#include "file_viewer.h"

#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fire {

namespace {

constexpr UINT   kMsgViewerLoaded = WM_APP + 61;
constexpr size_t kMaxTextBytes    = 2 * 1024 * 1024; // 2 MB cap for instant preview
constexpr size_t kMaxHexBytes     = 64 * 1024;       // 64 KB hex dump

bool is_image_ext(const std::wstring& path) {
    std::wstring ext = std::filesystem::path(path).extension().wstring();
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" ||
           ext == L".gif" || ext == L".ico" || ext == L".webp" || ext == L".tif" || ext == L".tiff";
}

std::wstring format_bytes(uint64_t b) {
    wchar_t buf[32]{};
    if (b >= 1024ULL * 1024 * 1024) swprintf_s(buf, L"%.1f GB", b / (1024.0 * 1024.0 * 1024.0));
    else if (b >= 1024ULL * 1024)   swprintf_s(buf, L"%.1f MB", b / (1024.0 * 1024.0));
    else if (b >= 1024ULL)          swprintf_s(buf, L"%.1f KB", b / 1024.0);
    else                            swprintf_s(buf, L"%llu B", static_cast<unsigned long long>(b));
    return buf;
}

std::vector<std::wstring> build_hex_lines(const std::string& raw) {
    size_t len = std::min(raw.size(), kMaxHexBytes);
    std::vector<std::wstring> out;
    out.reserve((len + 15) / 16);
    for (size_t off = 0; off < len; off += 16) {
        wchar_t line[128]{};
        int pos = swprintf_s(line, L"%08zX: ", off);
        for (size_t i = 0; i < 16; ++i) {
            if (off + i < len) {
                pos += swprintf_s(line + pos, 128 - pos, L"%02X ", static_cast<unsigned char>(raw[off + i]));
            } else {
                pos += swprintf_s(line + pos, 128 - pos, L"   ");
            }
            if (i == 7) pos += swprintf_s(line + pos, 128 - pos, L" ");
        }
        pos += swprintf_s(line + pos, 128 - pos, L"| ");
        for (size_t i = 0; i < 16 && off + i < len; ++i) {
            unsigned char c = static_cast<unsigned char>(raw[off + i]);
            line[pos++] = (c >= 32 && c < 127) ? static_cast<wchar_t>(c) : L'.';
        }
        line[pos] = L'\0';
        out.emplace_back(line);
    }
    return out;
}

bool decode_image_wic(const std::wstring& path,
                      farui::IconPixels& out_px,
                      uint32_t& orig_w,
                      uint32_t& orig_h) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.GetAddressOf())))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnLoad,
                                                  decoder.GetAddressOf()))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return false;

    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) return false;
    orig_w = w;
    orig_h = h;

    // Convert to 32bpp PBGRA BEFORE scaling so indexed/palette, grayscale, and 16-bit PNGs
    // never fail IWICBitmapScaler (which rejects several non-32bpp source formats).
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(factory->CreateFormatConverter(conv.GetAddressOf()))) return false;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut))) {
        return false;
    }

    ComPtr<IWICBitmapSource> src = conv;
    // Cap decoded bitmap to 1600x1200 to keep memory & upload fast
    if (w > 1600 || h > 1200) {
        double scale = std::min(1600.0 / w, 1200.0 / h);
        UINT nw = std::max<UINT>(1, static_cast<UINT>(std::round(w * scale)));
        UINT nh = std::max<UINT>(1, static_cast<UINT>(std::round(h * scale)));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(factory->CreateBitmapScaler(scaler.GetAddressOf())) &&
            SUCCEEDED(scaler->Initialize(conv.Get(), nw, nh, WICBitmapInterpolationModeFant))) {
            src = scaler;
            w = nw;
            h = nh;
        }
    }

    out_px.width = static_cast<int>(w);
    out_px.height = static_cast<int>(h);
    out_px.bgra.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(src->CopyPixels(nullptr, w * 4, static_cast<UINT>(out_px.bgra.size()), out_px.bgra.data()))) {
        out_px.bgra.clear();
        return false;
    }
    return true;
}

bool decode_text_lines(const std::string& raw, std::vector<std::wstring>& out_lines) {
    if (raw.empty()) return true;

    // Check UTF-16 LE BOM
    std::wstring content;
    if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF &&
        static_cast<unsigned char>(raw[1]) == 0xFE) {
        size_t wlen = (raw.size() - 2) / 2;
        content.resize(wlen);
        memcpy(content.data(), raw.data() + 2, wlen * sizeof(wchar_t));
    } else {
        // Heuristic: if NUL bytes appear in first 4KB, treat as binary
        size_t probe = std::min<size_t>(raw.size(), 4096);
        for (size_t i = 0; i < probe; ++i) {
            if (raw[i] == '\0') return false;
        }
        size_t off = (raw.size() >= 3 &&
                      static_cast<unsigned char>(raw[0]) == 0xEF &&
                      static_cast<unsigned char>(raw[1]) == 0xBB &&
                      static_cast<unsigned char>(raw[2]) == 0xBF) ? 3 : 0;
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                    raw.data() + off, static_cast<int>(raw.size() - off), nullptr, 0);
        UINT cp = CP_UTF8;
        DWORD fl = MB_ERR_INVALID_CHARS;
        if (n <= 0) {
            cp = CP_ACP;
            fl = 0;
            n = MultiByteToWideChar(cp, fl, raw.data() + off, static_cast<int>(raw.size() - off), nullptr, 0);
        }
        if (n > 0) {
            content.resize(static_cast<size_t>(n));
            MultiByteToWideChar(cp, fl, raw.data() + off, static_cast<int>(raw.size() - off), content.data(), n);
        }
    }

    std::wstring cur;
    for (size_t i = 0; i < content.size(); ++i) {
        wchar_t ch = content[i];
        if (ch == L'\r') {
            if (i + 1 < content.size() && content[i + 1] == L'\n') ++i;
            out_lines.push_back(std::move(cur));
            cur.clear();
        } else if (ch == L'\n') {
            out_lines.push_back(std::move(cur));
            cur.clear();
        } else if (ch == L'\t') {
            cur.append(L"    ");
        } else if (ch >= 0x20) {
            cur.push_back(ch);
        }
    }
    if (!cur.empty() || out_lines.empty()) out_lines.push_back(std::move(cur));
    return true;
}

} // namespace

FileViewerWindow::FileViewerWindow() : state_(std::make_shared<SharedState>()) {}

FileViewerWindow::~FileViewerWindow() {
    state_->alive.store(false);
}

void FileViewerWindow::open(HINSTANCE hinst,
                            const farui::Theme& theme,
                            const std::wstring& file_path,
                            std::function<void()> on_close,
                            bool topmost) {
    theme_ = theme;
    file_path_ = file_path;
    file_name_ = std::filesystem::path(file_path).filename().wstring();
    on_close_ = std::move(on_close);
    scroll_top_ = 0;
    force_hex_ = false;
    img_zoom_ = 1.0f;
    find_open_ = false;
    find_query_.clear();
    find_match_line_ = -1;
    toast_.clear();

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_paint = [this](farui::Canvas& cv, const farui::Rect& r) { paint(cv, r); };
        ev.on_keydown = [this](WPARAM vk, bool, bool) { on_keydown(vk); };
        ev.on_char = [this](wchar_t ch) { on_char(ch); };
        ev.on_mouse_leave = [this]() {
            if (close_hovered_) { close_hovered_ = false; win_.invalidate(); }
        };
        ev.on_mouse_move = [this](int x, int y) {
            bool ch = close_rc_.contains(static_cast<float>(x), static_cast<float>(y));
            if (ch != close_hovered_) { close_hovered_ = ch; win_.invalidate(); }
            SetCursor(LoadCursorW(nullptr, ch ? IDC_HAND : IDC_ARROW));
        };
        ev.on_mouse_down = [this](int x, int y, bool right, bool) {
            if (!right && close_rc_.contains(static_cast<float>(x), static_cast<float>(y))) {
                close();
            }
        };
        ev.on_wheel = [this](int delta) {
            std::lock_guard<std::mutex> lock(state_->mtx);
            if (state_->kind == ViewKind::Image && !force_hex_) {
                img_zoom_ = std::clamp(img_zoom_ * (delta > 0 ? 1.15f : 0.87f), 0.2f, 5.0f);
            } else {
                const auto& vec = (force_hex_ || state_->kind == ViewKind::Hex)
                                      ? state_->hex_lines : state_->text_lines;
                int max_s = std::max(0, static_cast<int>(vec.size()) - last_view_lines_);
                scroll_top_ = std::clamp(scroll_top_ + (delta < 0 ? 3 : -3), 0, max_s);
            }
            win_.invalidate();
        };
        ev.on_message = [this](UINT msg, WPARAM, LPARAM, LRESULT& out) {
            if (msg == WM_CLOSE) { close(); out = 0; return true; }
            if (msg == kMsgViewerLoaded) { win_.invalidate(); out = 0; return true; }
            return false;
        };

        if (!win_.create(hinst, L"FireFileViewerClass", L"Fire Viewer",
                         farui::WindowMode::App, 1120, 720, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    float s = win_.dpi_scale();
    win_.show_centered(static_cast<int>(std::round(1120.0f * s)),
                       static_cast<int>(std::round(720.0f * s)), 0.08f);
    start_load();
}

void FileViewerWindow::open_side_panel(HINSTANCE hinst,
                                       const farui::Theme& theme,
                                       HWND anchor_hwnd,
                                       const std::wstring& file_path,
                                       bool topmost) {
    theme_ = theme;
    on_close_ = nullptr;
    scroll_top_ = 0;
    force_hex_ = false;
    img_zoom_ = 1.0f;
    find_open_ = false;
    find_query_.clear();
    find_match_line_ = -1;
    toast_.clear();

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_paint = [this](farui::Canvas& cv, const farui::Rect& r) { paint(cv, r); };
        ev.on_message = [this](UINT msg, WPARAM, LPARAM, LRESULT& out) {
            if (msg == kMsgViewerLoaded) { win_.invalidate(); out = 0; return true; }
            return false;
        };
        if (!win_.create(hinst, L"FireQuickViewPanelClass", L"Fire Quick View",
                         farui::WindowMode::SidePanel, 480, 560, std::move(ev), anchor_hwnd, 0)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    reposition_beside(anchor_hwnd);
    set_file(file_path);
}

void FileViewerWindow::reposition_beside(HWND anchor_hwnd) {
    if (!created_ || !anchor_hwnd) return;
    RECT rc{};
    if (!GetWindowRect(anchor_hwnd, &rc)) return;
    float s = win_.dpi_scale();
    int gap = static_cast<int>(std::round(8.0f * s));
    int pw = static_cast<int>(std::round(480.0f * s));
    int ph = std::max(static_cast<int>(std::round(320.0f * s)), static_cast<int>(rc.bottom - rc.top));
    int px = rc.right + gap;
    int py = rc.top;

    HMONITOR mon = MonitorFromWindow(anchor_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (px + pw > mi.rcWork.right) {
            pw = std::max(static_cast<int>(std::round(280.0f * s)), static_cast<int>(mi.rcWork.right - px));
        }
    }
    win_.set_bounds(px, py, pw, ph, true, false);
}

void FileViewerWindow::set_file(const std::wstring& file_path) {
    if (file_path == file_path_ && state_->kind != ViewKind::Loading) return;
    file_path_ = file_path;
    file_name_ = file_path.empty() ? L"" : std::filesystem::path(file_path).filename().wstring();
    scroll_top_ = 0;
    force_hex_ = false;
    img_zoom_ = 1.0f;
    if (file_path_.empty()) {
        std::lock_guard<std::mutex> lock(state_->mtx);
        ++state_->load_gen;
        state_->kind = ViewKind::Error;
        state_->error_msg = L"Select a file to preview (Ctrl+Q to close)";
        win_.invalidate();
        return;
    }
    start_load();
}

void FileViewerWindow::close() {
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        ++state_->load_gen;
    }
    win_.hide();
    auto cb = std::move(on_close_);
    on_close_ = nullptr;
    if (cb) cb();
}

void FileViewerWindow::start_load() {
    uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        gen = ++state_->load_gen;
        state_->kind = ViewKind::Loading;
        state_->text_lines.clear();
        state_->hex_lines.clear();
        state_->image_pixels = {};
        state_->error_msg.clear();
        state_->file_size = 0;
        state_->truncated = false;
    }
    win_.invalidate();

    auto st = state_;
    std::wstring path = file_path_;
    HWND target_hwnd = win_.hwnd();

    std::thread([st, gen, path, target_hwnd]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        std::error_code ec;
        uint64_t fsize = std::filesystem::file_size(path, ec);
        if (ec) {
            std::lock_guard<std::mutex> lock(st->mtx);
            if (gen == st->load_gen) {
                st->kind = ViewKind::Error;
                st->error_msg = L"Cannot read file: " + path;
            }
            CoUninitialize();
            if (target_hwnd && st->alive.load()) PostMessageW(target_hwnd, kMsgViewerLoaded, 0, 0);
            return;
        }

        if (is_image_ext(path)) {
            farui::IconPixels px;
            uint32_t ow = 0, oh = 0;
            if (decode_image_wic(path, px, ow, oh)) {
                std::lock_guard<std::mutex> lock(st->mtx);
                if (gen == st->load_gen) {
                    st->kind = ViewKind::Image;
                    st->file_size = fsize;
                    st->image_pixels = std::move(px);
                    st->orig_img_w = ow;
                    st->orig_img_h = oh;
                    st->image_id = gen;
                }
                CoUninitialize();
                if (target_hwnd && st->alive.load()) PostMessageW(target_hwnd, kMsgViewerLoaded, 0, 0);
                return;
            }
        }

        std::ifstream f(path, std::ios::binary);
        if (!f.is_open()) {
            std::lock_guard<std::mutex> lock(st->mtx);
            if (gen == st->load_gen) {
                st->kind = ViewKind::Error;
                st->error_msg = L"Permission denied or file in use.";
            }
            CoUninitialize();
            if (target_hwnd && st->alive.load()) PostMessageW(target_hwnd, kMsgViewerLoaded, 0, 0);
            return;
        }

        size_t to_read = static_cast<size_t>(std::min<uint64_t>(fsize, kMaxTextBytes));
        std::string raw(to_read, '\0');
        if (to_read > 0) {
            f.read(raw.data(), static_cast<std::streamsize>(to_read));
            raw.resize(static_cast<size_t>(f.gcount()));
        }

        std::vector<std::wstring> text_lines;
        bool is_text = decode_text_lines(raw, text_lines);
        std::vector<std::wstring> hex_lines = build_hex_lines(raw);

        {
            std::lock_guard<std::mutex> lock(st->mtx);
            if (gen == st->load_gen) {
                st->file_size = fsize;
                st->truncated = (fsize > kMaxTextBytes);
                st->kind = is_text ? ViewKind::Text : ViewKind::Hex;
                st->text_lines = std::move(text_lines);
                st->hex_lines = std::move(hex_lines);
            }
        }

        CoUninitialize();
        if (target_hwnd && st->alive.load()) PostMessageW(target_hwnd, kMsgViewerLoaded, 0, 0);
    }).detach();
}

void FileViewerWindow::on_char(wchar_t ch) {
    if (!find_open_) return;
    if (ch >= 32 && ch != 127) {
        find_query_.push_back(ch);
        jump_find_match(0);
        win_.invalidate();
    }
}

void FileViewerWindow::jump_find_match(int dir) {
    if (find_query_.empty()) { find_match_line_ = -1; return; }
    std::wstring qlo = find_query_;
    for (auto& c : qlo) c = static_cast<wchar_t>(towlower(c));

    std::lock_guard<std::mutex> lock(state_->mtx);
    const auto& vec = (force_hex_ || state_->kind == ViewKind::Hex) ? state_->hex_lines : state_->text_lines;
    int n = static_cast<int>(vec.size());
    if (n == 0) { find_match_line_ = -1; return; }

    int start = (find_match_line_ < 0 || find_match_line_ >= n) ? 0 : find_match_line_;
    if (dir > 0) start = (start + 1) % n;
    else if (dir < 0) start = (start - 1 + n) % n;

    for (int step = 0; step < n; ++step) {
        int idx = (dir < 0) ? ((start - step + n) % n) : ((start + step) % n);
        std::wstring lo = vec[idx];
        for (auto& c : lo) c = static_cast<wchar_t>(towlower(c));
        if (lo.find(qlo) != std::wstring::npos) {
            find_match_line_ = idx;
            scroll_top_ = std::max(0, idx - last_view_lines_ / 3);
            return;
        }
    }
    find_match_line_ = -1;
}

void FileViewerWindow::copy_all_text() {
    std::wstring all;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        const auto& vec = (force_hex_ || state_->kind == ViewKind::Hex) ? state_->hex_lines : state_->text_lines;
        for (const auto& ln : vec) {
            all.append(ln);
            all.append(L"\r\n");
        }
    }
    if (all.empty()) return;
    if (OpenClipboard(win_.hwnd())) {
        EmptyClipboard();
        size_t bytes = (all.size() + 1) * sizeof(wchar_t);
        HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hmem) {
            void* dst = GlobalLock(hmem);
            if (dst) {
                memcpy(dst, all.c_str(), bytes);
                GlobalUnlock(hmem);
                if (!SetClipboardData(CF_UNICODETEXT, hmem)) GlobalFree(hmem);
            } else {
                GlobalFree(hmem);
            }
        }
        CloseClipboard();
        toast_ = L"Copied to clipboard";
        toast_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        win_.invalidate();
    }
}

void FileViewerWindow::on_keydown(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (ctrl && vk == 'F') {
        find_open_ = !find_open_;
        if (!find_open_) find_match_line_ = -1;
        win_.invalidate();
        return;
    }

    if (find_open_) {
        if (vk == VK_ESCAPE) { find_open_ = false; find_match_line_ = -1; win_.invalidate(); return; }
        if (vk == VK_BACK) {
            if (!find_query_.empty()) { find_query_.pop_back(); jump_find_match(0); win_.invalidate(); }
            return;
        }
        if (vk == VK_RETURN || vk == VK_F3) { jump_find_match(shift ? -1 : 1); win_.invalidate(); return; }
        return;
    }

    if (vk == VK_ESCAPE) { close(); return; }
    if (ctrl && vk == 'C') { copy_all_text(); return; }
    if (vk == VK_F3 && !find_query_.empty()) { jump_find_match(shift ? -1 : 1); win_.invalidate(); return; }
    if (!ctrl && vk == 'L') { show_line_nums_ = !show_line_nums_; win_.invalidate(); return; }
    if (!ctrl && vk == 'W') { wrap_lines_ = !wrap_lines_; win_.invalidate(); return; }
    if (!ctrl && vk == 'H') { force_hex_ = !force_hex_; scroll_top_ = 0; win_.invalidate(); return; }
    if (vk == VK_OEM_PLUS || vk == VK_ADD) { img_zoom_ = std::min(5.0f, img_zoom_ * 1.2f); win_.invalidate(); return; }
    if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) { img_zoom_ = std::max(0.2f, img_zoom_ / 1.2f); win_.invalidate(); return; }
    if (vk == '0') { img_zoom_ = 1.0f; win_.invalidate(); return; }

    int total = 0;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        const auto& vec = (force_hex_ || state_->kind == ViewKind::Hex) ? state_->hex_lines : state_->text_lines;
        total = static_cast<int>(vec.size());
    }
    int max_s = std::max(0, total - last_view_lines_);
    switch (vk) {
        case VK_UP:    scroll_top_ = std::max(0, scroll_top_ - 1); win_.invalidate(); break;
        case VK_DOWN:  scroll_top_ = std::min(max_s, scroll_top_ + 1); win_.invalidate(); break;
        case VK_PRIOR: scroll_top_ = std::max(0, scroll_top_ - last_view_lines_); win_.invalidate(); break;
        case VK_NEXT:  scroll_top_ = std::min(max_s, scroll_top_ + last_view_lines_); win_.invalidate(); break;
        case VK_HOME:  scroll_top_ = 0; win_.invalidate(); break;
        case VK_END:   scroll_top_ = max_s; win_.invalidate(); break;
    }
}

void FileViewerWindow::paint(farui::Canvas& cv, const farui::Rect& bounds) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    cv.fill_rect(bounds, t.bg);

    ViewKind kind = ViewKind::Loading;
    uint64_t fsize = 0;
    bool trunc = false;
    uint32_t ow = 0, oh = 0;
    uint64_t img_id = 0;
    std::wstring err;
    int total = 0;
    std::vector<std::wstring> vis_lines;

    float line_h = std::round((t.font_size + 4.0f) * s);
    float b1 = std::round((t.font_size * 0.65f) * s) + 0.5f;
    float hdr_h = std::round((t.font_size + 8.0f) * s);
    float approx_h = std::max(line_h, bounds.h - (b1 + 3.0f * s) * 2.0f - hdr_h - 16.0f * s);
    int vis = std::max(1, static_cast<int>(approx_h / line_h));
    last_view_lines_ = vis;

    std::lock_guard<std::mutex> lock(state_->mtx);
    kind = state_->kind;
    fsize = state_->file_size;
    trunc = state_->truncated;
    ow = state_->orig_img_w;
    oh = state_->orig_img_h;
    img_id = state_->image_id;
    err = state_->error_msg;

    bool showing_hex = (force_hex_ || kind == ViewKind::Hex);
    const auto& vec = showing_hex ? state_->hex_lines : state_->text_lines;
    total = static_cast<int>(vec.size());
    int max_s = std::max(0, total - vis);
    scroll_top_ = std::clamp(scroll_top_, 0, max_s);

    std::wstring meta;
    if (kind == ViewKind::Image && !force_hex_) {
        meta = L" [" + std::to_wstring(ow) + L"\u00D7" + std::to_wstring(oh) +
               L" \u00B7 " + format_bytes(fsize) + L"]";
    } else if (kind != ViewKind::Loading && kind != ViewKind::Error) {
        meta = L" [" + std::wstring(showing_hex ? L"HEX" : L"TEXT") +
               L" \u00B7 " + format_bytes(fsize) + (trunc ? L" (2MB preview)]" : L"]");
    }

    std::wstring title = file_name_.empty() ? L" QUICK VIEW " : (L" VIEW: " + file_name_ + meta + L" ");
    bool is_side = (win_.mode() == farui::WindowMode::SidePanel);
    std::wstring hints = is_side
        ? L" Ctrl+Q:Close  F3/Shift+Enter:Full View "
        : ((kind == ViewKind::Image && !force_hex_)
               ? L" +/-/Wheel:Zoom  0:Fit  Esc:Close "
               : L" Ctrl+F:Find  L:Lines  W:Wrap  H:Hex  Ctrl+C:Copy  Esc:Close ");

    auto box = cv.double_box(bounds, title, hints, !is_side, close_hovered_);
    close_rc_ = box.close_rect;

    farui::Rect inner = box.inner.inset(8.0f * s, 4.0f * s);
    farui::Rect hdr_rc = inner.split_top(hdr_h, 4.0f * s);
    cv.fill_rect(hdr_rc, t.input_bg);
    farui::Rect hdr_txt = hdr_rc.inset(6.0f * s, 0.0f);
    if (!toast_.empty() && std::chrono::steady_clock::now() < toast_until_) {
        farui::Rect tr = hdr_txt.split_right(170.0f * s, 6.0f * s);
        cv.text(tr, toast_, t.match_fg, farui::FontRole::Small, farui::Align::Right);
    }
    cv.text(hdr_txt, file_path_, t.prompt_fg, farui::FontRole::Small, farui::Align::Left, true);
    cv.hline(box.inner.x, box.inner.right(), hdr_rc.bottom() + 2.0f * s, t.border, 1.0f);

    if (find_open_ && kind != ViewKind::Image) {
        farui::Rect find_rc = inner.split_bottom(hdr_h, 4.0f * s);
        cv.fill_rect(find_rc, t.input_bg);
        cv.stroke_rect(find_rc, t.prompt_fg, 1.0f);
        std::wstring ftxt = L"Find: " + find_query_ + L"_";
        if (!find_query_.empty()) {
            ftxt += (find_match_line_ >= 0)
                ? (L"   [Line " + std::to_wstring(find_match_line_ + 1) + L"  Enter/F3:Next]")
                : L"   [No match]";
        }
        cv.text(find_rc.inset(6.0f * s, 0.0f), ftxt, t.match_fg, farui::FontRole::Small, farui::Align::Left, true);
    }

    if (kind == ViewKind::Loading) {
        cv.text(inner, L"Loading...", t.item_dim_fg, farui::FontRole::Main, farui::Align::Center);
        return;
    }
    if (kind == ViewKind::Error) {
        cv.text(inner, err, 0xFF6666, farui::FontRole::Main, farui::Align::Center, true);
        return;
    }

    if (kind == ViewKind::Image && !force_hex_ && !state_->image_pixels.bgra.empty()) {
        float iw = static_cast<float>(state_->image_pixels.width);
        float ih = static_cast<float>(state_->image_pixels.height);
        float fit_scale = std::min(inner.w / iw, inner.h / ih);
        float dw = std::min(inner.w, iw * fit_scale * img_zoom_);
        float dh = std::min(inner.h, ih * fit_scale * img_zoom_);
        farui::Rect img_rc{
            std::round(inner.x + (inner.w - dw) * 0.5f),
            std::round(inner.y + (inner.h - dh) * 0.5f),
            std::round(dw), std::round(dh)
        };
        cv.draw_icon(img_rc, &state_->image_pixels, img_id);
        return;
    }

    farui::Rect text_area = inner;
    text_area.w = std::max(40.0f, text_area.w - 10.0f * s);
    float gutter_w = (!showing_hex && show_line_nums_) ? (54.0f * s) : 0.0f;
    float ch_w = std::max(6.0f, cv.measure_text_width(L"M", farui::FontRole::Small));
    size_t max_cols = std::max<size_t>(20, static_cast<size_t>((text_area.w - gutter_w) / ch_w));

    int draw_row = 0;
    for (int i = 0; i < vis && (scroll_top_ + i) < total && draw_row < vis; ++i) {
        int abs_idx = scroll_top_ + i;
        const std::wstring& ln = vec[abs_idx];
        bool is_found = (find_match_line_ >= 0 && abs_idx == find_match_line_);

        if (!wrap_lines_ || ln.size() <= max_cols) {
            farui::Rect row_rc{ text_area.x, text_area.y + draw_row * line_h, text_area.w, line_h };
            if (is_found) cv.fill_rect(row_rc, t.sel_bg);
            if (gutter_w > 0.0f) {
                farui::Rect grc = row_rc.split_left(gutter_w, 6.0f * s);
                cv.text(grc, std::to_wstring(abs_idx + 1), t.item_dim_fg, farui::FontRole::Small, farui::Align::Right);
            }
            cv.text(row_rc, ln, is_found ? t.sel_fg : t.item_fg, farui::FontRole::Small, farui::Align::Left, true);
            ++draw_row;
        } else {
            for (size_t pos = 0; pos < ln.size() && draw_row < vis; pos += max_cols) {
                farui::Rect row_rc{ text_area.x, text_area.y + draw_row * line_h, text_area.w, line_h };
                if (is_found) cv.fill_rect(row_rc, t.sel_bg);
                if (gutter_w > 0.0f) {
                    farui::Rect grc = row_rc.split_left(gutter_w, 6.0f * s);
                    if (pos == 0) {
                        cv.text(grc, std::to_wstring(abs_idx + 1), t.item_dim_fg, farui::FontRole::Small, farui::Align::Right);
                    }
                }
                cv.text(row_rc, std::wstring_view(ln).substr(pos, max_cols),
                        is_found ? t.sel_fg : t.item_fg, farui::FontRole::Small, farui::Align::Left, true);
                ++draw_row;
            }
        }
    }

    if (total > vis) {
        cv.scrollbar(box.inner.right() - 4.0f * s, inner.y, inner.bottom(), total, vis, scroll_top_);
    }
}

} // namespace fire

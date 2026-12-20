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
                            farui::Window* parent,
                            bool topmost) {
    theme_ = theme;
    file_path_ = file_path;
    file_name_ = std::filesystem::path(file_path).filename().wstring();
    force_hex_ = false;
    img_zoom_ = 1.0f;

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_draw = [this](farui::Screen& screen, const farui::Theme& t) { draw(screen, t); };
        ev.on_paint = [this](farui::Canvas& cv) { paint_image(cv); };
        ev.on_keydown = [this](WPARAM vk, bool, bool) { on_keydown(vk); };
        ev.on_close = [this]() { close(); };
        ev.on_wheel = [this](int delta) {
            if (!shows_image()) return text_.wheel(delta);
            img_zoom_ = std::clamp(img_zoom_ * (delta > 0 ? 1.15f : 0.87f), 0.2f, 5.0f);
            win_.invalidate();
        };
        ev.on_message = [this](UINT msg, WPARAM, LPARAM, LRESULT& out) {
            if (msg == kMsgViewerLoaded) { win_.invalidate(); out = 0; return true; }
            return false;
        };

        attach_text(ev);

        if (!win_.create(hinst, L"FireFileViewerClass", L"Fire Viewer",
                         farui::WindowMode::App, 1120, 720, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    win_.set_parent(parent);
    win_.move_to_cursor_monitor();
    float s = win_.dpi_scale();
    SIZE size = win_.whole_cells(static_cast<int>(std::round(1120.0f * s)), static_cast<int>(std::round(720.0f * s)));
    win_.show_centered(size.cx, size.cy, 0.08f);
    text_.reset();
    start_load();
}

void FileViewerWindow::open_side_panel(HINSTANCE hinst,
                                       const farui::Theme& theme,
                                       HWND anchor_hwnd,
                                       const std::wstring& file_path,
                                       bool topmost) {
    theme_ = theme;
    force_hex_ = false;
    img_zoom_ = 1.0f;

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_draw = [this](farui::Screen& screen, const farui::Theme& t) { draw(screen, t); };
        ev.on_paint = [this](farui::Canvas& cv) { paint_image(cv); };
        ev.on_message = [this](UINT msg, WPARAM, LPARAM, LRESULT& out) {
            if (msg == kMsgViewerLoaded) { win_.invalidate(); out = 0; return true; }
            return false;
        };
        attach_text(ev);
        if (!win_.create(hinst, L"FireQuickViewPanelClass", L"Fire Quick View",
                         farui::WindowMode::SidePanel, 480, 560, std::move(ev), anchor_hwnd, 0)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    reposition_beside(anchor_hwnd);
    text_.reset();
    set_file(file_path);
}

void FileViewerWindow::reposition_beside(HWND anchor_hwnd) {
    if (!created_ || !anchor_hwnd) return;
    RECT rc{};
    if (!GetWindowRect(anchor_hwnd, &rc)) return;
    win_.set_dpi(GetDpiForWindow(anchor_hwnd));
    float s = win_.dpi_scale();
    int px = rc.right + win_.cell().w;
    int py = rc.top;
    int pw = static_cast<int>(std::round(480.0f * s));
    int ph = std::max(static_cast<int>(std::round(320.0f * s)), static_cast<int>(rc.bottom - rc.top));
    int room = static_cast<int>(win_.work_area_at(anchor_hwnd).right) - px;
    if (pw > room) pw = std::max(static_cast<int>(std::round(280.0f * s)), room);
    farui::CellSize cell = win_.cell();
    if (cell.w > 0 && cell.h > 0) {
        pw -= pw % cell.w;
        ph = (ph + cell.h / 2) / cell.h * cell.h;
    }
    win_.set_bounds(px, py, pw, ph, true, false);
}

void FileViewerWindow::set_file(const std::wstring& file_path) {
    if (file_path == file_path_ && state_->kind != ViewKind::Loading) return;
    file_path_ = file_path;
    file_name_ = file_path.empty() ? L"" : std::filesystem::path(file_path).filename().wstring();
    text_.to_start();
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

bool FileViewerWindow::shows_image() const {
    std::lock_guard<std::mutex> lock(state_->mtx);
    return state_->kind == ViewKind::Image && !force_hex_;
}

void FileViewerWindow::attach_text(farui::WindowEvents& ev) {
    text_.attach(win_, ev, [this](const farui::TextViewer::Read& read) {
        std::lock_guard<std::mutex> lock(state_->mtx);
        if (state_->kind == ViewKind::Loading || state_->kind == ViewKind::Error) read({}); // a message is shown
        else read(force_hex_ || state_->kind == ViewKind::Hex ? state_->hex_lines : state_->text_lines);
    });
}

void FileViewerWindow::on_keydown(WPARAM vk) {
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if ((text_.finding() || !shows_image()) && text_.key(vk)) return;

    if (vk == VK_ESCAPE) { close(); return; }
    if (!ctrl && vk == 'L') show_line_nums_ = !show_line_nums_;
    else if (!ctrl && vk == 'H') { force_hex_ = !force_hex_; text_.to_start(); }
    else if (vk == VK_OEM_PLUS || vk == VK_ADD) img_zoom_ = std::min(5.0f, img_zoom_ * 1.2f);
    else if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) img_zoom_ = std::max(0.2f, img_zoom_ / 1.2f);
    else if (vk == '0') img_zoom_ = 1.0f;
    else return;
    win_.invalidate();
}

void FileViewerWindow::draw(farui::Screen& screen, const farui::Theme& t) {
    ViewKind kind = ViewKind::Loading;
    uint64_t fsize = 0;
    bool trunc = false;
    uint32_t ow = 0, oh = 0;
    std::wstring err;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        kind = state_->kind;
        fsize = state_->file_size;
        trunc = state_->truncated;
        ow = state_->orig_img_w;
        oh = state_->orig_img_h;
        err = state_->error_msg;
    }
    const bool showing_hex = force_hex_ || kind == ViewKind::Hex;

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

    win_.draw_frame(screen, t, { .title = title, .hints = hints, .close = !is_side });
    text_.line_numbers = show_line_nums_ && !showing_hex;
    text_.draw(screen, t, file_path_);

    const farui::Cells& inner = text_.text_area();
    image_area_ = {};
    if (kind == ViewKind::Loading) {
        put_aligned(screen, { inner.x, inner.y + inner.h / 2, inner.w, 1 }, L"Loading...", farui::Align::Center,
                    t.item_dim_fg, t.bg);
        return;
    }
    if (kind == ViewKind::Error) {
        auto lines = farui::wrap_text(err, inner.w);
        farui::Cells row{ inner.x, inner.y + std::max(0, (inner.h - static_cast<int>(lines.size())) / 2), inner.w, 1 };
        for (const auto& line : lines) {
            if (row.y < inner.bottom()) put_aligned(screen, row, line, farui::Align::Center, 0xFF6666, t.bg);
            ++row.y;
        }
        return;
    }
    if (kind == ViewKind::Image && !force_hex_) image_area_ = inner;
}

// The image is pixels over the cells that draw() has left free for it.
void FileViewerWindow::paint_image(farui::Canvas& cv) {
    if (image_area_.empty()) return;
    std::lock_guard<std::mutex> lock(state_->mtx);
    const farui::IconPixels& image = state_->image_pixels;
    if (image.bgra.empty()) return;
    const farui::CellSize cell = cv.cell_size();
    float w = static_cast<float>(image_area_.w * cell.w), h = static_cast<float>(image_area_.h * cell.h);
    float iw = static_cast<float>(image.width), ih = static_cast<float>(image.height);
    float fit = std::min(w / iw, h / ih);
    float dw = std::round(std::min(w, iw * fit * img_zoom_)), dh = std::round(std::min(h, ih * fit * img_zoom_));
    cv.draw_icon({ static_cast<float>(image_area_.x * cell.w) + std::round((w - dw) * 0.5f),
                   static_cast<float>(image_area_.y * cell.h) + std::round((h - dh) * 0.5f), dw, dh },
                 &image, state_->image_id);
}

} // namespace fire

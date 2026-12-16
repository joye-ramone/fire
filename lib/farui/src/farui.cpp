#include "farui/farui.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace farui {

PopupWindow::~PopupWindow() {
    release_d2d();
}

D2D1_COLOR_F PopupWindow::color_from_rgb(uint32_t rgb, float a) {
    return D2D1::ColorF(
        ((rgb >> 16) & 0xFF) / 255.0f,
        ((rgb >> 8) & 0xFF) / 255.0f,
        (rgb & 0xFF) / 255.0f,
        a);
}

bool PopupWindow::create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title, Callbacks cb) {
    hinst_ = hinst;
    cb_ = std::move(cb);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_factory_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf())))) {
        return false;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &PopupWindow::wnd_proc;
    wc.hInstance = hinst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = class_name;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        class_name,
        title,
        WS_POPUP,
        CW_USEDEFAULT, CW_USEDEFAULT, base_width_, 460,
        nullptr, nullptr, hinst_, this);

    if (!hwnd_) return false;

    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    return true;
}

void PopupWindow::configure(const Theme& theme, int width, int max_visible) {
    theme_ = theme;
    base_width_ = width;
    max_visible_ = max_visible;
    release_d2d();
    if (visible_) {
        update_size();
        invalidate();
    }
}

void PopupWindow::show_centered(const ViewModel& vm) {
    vm_ = vm;

    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);

    UINT dpi = GetDpiForWindow(hwnd_);
    dpi_scale_ = dpi > 0 ? (dpi / 96.0f) : 1.0f;

    update_size();

    int mon_w = mi.rcWork.right - mi.rcWork.left;
    int mon_h = mi.rcWork.bottom - mi.rcWork.top;
    int x = mi.rcWork.left + (mon_w - win_w_) / 2;
    int y = mi.rcWork.top + static_cast<int>(mon_h * 0.16f);

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, win_w_, win_h_, SWP_SHOWWINDOW);
    BringWindowToTop(hwnd_);
    if (!SetForegroundWindow(hwnd_)) {
        HWND fg = GetForegroundWindow();
        DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        DWORD my_tid = GetCurrentThreadId();
        if (fg_tid && fg_tid != my_tid) {
            AttachThreadInput(fg_tid, my_tid, TRUE);
            BringWindowToTop(hwnd_);
            SetForegroundWindow(hwnd_);
            AttachThreadInput(fg_tid, my_tid, FALSE);
        }
    }
    SetActiveWindow(hwnd_);
    SetFocus(hwnd_);
    visible_ = true;
    invalidate();
}

void PopupWindow::hide() {
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void PopupWindow::update_view(const ViewModel& vm) {
    vm_ = vm;
    update_size();
    invalidate();
}

void PopupWindow::invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void PopupWindow::update_size() {
    float s = dpi_scale_;
    row_h_ = std::round((theme_.font_size + 9.0f) * s);
    input_h_ = std::round((theme_.font_size + 16.0f) * s);
    tab_h_ = std::round((theme_.font_size + 6.0f) * s);
    status_h_ = std::round((theme_.font_size + 6.0f) * s);

    int rows = std::max(1, std::min(static_cast<int>(vm_.visible_rows.size()), max_visible_));

    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    win_w_ = static_cast<int>(std::round(base_width_ * s));
    float total_h = (b2 + 8.0f * s) + input_h_ + 4.0f * s + tab_h_ + 6.0f * s +
                    rows * row_h_ + 6.0f * s + status_h_ + (b2 + 8.0f * s);
    win_h_ = static_cast<int>(std::round(total_h));

    if (visible_ && hwnd_) {
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        SetWindowPos(hwnd_, HWND_TOPMOST, rc.left, rc.top, win_w_, win_h_, SWP_NOACTIVATE);
    }
    if (rt_) {
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(win_w_), static_cast<UINT32>(win_h_)));
    }
}

bool PopupWindow::init_d2d() {
    if (rt_) return true;

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
        static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top)));

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;

    if (FAILED(d2d_factory_->CreateHwndRenderTarget(
            props,
            D2D1::HwndRenderTargetProperties(hwnd_, size),
            rt_.GetAddressOf()))) {
        return false;
    }

    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    float s = dpi_scale_;
    dwrite_factory_->CreateTextFormat(
        theme_.font_name.c_str(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        theme_.font_size * s, L"en-us", font_main_.GetAddressOf());
    if (font_main_) {
        font_main_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        font_main_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    dwrite_factory_->CreateTextFormat(
        theme_.font_name.c_str(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        std::max(11.0f, theme_.font_size - 2.0f) * s, L"en-us", font_small_.GetAddressOf());
    if (font_small_) {
        font_small_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        font_small_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    rt_->CreateSolidColorBrush(color_from_rgb(theme_.bg),          brush_bg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.border),      brush_border_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.title_fg),    brush_title_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.input_bg),    brush_input_bg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.input_fg),    brush_input_fg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.prompt_fg),   brush_prompt_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_fg),     brush_item_fg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_dim_fg), brush_dim_fg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.sel_bg),      brush_sel_bg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.sel_fg),      brush_sel_fg_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.match_fg),    brush_match_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.hint_fg),     brush_hint_.GetAddressOf());
    return true;
}

void PopupWindow::release_d2d() {
    brush_hint_.Reset();
    brush_match_.Reset();
    brush_sel_fg_.Reset();
    brush_sel_bg_.Reset();
    brush_dim_fg_.Reset();
    brush_item_fg_.Reset();
    brush_prompt_.Reset();
    brush_input_fg_.Reset();
    brush_input_bg_.Reset();
    brush_title_.Reset();
    brush_border_.Reset();
    brush_bg_.Reset();
    font_small_.Reset();
    font_main_.Reset();
    rt_.Reset();
}

void PopupWindow::render() {
    if (!init_d2d()) return;

    float s = dpi_scale_;
    float w = static_cast<float>(win_w_);
    float h = static_cast<float>(win_h_);

    rt_->BeginDraw();
    rt_->Clear(color_from_rgb(theme_.bg));

    // --- Far Manager double-line border ---
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float border_mid = (b1 + b2) * 0.5f;
    rt_->DrawRectangle(D2D1::RectF(b1, b1, w - b1, h - b1), brush_border_.Get(), 1.0f);
    rt_->DrawRectangle(D2D1::RectF(b2, b2, w - b2, h - b2), brush_border_.Get(), 1.0f);

    // --- Top border centered title cutout ---
    if (font_small_ && !vm_.title.empty()) {
        float box_h = std::round((theme_.font_size + 4.0f) * s);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> title_layout;
        dwrite_factory_->CreateTextLayout(
            vm_.title.c_str(), static_cast<UINT32>(vm_.title.size()),
            font_small_.Get(), w, box_h, title_layout.GetAddressOf());
        if (title_layout) {
            DWRITE_TEXT_METRICS tm{};
            title_layout->GetMetrics(&tm);
            float tx = std::round((w - tm.width) * 0.5f);
            float ty = std::round(border_mid - box_h * 0.5f);
            rt_->FillRectangle(D2D1::RectF(tx - 4.0f * s, 0.0f, tx + tm.width + 4.0f * s, b2 + 2.0f), brush_bg_.Get());
            rt_->DrawTextLayout(D2D1::Point2F(tx, ty), title_layout.Get(), brush_title_.Get());
        }
    }

    // --- Input bar ---
    float content_l = b2 + 8.0f * s;
    float content_r = w - b2 - 8.0f * s;
    float input_top = b2 + 8.0f * s;
    float input_bot = input_top + input_h_;

    rt_->FillRectangle(D2D1::RectF(b2 + 1.0f, input_top, w - b2 - 1.0f, input_bot), brush_input_bg_.Get());

    if (font_main_) {
        rt_->DrawTextW(L">", 1, font_main_.Get(),
                       D2D1::RectF(content_l, input_top, content_l + 24.0f * s, input_bot),
                       brush_prompt_.Get());
        std::wstring display_q = vm_.query + L"_";
        rt_->DrawTextW(display_q.c_str(), static_cast<UINT32>(display_q.size()),
                       font_main_.Get(),
                       D2D1::RectF(content_l + 20.0f * s, input_top, content_r - 90.0f * s, input_bot),
                       brush_input_fg_.Get());
    }

    if (font_small_ && !vm_.counter.empty()) {
        font_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        rt_->DrawTextW(vm_.counter.c_str(), static_cast<UINT32>(vm_.counter.size()),
                       font_small_.Get(),
                       D2D1::RectF(content_r - 120.0f * s, input_top, content_r, input_bot),
                       brush_dim_fg_.Get());
        font_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    float sep1_y = std::round(input_bot + 2.0f * s) + 0.5f;
    rt_->DrawLine(D2D1::Point2F(b2, sep1_y), D2D1::Point2F(w - b2, sep1_y), brush_border_.Get(), 1.0f);

    // --- Tab strip or breadcrumb ---
    float tab_top = sep1_y + 2.0f * s;
    float tab_bot = tab_top + tab_h_;
    tab_rects_.clear();

    if (font_small_) {
        if (!vm_.breadcrumb.empty()) {
            rt_->DrawTextW(vm_.breadcrumb.c_str(), static_cast<UINT32>(vm_.breadcrumb.size()),
                           font_small_.Get(),
                           D2D1::RectF(content_l, tab_top, content_r, tab_bot),
                           brush_title_.Get());
        } else {
            float tx = content_l;
            float hpad = std::round(6.0f * s);
            for (int ti = 0; ti < static_cast<int>(vm_.tabs.size()); ++ti) {
                const auto& tab = vm_.tabs[ti];
                std::wstring full_lbl = tab.key_prefix + tab.label;
                Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
                dwrite_factory_->CreateTextLayout(
                    full_lbl.c_str(), static_cast<UINT32>(full_lbl.size()),
                    font_small_.Get(), w, tab_h_, tl.GetAddressOf());
                float text_w = 40.0f * s;
                bool active = (ti == vm_.active_tab);
                if (tl) {
                    DWRITE_TEXT_METRICS tm{};
                    tl->GetMetrics(&tm);
                    text_w = std::ceil(tm.width);
                    if (!tab.key_prefix.empty()) {
                        DWRITE_TEXT_RANGE num_range{ 0, static_cast<UINT32>(tab.key_prefix.size()) };
                        tl->SetDrawingEffect(active ? brush_sel_fg_.Get() : brush_prompt_.Get(), num_range);
                    }
                }
                float tw = text_w + hpad * 2.0f;
                D2D1_RECT_F trc = D2D1::RectF(tx, tab_top + 1.0f * s, tx + tw, tab_bot - 1.0f * s);
                tab_rects_.push_back(trc);

                if (active) {
                    rt_->FillRectangle(trc, brush_sel_bg_.Get());
                }
                if (tl) {
                    rt_->DrawTextLayout(D2D1::Point2F(std::round(tx + hpad), tab_top), tl.Get(),
                                        active ? brush_title_.Get() : brush_dim_fg_.Get());
                }
                tx += tw + 2.0f * s;
            }
        }
    }

    float sep_y = std::round(tab_bot + 2.0f * s) + 0.5f;
    rt_->DrawLine(D2D1::Point2F(b2, sep_y), D2D1::Point2F(w - b2, sep_y), brush_border_.Get(), 1.0f);

    // --- Results list ---
    float list_top = sep_y + 4.0f * s;
    int visible_count = static_cast<int>(vm_.visible_rows.size());

    if (visible_count == 0 && font_main_) {
        rt_->DrawTextW(vm_.empty_message.c_str(), static_cast<UINT32>(vm_.empty_message.size()),
                       font_main_.Get(),
                       D2D1::RectF(content_l + 20.0f * s, list_top, content_r, list_top + row_h_),
                       brush_dim_fg_.Get());
    }

    float mnemonic_w = 24.0f * s;
    float tag_w = 92.0f * s;

    for (int i = 0; i < visible_count; ++i) {
        const auto& row = vm_.visible_rows[i];
        bool is_sel = (i == vm_.selected_in_view);
        float ry = list_top + i * row_h_;

        if (is_sel) {
            rt_->FillRectangle(D2D1::RectF(b2 + 2.0f, ry, w - b2 - 2.0f, ry + row_h_), brush_sel_bg_.Get());
        }

        if (row.mnemonic != 0 && font_main_) {
            wchar_t hk[2] = { row.mnemonic, 0 };
            rt_->DrawTextW(hk, 1, font_main_.Get(),
                           D2D1::RectF(content_l, ry, content_l + mnemonic_w, ry + row_h_),
                           brush_match_.Get());
        }

        float title_l = content_l + mnemonic_w;
        float title_w = std::max(40.0f, (content_r - tag_w - 8.0f * s) - title_l);

        if (font_main_) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
            dwrite_factory_->CreateTextLayout(
                row.title.c_str(), static_cast<UINT32>(row.title.size()),
                font_main_.Get(), title_w, row_h_, layout.GetAddressOf());
            if (layout) {
                DWRITE_TRIMMING trim{};
                trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
                dwrite_factory_->CreateEllipsisTrimmingSign(font_main_.Get(), ellipsis.GetAddressOf());
                layout->SetTrimming(&trim, ellipsis.Get());

                for (int pos : row.highlights) {
                    if (pos >= 0 && pos < static_cast<int>(row.title.size())) {
                        DWRITE_TEXT_RANGE range{ static_cast<UINT32>(pos), 1 };
                        layout->SetDrawingEffect(brush_match_.Get(), range);
                    }
                }
                rt_->DrawTextLayout(D2D1::Point2F(title_l, ry), layout.Get(),
                                    is_sel ? brush_sel_fg_.Get() : brush_item_fg_.Get());
            }
        }

        if (font_small_ && !row.tag.empty()) {
            font_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            rt_->DrawTextW(row.tag.c_str(), static_cast<UINT32>(row.tag.size()),
                           font_small_.Get(),
                           D2D1::RectF(content_r - tag_w, ry, content_r, ry + row_h_),
                           is_sel ? brush_sel_fg_.Get() : brush_dim_fg_.Get());
            font_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }

    // --- Status bar ---
    int display_rows = std::max(1, visible_count);
    float status_sep_y = std::round(list_top + display_rows * row_h_ + 3.0f * s) + 0.5f;
    rt_->DrawLine(D2D1::Point2F(b2, status_sep_y), D2D1::Point2F(w - b2, status_sep_y), brush_border_.Get(), 1.0f);

    // --- Far Manager embedded right-border scrollbar (▲ ░ █ ▼) ---
    if (vm_.total_items > vm_.max_visible && vm_.max_visible > 0) {
        float sb_cx = w - border_mid;
        float sb_w = std::round(7.0f * s);
        if (static_cast<int>(sb_w) % 2 == 0) sb_w += 1.0f;
        float sb_l = std::round(sb_cx - sb_w * 0.5f);
        float sb_r = sb_l + sb_w;
        float sb_top = sep_y + 2.0f * s;
        float sb_bot = status_sep_y - 2.0f * s;

        rt_->FillRectangle(D2D1::RectF(sb_l - 1.0f, sb_top, sb_r + 1.0f, sb_bot), brush_bg_.Get());

        int steps = std::max(3, static_cast<int>(std::round(sb_w * 0.5f)) + 1);
        float arrow_h = static_cast<float>(steps) * std::max(1.0f, std::round(1.5f * s));
        float step_h = arrow_h / static_cast<float>(steps);
        for (int k = 0; k < steps; ++k) {
            float half_w = (k + 0.5f) * (sb_w * 0.5f / static_cast<float>(steps));
            float uy0 = sb_top + k * step_h;
            rt_->FillRectangle(D2D1::RectF(sb_cx - half_w, uy0, sb_cx + half_w, uy0 + step_h), brush_border_.Get());
            float dy0 = sb_bot - (k + 1) * step_h;
            rt_->FillRectangle(D2D1::RectF(sb_cx - half_w, dy0, sb_cx + half_w, dy0 + step_h), brush_border_.Get());
        }

        float track_top = std::round(sb_top + arrow_h + 3.0f * s);
        float track_bot = std::round(sb_bot - arrow_h - 3.0f * s);
        float track_h = std::max(1.0f, track_bot - track_top);

        float dot = std::max(1.0f, std::round(1.0f * s));
        float pitch = dot * 2.0f;
        int row_idx = 0;
        for (float y = track_top; y + dot <= track_bot; y += pitch, ++row_idx) {
            float x_off = (row_idx % 2 == 0) ? 0.0f : dot;
            for (float x = sb_l + x_off; x + dot <= sb_r; x += pitch) {
                rt_->FillRectangle(D2D1::RectF(x, y, x + dot, y + dot), brush_dim_fg_.Get());
            }
        }

        float total = static_cast<float>(vm_.total_items);
        float vis = static_cast<float>(vm_.max_visible);
        float thumb_h = std::max(14.0f * s, std::round(track_h * (vis / total)));
        float max_scroll = std::max(1.0f, total - vis);
        float frac = std::clamp(vm_.scroll_top / max_scroll, 0.0f, 1.0f);
        float thumb_y = std::round(track_top + frac * (track_h - thumb_h));

        rt_->FillRectangle(D2D1::RectF(sb_l, thumb_y, sb_r, thumb_y + thumb_h), brush_border_.Get());
    }

    if (font_small_ && !vm_.status_text.empty()) {
        float st_top = status_sep_y + 2.0f * s;
        float st_w = std::max(40.0f, content_r - content_l);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> st_layout;
        dwrite_factory_->CreateTextLayout(
            vm_.status_text.c_str(), static_cast<UINT32>(vm_.status_text.size()),
            font_small_.Get(), st_w, status_h_, st_layout.GetAddressOf());
        if (st_layout) {
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
            dwrite_factory_->CreateEllipsisTrimmingSign(font_small_.Get(), ellipsis.GetAddressOf());
            st_layout->SetTrimming(&trim, ellipsis.Get());
            rt_->DrawTextLayout(D2D1::Point2F(content_l, st_top), st_layout.Get(), brush_dim_fg_.Get());
        }
    }

    // --- Bottom border keybind hints ---
    if (font_small_ && !vm_.hints_text.empty()) {
        float box_h = std::round((theme_.font_size + 4.0f) * s);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> hint_layout;
        dwrite_factory_->CreateTextLayout(
            vm_.hints_text.c_str(), static_cast<UINT32>(vm_.hints_text.size()),
            font_small_.Get(), w, box_h, hint_layout.GetAddressOf());
        if (hint_layout) {
            DWRITE_TEXT_METRICS hm{};
            hint_layout->GetMetrics(&hm);
            float hx = std::round((w - hm.width) * 0.5f);
            float hy = std::round((h - border_mid) - box_h * 0.5f);
            rt_->FillRectangle(D2D1::RectF(hx - 4.0f * s, h - b2 - 2.0f, hx + hm.width + 4.0f * s, h), brush_bg_.Get());
            rt_->DrawTextLayout(D2D1::Point2F(hx, hy), hint_layout.Get(), brush_hint_.Get());
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        release_d2d();
    }
}

LRESULT CALLBACK PopupWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PopupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<PopupWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<PopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_message(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PopupWindow::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (cb_.on_message) {
        LRESULT custom_res = 0;
        if (cb_.on_message(msg, wp, lp, custom_res)) {
            return custom_res;
        }
    }

    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && visible_) {
                if (cb_.on_focus_lost) cb_.on_focus_lost();
            }
            return 0;

        case WM_CHAR:
            if (cb_.on_char) cb_.on_char(static_cast<wchar_t>(wp));
            return 0;

        case WM_SYSCHAR:
            return 0;

        case WM_KEYDOWN:
            if (cb_.on_keydown) cb_.on_keydown(wp, false, (lp & (1 << 30)) != 0);
            return 0;

        case WM_SYSKEYDOWN:
            if (cb_.on_keydown) cb_.on_keydown(wp, true, (lp & (1 << 30)) != 0);
            return 0;

        case WM_MOUSEWHEEL:
            if (cb_.on_wheel) cb_.on_wheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            bool is_right = (msg == WM_RBUTTONDOWN);
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            if (!is_right && vm_.breadcrumb.empty()) {
                for (size_t ti = 0; ti < tab_rects_.size(); ++ti) {
                    const auto& r = tab_rects_[ti];
                    if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) {
                        if (cb_.on_tab_click) cb_.on_tab_click(static_cast<int>(ti));
                        return 0;
                    }
                }
            }
            float b1 = std::round((theme_.font_size * 0.65f) * dpi_scale_) + 0.5f;
            float b2 = b1 + std::round(3.0f * dpi_scale_);
            float list_top = b2 + 8.0f * dpi_scale_ + input_h_ + 4.0f * dpi_scale_ + tab_h_ + 6.0f * dpi_scale_;
            if (y >= list_top) {
                int row = static_cast<int>((y - list_top) / row_h_);
                if (row >= 0 && row < static_cast<int>(vm_.visible_rows.size())) {
                    if (cb_.on_row_click) {
                        cb_.on_row_click(row, is_right, (GetKeyState(VK_CONTROL) & 0x8000) != 0);
                    }
                }
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            render();
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace farui

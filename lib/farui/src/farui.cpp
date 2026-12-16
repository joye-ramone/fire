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
    wc.hIcon = LoadIconW(hinst_, MAKEINTRESOURCEW(101));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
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

    // Companion left-docked hotkeys window (never steals focus)
    std::wstring help_cls = std::wstring(class_name) + L"_Help";
    WNDCLASSEXW hwc{};
    hwc.cbSize = sizeof(hwc);
    hwc.style = CS_HREDRAW | CS_VREDRAW;
    hwc.lpfnWndProc = &PopupWindow::help_wnd_proc;
    hwc.hInstance = hinst_;
    hwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    hwc.hbrBackground = nullptr;
    hwc.lpszClassName = help_cls.c_str();
    RegisterClassExW(&hwc);

    help_hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        help_cls.c_str(),
        L"Hotkeys",
        WS_POPUP,
        CW_USEDEFAULT, CW_USEDEFAULT, 280, 420,
        hwnd_, nullptr, hinst_, this);
    if (help_hwnd_) {
        DwmSetWindowAttribute(help_hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    }

    // Companion right-docked SysInfo window (mirrors left Hotkeys panel, never steals focus)
    std::wstring info_cls = std::wstring(class_name) + L"_Info";
    WNDCLASSEXW iwc{};
    iwc.cbSize = sizeof(iwc);
    iwc.style = CS_HREDRAW | CS_VREDRAW;
    iwc.lpfnWndProc = &PopupWindow::info_wnd_proc;
    iwc.hInstance = hinst_;
    iwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    iwc.hbrBackground = nullptr;
    iwc.lpszClassName = info_cls.c_str();
    RegisterClassExW(&iwc);

    info_hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        info_cls.c_str(),
        L"SysInfo",
        WS_POPUP,
        CW_USEDEFAULT, CW_USEDEFAULT, 280, 420,
        hwnd_, nullptr, hinst_, this);
    if (info_hwnd_) {
        DwmSetWindowAttribute(info_hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    }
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
    hovered_row_ = -1;
    hovered_tab_ = -1;
    hovered_close_ = false;
    last_mouse_pt_ = {-1, -1};
    tracking_mouse_ = false;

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
    update_help_window();
    update_info_window();
    invalidate();
    invalidate_sysinfo();
}

void PopupWindow::hide() {
    if (help_hwnd_) ShowWindow(help_hwnd_, SW_HIDE);
    if (info_hwnd_) ShowWindow(info_hwnd_, SW_HIDE);
    help_visible_ = false;
    info_visible_ = false;
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void PopupWindow::update_view(const ViewModel& vm) {
    bool help_changed = (vm.show_hotkeys != vm_.show_hotkeys) ||
                        (vm.hotkeys.size() != vm_.hotkeys.size()) ||
                        (vm.hotkeys_title != vm_.hotkeys_title);
    bool info_changed = (vm.show_sysinfo != vm_.show_sysinfo) ||
                        (vm.sysinfo_rows.size() != vm_.sysinfo_rows.size()) ||
                        (vm.preview_title != vm_.preview_title) ||
                        (vm.preview_icon_id != vm_.preview_icon_id);
    vm_ = vm;
    update_size();
    if (help_changed || (vm_.show_hotkeys && !help_visible_)) {
        update_help_window();
        if (help_hwnd_ && help_visible_) InvalidateRect(help_hwnd_, nullptr, FALSE);
    }
    if (info_changed || (vm_.show_sysinfo && !info_visible_)) {
        update_info_window();
        invalidate_sysinfo();
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void PopupWindow::invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void PopupWindow::invalidate_sysinfo() {
    if (info_hwnd_ && info_visible_) InvalidateRect(info_hwnd_, nullptr, FALSE);
}

void PopupWindow::update_info_window() {
    if (!info_hwnd_) return;
    if (!visible_ || !vm_.show_sysinfo || vm_.sysinfo_rows.empty()) {
        if (info_visible_) {
            ShowWindow(info_hwnd_, SW_HIDE);
            info_visible_ = false;
        }
        return;
    }

    float s = dpi_scale_;
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float irow_h = std::round((theme_.font_size + 4.0f) * s);
    float bar_extra = std::round(10.0f * s);
    float rows_h = 0.0f;
    for (const auto& r : vm_.sysinfo_rows) {
        rows_h += irow_h + (r.bar_pct >= 0.0f ? bar_extra : 0.0f);
    }
    float preview_h = vm_.preview_title.empty() ? 0.0f : std::round(64.0f * s);

    int new_w = static_cast<int>(std::round(280.0f * s));
    int new_h = static_cast<int>(std::round((b2 + 8.0f * s) * 2.0f + rows_h + preview_h));

    RECT main_rc{};
    GetWindowRect(hwnd_, &main_rc);
    int gap = static_cast<int>(std::round(8.0f * s));
    int ix = main_rc.right + gap;
    int iy = main_rc.top;

    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (ix + new_w > mi.rcWork.right) ix = mi.rcWork.right - new_w;
    }

    bool geom_changed = (!info_visible_ || ix != info_x_ || iy != info_y_ || new_w != info_w_ || new_h != info_h_);
    bool size_changed = (new_w != info_w_ || new_h != info_h_);
    info_x_ = ix;
    info_y_ = iy;
    info_w_ = new_w;
    info_h_ = new_h;

    if (geom_changed) {
        SetWindowPos(info_hwnd_, HWND_TOPMOST, ix, iy, info_w_, info_h_, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        info_visible_ = true;
    }
    if (size_changed && info_rt_) {
        info_rt_->Resize(D2D1::SizeU(static_cast<UINT32>(info_w_), static_cast<UINT32>(info_h_)));
    }
}

void PopupWindow::update_help_window() {
    if (!help_hwnd_) return;
    if (!visible_ || !vm_.show_hotkeys || vm_.hotkeys.empty()) {
        if (help_visible_) {
            ShowWindow(help_hwnd_, SW_HIDE);
            help_visible_ = false;
        }
        return;
    }

    float s = dpi_scale_;
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float hrow_h = std::round((theme_.font_size + 3.0f) * s);
    int new_w = static_cast<int>(std::round(270.0f * s));
    int new_h = static_cast<int>(std::round((b2 + 8.0f * s) * 2.0f + vm_.hotkeys.size() * hrow_h));

    RECT main_rc{};
    GetWindowRect(hwnd_, &main_rc);
    int gap = static_cast<int>(std::round(8.0f * s));
    int hx = main_rc.left - new_w - gap;
    int hy = main_rc.top;

    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (hx < mi.rcWork.left) hx = mi.rcWork.left;
    }

    bool geom_changed = (!help_visible_ || hx != help_x_ || hy != help_y_ || new_w != help_w_ || new_h != help_h_);
    bool size_changed = (new_w != help_w_ || new_h != help_h_);
    help_x_ = hx;
    help_y_ = hy;
    help_w_ = new_w;
    help_h_ = new_h;

    if (geom_changed) {
        SetWindowPos(help_hwnd_, HWND_TOPMOST, hx, hy, help_w_, help_h_, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        help_visible_ = true;
    }
    if (size_changed && help_rt_) {
        help_rt_->Resize(D2D1::SizeU(static_cast<UINT32>(help_w_), static_cast<UINT32>(help_h_)));
    }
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
    int new_w = static_cast<int>(std::round(base_width_ * s));
    float total_h = (b2 + 8.0f * s) + input_h_ + 4.0f * s + tab_h_ + 6.0f * s +
                    rows * row_h_ + 6.0f * s + status_h_ + (b2 + 8.0f * s);
    int new_h = static_cast<int>(std::round(total_h));

    bool size_changed = (new_w != win_w_ || new_h != win_h_);
    win_w_ = new_w;
    win_h_ = new_h;

    if (size_changed) {
        if (visible_ && hwnd_) {
            RECT rc{};
            GetWindowRect(hwnd_, &rc);
            SetWindowPos(hwnd_, HWND_TOPMOST, rc.left, rc.top, win_w_, win_h_, SWP_NOACTIVATE);
        }
        if (rt_) {
            rt_->Resize(D2D1::SizeU(static_cast<UINT32>(win_w_), static_cast<UINT32>(win_h_)));
        }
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
        dwrite_factory_->CreateEllipsisTrimmingSign(font_main_.Get(), ellipsis_main_.GetAddressOf());
    }

    dwrite_factory_->CreateTextFormat(
        theme_.font_name.c_str(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        std::max(11.0f, theme_.font_size - 2.0f) * s, L"en-us", font_small_.GetAddressOf());
    if (font_small_) {
        font_small_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        font_small_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        dwrite_factory_->CreateEllipsisTrimmingSign(font_small_.Get(), ellipsis_small_.GetAddressOf());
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
    info_icon_bmp_.Reset();
    info_icon_bmp_id_ = 0;
    ibrush_dim_.Reset();
    ibrush_bar_.Reset();
    ibrush_val_.Reset();
    ibrush_label_.Reset();
    ibrush_title_.Reset();
    ibrush_border_.Reset();
    ibrush_bg_.Reset();
    info_rt_.Reset();
    hbrush_desc_.Reset();
    hbrush_key_.Reset();
    hbrush_title_.Reset();
    hbrush_border_.Reset();
    hbrush_bg_.Reset();
    help_rt_.Reset();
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
    ellipsis_small_.Reset();
    ellipsis_main_.Reset();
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

    // --- Top-right Far-style [×] close button on the double-line border ---
    close_rect_ = D2D1::RectF(0, 0, 0, 0);
    if (font_small_) {
        static constexpr wchar_t kCloseLbl[] = L" [\u00D7] ";
        float box_h = std::round((theme_.font_size + 4.0f) * s);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> cl;
        dwrite_factory_->CreateTextLayout(
            kCloseLbl, static_cast<UINT32>(wcslen(kCloseLbl)),
            font_small_.Get(), w, box_h, cl.GetAddressOf());
        if (cl) {
            DWRITE_TEXT_METRICS cm{};
            cl->GetMetrics(&cm);
            float cx = std::round(w - b2 - cm.width - 10.0f * s);
            float cy = std::round(border_mid - box_h * 0.5f);
            close_rect_ = D2D1::RectF(cx - 2.0f * s, 0.0f, cx + cm.width + 2.0f * s, b2 + 6.0f * s);
            rt_->FillRectangle(D2D1::RectF(cx - 2.0f * s, 0.0f, cx + cm.width + 2.0f * s, b2 + 2.0f), brush_bg_.Get());
            if (hovered_close_) {
                rt_->FillRectangle(D2D1::RectF(cx + 2.0f * s, cy + 1.0f * s, cx + cm.width - 2.0f * s, cy + box_h - 1.0f * s),
                                   brush_sel_bg_.Get());
            }
            rt_->DrawTextLayout(D2D1::Point2F(cx, cy), cl.Get(),
                                hovered_close_ ? brush_match_.Get() : brush_border_.Get());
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
                } else if (ti == hovered_tab_) {
                    rt_->DrawRectangle(D2D1::RectF(trc.left + 0.5f, trc.top + 0.5f, trc.right - 0.5f, trc.bottom - 0.5f),
                                       brush_prompt_.Get(), 1.0f);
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
        if (i == hovered_row_) {
            // Crisp cyan frame + left accent bar indicating the row under the mouse cursor
            rt_->DrawRectangle(D2D1::RectF(b2 + 2.5f, ry + 0.5f, w - b2 - 2.5f, ry + row_h_ - 0.5f),
                               brush_prompt_.Get(), 1.0f);
            rt_->FillRectangle(D2D1::RectF(b2 + 2.0f, ry, b2 + 2.0f + std::round(3.0f * s), ry + row_h_),
                               brush_match_.Get());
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
                layout->SetTrimming(&trim, ellipsis_main_.Get());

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
            st_layout->SetTrimming(&trim, ellipsis_small_.Get());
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

void PopupWindow::render_help() {
    if (!help_hwnd_ || !vm_.show_hotkeys || vm_.hotkeys.empty()) return;
    if (!init_d2d()) return;

    if (!help_rt_) {
        RECT rc{};
        GetClientRect(help_hwnd_, &rc);
        D2D1_SIZE_U sz = D2D1::SizeU(
            static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
            static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top)));
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
        props.dpiX = 96.0f;
        props.dpiY = 96.0f;
        if (FAILED(d2d_factory_->CreateHwndRenderTarget(
                props, D2D1::HwndRenderTargetProperties(help_hwnd_, sz), help_rt_.GetAddressOf()))) {
            return;
        }
        help_rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        help_rt_->CreateSolidColorBrush(color_from_rgb(theme_.bg),       hbrush_bg_.GetAddressOf());
        help_rt_->CreateSolidColorBrush(color_from_rgb(theme_.border),   hbrush_border_.GetAddressOf());
        help_rt_->CreateSolidColorBrush(color_from_rgb(theme_.title_fg), hbrush_title_.GetAddressOf());
        help_rt_->CreateSolidColorBrush(color_from_rgb(theme_.match_fg), hbrush_key_.GetAddressOf());
        help_rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_fg),  hbrush_desc_.GetAddressOf());
    }

    float s = dpi_scale_;
    float w = static_cast<float>(help_w_);
    float h = static_cast<float>(help_h_);

    help_rt_->BeginDraw();
    help_rt_->Clear(color_from_rgb(theme_.bg));

    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float border_mid = (b1 + b2) * 0.5f;
    help_rt_->DrawRectangle(D2D1::RectF(b1, b1, w - b1, h - b1), hbrush_border_.Get(), 1.0f);
    help_rt_->DrawRectangle(D2D1::RectF(b2, b2, w - b2, h - b2), hbrush_border_.Get(), 1.0f);

    if (font_small_ && !vm_.hotkeys_title.empty()) {
        float box_h = std::round((theme_.font_size + 4.0f) * s);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
        dwrite_factory_->CreateTextLayout(
            vm_.hotkeys_title.c_str(), static_cast<UINT32>(vm_.hotkeys_title.size()),
            font_small_.Get(), w, box_h, tl.GetAddressOf());
        if (tl) {
            DWRITE_TEXT_METRICS tm{};
            tl->GetMetrics(&tm);
            float tx = std::round((w - tm.width) * 0.5f);
            float ty = std::round(border_mid - box_h * 0.5f);
            help_rt_->FillRectangle(D2D1::RectF(tx - 4.0f * s, 0.0f, tx + tm.width + 4.0f * s, b2 + 2.0f), hbrush_bg_.Get());
            help_rt_->DrawTextLayout(D2D1::Point2F(tx, ty), tl.Get(), hbrush_title_.Get());
        }
    }

    float hrow_h = std::round((theme_.font_size + 3.0f) * s);
    float left = b2 + 8.0f * s;
    float key_w = std::round(108.0f * s);
    float right = w - b2 - 8.0f * s;
    float y = b2 + 8.0f * s;

    if (font_small_) {
        for (const auto& hk : vm_.hotkeys) {
            help_rt_->DrawTextW(hk.key.c_str(), static_cast<UINT32>(hk.key.size()),
                                font_small_.Get(), D2D1::RectF(left, y, left + key_w, y + hrow_h),
                                hbrush_key_.Get());
            help_rt_->DrawTextW(hk.desc.c_str(), static_cast<UINT32>(hk.desc.size()),
                                font_small_.Get(), D2D1::RectF(left + key_w, y, right, y + hrow_h),
                                hbrush_desc_.Get());
            y += hrow_h;
        }
    }

    HRESULT hr = help_rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        hbrush_desc_.Reset();
        hbrush_key_.Reset();
        hbrush_title_.Reset();
        hbrush_border_.Reset();
        hbrush_bg_.Reset();
        help_rt_.Reset();
    }
}

LRESULT CALLBACK PopupWindow::help_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PopupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<PopupWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<PopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        self->render_help();
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void PopupWindow::render_info() {
    if (!info_hwnd_ || !vm_.show_sysinfo || vm_.sysinfo_rows.empty()) return;
    if (!init_d2d()) return;

    if (!info_rt_) {
        RECT rc{};
        GetClientRect(info_hwnd_, &rc);
        D2D1_SIZE_U sz = D2D1::SizeU(
            static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
            static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top)));
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
        props.dpiX = 96.0f;
        props.dpiY = 96.0f;
        if (FAILED(d2d_factory_->CreateHwndRenderTarget(
                props, D2D1::HwndRenderTargetProperties(info_hwnd_, sz), info_rt_.GetAddressOf()))) {
            return;
        }
        info_rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.bg),          ibrush_bg_.GetAddressOf());
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.border),      ibrush_border_.GetAddressOf());
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.title_fg),    ibrush_title_.GetAddressOf());
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.prompt_fg),   ibrush_label_.GetAddressOf());
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_fg),     ibrush_val_.GetAddressOf());
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.sel_bg),      ibrush_bar_.GetAddressOf());
        info_rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_dim_fg), ibrush_dim_.GetAddressOf());
    }

    // Upload selected item 32x32 icon bitmap only when icon ID changes
    if (vm_.preview_icon_id != info_icon_bmp_id_) {
        info_icon_bmp_.Reset();
        info_icon_bmp_id_ = vm_.preview_icon_id;
        if (vm_.preview_icon && vm_.preview_icon->width > 0 && vm_.preview_icon->height > 0 &&
            vm_.preview_icon->bgra.size() == static_cast<size_t>(vm_.preview_icon->width * vm_.preview_icon->height * 4)) {
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            info_rt_->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(vm_.preview_icon->width), static_cast<UINT32>(vm_.preview_icon->height)),
                vm_.preview_icon->bgra.data(),
                static_cast<UINT32>(vm_.preview_icon->width * 4),
                bp,
                info_icon_bmp_.GetAddressOf());
        }
    }

    float s = dpi_scale_;
    float w = static_cast<float>(info_w_);
    float h = static_cast<float>(info_h_);

    info_rt_->BeginDraw();
    info_rt_->Clear(color_from_rgb(theme_.bg));

    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float border_mid = (b1 + b2) * 0.5f;
    info_rt_->DrawRectangle(D2D1::RectF(b1, b1, w - b1, h - b1), ibrush_border_.Get(), 1.0f);
    info_rt_->DrawRectangle(D2D1::RectF(b2, b2, w - b2, h - b2), ibrush_border_.Get(), 1.0f);

    if (font_small_ && !vm_.sysinfo_title.empty()) {
        float box_h = std::round((theme_.font_size + 4.0f) * s);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
        dwrite_factory_->CreateTextLayout(
            vm_.sysinfo_title.c_str(), static_cast<UINT32>(vm_.sysinfo_title.size()),
            font_small_.Get(), w, box_h, tl.GetAddressOf());
        if (tl) {
            DWRITE_TEXT_METRICS tm{};
            tl->GetMetrics(&tm);
            float tx = std::round((w - tm.width) * 0.5f);
            float ty = std::round(border_mid - box_h * 0.5f);
            info_rt_->FillRectangle(D2D1::RectF(tx - 4.0f * s, 0.0f, tx + tm.width + 4.0f * s, b2 + 2.0f), ibrush_bg_.Get());
            info_rt_->DrawTextLayout(D2D1::Point2F(tx, ty), tl.Get(), ibrush_title_.Get());
        }
    }

    float irow_h = std::round((theme_.font_size + 4.0f) * s);
    float bar_extra = std::round(10.0f * s);
    float left = b2 + 8.0f * s;
    float right = w - b2 - 8.0f * s;
    float lbl_w = std::round(78.0f * s);
    float y = b2 + 8.0f * s;

    if (font_small_) {
        for (const auto& row : vm_.sysinfo_rows) {
            info_rt_->DrawTextW(row.label.c_str(), static_cast<UINT32>(row.label.size()),
                                font_small_.Get(), D2D1::RectF(left, y, left + lbl_w, y + irow_h),
                                ibrush_label_.Get());
            font_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            info_rt_->DrawTextW(row.value.c_str(), static_cast<UINT32>(row.value.size()),
                                font_small_.Get(), D2D1::RectF(left + lbl_w, y, right, y + irow_h),
                                ibrush_val_.Get());
            font_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            y += irow_h;

            if (row.bar_pct >= 0.0f) {
                float pct = std::clamp(row.bar_pct, 0.0f, 100.0f) / 100.0f;
                float bar_h = std::round(6.0f * s);
                float by = std::round(y + 1.0f * s);
                float bw = right - left;
                info_rt_->DrawRectangle(D2D1::RectF(left + 0.5f, by + 0.5f, right - 0.5f, by + bar_h - 0.5f),
                                        ibrush_dim_.Get(), 1.0f);
                if (pct > 0.0f) {
                    info_rt_->FillRectangle(D2D1::RectF(left + 1.0f, by + 1.0f,
                                                        left + 1.0f + (bw - 2.0f) * pct, by + bar_h - 1.0f),
                                            ibrush_bar_.Get());
                }
                y += bar_extra;
            }
        }
    }

    // Selected Item Preview Card (32x32 icon + title + subtitle)
    if (!vm_.preview_title.empty() && font_small_) {
        float sep_y = std::round(y + 4.0f * s) + 0.5f;
        info_rt_->DrawLine(D2D1::Point2F(b2, sep_y), D2D1::Point2F(w - b2, sep_y), ibrush_border_.Get(), 1.0f);
        float py = sep_y + 8.0f * s;
        float text_l = left;
        float icon_sz = std::round(32.0f * s);

        if (info_icon_bmp_) {
            info_rt_->DrawBitmap(info_icon_bmp_.Get(),
                                 D2D1::RectF(left, py + 2.0f * s, left + icon_sz, py + 2.0f * s + icon_sz));
            text_l = left + icon_sz + 8.0f * s;
        }

        float tw = std::max(40.0f, right - text_l);
        DWRITE_TRIMMING trim{};
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;

        Microsoft::WRL::ComPtr<IDWriteTextLayout> tl1;
        dwrite_factory_->CreateTextLayout(
            vm_.preview_title.c_str(), static_cast<UINT32>(vm_.preview_title.size()),
            font_small_.Get(), tw, irow_h, tl1.GetAddressOf());
        if (tl1) {
            tl1->SetTrimming(&trim, ellipsis_small_.Get());
            info_rt_->DrawTextLayout(D2D1::Point2F(text_l, py), tl1.Get(), ibrush_title_.Get());
        }

        if (!vm_.preview_sub.empty()) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout> tl2;
            dwrite_factory_->CreateTextLayout(
                vm_.preview_sub.c_str(), static_cast<UINT32>(vm_.preview_sub.size()),
                font_small_.Get(), tw, irow_h, tl2.GetAddressOf());
            if (tl2) {
                tl2->SetTrimming(&trim, ellipsis_small_.Get());
                info_rt_->DrawTextLayout(D2D1::Point2F(text_l, py + irow_h), tl2.Get(), ibrush_dim_.Get());
            }
        }
    }

    HRESULT hr = info_rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        info_icon_bmp_.Reset();
        info_icon_bmp_id_ = 0;
        ibrush_dim_.Reset();
        ibrush_bar_.Reset();
        ibrush_val_.Reset();
        ibrush_label_.Reset();
        ibrush_title_.Reset();
        ibrush_border_.Reset();
        ibrush_bg_.Reset();
        info_rt_.Reset();
    }
}

LRESULT CALLBACK PopupWindow::info_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PopupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<PopupWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<PopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT && self) {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        self->render_info();
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wp, lp);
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

        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            // Ignore synthetic WM_MOUSEMOVE when cursor hasn't actually moved
            if (x == last_mouse_pt_.x && y == last_mouse_pt_.y) return 0;
            last_mouse_pt_ = {x, y};

            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }

            bool new_close = (x >= close_rect_.left && x <= close_rect_.right &&
                              y >= close_rect_.top && y <= close_rect_.bottom);

            int new_tab = -1;
            if (!new_close && vm_.breadcrumb.empty()) {
                for (size_t ti = 0; ti < tab_rects_.size(); ++ti) {
                    const auto& r = tab_rects_[ti];
                    if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) {
                        new_tab = static_cast<int>(ti);
                        break;
                    }
                }
            }

            int new_row = -1;
            float b1 = std::round((theme_.font_size * 0.65f) * dpi_scale_) + 0.5f;
            float b2 = b1 + std::round(3.0f * dpi_scale_);
            float list_top = b2 + 8.0f * dpi_scale_ + input_h_ + 4.0f * dpi_scale_ + tab_h_ + 6.0f * dpi_scale_;
            if (!new_close && new_tab < 0 && y >= list_top) {
                int row = static_cast<int>((y - list_top) / row_h_);
                if (row >= 0 && row < static_cast<int>(vm_.visible_rows.size())) {
                    new_row = row;
                }
            }

            SetCursor(LoadCursorW(nullptr, (new_close || new_tab >= 0 || new_row >= 0) ? IDC_HAND : IDC_ARROW));

            bool changed = (new_close != hovered_close_ || new_tab != hovered_tab_ || new_row != hovered_row_);
            hovered_close_ = new_close;
            hovered_tab_ = new_tab;
            hovered_row_ = new_row;

            if (new_row >= 0 && cb_.on_row_hover) {
                cb_.on_row_hover(new_row);
            } else if (changed) {
                invalidate();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            if (hovered_close_ || hovered_row_ != -1 || hovered_tab_ != -1) {
                hovered_close_ = false;
                hovered_row_ = -1;
                hovered_tab_ = -1;
                invalidate();
            }
            return 0;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            bool is_right = (msg == WM_RBUTTONDOWN);
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            if (!is_right && x >= close_rect_.left && x <= close_rect_.right &&
                y >= close_rect_.top && y <= close_rect_.bottom) {
                if (cb_.on_close) cb_.on_close();
                else hide();
                return 0;
            }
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

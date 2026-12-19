#include "farui/farui.h"

#include <algorithm>
#include <cmath>

namespace farui {

namespace {
constexpr UINT kTimerCursorBlink = 0xFA01;
UINT get_blink_ms() {
    UINT ms = GetCaretBlinkTime();
    if (ms == 0 || ms == INFINITE) return 530;
    return std::clamp(ms, 300u, 800u);
}
} // namespace

bool PopupWindow::create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title, Callbacks cb) {
    cb_ = std::move(cb);

    WindowEvents ev;
    ev.on_paint = [this](Canvas& cv, const Rect& r) { paint_main(cv, r); };
    ev.on_char = [this](wchar_t ch) { if (cb_.on_char) cb_.on_char(ch); };
    ev.on_keydown = [this](WPARAM vk, bool sys, bool rep) { if (cb_.on_keydown) cb_.on_keydown(vk, sys, rep); };
    ev.on_wheel = [this](int delta) { if (cb_.on_wheel) cb_.on_wheel(delta); };
    ev.on_focus_lost = [this]() { if (cb_.on_focus_lost) cb_.on_focus_lost(); };
    ev.on_destroy = []() { PostQuitMessage(0); };
    ev.on_message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& out) {
        if (m == WM_TIMER && w == kTimerCursorBlink) {
            cursor_on_ = !cursor_on_;
            if (main_win_.is_visible()) main_win_.invalidate();
            out = 0;
            return true;
        }
        return cb_.on_message ? cb_.on_message(m, w, l, out) : false;
    };

    ev.on_mouse_move = [this](int x, int y) {
        float fx = static_cast<float>(x), fy = static_cast<float>(y);
        bool new_close = close_rect_.contains(fx, fy);

        int new_tab = -1;
        if (!new_close && vm_.breadcrumb.empty()) {
            for (size_t ti = 0; ti < tab_rects_.size(); ++ti) {
                if (tab_rects_[ti].contains(fx, fy)) {
                    new_tab = static_cast<int>(ti);
                    break;
                }
            }
        }

        int new_row = -1;
        if (!new_close && new_tab < 0 && list_area_.contains(fx, fy) && row_h_ > 0.0f) {
            int row = static_cast<int>((fy - list_area_.y) / row_h_);
            if (row >= 0 && row < static_cast<int>(vm_.visible_rows.size())) {
                new_row = row;
            }
        }

        SetCursor(LoadCursorW(nullptr, (new_close || new_tab >= 0 || new_row >= 0) ? IDC_HAND : IDC_ARROW));
        bool changed = (new_close != hovered_close_ || new_tab != hovered_tab_ || new_row != hovered_row_);
        hovered_close_ = new_close;
        hovered_tab_ = new_tab;
        hovered_row_ = new_row;

        if (new_row >= 0 && cb_.on_row_hover) cb_.on_row_hover(new_row);
        else if (changed) main_win_.invalidate();
    };

    ev.on_mouse_leave = [this]() {
        if (hovered_close_ || hovered_tab_ != -1 || hovered_row_ != -1) {
            hovered_close_ = false;
            hovered_tab_ = -1;
            hovered_row_ = -1;
            main_win_.invalidate();
        }
    };

    ev.on_mouse_down = [this](int x, int y, bool right_btn, bool ctrl) {
        float fx = static_cast<float>(x), fy = static_cast<float>(y);
        if (vm_.modal.open) {
            if (!right_btn && vm_.modal.ok_rect.contains(fx, fy)) {
                if (cb_.on_modal_click) cb_.on_modal_click(true);
            } else if (!right_btn && vm_.modal.cancel_rect.contains(fx, fy)) {
                if (cb_.on_modal_click) cb_.on_modal_click(false);
            }
            return;
        }
        if (!right_btn && close_rect_.contains(fx, fy)) {
            if (cb_.on_close) cb_.on_close();
            else hide();
            return;
        }
        if (!right_btn && vm_.breadcrumb.empty()) {
            for (size_t ti = 0; ti < tab_rects_.size(); ++ti) {
                if (tab_rects_[ti].contains(fx, fy)) {
                    if (cb_.on_tab_click) cb_.on_tab_click(static_cast<int>(ti));
                    return;
                }
            }
        }
        if (list_area_.contains(fx, fy) && row_h_ > 0.0f) {
            int row = static_cast<int>((fy - list_area_.y) / row_h_);
            if (row >= 0 && row < static_cast<int>(vm_.visible_rows.size())) {
                if (cb_.on_row_click) cb_.on_row_click(row, right_btn, ctrl);
            }
        }
    };

    if (!main_win_.create(hinst, class_name, title, WindowMode::Popup,
                          base_width_, 460, std::move(ev), nullptr, 101)) {
        return false;
    }

    WindowEvents help_ev;
    help_ev.on_paint = [this](Canvas& cv, const Rect& r) { paint_help(cv, r); };
    std::wstring help_cls = std::wstring(class_name) + L"_Help";
    help_win_.create(hinst, help_cls.c_str(), L"Hotkeys", WindowMode::SidePanel,
                     270, 420, std::move(help_ev), main_win_.hwnd());

    WindowEvents info_ev;
    info_ev.on_paint = [this](Canvas& cv, const Rect& r) { paint_info(cv, r); };
    std::wstring info_cls = std::wstring(class_name) + L"_Info";
    info_win_.create(hinst, info_cls.c_str(), L"SysInfo", WindowMode::SidePanel,
                     280, 420, std::move(info_ev), main_win_.hwnd());

    WindowEvents notice_ev;
    notice_ev.on_paint = [this](Canvas& cv, const Rect& r) { paint_notice(cv, r); };
    notice_ev.on_mouse_move = [this](int x, int y) {
        float fx = static_cast<float>(x), fy = static_cast<float>(y);
        bool on_button = notice_button_rect_.contains(fx, fy);
        bool on_close = notice_close_rect_.contains(fx, fy);
        SetCursor(LoadCursorW(nullptr, (on_button || on_close) ? IDC_HAND : IDC_ARROW));
        if (on_button != hovered_notice_button_ || on_close != hovered_notice_close_) {
            hovered_notice_button_ = on_button;
            hovered_notice_close_ = on_close;
            notice_win_.invalidate();
        }
    };
    notice_ev.on_mouse_leave = [this]() {
        hovered_notice_button_ = hovered_notice_close_ = false;
        notice_win_.invalidate();
    };
    notice_ev.on_mouse_down = [this](int x, int y, bool right_btn, bool) {
        float fx = static_cast<float>(x), fy = static_cast<float>(y);
        if (right_btn || !cb_.on_notice_click) return;
        if (notice_close_rect_.contains(fx, fy)) cb_.on_notice_click(false);
        else if (notice_button_rect_.contains(fx, fy)) cb_.on_notice_click(true);
    };
    std::wstring notice_cls = std::wstring(class_name) + L"_Notice";
    notice_win_.create(hinst, notice_cls.c_str(), L"Notice", WindowMode::SidePanel,
                       420, 72, std::move(notice_ev), main_win_.hwnd());

    return true;
}

void PopupWindow::configure(const Theme& theme, int width, int max_visible) {
    theme_ = theme;
    base_width_ = width;
    max_visible_ = max_visible;
    main_win_.set_theme(theme_);
    help_win_.set_theme(theme_);
    info_win_.set_theme(theme_);
    notice_win_.set_theme(theme_);
    if (is_visible()) {
        update_main_size();
        update_help_panel();
        update_info_panel();
        update_notice_panel();
        main_win_.invalidate();
    }
}

void PopupWindow::set_topmost(bool topmost) {
    main_win_.set_topmost(topmost);
    help_win_.set_topmost(topmost);
    info_win_.set_topmost(topmost);
    notice_win_.set_topmost(topmost);
}

void PopupWindow::compute_metrics(int& out_w, int& out_h) const {
    float s = main_win_.dpi_scale();
    float row_h = std::round((theme_.font_size + 9.0f) * s);
    float input_h = std::round((theme_.font_size + 16.0f) * s);
    float tab_h = std::round((theme_.font_size + 6.0f) * s);
    float status_h = std::max(std::round(38.0f * s), std::round((theme_.font_size + 3.0f) * 2.0f * s));

    int rows = vm_.visible_rows.empty() ? 3 : std::min(static_cast<int>(vm_.visible_rows.size()), max_visible_);
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);

    out_w = static_cast<int>(std::round(base_width_ * s));
    float total_h = (b2 + 8.0f * s) + input_h + 4.0f * s + tab_h + 6.0f * s +
                    rows * row_h + 6.0f * s + status_h + (b2 + 8.0f * s);
    out_h = static_cast<int>(std::round(total_h));
}

void PopupWindow::show_centered(const ViewModel& vm) {
    vm_ = vm;
    hovered_row_ = -1;
    hovered_tab_ = -1;
    hovered_close_ = false;
    cursor_on_ = true;
    int w = 0, h = 0;
    compute_metrics(w, h);
    main_win_.show_centered(w, h, 0.16f);
    if (main_win_.hwnd()) SetTimer(main_win_.hwnd(), kTimerCursorBlink, get_blink_ms(), nullptr);
    update_help_panel();
    update_info_panel();
    update_notice_panel();
    help_win_.invalidate();
    info_win_.invalidate();
}

void PopupWindow::hide() {
    if (main_win_.hwnd()) KillTimer(main_win_.hwnd(), kTimerCursorBlink);
    help_win_.hide();
    info_win_.hide();
    notice_win_.hide();
    main_win_.hide();
}

void PopupWindow::update_view(const ViewModel& vm) {
    bool query_changed = (vm.query != vm_.query);
    bool help_changed = (vm.show_hotkeys != vm_.show_hotkeys) ||
                        (vm.hotkeys.size() != vm_.hotkeys.size()) ||
                        (vm.hotkeys_title != vm_.hotkeys_title);
    bool info_changed = (vm.show_sysinfo != vm_.show_sysinfo) ||
                        (vm.sysinfo_rows.size() != vm_.sysinfo_rows.size());
    bool notice_changed = !(vm.notice == vm_.notice);
    vm_ = vm;
    if (query_changed && is_visible() && main_win_.hwnd()) {
        cursor_on_ = true;
        SetTimer(main_win_.hwnd(), kTimerCursorBlink, get_blink_ms(), nullptr);
    }
    update_main_size();
    if (help_changed || (vm_.show_hotkeys && !help_win_.is_visible())) {
        update_help_panel();
        if (help_win_.is_visible()) help_win_.invalidate();
    }
    if (info_changed || (vm_.show_sysinfo && !info_win_.is_visible())) {
        update_info_panel();
        if (info_win_.is_visible()) info_win_.invalidate();
    }
    if (notice_changed) update_notice_panel();
    main_win_.invalidate();
}

void PopupWindow::invalidate() {
    main_win_.invalidate();
}

void PopupWindow::invalidate_sysinfo() {
    if (info_win_.is_visible()) info_win_.invalidate();
}

void PopupWindow::update_main_size() {
    if (!is_visible()) return;
    int w = 0, h = 0;
    compute_metrics(w, h);
    if (w != main_win_.width() || h != main_win_.height()) {
        RECT rc{};
        GetWindowRect(main_win_.hwnd(), &rc);
        main_win_.set_bounds(rc.left, rc.top, w, h, true, false);
    }
}

void PopupWindow::update_help_panel() {
    if (!is_visible() || !vm_.show_hotkeys || vm_.hotkeys.empty()) {
        help_win_.hide();
        return;
    }
    float s = main_win_.dpi_scale();
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float hrow_h = std::round((theme_.font_size + 3.0f) * s);
    int hw = static_cast<int>(std::round(270.0f * s));
    int hh = static_cast<int>(std::round((b2 + 8.0f * s) * 2.0f + vm_.hotkeys.size() * hrow_h));

    RECT main_rc{};
    GetWindowRect(main_win_.hwnd(), &main_rc);
    int gap = static_cast<int>(std::round(8.0f * s));
    int hx = main_rc.left - hw - gap;
    int hy = main_rc.top;

    HMONITOR mon = MonitorFromWindow(main_win_.hwnd(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi) && hx < mi.rcWork.left) hx = mi.rcWork.left;

    help_win_.set_bounds(hx, hy, hw, hh, true, false);
}

void PopupWindow::update_info_panel() {
    if (!is_visible() || !vm_.show_sysinfo || vm_.sysinfo_rows.empty()) {
        info_win_.hide();
        return;
    }
    float s = main_win_.dpi_scale();
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float irow_h = std::round((theme_.font_size + 4.0f) * s);
    float bar_extra = std::round(10.0f * s);
    float rows_h = 0.0f;
    for (const auto& r : vm_.sysinfo_rows) {
        rows_h += irow_h + (r.bar_pct >= 0.0f ? bar_extra : 0.0f);
    }
    int iw = static_cast<int>(std::round(280.0f * s));
    int ih = static_cast<int>(std::round((b2 + 8.0f * s) * 2.0f + rows_h));
    if (help_win_.is_visible()) {
        ih = std::max(ih, help_win_.height());
    }

    RECT main_rc{};
    GetWindowRect(main_win_.hwnd(), &main_rc);
    int gap = static_cast<int>(std::round(8.0f * s));
    int ix = main_rc.right + gap;
    int iy = main_rc.top;

    HMONITOR mon = MonitorFromWindow(main_win_.hwnd(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi) && ix + iw > mi.rcWork.right) ix = mi.rcWork.right - iw;

    info_win_.set_bounds(ix, iy, iw, ih, true, false);
}

// Above the window, its right end at the window's: there it covers neither the list nor the panels.
void PopupWindow::update_notice_panel() {
    float s = notice_win_.dpi_scale();
    Canvas& cv = notice_win_.canvas();
    if (!is_visible() || vm_.notice.text.empty() || !cv.ensure_target(notice_win_.hwnd(), theme_, s)) {
        notice_win_.hide();
        return;
    }
    hovered_notice_button_ = hovered_notice_close_ = false;
    float b2 = std::round((theme_.font_size * 0.65f) * s) + 0.5f + std::round(3.0f * s);
    float content_w = cv.measure_text_width(vm_.notice.text, FontRole::Main);
    if (!vm_.notice.button.empty()) {
        content_w += cv.measure_text_width(L"[ " + vm_.notice.button + L" ]", FontRole::Main) + 32.0f * s;
    }
    int min_w = static_cast<int>(std::round(260.0f * s));
    int w = static_cast<int>(std::round((b2 + 15.0f * s) * 2.0f + content_w));
    w = std::clamp(w, min_w, std::max(min_w, main_win_.width()));
    int h = static_cast<int>(std::round((b2 + 5.0f * s) * 2.0f + (theme_.font_size + 9.0f) * s));

    RECT main_rc{};
    GetWindowRect(main_win_.hwnd(), &main_rc);
    int x = main_rc.right - w;
    int y = main_rc.top - h - static_cast<int>(std::round(8.0f * s));
    HMONITOR mon = MonitorFromWindow(main_win_.hwnd(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi) && y < mi.rcWork.top) y = mi.rcWork.top;

    notice_win_.set_bounds(x, y, w, h, true, false);
    notice_win_.invalidate();
}

void PopupWindow::paint_main(Canvas& cv, const Rect& bounds) {
    float s = cv.dpi_scale();
    const std::wstring* badge = &vm_.left_badge;
    if (!vm_.left_badge_short.empty()) {
        // The same positions as in Canvas::double_box.
        float b2 = std::round((theme_.font_size * 0.65f) * s) + 0.5f + std::round(3.0f * s);
        float badge_end = b2 + 20.0f * s + cv.measure_text_width(vm_.left_badge, FontRole::Small);
        float title_start = (bounds.w - cv.measure_text_width(vm_.title, FontRole::Small)) * 0.5f;
        if (badge_end > title_start) badge = &vm_.left_badge_short;
    }
    auto box = cv.double_box(bounds, vm_.title, vm_.hints_text, true, hovered_close_, *badge);
    close_rect_ = box.close_rect;

    Rect body = box.inner;
    body.split_top(7.0f * s); // breathing room below top border

    float input_h  = std::round((theme_.font_size + 16.0f) * s);
    float tab_h    = std::round((theme_.font_size + 6.0f) * s);
    float status_h = std::max(std::round(38.0f * s), std::round((theme_.font_size + 3.0f) * 2.0f * s));
    row_h_         = std::round((theme_.font_size + 9.0f) * s);

    // 1. Input bar
    Rect input_rc = body.split_top(input_h, 4.0f * s);
    draw_text_input(cv, input_rc, vm_.query, vm_.counter, vm_.prompt.empty() ? L">" : vm_.prompt, cursor_on_);
    cv.hline(box.b2, bounds.right() - box.b2, input_rc.bottom() + 2.0f * s, theme_.border);

    // 2. Tab strip or submenu breadcrumb
    Rect tab_rc = body.split_top(tab_h, 6.0f * s);
    tab_rects_.clear();
    if (!vm_.breadcrumb.empty()) {
        cv.text(tab_rc.inset(8.0f * s, 0.0f), vm_.breadcrumb, theme_.title_fg, FontRole::Small, Align::Left, true);
    } else {
        tab_rects_ = draw_tab_bar(cv, tab_rc, vm_.tabs, vm_.active_tab, hovered_tab_);
    }
    float sep_y = tab_rc.bottom() + 2.0f * s;
    cv.hline(box.b2, bounds.right() - box.b2, sep_y, theme_.border);

    // 3. Status bar at bottom (2-line + reserved 32x32 icon slot)
    body.split_bottom(6.0f * s);
    Rect status_rc = body.split_bottom(status_h, 6.0f * s);
    float status_sep_y = status_rc.top() - 3.0f * s;
    cv.hline(box.b2, bounds.right() - box.b2, status_sep_y, theme_.border);
    draw_status_bar(cv, status_rc, vm_.preview_title, vm_.preview_sub, vm_.status_text,
                    vm_.preview_icon, vm_.preview_icon_id, true);

    // 4. Results list + Far Manager embedded right-border scrollbar
    list_area_ = body;
    draw_list_view(cv, list_area_, vm_.visible_rows, vm_.selected_in_view, hovered_row_,
                   row_h_, vm_.empty_message, vm_.detail_col);
    cv.scrollbar(bounds.right() - box.border_mid, sep_y + 2.0f * s, status_sep_y - 2.0f * s,
                 vm_.total_items, vm_.max_visible, vm_.scroll_top);

    // 5. Optional centered Far-style modal dialog overlay
    if (vm_.modal.open) {
        vm_.modal.draw(cv, bounds);
    }
}

void PopupWindow::paint_help(Canvas& cv, const Rect& bounds) {
    float s = cv.dpi_scale();
    auto box = cv.double_box(bounds, vm_.hotkeys_title);
    draw_hotkeys_list(cv, box.inner.inset(7.0f * s, 7.0f * s), vm_.hotkeys);
}

void PopupWindow::paint_info(Canvas& cv, const Rect& bounds) {
    float s = cv.dpi_scale();
    auto box = cv.double_box(bounds, vm_.sysinfo_title);
    draw_key_value_list(cv, box.inner.inset(7.0f * s, 7.0f * s), vm_.sysinfo_rows);
}

void PopupWindow::paint_notice(Canvas& cv, const Rect& bounds) {
    float s = cv.dpi_scale();
    auto box = cv.double_box(bounds, {}, {}, true, hovered_notice_close_);
    notice_close_rect_ = box.close_rect;
    Rect row = box.inner.inset(12.0f * s, 4.0f * s);
    notice_button_rect_ = {};
    if (!vm_.notice.button.empty()) {
        std::wstring label = L"[ " + vm_.notice.button + L" ]";
        notice_button_rect_ = row.split_right(cv.measure_text_width(label, FontRole::Main) + 16.0f * s, 14.0f * s);
        if (hovered_notice_button_) cv.fill_rect(notice_button_rect_, theme_.sel_bg);
        cv.text(notice_button_rect_, label, theme_.match_fg, FontRole::Main, Align::Center);
    }
    cv.text(row, vm_.notice.text, vm_.notice.is_error ? 0xFF5555 : theme_.item_fg, FontRole::Main, Align::Left, true);
}

} // namespace farui

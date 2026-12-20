#include "farui/farui.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace farui {

namespace {

constexpr UINT_PTR kTimerCursorBlink = 0xFA01;

UINT get_blink_ms() {
    UINT ms = GetCaretBlinkTime();
    if (ms == 0 || ms == INFINITE) return 530;
    return std::clamp(ms, 300u, 800u);
}

// The launcher's rows, from the top: frame, input, line, tabs, line, the list, line, two of status, frame.
constexpr int kInputRow = 1, kTabsRow = 3, kListRow = 5;
constexpr int kRowsBelowList = 4;
constexpr int kEmptyListRows = 3;
constexpr int kLeastCols = 44;

constexpr int kPanelPad = 2; // the frame and one empty column
constexpr int kInfoCols = 26, kInfoMostCols = 32; // values change all the time, the width does not

int round_to_int(float v) {
    return static_cast<int>(std::round(v));
}

LONG width_of(const RECT& r) { return r.right - r.left; }
LONG height_of(const RECT& r) { return r.bottom - r.top; }

} // namespace

bool PopupWindow::create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title, Callbacks cb) {
    cb_ = std::move(cb);

    WindowEvents ev;
    ev.on_draw = [this](Screen& screen, const Theme& t) { draw_main(screen, t); };
    ev.on_paint = [this](Canvas& cv) { paint_icon(cv); };
    ev.on_char = [this](wchar_t ch) { if (cb_.on_char) cb_.on_char(ch); };
    ev.on_keydown = [this](WPARAM vk, bool sys, bool rep) { if (cb_.on_keydown) cb_.on_keydown(vk, sys, rep); };
    ev.on_wheel = [this](int delta) { if (cb_.on_wheel && !vm_.modal.open) cb_.on_wheel(delta); };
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
        mouse_ = { x, y };
        if (vm_.modal.open) { // what is behind the dialog does not react
            if (pressed_ == Pressed::ModalInput && main_win_.is_mouse_down()) {
                size_t at = text_edit_index_at(vm_.modal.input_area, vm_.modal.input, vm_.modal.input_scroll, x);
                if (at != vm_.modal.input.caret && cb_.on_modal_text) cb_.on_modal_text(at, Callbacks::TextMouse::Extend);
            }
            main_win_.invalidate();
            return;
        }
        hovered_tab_ = tab_at(x, y);
        hovered_row_ = row_at(x, y);
        if (hovered_row_ >= 0 && cb_.on_row_hover) cb_.on_row_hover(hovered_row_);
        main_win_.invalidate();
    };

    ev.on_mouse_leave = [this]() {
        mouse_ = kNoMouse;
        hovered_tab_ = hovered_row_ = -1;
        main_win_.invalidate();
    };

    ev.on_mouse_down = [this](int x, int y, bool right_btn, bool ctrl) {
        if (right_btn && vm_.modal.open) return;
        pressed_ = Pressed::None;
        if (vm_.modal.open) {
            if (vm_.modal.ok_area.contains(x, y)) pressed_ = Pressed::ModalOk;
            else if (vm_.modal.cancel_area.contains(x, y)) pressed_ = Pressed::ModalCancel;
            else if (vm_.modal.is_input && vm_.modal.input_area.contains(x, y) && cb_.on_modal_text) {
                size_t at = text_edit_index_at(vm_.modal.input_area, vm_.modal.input, vm_.modal.input_scroll, x);
                DWORD now = static_cast<DWORD>(GetMessageTime());
                bool twice = input_press_time_ != 0 && now - input_press_time_ <= GetDoubleClickTime() &&
                             at == input_press_at_;
                input_press_time_ = twice ? 0 : now;
                input_press_at_ = at;
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                // A moving hand must not change the word it has just selected.
                if (!twice) pressed_ = Pressed::ModalInput;
                cb_.on_modal_text(at, twice ? Callbacks::TextMouse::Word
                                            : (shift ? Callbacks::TextMouse::Extend : Callbacks::TextMouse::Place));
            }
            return;
        }
        if (!right_btn && close_area_.contains(x, y)) {
            if (cb_.on_close) cb_.on_close();
            else hide();
            return;
        }
        if (int tab = tab_at(x, y); tab >= 0 && !right_btn) {
            if (cb_.on_tab_click) cb_.on_tab_click(tab);
            return;
        }
        if (int row = row_at(x, y); row >= 0 && cb_.on_row_click) cb_.on_row_click(row, right_btn, ctrl);
    };

    ev.on_mouse_up = [this](int x, int y) {
        Pressed was = std::exchange(pressed_, Pressed::None);
        if (!vm_.modal.open || !cb_.on_modal_click) return;
        if (was == Pressed::ModalOk && vm_.modal.ok_area.contains(x, y)) cb_.on_modal_click(true);
        else if (was == Pressed::ModalCancel && vm_.modal.cancel_area.contains(x, y)) cb_.on_modal_click(false);
    };

    add_scrollbar_mouse(main_win_, ev, scroll_bar_, [this](int top) { if (cb_.on_scroll) cb_.on_scroll(top); });

    if (!main_win_.create(hinst, class_name, title, WindowMode::Popup, 100, 100, std::move(ev), nullptr, 101)) {
        return false;
    }

    const std::wstring cls = class_name;
    WindowEvents help_ev;
    help_ev.on_draw = [this](Screen& screen, const Theme& t) {
        Cells all{ 0, 0, screen.cols(), screen.rows() };
        draw_frame(screen, t, all, { .title = vm_.hotkeys_title });
        draw_hotkeys_list(screen, t, all.inset(kPanelPad, 1), vm_.hotkeys);
    };
    help_win_.create(hinst, (cls + L"_Help").c_str(), L"Hotkeys", WindowMode::SidePanel,
                     100, 100, std::move(help_ev), main_win_.hwnd());

    WindowEvents info_ev;
    info_ev.on_draw = [this](Screen& screen, const Theme& t) {
        Cells all{ 0, 0, screen.cols(), screen.rows() };
        draw_frame(screen, t, all, { .title = vm_.sysinfo_title });
        draw_key_value_list(screen, t, all.inset(kPanelPad, 1), vm_.sysinfo_rows);
    };
    info_win_.create(hinst, (cls + L"_Info").c_str(), L"SysInfo", WindowMode::SidePanel,
                     100, 100, std::move(info_ev), main_win_.hwnd());

    WindowEvents notice_ev;
    notice_ev.on_draw = [this](Screen& screen, const Theme& t) { draw_notice(screen, t); };
    notice_ev.on_mouse_move = [this](int x, int y) {
        notice_mouse_ = { x, y };
        notice_win_.invalidate();
    };
    notice_ev.on_mouse_leave = [this]() {
        notice_mouse_ = kNoMouse;
        notice_win_.invalidate();
    };
    notice_ev.on_mouse_down = [this](int x, int y, bool right_btn, bool) {
        if (right_btn || !cb_.on_notice_click) return;
        pressed_ = Pressed::None;
        if (notice_close_area_.contains(x, y)) cb_.on_notice_click(false);
        else if (notice_button_area_.contains(x, y)) pressed_ = Pressed::NoticeButton;
    };
    notice_ev.on_mouse_up = [this](int x, int y) {
        bool was = std::exchange(pressed_, Pressed::None) == Pressed::NoticeButton;
        if (was && cb_.on_notice_click && notice_button_area_.contains(x, y)) cb_.on_notice_click(true);
    };
    notice_win_.create(hinst, (cls + L"_Notice").c_str(), L"Notice", WindowMode::SidePanel,
                       100, 100, std::move(notice_ev), main_win_.hwnd());
    return true;
}

int PopupWindow::tab_at(int x, int y) const {
    if (!vm_.breadcrumb.empty()) return -1;
    for (size_t i = 0; i < tab_areas_.size(); ++i) {
        if (tab_areas_[i].contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

int PopupWindow::row_at(int x, int y) const {
    int row = y - list_area_.y;
    return list_area_.contains(x, y) && row < static_cast<int>(vm_.visible_rows.size()) ? row : -1;
}

void PopupWindow::configure(const Theme& theme, int width, int max_visible) {
    theme_ = theme;
    base_width_ = width;
    max_visible_ = max_visible;
    if (is_visible()) {
        fit_font();
        update_main_size();
        update_panels();
        main_win_.invalidate();
    }
}

void PopupWindow::set_topmost(bool topmost) {
    main_win_.set_topmost(topmost);
    help_win_.set_topmost(topmost);
    info_win_.set_topmost(topmost);
    notice_win_.set_topmost(topmost);
}

// The width is set in pixels, and the window has as many whole columns as come nearest to it.
int PopupWindow::cols(CellSize cell) const {
    if (cell.w <= 0) return kLeastCols;
    int most = static_cast<int>(width_of(main_win_.work_area())) / cell.w;
    int wanted = round_to_int(static_cast<float>(base_width_) * main_win_.dpi_scale() / static_cast<float>(cell.w));
    return std::max(std::min(wanted, most), kLeastCols);
}

int PopupWindow::rows(int cols) const {
    int list = vm_.visible_rows.empty() ? kEmptyListRows : std::min(static_cast<int>(vm_.visible_rows.size()), max_visible_);
    int rows = kListRow + list + kRowsBelowList;
    return vm_.modal.open ? std::max(rows, vm_.modal.size(cols).h) : rows;
}

// By the longest list, so that the characters do not change their size while something is typed.
void PopupWindow::fit_font() {
    RECT work = main_win_.work_area();
    main_win_.fit_font(theme_, [this](CellSize cell) {
        return SIZE{ cols(cell), kListRow + max_visible_ + kRowsBelowList };
    }, { width_of(work), height_of(work) });
}

SIZE PopupWindow::main_size() {
    CellSize cell = main_win_.cell();
    int c = cols(cell);
    return { c * cell.w, rows(c) * cell.h };
}

void PopupWindow::show_centered(const ViewModel& vm) {
    vm_ = vm;
    mouse_ = kNoMouse;
    hovered_row_ = hovered_tab_ = -1;
    cursor_on_ = true;
    main_win_.move_to_cursor_monitor();
    fit_font();
    SIZE size = main_size();
    float room = static_cast<float>(height_of(main_win_.work_area()));
    main_win_.show_centered(size.cx, size.cy, std::clamp((room - static_cast<float>(size.cy)) * 0.5f / room, 0.0f, 0.16f));
    if (main_win_.hwnd()) SetTimer(main_win_.hwnd(), kTimerCursorBlink, get_blink_ms(), nullptr);
    update_panels();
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
    // The same dialog again keeps its buttons' places, which only drawing works out.
    // A press belongs to the dialog or notice it was made on.
    const ModalDialog old = vm_.modal;
    bool same_modal = vm.modal.open && old.open && vm.modal.title == old.title && vm.modal.message == old.message &&
                      vm.modal.ok_label == old.ok_label && vm.modal.cancel_label == old.cancel_label;
    bool input_changed = vm.modal.open && !(vm.modal.input == old.input);
    if (pressed_ == Pressed::NoticeButton ? notice_changed : !same_modal) pressed_ = Pressed::None;
    vm_ = vm;
    if (same_modal) {
        vm_.modal.ok_area = old.ok_area;
        vm_.modal.cancel_area = old.cancel_area;
        vm_.modal.input_area = old.input_area;
        vm_.modal.input_scroll = old.input_scroll;
    }
    if (vm_.modal.open) {
        hovered_tab_ = hovered_row_ = -1;
        scroll_bar_ = {}; // out of reach behind the dialog
    }
    if ((query_changed || input_changed) && is_visible() && main_win_.hwnd()) {
        cursor_on_ = true;
        SetTimer(main_win_.hwnd(), kTimerCursorBlink, get_blink_ms(), nullptr);
    }
    update_main_size();
    if (help_changed || (vm_.show_hotkeys && !help_win_.is_visible())) update_help_panel();
    if (info_changed || (vm_.show_sysinfo && !info_win_.is_visible())) update_info_panel();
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
    SIZE size = main_size();
    if (size.cx != main_win_.width() || size.cy != main_win_.height()) {
        RECT rc{};
        GetWindowRect(main_win_.hwnd(), &rc);
        main_win_.set_bounds(rc.left, rc.top, size.cx, size.cy, true, false);
    }
}

// ---- The panels around it

void PopupWindow::update_panels() {
    update_help_panel();
    update_info_panel();
    update_notice_panel();
}

// The size of a panel with the launcher's characters, or smaller ones where it would end below the screen.
SIZE PopupWindow::fit_panel(Window& win, SIZE cells) {
    win.set_dpi(static_cast<UINT>(std::lround(main_win_.dpi_scale() * 96.0f)));
    RECT work = main_win_.work_area(), main{};
    GetWindowRect(main_win_.hwnd(), &main);
    return win.fit_font(main_win_.theme(), [&](CellSize) { return cells; },
                        { width_of(work), std::max<LONG>(1, work.bottom - std::max(main.top, work.top)) });
}

int PopupWindow::panel_gap() {
    return main_win_.cell().w;
}

void PopupWindow::update_help_panel() {
    if (!is_visible() || !vm_.show_hotkeys || vm_.hotkeys.empty()) {
        help_win_.hide();
        return;
    }
    Cells list = hotkeys_list_size(vm_.hotkeys);
    SIZE size = fit_panel(help_win_, { list.w + kPanelPad * 2, list.h + 2 });
    RECT main{};
    GetWindowRect(main_win_.hwnd(), &main);
    LONG x = std::max(main.left - panel_gap() - size.cx, main_win_.work_area().left);
    help_win_.set_bounds(x, main.top, size.cx, size.cy, true, false);
    help_win_.invalidate();
}

void PopupWindow::update_info_panel() {
    if (!is_visible() || !vm_.show_sysinfo || vm_.sysinfo_rows.empty()) {
        info_win_.hide();
        return;
    }
    Cells list = key_value_list_size(vm_.sysinfo_rows);
    int rows = list.h + 2;
    if (help_win_.is_visible()) rows = std::max(rows, static_cast<int>(vm_.hotkeys.size()) + 2); // as high as the other
    SIZE size = fit_panel(info_win_, { std::clamp(list.w, kInfoCols, kInfoMostCols) + kPanelPad * 2, rows });
    RECT main{};
    GetWindowRect(main_win_.hwnd(), &main);
    LONG x = std::min(main.right + panel_gap(), main_win_.work_area().right - size.cx);
    info_win_.set_bounds(x, main.top, size.cx, size.cy, true, false);
    info_win_.invalidate();
}

// Above the window, its right end at the window's: there it covers neither the list nor the panels.
void PopupWindow::update_notice_panel() {
    if (!is_visible() || vm_.notice.text.empty()) {
        notice_win_.hide();
        return;
    }
    notice_mouse_ = kNoMouse;
    int wanted = text_cells(vm_.notice.text) + (kPanelPad + 1) * 2;
    if (!vm_.notice.button.empty()) wanted += button_cells(vm_.notice.button) + 2;
    int most = cols(main_win_.cell());
    SIZE size = fit_panel(notice_win_, { std::clamp(wanted, std::min(28, most), most), 3 });
    RECT main{};
    GetWindowRect(main_win_.hwnd(), &main);
    LONG y = std::max(main.top - size.cy - panel_gap(), main_win_.work_area().top);
    notice_win_.set_bounds(main.right - size.cx, y, size.cx, size.cy, true, false);
    notice_win_.invalidate();
}

// ---- Drawing

void PopupWindow::draw_main(Screen& screen, const Theme& t) {
    Cells all{ 0, 0, screen.cols(), screen.rows() };
    close_area_ = draw_frame(screen, t, all, { .title = vm_.title, .hints = vm_.hints_text,
                                               .badge = vm_.left_badge, .short_badge = vm_.left_badge_short,
                                               .close = true, .mouse = vm_.modal.open ? kNoMouse : mouse_ });
    Cells row{ 1, kInputRow, all.w - 2, 1 };
    draw_text_input(screen, t, row, vm_.prompt.empty() ? L">" : vm_.prompt, vm_.query, vm_.counter,
                    cursor_on_ && !vm_.modal.open);
    draw_separator(screen, t, all, kInputRow + 1);

    row.y = kTabsRow;
    tab_areas_.clear();
    if (!vm_.breadcrumb.empty()) screen.put(row.x + 1, row.y, vm_.breadcrumb, t.title_fg, t.bg, row.w - 2);
    else tab_areas_ = draw_tab_bar(screen, t, row, vm_.tabs, vm_.active_tab, hovered_tab_);
    draw_separator(screen, t, all, kTabsRow + 1);

    list_area_ = { 1, kListRow, all.w - 2, std::max(0, all.h - kListRow - kRowsBelowList) };
    CellSize cell = main_win_.cell();
    int detail = round_to_int(vm_.detail_col * main_win_.dpi_scale() / static_cast<float>(std::max(1, cell.w)));
    draw_list_view(screen, t, list_area_, vm_.visible_rows, vm_.selected_in_view, hovered_row_, vm_.empty_message, detail);
    scroll_bar_ = draw_scroll_bar(screen, t, { all.w - 1, list_area_.y, 1, list_area_.h },
                                  vm_.total_items, vm_.max_visible, vm_.scroll_top);

    draw_separator(screen, t, all, list_area_.bottom());
    draw_status_bar(screen, t, status_area(), vm_.preview_title, vm_.preview_sub, vm_.status_text, icon_cols());

    if (vm_.modal.open) {
        scroll_bar_ = {};
        vm_.modal.draw(screen, t, cursor_on_, mouse_);
    }
}

Cells PopupWindow::status_area() const {
    return { 1, list_area_.bottom() + 1, list_area_.w, 2 };
}

// As high as the two lines beside it, but not larger than the picture is.
int PopupWindow::icon_side() {
    return std::min(main_win_.cell().h * 2, round_to_int(32.0f * main_win_.dpi_scale()));
}

int PopupWindow::icon_cols() {
    int w = std::max(1, main_win_.cell().w);
    return (icon_side() + w - 1) / w + 1;
}

void PopupWindow::paint_icon(Canvas& cv) {
    if (!vm_.preview_icon) return;
    CellSize cell = cv.cell_size();
    int side = icon_side();
    Cells at = status_area();
    if (vm_.modal.open) { // the dialog may be over it
        Cells box = vm_.modal.size(main_win_.screen().cols());
        int x = (main_win_.screen().cols() - box.w) / 2, y = (main_win_.screen().rows() - box.h) / 2;
        Cells over{ x, y, box.w, box.h };
        if (over.right() > at.x && over.x < at.x + 1 + icon_cols() && over.bottom() > at.y && over.y < at.bottom()) return;
    }
    cv.draw_icon({ static_cast<float>((at.x + 1) * cell.w), static_cast<float>(at.y * cell.h + (cell.h * 2 - side) / 2),
                   static_cast<float>(side), static_cast<float>(side) }, vm_.preview_icon, vm_.preview_icon_id);
}

void PopupWindow::draw_notice(Screen& screen, const Theme& t) {
    Cells all{ 0, 0, screen.cols(), screen.rows() };
    notice_close_area_ = draw_frame(screen, t, all, { .close = true, .mouse = notice_mouse_ });
    Cells row{ kPanelPad + 1, 1, all.w - (kPanelPad + 1) * 2, 1 };
    notice_button_area_ = {};
    if (!vm_.notice.button.empty()) {
        int w = button_cells(vm_.notice.button);
        notice_button_area_ = { row.right() - w, 1, w, 1 };
        draw_button(screen, t, notice_button_area_.x, 1, vm_.notice.button,
                    { .hovered = notice_button_area_.contains(notice_mouse_.x, notice_mouse_.y) });
        row.w -= w + 2;
    }
    screen.put(row.x, 1, vm_.notice.text, vm_.notice.is_error ? 0xFF5555 : t.item_fg, t.bg, row.w);
}

} // namespace farui

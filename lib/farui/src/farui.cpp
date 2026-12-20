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
    ev.on_focus_lost = [this]() { if (cb_.on_focus_lost) cb_.on_focus_lost(); };
    ev.on_close = [this]() {
        if (cb_.on_close) cb_.on_close();
        else hide();
    };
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
        if (!main_win_.is_mouse_down()) query_mouse_.selecting = false;
        if (query_mouse_.selecting) {
            select_query(x, false);
            return;
        }
        hovered_tab_ = tab_at(x, y);
        main_win_.invalidate();
    };

    ev.on_mouse_leave = [this]() {
        hovered_tab_ = -1;
        main_win_.invalidate();
    };

    ev.on_mouse_up = [this](int, int) { query_mouse_.selecting = false; };
    ev.on_mouse_down = [this](int x, int y, bool right_btn, bool) {
        if (!right_btn && query_area_.contains(x, y)) {
            select_query(x, true);
            return;
        }
        query_mouse_ = {};
        if (int tab = tab_at(x, y); tab >= 0 && !right_btn && cb_.on_tab_click) cb_.on_tab_click(tab);
    };

    list_.menu = true;
    list_.count = [this]() { return vm_.total_items; };
    list_.row = [this](int i) { // vm_ has only those in view
        size_t at = static_cast<size_t>(i - vm_.list.top);
        return at < vm_.visible_rows.size() ? vm_.visible_rows[at] : ListRow{};
    };
    list_.on_move = [this]() { if (cb_.on_list_move) cb_.on_list_move(list_.cursor); };
    list_.on_run = [this](int row, bool ctrl) { if (cb_.on_row_run) cb_.on_row_run(row, ctrl); };
    list_.on_menu = [this](int row) { if (cb_.on_row_menu) cb_.on_row_menu(row); };
    list_.attach(main_win_, ev);

    dialog_.on_button = [this](Control& c) { answer(c.id == Question::kOk ? Answer::Ok : Answer::Cancel); };
    dialog_.on_cancel = [this]() { answer(Answer::None); };
    add_form_input(main_win_, ev, [this]() { return asking_ ? &dialog_ : nullptr; }, [this](WPARAM, bool, bool) {
        if (asking_) show_cursor();
        return false;
    });

    if (!main_win_.create(hinst, class_name, title, WindowMode::Popup, 100, 100, std::move(ev), nullptr, 101)) {
        return false;
    }

    const std::wstring cls = class_name;
    WindowEvents help_ev;
    help_ev.on_draw = [this](Screen& screen, const Theme& t) {
        Cells all{ 0, 0, screen.cols(), screen.rows() };
        help_win_.draw_frame(screen, t, { .title = vm_.hotkeys_title });
        draw_hotkeys_list(screen, t, all.inset(kPanelPad, 1), vm_.hotkeys);
    };
    help_win_.create(hinst, (cls + L"_Help").c_str(), L"Hotkeys", WindowMode::SidePanel,
                     100, 100, std::move(help_ev), main_win_.hwnd());

    WindowEvents info_ev;
    info_ev.on_draw = [this](Screen& screen, const Theme& t) {
        Cells all{ 0, 0, screen.cols(), screen.rows() };
        info_win_.draw_frame(screen, t, { .title = vm_.sysinfo_title });
        draw_key_value_list(screen, t, all.inset(kPanelPad, 1), vm_.sysinfo_rows);
    };
    info_win_.create(hinst, (cls + L"_Info").c_str(), L"SysInfo", WindowMode::SidePanel,
                     100, 100, std::move(info_ev), main_win_.hwnd());

    WindowEvents notice_ev;
    notice_ev.on_draw = [this](Screen& screen, const Theme& t) { draw_notice(screen, t); };
    notice_ev.on_close = [this]() { if (cb_.on_notice_click) cb_.on_notice_click(false); };
    notice_ev.on_mouse_move = [this](int, int) { notice_win_.invalidate(); };
    notice_ev.on_mouse_leave = [this]() { notice_win_.invalidate(); };
    notice_ev.on_mouse_down = [this](int x, int y, bool right_btn, bool) {
        if (right_btn || !cb_.on_notice_click) return;
        notice_pressed_ = notice_button_area_.contains(x, y);
    };
    notice_ev.on_mouse_up = [this](int x, int y) {
        bool was = std::exchange(notice_pressed_, false);
        if (was && cb_.on_notice_click && notice_button_area_.contains(x, y)) cb_.on_notice_click(true);
    };
    notice_win_.create(hinst, (cls + L"_Notice").c_str(), L"Notice", WindowMode::SidePanel,
                       100, 100, std::move(notice_ev), main_win_.hwnd());
    return true;
}

void PopupWindow::select_query(int x, bool press) {
    TextEdit query = vm_.query;
    size_t at = text_edit_index_at(query_area_, query, query_scroll_, x);
    if (press) query_mouse_.press(query, at, (GetKeyState(VK_SHIFT) & 0x8000) != 0, static_cast<DWORD>(GetMessageTime()));
    else query_mouse_.drag(query, at);
    if (cb_.on_query_select) cb_.on_query_select(query);
}

int PopupWindow::tab_at(int x, int y) const {
    if (!vm_.breadcrumb.empty()) return -1;
    for (size_t i = 0; i < tab_areas_.size(); ++i) {
        if (tab_areas_[i].contains(x, y)) return static_cast<int>(i);
    }
    return -1;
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

int PopupWindow::rows() const {
    int list = vm_.visible_rows.empty() ? kEmptyListRows : std::min(static_cast<int>(vm_.visible_rows.size()), max_visible_);
    int rows = kListRow + list + kRowsBelowList;
    return asking_ ? std::max(rows, dialog_.size().h + kDialogExtraRows) : rows;
}

// By the longest list, so that the characters do not change their size while something is typed.
void PopupWindow::fit_font() {
    RECT work = main_win_.work_area();
    main_win_.fit_font(theme_, [this](CellSize cell) {
        return SIZE{ cols(cell), kListRow + max_visible_ + kRowsBelowList };
    }, { width_of(work), height_of(work) });
    if (asking_) lay_out_question();
}

SIZE PopupWindow::main_size() {
    CellSize cell = main_win_.cell();
    return { cols(cell) * cell.w, rows() * cell.h };
}

void PopupWindow::show_centered(const ViewModel& vm) {
    vm_ = vm;
    list_.cursor = vm.list;
    hovered_tab_ = -1;
    main_win_.move_to_cursor_monitor();
    fit_font();
    SIZE size = main_size();
    float room = static_cast<float>(height_of(main_win_.work_area()));
    main_win_.show_centered(size.cx, size.cy, std::clamp((room - static_cast<float>(size.cy)) * 0.5f / room, 0.0f, 0.16f));
    show_cursor();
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
    if (notice_changed) notice_pressed_ = false; // it was pressed on another one
    vm_ = vm;
    list_.cursor = vm.list;
    if (query_changed && is_visible()) show_cursor();
    update_main_size();
    if (help_changed || (vm_.show_hotkeys && !help_win_.is_visible())) update_help_panel();
    if (info_changed || (vm_.show_sysinfo && !info_win_.is_visible())) update_info_panel();
    if (notice_changed) update_notice_panel();
    main_win_.invalidate();
}

void PopupWindow::show_cursor() {
    cursor_on_ = true;
    if (main_win_.hwnd()) SetTimer(main_win_.hwnd(), kTimerCursorBlink, get_blink_ms(), nullptr);
}

// ---- Questions

void PopupWindow::ask(Question question, OnAnswer on_answer) {
    question_ = std::move(question);
    on_answer_ = std::move(on_answer);
    asking_ = true;
    hovered_tab_ = -1; // what is behind the dialog does not react
    build_question(dialog_, question_, cols(main_win_.cell()));
    show_cursor();
    update_main_size();
    main_win_.invalidate();
}

// The window may have other columns now. What was typed stays.
void PopupWindow::lay_out_question() {
    int focus = dialog_.focused()->id;
    if (question_.has_input) question_.input = dialog_.get(Question::kInput).edit;
    build_question(dialog_, question_, cols(main_win_.cell()));
    dialog_.set_focus(focus);
}

void PopupWindow::drop_question() {
    if (!asking_) return;
    asking_ = false;
    on_answer_ = nullptr;
    dialog_.clear();
    update_main_size();
    main_win_.invalidate();
}

void PopupWindow::answer(Answer answer) {
    std::wstring typed = question_.has_input ? dialog_.get(Question::kInput).edit.text : std::wstring();
    OnAnswer on_answer = std::move(on_answer_);
    drop_question();
    if (on_answer) on_answer(answer, typed);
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

void PopupWindow::update_help_panel() {
    if (!is_visible() || !vm_.show_hotkeys || vm_.hotkeys.empty()) {
        help_win_.hide();
        return;
    }
    Cells list = hotkeys_list_size(vm_.hotkeys);
    SIZE size = fit_panel(help_win_, { list.w + kPanelPad * 2, list.h + 2 });
    help_win_.dock(main_win_.hwnd(), Window::Side::Left, size);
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
    info_win_.dock(main_win_.hwnd(), Window::Side::Right, size);
    info_win_.invalidate();
}

// Above the window, its right end at the window's: there it covers neither the list nor the panels.
void PopupWindow::update_notice_panel() {
    if (!is_visible() || vm_.notice.text.empty()) {
        notice_win_.hide();
        return;
    }
    int wanted = text_cells(vm_.notice.text) + (kPanelPad + 1) * 2;
    if (!vm_.notice.button.empty()) wanted += button_cells(vm_.notice.button) + 2;
    int most = cols(main_win_.cell());
    SIZE size = fit_panel(notice_win_, { std::clamp(wanted, std::min(28, most), most), 3 });
    notice_win_.dock(main_win_.hwnd(), Window::Side::Above, size);
    notice_win_.invalidate();
}

// ---- Drawing

void PopupWindow::draw_main(Screen& screen, const Theme& t) {
    Cells all{ 0, 0, screen.cols(), screen.rows() };
    main_win_.draw_frame(screen, t, { .title = vm_.title, .hints = vm_.hints_text, .badge = vm_.left_badge,
                                      .short_badge = vm_.left_badge_short, .close = true }, !asking_);
    Cells row{ 1, kInputRow, all.w - 2, 1 };
    query_area_ = draw_text_input(screen, t, row, vm_.prompt.empty() ? L">" : vm_.prompt, vm_.query, query_scroll_,
                                  vm_.counter, !asking_, cursor_on_);
    draw_separator(screen, t, all, kInputRow + 1);

    row.y = kTabsRow;
    tab_areas_.clear();
    if (!vm_.breadcrumb.empty()) screen.put(row.x + 1, row.y, vm_.breadcrumb, t.title_fg, t.bg, row.w - 2);
    else tab_areas_ = draw_tab_bar(screen, t, row, vm_.tabs, vm_.active_tab, hovered_tab_);
    draw_separator(screen, t, all, kTabsRow + 1);

    list_area_ = { 1, kListRow, all.w - 2, std::max(0, all.h - kListRow - kRowsBelowList) };
    CellSize cell = main_win_.cell();
    list_.detail_col = round_to_int(vm_.detail_col * main_win_.dpi_scale() / static_cast<float>(std::max(1, cell.w)));
    list_.empty_message = vm_.empty_message;
    list_.rows = vm_.max_visible;
    list_.draw(screen, t, list_area_, all.w - 1, !asking_);

    draw_separator(screen, t, all, list_area_.bottom());
    draw_status_bar(screen, t, status_area(), vm_.preview_title, vm_.preview_sub, vm_.status_text, icon_cols());

    if (asking_) dialog_.draw(screen, t, true, true, cursor_on_);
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
    if (asking_) { // the dialog may be over it
        Cells over = dialog_.area().inset(-kDialogExtraCols / 2, -kDialogExtraRows / 2);
        if (over.right() > at.x && over.x < at.x + 1 + icon_cols() && over.bottom() > at.y && over.y < at.bottom()) return;
    }
    cv.draw_icon({ static_cast<float>((at.x + 1) * cell.w), static_cast<float>(at.y * cell.h + (cell.h * 2 - side) / 2),
                   static_cast<float>(side), static_cast<float>(side) }, vm_.preview_icon, vm_.preview_icon_id);
}

void PopupWindow::draw_notice(Screen& screen, const Theme& t) {
    Cells all{ 0, 0, screen.cols(), screen.rows() };
    notice_win_.draw_frame(screen, t, { .close = true });
    Cells row{ kPanelPad + 1, 1, all.w - (kPanelPad + 1) * 2, 1 };
    notice_button_area_ = {};
    if (!vm_.notice.button.empty()) {
        int w = button_cells(vm_.notice.button);
        notice_button_area_ = { row.right() - w, 1, w, 1 };
        POINT mouse = notice_win_.mouse();
        draw_button(screen, t, notice_button_area_.x, 1, vm_.notice.button,
                    { .hovered = notice_button_area_.contains(mouse.x, mouse.y) });
        row.w -= w + 2;
    }
    screen.put(row.x, 1, vm_.notice.text, vm_.notice.is_error ? 0xFF5555 : t.item_fg, t.bg, row.w);
}

} // namespace farui

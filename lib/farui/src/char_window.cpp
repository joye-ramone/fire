#include "farui/char_window.h"
#include "farui/widgets.h"

#include <algorithm>
#include <cmath>

namespace farui {

namespace {

constexpr UINT_PTR kTimerCursor = 0xFA03;

} // namespace

bool CharWindow::create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title,
                        WindowMode mode, int icon_resource_id) {
    WindowEvents ev;
    ev.on_draw = [this](Screen& screen, const Theme& t) {
        for (Form* form : forms_) form->draw(screen, t, form != forms_.front(), form == forms_.back(), cursor_on_);
        if (!grid_) return;
        std::wstring line = L" " + std::to_wstring(cols()) + L"\u00D7" + std::to_wstring(rows()) + L" cells of " +
                            std::to_wstring(cell_.w) + L"\u00D7" + std::to_wstring(cell_.h) + L" px  Font " +
                            std::to_wstring(shown_font_size()) + L"  ";
        line += mouse_at_.x < 0 ? std::wstring(L"Mouse - ")
                                : L"Mouse " + std::to_wstring(mouse_at_.x) + L"," + std::to_wstring(mouse_at_.y) + L" ";
        screen.fill({ 1, rows() - 1, cols() - 2, 1 }, U' ', t.item_fg, t.bg);
        screen.put(1, rows() - 1, line, t.match_fg, t.bg, cols() - 2);
    };
    ev.on_paint = [this](Canvas& cv) {
        if (grid_) cv.draw_cell_grid(cols(), rows(), theme_.prompt_fg);
    };
    ev.on_keydown = [this](WPARAM vk, bool alt, bool repeat) {
        show_cursor();
        char_for_form_ = false;
        auto close_window = [this] { if (on_close) on_close(); else win_.close(); };
        if (alt && vk == VK_F4) {
            if (!repeat) close_window();
            return;
        }
        if (on_key && on_key(vk, alt, repeat)) return;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        // AltGr is Ctrl with Alt: it types characters, and is neither of them.
        bool alt_gr = ctrl && (GetKeyState(VK_MENU) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (Form* form = top()) char_for_form_ = form->key(vk, ctrl && !alt_gr, alt && !alt_gr, shift, repeat, win_.hwnd());
        refresh();
    };
    ev.on_char = [this](wchar_t ch) {
        if (char_for_form_ && top()) top()->type(ch);
        refresh();
    };
    ev.on_mouse_down = [this](int x, int y, bool right, bool) {
        if (right || !top()) return;
        show_cursor();
        top()->press(x, y, (GetKeyState(VK_SHIFT) & 0x8000) != 0, static_cast<DWORD>(GetMessageTime()));
        refresh();
    };
    ev.on_mouse_move = [this](int x, int y) {
        mouse_at_ = { x, y };
        if (!top()) return;
        top()->move(x, y, win_.is_mouse_down());
        refresh();
    };
    ev.on_mouse_leave = [this]() {
        mouse_at_ = { -1, -1 };
        if (top() && !win_.is_mouse_down()) top()->move(-1, -1, false);
        refresh();
    };
    ev.on_mouse_up = [this](int x, int y) {
        if (top()) top()->release(x, y);
        refresh();
    };
    ev.on_mouse_hold = [this](int, int) {
        if (top()) top()->hold();
        refresh();
    };
    ev.on_wheel = [this](int delta) {
        if (top()) top()->wheel(delta);
        refresh();
    };
    ev.on_destroy = [this]() { if (on_destroy) on_destroy(); };
    ev.on_message = [this](UINT msg, WPARAM wp, LPARAM, LRESULT& out) {
        switch (msg) {
            case WM_TIMER:
                if (wp != kTimerCursor) return false;
                cursor_on_ = !cursor_on_;
                refresh();
                out = 0;
                return true;
            case WM_ACTIVATE:
                if (LOWORD(wp) == WA_INACTIVE && top()) top()->focus_lost();
                return false;
            case WM_CLOSE:
                if (!on_close) return false;
                on_close();
                out = 0;
                return true;
            case WM_DPICHANGED:
                win_.set_dpi(LOWORD(wp));
                if (shown_) fit();
                out = 0;
                return true;
        }
        return false;
    };
    if (!win_.create(hinst, class_name, title, mode, 100, 100, std::move(ev), nullptr, icon_resource_id)) return false;
    win_.set_fixed_size();
    return true;
}

void CharWindow::show() {
    win_.move_to_cursor_monitor();
    SIZE size = fit_font();
    RECT work = win_.work_area();
    float room = static_cast<float>(work.bottom - work.top);
    shown_ = true;
    win_.show_centered(size.cx, size.cy, std::clamp((room - static_cast<float>(size.cy)) * 0.5f / room, 0.0f, 0.12f));
    show_cursor();
}

void CharWindow::hide() {
    if (top()) top()->focus_lost();
    shown_ = false;
    mouse_at_ = { -1, -1 };
    if (win_.hwnd()) KillTimer(win_.hwnd(), kTimerCursor);
    win_.hide();
}

void CharWindow::bring_to_front() {
    if (!is_visible()) return;
    SetForegroundWindow(win_.hwnd());
    SetFocus(win_.hwnd());
}

void CharWindow::show_cursor() {
    cursor_on_ = true;
    UINT blink = GetCaretBlinkTime();
    if (blink != INFINITE && blink > 0) SetTimer(win_.hwnd(), kTimerCursor, blink, nullptr);
}

void CharWindow::set_theme(const Theme& theme) {
    theme_ = theme;
    if (shown_) fit();
}

void CharWindow::open(Form& form) {
    if (top()) top()->focus_lost();
    forms_.push_back(&form);
    if (shown_) fit();
}

void CharWindow::close(Form& form) {
    std::erase(forms_, &form);
    if (shown_) fit();
}

int CharWindow::cols() const {
    int cols = 0;
    for (Form* form : forms_) cols = std::max(cols, form->size().w + (form == forms_.front() ? 0 : kDialogExtraCols));
    return cols;
}

int CharWindow::rows() const {
    int rows = 0;
    for (Form* form : forms_) rows = std::max(rows, form->size().h + (form == forms_.front() ? 0 : kDialogExtraRows));
    return rows;
}

SIZE CharWindow::fit_font() {
    RECT work = win_.work_area();
    SIZE size = win_.fit_font(theme_, [this](CellSize) { return SIZE{ cols(), rows() }; },
                              { work.right - work.left, work.bottom - work.top });
    cell_ = win_.cell();
    return size;
}

void CharWindow::fit() {
    CellSize old = cell_;
    int old_cols = screen().cols(), old_rows = screen().rows();
    RECT now{};
    GetWindowRect(win_.hwnd(), &now);
    SIZE size = fit_font();

    // The place that is being used stays where it is, and the window changes around it.
    POINT keep = top() ? top()->anchor() : POINT{};
    bool same_grid = old_cols == cols() && old_rows == rows();
    LONG x = now.left, y = now.top;
    if (same_grid) {
        x += (keep.x * 2 + 1) * (old.w - cell_.w) / 2;
        y += (keep.y * 2 + 1) * (old.h - cell_.h) / 2;
    } else {
        x += (now.right - now.left - size.cx) / 2;
        y += (now.bottom - now.top - size.cy) / 2;
    }
    RECT work = win_.work_area();
    x = std::max(work.left, std::min(x, work.right - size.cx));
    y = std::max(work.top, std::min(y, work.bottom - size.cy));
    win_.set_bounds(x, y, size.cx, size.cy, true, false);
    refresh();
}

} // namespace farui

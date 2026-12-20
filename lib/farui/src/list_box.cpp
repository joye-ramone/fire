#include "farui/list_box.h"
#include "farui/window.h"

#include <algorithm>
#include <utility>

namespace farui {

void ListBox::attach(Window& win, WindowEvents& ev) {
    win_ = &win;
    if (!ev.on_wheel) ev.on_wheel = [this](int delta) { wheel(delta); };
    ev.on_mouse_move = [this, next = std::move(ev.on_mouse_move)](int x, int y) {
        // While the button is held, the mouse is for what it was pressed on.
        int at = win_->is_mouse_down() ? -1 : row_at(x, y);
        if (std::exchange(hovered_, at) != at) win_->invalidate();
        if (at >= 0 && menu) {
            ListCursor was = cursor;
            cursor.select(cursor.top + at, total(), rows_);
            moved(was);
        }
        if (next) next(x, y);
    };
    ev.on_mouse_leave = [this, next = std::move(ev.on_mouse_leave)]() {
        if (std::exchange(hovered_, -1) >= 0) win_->invalidate();
        if (next) next();
    };
    ev.on_mouse_down = [this, next = std::move(ev.on_mouse_down)](int x, int y, bool right, bool ctrl) {
        int at = row_at(x, y);
        int last = std::exchange(clicked_, -1);
        if (at < 0) {
            if (next) next(x, y, right, ctrl);
            return;
        }
        int index = cursor.top + at;
        ListCursor was = cursor;
        cursor.select(index, total(), rows_);
        moved(was);
        if (right) {
            if (on_menu) on_menu(index);
            return;
        }
        DWORD now = static_cast<DWORD>(GetMessageTime());
        bool twice = last == index && now - click_time_ <= GetDoubleClickTime();
        if (menu || twice) {
            if (on_run) on_run(index, ctrl);
        } else {
            clicked_ = index;
            click_time_ = now;
        }
    };
    add_scrollbar_mouse(win, ev, bar_, [this](int top) {
        ListCursor was = cursor;
        cursor.scroll_to(top, total(), rows_);
        moved(was);
    });
}

void ListBox::moved(const ListCursor& was) {
    if (cursor == was) return;
    if (win_) win_->invalidate();
    if (on_move) on_move();
}

int ListBox::row_at(int x, int y) const {
    int at = y - area_.y;
    return area_.contains(x, y) && at < rows_ && cursor.top + at < total() ? at : -1;
}

bool ListBox::key(WPARAM vk, bool repeat) {
    ListCursor was = cursor;
    if (vk == VK_HOME) cursor.select(0, total(), rows_);
    else if (vk == VK_END) cursor.select(total() - 1, total(), rows_);
    else if (vk == VK_RETURN) {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (!repeat && on_run && cursor.has(total())) on_run(cursor.selected, ctrl);
        return true;
    } else if (!cursor.key(vk, repeat, total(), rows_)) return false;
    moved(was);
    return true;
}

void ListBox::wheel(int delta) {
    if (delta == 0) return;
    ListCursor was = cursor;
    cursor.step(delta < 0 ? 1 : -1, false, total(), rows_);
    moved(was);
}

void ListBox::draw(Screen& screen, const Theme& t, const Cells& area, int bar_x, bool active) {
    const int head = columns.empty() ? 0 : 2; // of a table: the titles and a line
    Cells body{ area.x, area.y + head, area.w, std::max(0, area.h - head) };
    const int n = total();
    rows_ = std::max(1, rows > 0 ? rows : body.h);
    cursor.fit(n, rows_);
    area_ = active ? body : Cells{};
    if (!active) hovered_ = -1;

    const int shown = std::max(0, std::min({ rows_, body.h, n - cursor.top }));
    if (columns.empty()) {
        std::vector<ListRow> view;
        view.reserve(shown);
        for (int i = 0; i < shown; ++i) view.push_back(row(cursor.top + i));
        draw_list_view(screen, t, area, view, cursor.in_view(), hovered_, empty_message, detail_col);
    } else {
        std::vector<TableRow> view;
        view.reserve(shown);
        for (int i = 0; i < shown; ++i) view.push_back(table_row(cursor.top + i));
        draw_table_view(screen, t, area, columns, view, cursor.in_view(), hovered_);
        if (n == 0 && body.h > 0) {
            put_aligned(screen, { body.x, body.y + body.h / 2, body.w, 1 }, empty_message, Align::Center, t.item_dim_fg, t.bg);
        }
    }
    if (active && shown > 0) screen.set_focus({ body.x, body.y + cursor.in_view(), body.w, 1 });
    bar_ = draw_scroll_bar(screen, t, { bar_x, body.y, 1, body.h }, n, rows_, cursor.top);
    if (!active) bar_ = {};
}

} // namespace farui

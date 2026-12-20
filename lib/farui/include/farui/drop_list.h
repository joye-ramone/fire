#pragma once

#include "farui/list_cursor.h"
#include "farui/rect.h"
#include "farui/screen.h"
#include "farui/scroll_bar.h"
#include "farui/theme.h"
#include <windows.h>
#include <string>
#include <vector>

namespace farui {

// Far's combobox: a field with the chosen item and an arrow, and a list that opens over the window.
// What is typed while the list is open is shown in the field and leaves only the items that have it.
struct DropList {
    std::vector<std::wstring> items;
    int selected = 0; // the chosen item

    enum class Result {
        None,      // nothing for the list
        Moved,     // the list is still open; current_item() may be another one
        Chosen,    // closed, `selected` is new
        Cancelled, // closed, `selected` is as it was
    };

    void   show();
    Result choose(); // takes the current item
    Result cancel();
    bool   is_open() const { return open_; }
    int    current_item() const;
    void   step(int dir); // the next item without opening the list, around its ends

    // While the list is open:
    Result key(WPARAM vk, bool alt);
    Result type(wchar_t ch);
    void   scroll_to(int top);             // the current item stays in view
    bool   hover(float x, float y);        // makes the item there the current one; false: nothing changed
    int    row_at(float x, float y) const; // -1: none
    int    scroll_top() const { return cursor_.top; }
    int    shown_count() const { return static_cast<int>(shown_.size()); }
    const std::wstring& find_text() const { return find_; }

    // The list on a text screen, last of all, below the field or above it. field is the control with
    // its arrow. list_rect, bar and what the mouse gives to row_at and hover are in cells.
    void draw_list(Screen& screen, const Theme& theme, const Cells& field);

    Rect      list_rect{};
    ScrollBar bar{};

private:
    void   filter();
    void   move_to(int row) { cursor_.select(row, shown_count(), rows_); }
    Result close(Result result);

    bool             open_ = false;
    std::wstring     find_;
    std::vector<int> shown_;       // items that match find_, never none while open
    ListCursor       cursor_;      // in shown_
    int              rows_ = 8;    // in view, from the last draw_list
    Rect             rows_rect_{};
    float            row_h_ = 0.0f;
};

} // namespace farui

#pragma once

#include <windows.h>

namespace farui {

// The selected row of a list that shows `rows` of its `total` rows, and the first one in view. As in
// Far's panels, the selected row is always in view.
struct ListCursor {
    int selected = 0;
    int top = 0;
    bool operator==(const ListCursor&) const = default;

    void reset() { *this = {}; }
    bool has(int total) const { return selected >= 0 && selected < total; }
    int  in_view() const { return selected - top; }

    void select(int row, int total, int rows);    // the nearest one there is
    void fit(int total, int rows) { select(selected, total, rows); } // the list has changed
    void show_top(int total, int rows); // a new list: a selection that is out of view there is at its first row
    void scroll_to(int new_top, int total, int rows); // the selection comes along
    void step(int dir, bool around, int total, int rows);

    // Up, Down, PgUp and PgDn. Up and Down go around the ends, but not while the key is held.
    // False: another key.
    bool key(WPARAM vk, bool repeat, int total, int rows);
};

} // namespace farui

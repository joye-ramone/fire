#include "farui/list_cursor.h"

#include <algorithm>

namespace farui {

void ListCursor::select(int row, int total, int rows) {
    rows = std::max(1, rows);
    selected = std::clamp(row, 0, std::max(0, total - 1));
    top = std::clamp(top, selected - rows + 1, selected);
    top = std::clamp(top, 0, std::max(0, total - rows));
}

void ListCursor::show_top(int total, int rows) {
    top = 0;
    select(selected < std::min(total, rows) ? selected : (total <= rows ? total - 1 : 0), total, rows);
}

void ListCursor::scroll_to(int new_top, int total, int rows) {
    rows = std::max(1, rows);
    top = std::clamp(new_top, 0, std::max(0, total - rows));
    selected = std::clamp(selected, top, std::max(top, std::min(top + rows, total) - 1));
}

void ListCursor::step(int dir, bool around, int total, int rows) {
    int row = selected + dir;
    if (around && total > 0) row = (row + total) % total;
    select(row, total, rows);
}

bool ListCursor::key(WPARAM vk, bool repeat, int total, int rows) {
    switch (vk) {
        case VK_UP:    step(-1, !repeat, total, rows); return true;
        case VK_DOWN:  step(1, !repeat, total, rows); return true;
        case VK_PRIOR: select(selected - rows, total, rows); return true;
        case VK_NEXT:  select(selected + rows, total, rows); return true;
    }
    return false;
}

} // namespace farui

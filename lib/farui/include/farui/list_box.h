#pragma once

#include "farui/list_cursor.h"
#include "farui/screen.h"
#include "farui/scroll_bar.h"
#include "farui/theme.h"
#include "farui/widgets.h"
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace farui {

class Window;
struct WindowEvents;

// A list or a table in a window, with its scrollbar, the mouse and the keys. The rows belong to the
// window: the list asks for those in view when it is drawn.
class ListBox {
public:
    std::function<int()>         count;
    std::function<ListRow(int)>  row;       // without columns
    std::vector<TableColumn>     columns;
    std::function<TableRow(int)> table_row; // with columns
    std::wstring                 empty_message;
    int                          detail_col = 0; // of a ListRow: the column where its path and detail start
    int                          rows = 0;       // in view; 0: as many as there is room for

    // As in a menu: the row under the mouse is the selected one, and a click runs it. Otherwise a
    // click selects, and a second one runs.
    bool menu = false;

    ListCursor cursor;

    std::function<void()>                   on_move; // the user has changed the cursor
    std::function<void(int row, bool ctrl)> on_run;  // Enter or the mouse
    std::function<void(int row)>            on_menu; // the right button

    // Takes the mouse from the window where the list is, and the wheel if ev does not have it yet. Call
    // it when the other handlers are set. The window itself passes the keys on to key().
    void attach(Window& win, WindowEvents& ev);

    // bar_x is the column of the scrollbar, usually on the window's border. Not active: something is
    // over the list, and the mouse does nothing here.
    void draw(Screen& screen, const Theme& t, const Cells& area, int bar_x, bool active = true);

    // Arrows, PgUp, PgDn, Home, End and Enter. False: the key is for something else.
    bool key(WPARAM vk, bool repeat);
    void wheel(int delta);

private:
    int  total() const { return count ? count() : 0; }
    int  row_at(int x, int y) const; // in view; -1: none
    void moved(const ListCursor& was);

    Window*   win_ = nullptr;
    Cells     area_{}; // of the rows
    ScrollBar bar_{};
    int       rows_ = 1;
    int       hovered_ = -1; // in view
    int       clicked_ = -1; // the row of the last click, and when it was
    DWORD     click_time_ = 0;
};

} // namespace farui

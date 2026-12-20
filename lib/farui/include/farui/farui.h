#pragma once

// Umbrella header for the Far Manager–style text user interface library (Win32, Direct2D, DirectWrite).
#include "farui/list_box.h"
#include "farui/canvas.h"
#include "farui/char_window.h"
#include "farui/drop_list.h"
#include "farui/form.h"
#include "farui/rect.h"
#include "farui/screen.h"
#include "farui/theme.h"
#include "farui/widgets.h"
#include "farui/window.h"

#include <functional>
#include <string>
#include <vector>

namespace farui {

// A line above the right end of the window, with one button and a cross. It takes no keys.
struct Notice {
    std::wstring text;   // empty: no notice
    std::wstring button; // empty: no button
    bool         is_error = false;
    bool operator==(const Notice&) const = default;
};

struct ViewModel {
    std::wstring             title;         // centered top border cutout
    std::wstring             left_badge;    // optional top-left border cutout (e.g. " v0.7.0 ")
    std::wstring             left_badge_short; // optional, shown instead where left_badge would push the title aside
    std::wstring             prompt = L">"; // left prompt in input bar (e.g. ">", "CMD>")
    TextEdit                 query;         // input bar text
    std::wstring             counter;       // right of input bar (e.g. "12/180")
    std::wstring             breadcrumb;    // if non-empty, replaces tab strip
    std::vector<TabItem>     tabs;
    int                      active_tab = 0;
    std::vector<ListRow>     visible_rows;  // rows currently in viewport
    int                      total_items = 0;
    ListCursor               list;          // in all the items
    int                      max_visible = 14;
    float                    detail_col = 260.0f; // where the middle column starts, in pixels at 96 dpi; it goes to a whole column
    std::wstring             empty_message = L"No matching items";
    std::wstring             status_text;   // bottom status bar detail line
    std::wstring             hints_text;    // centered bottom border cutout
    bool                     show_hotkeys = false;
    std::wstring             hotkeys_title = L" HOTKEYS ";
    std::vector<HotkeyEntry> hotkeys;
    bool                     show_sysinfo = false;
    std::wstring             sysinfo_title = L" SYSINFO ";
    std::vector<InfoRow>     sysinfo_rows;
    std::wstring             preview_title;
    std::wstring             preview_sub;
    const IconPixels*        preview_icon = nullptr; // optional 32x32 BGRA icon
    uint64_t                 preview_icon_id = 0;    // changes when icon bitmap changes
    Notice                   notice;                 // optional line above the window
};

struct Callbacks {
    std::function<void(wchar_t)>                        on_char;
    std::function<void(WPARAM, bool, bool)>             on_keydown;
    std::function<void(const TextEdit&)>                on_query_select; // the mouse moved its caret or its selection
    std::function<void(int)>                            on_tab_click;
    std::function<void(const ListCursor&)>              on_list_move; // with the mouse
    std::function<void(int, bool)>                      on_row_run;   // a click; the item and whether Ctrl is down
    std::function<void(int)>                            on_row_menu;  // the right button
    std::function<void(bool)>                           on_notice_click; // true = its button, false = its cross
    std::function<void()>                               on_focus_lost;
    std::function<void()>                               on_close;
    std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> on_message;
};

// The launcher: a text screen with an input line, tabs, a list and a status line, and text screens beside it.
class PopupWindow {
public:
    PopupWindow() = default;
    ~PopupWindow() = default;
    PopupWindow(const PopupWindow&) = delete;
    PopupWindow& operator=(const PopupWindow&) = delete;

    bool create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title, Callbacks cb);
    void configure(const Theme& theme, int width, int max_visible);
    void set_topmost(bool topmost);
    void show_centered(const ViewModel& vm);
    void hide();
    void update_view(const ViewModel& vm);
    void invalidate();
    void invalidate_sysinfo();

    // A question over the window, instead of one that is there already. It has the keys and the mouse
    // until it is answered; the answer comes when it is gone.
    enum class Answer { Ok, Cancel, None }; // None: Esc or its cross
    using OnAnswer = std::function<void(Answer, const std::wstring& typed)>;
    void  ask(Question question, OnAnswer on_answer);
    void  drop_question(); // without an answer
    bool  is_asking() const { return asking_; }

    HWND hwnd() const { return main_win_.hwnd(); }
    Window* window() { return &main_win_; } // the parent of windows opened from it
    bool is_visible() const { return main_win_.is_visible(); }

private:
    int  tab_at(int x, int y) const; // -1: none

    int  cols(CellSize cell) const;
    int  rows() const;
    void fit_font();
    SIZE main_size();
    void update_main_size();
    SIZE fit_panel(Window& win, SIZE cells);
    void update_panels();
    void update_help_panel();
    void update_info_panel();
    void update_notice_panel();

    void  select_query(int x, bool press);
    void  lay_out_question();
    void  answer(Answer answer);
    void  show_cursor();

    void  draw_main(Screen& screen, const Theme& t);
    void  draw_notice(Screen& screen, const Theme& t);
    void  paint_icon(Canvas& cv);
    Cells status_area() const;
    int   icon_side(); // in pixels
    int   icon_cols(); // with the space after it

    Theme     theme_;
    int       base_width_ = 1040;
    int       max_visible_ = 14;
    Callbacks cb_;
    ViewModel vm_;

    // Where the last draw has put things, and what the mouse is on.
    Cells              list_area_{};
    ListBox            list_;
    std::vector<Cells> tab_areas_;
    int                hovered_tab_ = -1;
    bool               cursor_on_ = true;
    bool               notice_pressed_ = false; // its button acts when the mouse is released on it too
    Cells              notice_button_area_{};

    Cells              query_area_{};
    int                query_scroll_ = 0;
    TextEditMouse      query_mouse_;

    Question           question_;
    Form               dialog_; // for question_
    OnAnswer           on_answer_;
    bool               asking_ = false;

    Window main_win_;
    Window help_win_;
    Window info_win_;
    Window notice_win_;
};

} // namespace farui

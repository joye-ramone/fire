#pragma once

// Umbrella header for the Far Manager–style text user interface library (Win32, Direct2D, DirectWrite).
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
    std::wstring             query;         // input bar text
    std::wstring             counter;       // right of input bar (e.g. "12/180")
    std::wstring             breadcrumb;    // if non-empty, replaces tab strip
    std::vector<TabItem>     tabs;
    int                      active_tab = 0;
    std::vector<ListRow>     visible_rows;  // rows currently in viewport
    int                      selected_in_view = 0;
    int                      total_items = 0;
    int                      scroll_top = 0;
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
    ModalDialog              modal;                  // optional confirmation/alert overlay
    Notice                   notice;                 // optional line above the window
};

struct Callbacks {
    std::function<void(wchar_t)>                        on_char;
    std::function<void(WPARAM, bool, bool)>             on_keydown;
    std::function<void(int)>                            on_tab_click;
    std::function<void(int, bool, bool)>                on_row_click; // (row_in_view, right_btn, ctrl)
    std::function<void(int)>                            on_row_hover; // (row_in_view)
    std::function<void(bool)>                           on_modal_click; // true = OK, false = Cancel
    // The mouse in a dialog's input box: at a place in the text, to put the caret there,
    // to select up to there, or to select the word there.
    enum class TextMouse { Place, Extend, Word };
    std::function<void(size_t, TextMouse)>              on_modal_text;
    std::function<void(bool)>                           on_notice_click; // true = its button, false = its cross
    std::function<void(int)>                            on_scroll; // the first row in view, set with the scrollbar
    std::function<void(int)>                            on_wheel;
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

    HWND hwnd() const { return main_win_.hwnd(); }
    bool is_visible() const { return main_win_.is_visible(); }

private:
    int  tab_at(int x, int y) const; // -1: none
    int  row_at(int x, int y) const;

    int  cols(CellSize cell) const;
    int  rows(int cols) const;
    void fit_font();
    SIZE main_size();
    void update_main_size();
    SIZE fit_panel(Window& win, SIZE cells);
    int  panel_gap();
    void update_panels();
    void update_help_panel();
    void update_info_panel();
    void update_notice_panel();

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

    // Where the last draw has put things, and the mouse.
    Cells              close_area_{};
    Cells              list_area_{};
    ScrollBar          scroll_bar_{};
    std::vector<Cells> tab_areas_;
    POINT              mouse_ = kNoMouse;
    int                hovered_row_ = -1;
    int                hovered_tab_ = -1;
    bool               cursor_on_ = true;
    // The button the mouse was pressed on; it acts when the mouse is released on it too.
    enum class Pressed { None, ModalOk, ModalCancel, ModalInput, NoticeButton };
    Pressed            pressed_ = Pressed::None;
    DWORD              input_press_time_ = 0; // of the last press in a dialog's input box, for double clicks
    size_t             input_press_at_ = 0;
    Cells              notice_button_area_{};
    Cells              notice_close_area_{};
    POINT              notice_mouse_ = kNoMouse;

    Window main_win_;
    Window help_win_;
    Window info_win_;
    Window notice_win_;
};

} // namespace farui

#pragma once

// Umbrella header for the Far Manager–style Win32 + Direct2D/DirectWrite UI library.
#include "farui/canvas.h"
#include "farui/rect.h"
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
    float                    detail_col = 260.0f; // default X offset for aligned middle detail column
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
    std::function<void(bool)>                           on_notice_click; // true = its button, false = its cross
    std::function<void(int)>                            on_wheel;
    std::function<void()>                               on_focus_lost;
    std::function<void()>                               on_close;
    std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> on_message;
};

// High-level Far-style command palette composed from Window + Canvas + Widgets + SidePanels.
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
    void compute_metrics(int& out_w, int& out_h) const;
    void update_main_size();
    void update_help_panel();
    void update_info_panel();
    void update_notice_panel();

    void paint_main(Canvas& cv, const Rect& bounds);
    void paint_help(Canvas& cv, const Rect& bounds);
    void paint_info(Canvas& cv, const Rect& bounds);
    void paint_notice(Canvas& cv, const Rect& bounds);

    Window    main_win_;
    Window    help_win_;
    Window    info_win_;
    Window    notice_win_;
    Theme     theme_;
    int       base_width_ = 1040;
    int       max_visible_ = 14;
    Callbacks cb_;
    ViewModel vm_;

    // Cached layout hitboxes (updated during paint_main)
    Rect              close_rect_{};
    Rect              list_area_{};
    float             row_h_ = 27.0f;
    std::vector<Rect> tab_rects_;
    int               hovered_row_ = -1;
    int               hovered_tab_ = -1;
    bool              hovered_close_ = false;
    bool              cursor_on_ = true;
    Rect              notice_button_rect_{};
    Rect              notice_close_rect_{};
    bool              hovered_notice_button_ = false;
    bool              hovered_notice_close_ = false;
};

} // namespace farui

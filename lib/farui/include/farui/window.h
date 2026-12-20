#pragma once

#include "farui/canvas.h"
#include "farui/screen.h"
#include "farui/theme.h"
#include "farui/widgets.h"
#include <windows.h>
#include <functional>
#include <vector>

namespace farui {

enum class WindowMode {
    Popup,     // Frameless topmost tool popup (e.g. launcher)
    SidePanel, // Frameless non-activating docked companion window
    App,       // Taskbar-visible resizable Far-style desktop window
};

// The window is a text screen: x and y of the mouse are columns and rows.
struct WindowEvents {
    std::function<void(Screen&, const Theme&)>          on_draw;
    std::function<void(Canvas&)>                        on_paint; // over the screen, in pixels: for pictures
    std::function<void(wchar_t)>                        on_char;
    std::function<void(WPARAM, bool, bool)>             on_keydown;
    std::function<void(int, int)>                       on_mouse_move;
    std::function<void()>                               on_mouse_leave;
    std::function<void(int, int, bool, bool)>           on_mouse_down; // x, y, right_btn, ctrl
    // The left button, pressed in this window, is released: maybe outside it, as the mouse is captured.
    // Not called when the capture is lost in between.
    std::function<void(int, int)>                       on_mouse_up;
    // The left button is still held down: after a moment, then about 20 times a second.
    std::function<void(int, int)>                       on_mouse_hold;
    std::function<void(int)>                            on_wheel;
    std::function<void(int, int)>                       on_resize;
    // A Popup: another window has the focus, and it is none of its children.
    std::function<void()>                               on_focus_lost;
    // Its cross and Alt+F4, and for an App the taskbar. Without it an App is destroyed, others are hidden.
    std::function<void()>                               on_close;
    std::function<void()>                               on_destroy;
    std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> on_message;
};

// A Win32 window that is a text screen of whole character cells.
class Window {
public:
    Window() = default;
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool create(HINSTANCE hinst,
                const wchar_t* class_name,
                const wchar_t* title,
                WindowMode mode,
                int width,
                int height,
                WindowEvents events,
                HWND owner = nullptr,
                int icon_resource_id = 0);

    void set_theme(const Theme& theme);
    void set_topmost(bool topmost);
    void set_bounds(int x, int y, int w, int h, bool show = true, bool activate = true);
    void show_centered(int width, int height, float top_ratio = 0.16f);
    void hide();
    void activate(); // brings it to the front with the focus, when it is shown
    void invalidate();
    void close();    // destroys it
    void switch_on(); // plays the theme's switch_on effect, as when it is shown
    void break_glass(float x, float y); // the theme's cracks run from there; x and y are parts of the window

    // Call it before the window is shown. The parent gets the focus back when this window is hidden or
    // destroyed, and a Popup stays open until then. A parent that is not shown is no parent, and when
    // it is hidden its children stay open on their own.
    void set_parent(Window* parent);

    // For on_draw: draw_frame around the whole window. The window itself sees to the cross: its tint,
    // and on_close. can_close is false while something over the window has the mouse.
    void draw_frame(Screen& screen, const Theme& t, FrameText text, bool can_close = true);

    HWND  hwnd() const { return hwnd_; }
    bool  is_visible() const { return visible_; }
    bool  is_focused() const { return focused_; }
    POINT mouse() const { return mouse_; } // the column and row it is at, or kNoMouse
    bool  is_mouse_down() const { return left_down_; } // pressed here and not yet released
    float dpi_scale() const { return dpi_scale_; }
    WindowMode mode() const { return mode_; }
    int   width() const { return win_w_; }
    int   height() const { return win_h_; }
    const Theme&  theme() const { return theme_; }
    const Screen& screen() const { return screen_; } // from the last paint

    CellSize cell();                 // the size of a character with the theme's font
    POINT    cell_at(int x, int y);  // the column and row of a pixel; also outside the window
    RECT     work_area() const { return work_area_at(hwnd_); } // of the monitor it is on
    static RECT work_area_at(HWND hwnd);

    // For a window that sets its size by what is in it:
    void move_to_cursor_monitor(); // before it is shown, so dpi_scale() is the one it will have
    // Shows it beside another window, one character away and inside its work area, without the focus:
    // at the left or the right with the upper ends in line, or above with the right ends in line.
    enum class Side { Left, Right, Above };
    void dock(HWND beside, Side side, SIZE size);
    void set_dpi(UINT dpi) { if (dpi > 0) dpi_scale_ = static_cast<float>(dpi) / 96.0f; }
    void set_fixed_size();         // the user cannot change it
    // Takes the theme, with a smaller font where a window of so many cells would not fit into
    // the room, which is the work area's size. Returns the size in pixels.
    SIZE fit_font(const Theme& theme, const std::function<SIZE(CellSize)>& cells, SIZE room);
    // For a window that the user sizes: the nearest size of whole cells that fits into the work area.
    SIZE whole_cells(int width, int height);

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);
    POINT   origin(); // of the screen: what is left of the last cells is divided between both sides
    void    paint();
    void    request_close();
    void    animate();
    void    set_mouse(POINT at);
    void    leave_parent(bool give_focus);
    void    leave_children();
    void    snap(RECT& window, WPARAM edge);

    HWND         hwnd_ = nullptr;
    WindowMode   mode_ = WindowMode::Popup;
    Theme        theme_;
    WindowEvents events_;
    Canvas       canvas_;
    Screen       screen_;

    Window*              parent_ = nullptr;
    std::vector<Window*> children_;
    Cells                close_area_{}; // where draw_frame drew the cross
    POINT                mouse_ = kNoMouse;

    bool  fixed_size_ = false;
    bool  visible_ = false;
    bool  topmost_ = true;
    bool  focused_ = true;
    float dpi_scale_ = 1.0f;
    int   win_x_ = 0;
    int   win_y_ = 0;
    int   win_w_ = 0;
    int   win_h_ = 0;
    POINT last_mouse_{-1, -1};
    bool  tracking_mouse_ = false;
    bool  left_down_ = false;
    bool  animating_ = false;
    POINT held_at_{};
};

} // namespace farui

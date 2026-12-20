#pragma once

#include "farui/canvas.h"
#include "farui/screen.h"
#include "farui/theme.h"
#include <windows.h>
#include <functional>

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
    std::function<void()>                               on_focus_lost;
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
    void invalidate();
    void close();

    HWND  hwnd() const { return hwnd_; }
    bool  is_visible() const { return visible_; }
    bool  is_focused() const { return focused_; }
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
    void    snap(RECT& window, WPARAM edge);

    HWND         hwnd_ = nullptr;
    WindowMode   mode_ = WindowMode::Popup;
    Theme        theme_;
    WindowEvents events_;
    Canvas       canvas_;
    Screen       screen_;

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
    POINT held_at_{};
};

} // namespace farui

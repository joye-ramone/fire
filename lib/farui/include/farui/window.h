#pragma once

#include "farui/canvas.h"
#include "farui/rect.h"
#include "farui/theme.h"
#include <windows.h>
#include <functional>

namespace farui {

enum class WindowMode {
    Popup,     // Frameless topmost tool popup (e.g. launcher)
    SidePanel, // Frameless non-activating docked companion window
    App,       // Taskbar-visible resizable Far-style desktop window
};

struct WindowEvents {
    std::function<void(Canvas&, const Rect&)>           on_paint;
    std::function<void(wchar_t)>                        on_char;
    std::function<void(WPARAM, bool, bool)>             on_keydown;
    std::function<void(int, int)>                       on_mouse_move;
    std::function<void()>                               on_mouse_leave;
    std::function<void(int, int, bool, bool)>           on_mouse_down; // x, y, right_btn, ctrl
    std::function<void(int)>                            on_wheel;
    std::function<void(int, int)>                       on_resize;
    std::function<void()>                               on_focus_lost;
    std::function<void()>                               on_destroy;
    std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> on_message;
};

// Generic Far-style Win32 + Direct2D/DirectWrite window host.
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
    float dpi_scale() const { return dpi_scale_; }
    WindowMode mode() const { return mode_; }
    int   width() const { return win_w_; }
    int   height() const { return win_h_; }
    Canvas& canvas() { return canvas_; }

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    HWND         hwnd_ = nullptr;
    WindowMode   mode_ = WindowMode::Popup;
    Theme        theme_;
    WindowEvents events_;
    Canvas       canvas_;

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
};

} // namespace farui

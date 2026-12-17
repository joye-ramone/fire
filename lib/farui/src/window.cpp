#include "farui/window.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace farui {

Window::~Window() {
    canvas_.release();
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
}

bool Window::create(HINSTANCE hinst,
                    const wchar_t* class_name,
                    const wchar_t* title,
                    WindowMode mode,
                    int width,
                    int height,
                    WindowEvents events,
                    HWND owner,
                    int icon_resource_id) {
    mode_ = mode;
    topmost_ = (mode != WindowMode::App);
    events_ = std::move(events);
    if (!canvas_.init_factories()) return false;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Window::wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = class_name;
    if (icon_resource_id > 0) {
        wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(icon_resource_id));
        wc.hIconSm = static_cast<HICON>(LoadImageW(hinst, MAKEINTRESOURCEW(icon_resource_id),
                                                   IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR | LR_SHARED));
    }
    RegisterClassExW(&wc);

    DWORD ex_style = 0;
    DWORD style = WS_POPUP;
    if (mode_ == WindowMode::Popup) {
        ex_style = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    } else if (mode_ == WindowMode::SidePanel) {
        ex_style = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    } else {
        // WindowMode::App — frameless resizable Far-style desktop window with taskbar presence
        ex_style = WS_EX_APPWINDOW;
        style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    }

    win_w_ = width;
    win_h_ = height;
    hwnd_ = CreateWindowExW(
        ex_style, class_name, title, style,
        CW_USEDEFAULT, CW_USEDEFAULT, width, height,
        owner, nullptr, hinst, this);
    if (!hwnd_) return false;

    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    UINT dpi = GetDpiForWindow(hwnd_);
    dpi_scale_ = dpi > 0 ? (dpi / 96.0f) : 1.0f;
    return true;
}

void Window::set_theme(const Theme& theme) {
    bool font_changed = (theme.font_name != theme_.font_name || theme.font_size != theme_.font_size);
    theme_ = theme;
    if (font_changed) canvas_.release();
    if (visible_) invalidate();
}

void Window::set_topmost(bool topmost) {
    topmost_ = topmost;
    if (hwnd_) {
        SetWindowPos(hwnd_, topmost_ ? HWND_TOPMOST : HWND_NOTOPMOST,
                     0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void Window::set_bounds(int x, int y, int w, int h, bool show, bool activate) {
    if (!hwnd_) return;
    bool geom_changed = (!visible_ && show) || x != win_x_ || y != win_y_ || w != win_w_ || h != win_h_;
    bool size_changed = (w != win_w_ || h != win_h_);
    win_x_ = x;
    win_y_ = y;
    win_w_ = w;
    win_h_ = h;

    if (geom_changed) {
        if (show) visible_ = true;
        UINT flags = 0;
        if (show) flags |= SWP_SHOWWINDOW;
        if (!activate) flags |= SWP_NOACTIVATE;
        HWND z = topmost_ ? HWND_TOPMOST : HWND_TOP;
        SetWindowPos(hwnd_, z, x, y, w, h, flags);
    }
    if (size_changed) {
        canvas_.resize(w, h);
    }
}

void Window::show_centered(int width, int height, float top_ratio) {
    if (!hwnd_) return;
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);

    UINT dpi = GetDpiForWindow(hwnd_);
    dpi_scale_ = dpi > 0 ? (dpi / 96.0f) : 1.0f;

    int mon_w = mi.rcWork.right - mi.rcWork.left;
    int mon_h = mi.rcWork.bottom - mi.rcWork.top;
    int x = mi.rcWork.left + (mon_w - width) / 2;
    int y = mi.rcWork.top + static_cast<int>(mon_h * top_ratio);

    last_mouse_ = {-1, -1};
    tracking_mouse_ = false;
    set_bounds(x, y, width, height, true, mode_ != WindowMode::SidePanel);

    if (mode_ != WindowMode::SidePanel) {
        BringWindowToTop(hwnd_);
        if (!SetForegroundWindow(hwnd_)) {
            HWND fg = GetForegroundWindow();
            DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
            DWORD my_tid = GetCurrentThreadId();
            if (fg_tid && fg_tid != my_tid) {
                AttachThreadInput(fg_tid, my_tid, TRUE);
                BringWindowToTop(hwnd_);
                SetForegroundWindow(hwnd_);
                AttachThreadInput(fg_tid, my_tid, FALSE);
            }
        }
        SetActiveWindow(hwnd_);
        SetFocus(hwnd_);
    }
    invalidate();
}

void Window::hide() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void Window::invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Window::close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

LRESULT CALLBACK Window::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_message(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (events_.on_message) {
        LRESULT res = 0;
        if (events_.on_message(msg, wp, lp, res)) return res;
    }

    switch (msg) {
        case WM_NCCALCSIZE:
            // Keep WindowMode::App borderless while preserving resize grip
            if (mode_ == WindowMode::App && wp == TRUE) return 0;
            break;

        case WM_NCACTIVATE:
            // Prevent DefWindowProcW from painting a classic Win32 frame when App windows focus/unfocus
            if (mode_ == WindowMode::App) {
                focused_ = (wp != FALSE);
                invalidate();
                return TRUE;
            }
            break;

        case WM_NCPAINT:
            if (mode_ == WindowMode::App) return 0;
            break;

        case WM_NCHITTEST:
            if (mode_ == WindowMode::App) {
                POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                ScreenToClient(hwnd_, &pt);
                int grip = static_cast<int>(std::round(6.0f * dpi_scale_));
                bool l = pt.x < grip, r = pt.x >= win_w_ - grip;
                bool t = pt.y < grip, b = pt.y >= win_h_ - grip;
                if (t && l) return HTTOPLEFT;
                if (t && r) return HTTOPRIGHT;
                if (b && l) return HTBOTTOMLEFT;
                if (b && r) return HTBOTTOMRIGHT;
                if (l) return HTLEFT;
                if (r) return HTRIGHT;
                if (t) return HTTOP;
                if (b) return HTBOTTOM;
                // Drag window by top border bar (except right close button area)
                int drag_h = static_cast<int>(std::round(22.0f * dpi_scale_));
                int close_keepout = static_cast<int>(std::round(70.0f * dpi_scale_));
                if (pt.y < drag_h && pt.x < win_w_ - close_keepout) return HTCAPTION;
                return HTCLIENT;
            }
            break;

        case WM_MOUSEACTIVATE:
            if (mode_ == WindowMode::SidePanel) return MA_NOACTIVATE;
            break;

        case WM_SIZE: {
            int nw = LOWORD(lp);
            int nh = HIWORD(lp);
            if (nw > 0 && nh > 0) {
                win_w_ = nw;
                win_h_ = nh;
                canvas_.resize(nw, nh);
                if (events_.on_resize) events_.on_resize(nw, nh);
                invalidate();
            }
            return 0;
        }

        case WM_ACTIVATE:
            focused_ = (LOWORD(wp) != WA_INACTIVE);
            if (LOWORD(wp) == WA_INACTIVE && visible_ && mode_ == WindowMode::Popup) {
                if (events_.on_focus_lost) events_.on_focus_lost();
            } else if (mode_ == WindowMode::App) {
                invalidate();
            }
            return 0;

        case WM_CHAR:
            if (events_.on_char) events_.on_char(static_cast<wchar_t>(wp));
            return 0;

        case WM_SYSCHAR:
            return 0;

        case WM_KEYDOWN:
            if (events_.on_keydown) events_.on_keydown(wp, false, (lp & (1 << 30)) != 0);
            return 0;

        case WM_SYSKEYDOWN:
            if (events_.on_keydown) events_.on_keydown(wp, true, (lp & (1 << 30)) != 0);
            return 0;

        case WM_MOUSEWHEEL:
            if (events_.on_wheel) events_.on_wheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;

        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            if (x == last_mouse_.x && y == last_mouse_.y) return 0;
            last_mouse_ = {x, y};
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }
            if (events_.on_mouse_move) events_.on_mouse_move(x, y);
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            if (events_.on_mouse_leave) events_.on_mouse_leave();
            return 0;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            if (events_.on_mouse_down) {
                events_.on_mouse_down(GET_X_LPARAM(lp), GET_Y_LPARAM(lp),
                                      msg == WM_RBUTTONDOWN,
                                      (GetKeyState(VK_CONTROL) & 0x8000) != 0);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            const Theme draw_theme = (mode_ == WindowMode::App && !focused_) ? theme_.dimmed() : theme_;
            if (canvas_.ensure_target(hwnd_, draw_theme, dpi_scale_) &&
                canvas_.begin_draw(draw_theme.bg)) {
                if (events_.on_paint) {
                    events_.on_paint(canvas_, Rect{0.0f, 0.0f, static_cast<float>(win_w_), static_cast<float>(win_h_)});
                }
                canvas_.end_draw();
            }
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOVE:
            win_x_ = static_cast<int>(static_cast<short>(LOWORD(lp)));
            win_y_ = static_cast<int>(static_cast<short>(HIWORD(lp)));
            return 0;

        case WM_DESTROY:
            if (events_.on_destroy) events_.on_destroy();
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            visible_ = false;
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace farui

#include "farui/window.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace farui {

namespace {

constexpr int kSmallestFont = 8;
constexpr int kMinCols = 40, kMinRows = 10; // of a window that the user sizes

int floor_div(int a, int b) {
    return a >= 0 ? a / b : -((b - 1 - a) / b);
}

constexpr UINT_PTR kTimerEffects = 0xFA05;

} // namespace

Window::~Window() {
    leave_children();
    leave_parent(false);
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
    theme_ = theme;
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
        if (show && !visible_) canvas_.switch_on();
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
    mouse_ = kNoMouse;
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

void Window::move_to_cursor_monitor() {
    if (!hwnd_ || visible_) return;
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi)) return;
    SetWindowPos(hwnd_, nullptr, mi.rcWork.left, mi.rcWork.top, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    set_dpi(GetDpiForWindow(hwnd_));
}

CellSize Window::cell() {
    canvas_.ensure_target(hwnd_, theme_, dpi_scale_);
    return canvas_.cell_size();
}

POINT Window::origin() {
    CellSize c = cell();
    if (c.w <= 0 || c.h <= 0) return {};
    return { (win_w_ % c.w) / 2, (win_h_ % c.h) / 2 };
}

POINT Window::cell_at(int x, int y) {
    CellSize c = cell();
    if (c.w <= 0 || c.h <= 0) return { -1, -1 };
    POINT o = origin();
    POINT seen = canvas_.under_glass({ x, y });
    x = seen.x;
    y = seen.y;
    return { floor_div(x - o.x, c.w), floor_div(y - o.y, c.h) };
}

void Window::set_fixed_size() {
    fixed_size_ = true;
    if (!hwnd_) return;
    LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
    SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~(WS_THICKFRAME | WS_MAXIMIZEBOX));
}

SIZE Window::fit_font(const Theme& theme, const std::function<SIZE(CellSize)>& cells, SIZE room) {
    Theme t = theme;
    int wanted = static_cast<int>(std::round(theme.font_size));
    for (int px = wanted;; --px) {
        if (px != wanted) t.font_size = static_cast<float>(px);
        set_theme(t);
        CellSize c = cell();
        SIZE n = cells(c);
        SIZE size{ n.cx * c.w, n.cy * c.h };
        if ((size.cx <= room.cx && size.cy <= room.cy) || px <= kSmallestFont) return size;
    }
}

SIZE Window::whole_cells(int width, int height) {
    CellSize c = cell();
    if (c.w <= 0 || c.h <= 0) return { width, height };
    RECT work = work_area();
    auto whole = [](int size, int step, int least, LONG room) {
        int n = std::min(std::max((size + step / 2) / step, least), static_cast<int>(room) / step);
        return static_cast<LONG>(std::max(1, n) * step);
    };
    return { whole(width, c.w, kMinCols, work.right - work.left), whole(height, c.h, kMinRows, work.bottom - work.top) };
}

// The border that is moved goes from cell to cell.
void Window::snap(RECT& r, WPARAM edge) {
    CellSize c = cell();
    if (c.w <= 0 || c.h <= 0) return;
    LONG w = std::max<LONG>(kMinCols, (r.right - r.left + c.w / 2) / c.w) * c.w;
    LONG h = std::max<LONG>(kMinRows, (r.bottom - r.top + c.h / 2) / c.h) * c.h;
    if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT) r.left = r.right - w;
    else r.right = r.left + w;
    if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) r.top = r.bottom - h;
    else r.bottom = r.top + h;
}

void Window::paint() {
    CellSize c = canvas_.cell_size();
    if (c.w <= 0 || c.h <= 0) return;
    Theme t = canvas_.theme();
    if (!canvas_.has_effects()) t.effects = {}; // nothing may count on them
    screen_.resize(win_w_ / c.w, win_h_ / c.h);
    screen_.clear(t.item_fg, t.bg);
    if (events_.on_draw) events_.on_draw(screen_, t);
    canvas_.set_origin((win_w_ % c.w) / 2, (win_h_ % c.h) / 2);
    canvas_.draw_screen(screen_);
    if (events_.on_paint) events_.on_paint(canvas_);
    canvas_.set_origin(0, 0);
}

void Window::dock(HWND beside, Side side, SIZE size) {
    RECT to{};
    if (!GetWindowRect(beside, &to)) return;
    const RECT work = work_area_at(beside);
    const LONG gap = cell().w;
    LONG x = to.right - size.cx, y = to.top;
    switch (side) {
        case Side::Left:  x = std::max(to.left - gap - size.cx, work.left); break;
        case Side::Right: x = std::min(to.right + gap, work.right - size.cx); break;
        case Side::Above: y = std::max(to.top - size.cy - gap, work.top); break;
    }
    set_bounds(x, y, size.cx, size.cy, true, false);
}

RECT Window::work_area_at(HWND hwnd) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcWork;
}

void Window::hide() {
    leave_children();
    leave_parent(visible_); // while this window has the focus, it can give it away
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
    mouse_ = kNoMouse;
}

void Window::switch_on() {
    canvas_.switch_on();
    if (visible_) invalidate();
}

void Window::break_glass(float x, float y) {
    canvas_.break_glass(x, y);
    if (visible_) invalidate();
}

// A timer runs only while the effects have something to show.
void Window::animate() {
    bool on = visible_ && !IsIconic(hwnd_) && canvas_.wants_frame();
    if (on == animating_) return;
    animating_ = on;
    if (on) SetTimer(hwnd_, kTimerEffects, 16, nullptr);
    else KillTimer(hwnd_, kTimerEffects);
}

void Window::activate() {
    if (!hwnd_ || !visible_) return;
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
}

void Window::set_parent(Window* parent) {
    if (parent && !parent->visible_) parent = nullptr;
    if (parent == parent_) return;
    leave_parent(false);
    parent_ = parent;
    if (parent_) parent_->children_.push_back(this);
}

void Window::leave_parent(bool give_focus) {
    Window* parent = std::exchange(parent_, nullptr);
    if (!parent) return;
    if (give_focus) parent->activate();
    std::erase(parent->children_, this); // only now: until it has the focus, it stays open for this child
}

void Window::leave_children() {
    for (Window* child : children_) child->parent_ = nullptr;
    children_.clear();
}

void Window::draw_frame(Screen& screen, const Theme& t, FrameText text, bool can_close) {
    text.mouse = can_close ? mouse_ : kNoMouse;
    Cells cross = farui::draw_frame(screen, t, { 0, 0, screen.cols(), screen.rows() }, text);
    close_area_ = can_close ? cross : Cells{};
}

void Window::request_close() {
    if (events_.on_close) events_.on_close();
    else if (mode_ == WindowMode::App) close();
    else hide();
}

void Window::set_mouse(POINT at) {
    bool was = close_area_.contains(mouse_.x, mouse_.y);
    mouse_ = at;
    if (close_area_.contains(at.x, at.y) != was) invalidate();
}

void Window::invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Window::close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

static constexpr UINT_PTR kTimerMouseHold = 0xFA02;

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
    if (msg == WM_TIMER && wp == kTimerMouseHold) {
        if (left_down_ && visible_ && events_.on_mouse_hold) {
            SetTimer(hwnd_, kTimerMouseHold, 50, nullptr);
            POINT at = cell_at(held_at_.x, held_at_.y);
            events_.on_mouse_hold(at.x, at.y);
        } else {
            KillTimer(hwnd_, kTimerMouseHold);
        }
        return 0;
    }
    if (msg == WM_TIMER && wp == kTimerEffects) {
        if (visible_ && !IsIconic(hwnd_) && canvas_.wants_frame() && !canvas_.next_frame()) invalidate();
        animate();
        return 0;
    }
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
                if (!fixed_size_) {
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
                }
                // The upper line moves the window, up to its cross.
                POINT at = cell_at(pt.x, pt.y);
                if (at.y <= 0 && at.x < screen_.cols() - 5) return HTCAPTION;
                return HTCLIENT;
            }
            break;

        case WM_SIZING:
            if (mode_ != WindowMode::App) break;
            snap(*reinterpret_cast<RECT*>(lp), wp);
            return TRUE;

        case WM_DPICHANGED: {
            if (mode_ != WindowMode::App || !visible_) break;
            set_dpi(LOWORD(wp));
            const RECT& r = *reinterpret_cast<const RECT*>(lp);
            SIZE size = whole_cells(r.right - r.left, r.bottom - r.top);
            set_bounds(r.left, r.top, size.cx, size.cy, true, false);
            invalidate();
            return 0;
        }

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
                if (children_.empty() && events_.on_focus_lost) events_.on_focus_lost();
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
            if (wp == VK_F4) {
                if ((lp & (1 << 30)) == 0) request_close(); // not again in the next window while it is held
                return 0;
            }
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
            canvas_.point_at(last_mouse_);
            animate();
            held_at_ = {x, y};
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }
            POINT at = cell_at(x, y);
            set_mouse(at);
            if (events_.on_mouse_move) events_.on_mouse_move(at.x, at.y);
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_mouse_ = false;
            canvas_.point_away();
            animate();
            set_mouse(kNoMouse);
            if (events_.on_mouse_leave) events_.on_mouse_leave();
            return 0;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            POINT at = cell_at(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (msg == WM_LBUTTONDOWN && close_area_.contains(at.x, at.y)) {
                request_close();
                return 0;
            }
            if (msg == WM_LBUTTONDOWN && events_.on_mouse_up) {
                left_down_ = true;
                SetCapture(hwnd_);
                held_at_ = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                canvas_.ripple_at(held_at_);
                animate();
                if (events_.on_mouse_hold) SetTimer(hwnd_, kTimerMouseHold, 400, nullptr);
            }
            if (events_.on_mouse_down) {
                events_.on_mouse_down(at.x, at.y,
                                      msg == WM_RBUTTONDOWN,
                                      (GetKeyState(VK_CONTROL) & 0x8000) != 0);
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (left_down_) {
                left_down_ = false; // before ReleaseCapture, which sends WM_CAPTURECHANGED
                ReleaseCapture();
                if (events_.on_mouse_up) {
                    POINT at = cell_at(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
                    events_.on_mouse_up(at.x, at.y);
                }
            }
            return 0;

        case WM_CAPTURECHANGED:
            left_down_ = false;
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            bool again = false;
            const Theme draw_theme = (mode_ == WindowMode::App && !focused_) ? theme_.dimmed() : theme_;
            if (canvas_.ensure_target(hwnd_, draw_theme, dpi_scale_) &&
                canvas_.begin_draw(draw_theme.bg)) {
                paint();
                again = !canvas_.end_draw();
            }
            EndPaint(hwnd_, &ps);
            if (again) invalidate();
            animate();
            return 0;
        }

        case WM_MOVE:
            win_x_ = static_cast<int>(static_cast<short>(LOWORD(lp)));
            win_y_ = static_cast<int>(static_cast<short>(HIWORD(lp)));
            return 0;

        case WM_CLOSE:
            // For the others it ends the program: it comes from outside, as with taskkill.
            if (mode_ != WindowMode::App) break;
            request_close();
            return 0;

        case WM_DESTROY:
            leave_children();
            leave_parent(visible_);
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

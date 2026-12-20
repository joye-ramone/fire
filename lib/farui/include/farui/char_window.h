#pragma once

#include "farui/form.h"
#include "farui/screen.h"
#include "farui/window.h"
#include <functional>
#include <vector>

namespace farui {

// A window that is a text screen with forms on it. Its size is always a whole number of characters,
// and it follows from the forms and the font: with another font or scaling the window changes, and
// the columns and rows stay. A font too big for the monitor is made smaller until the window fits.
class CharWindow {
public:
    bool create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title,
                WindowMode mode = WindowMode::App, int icon_resource_id = 0);
    void show();                  // on the monitor with the mouse
    void hide();
    void close() { win_.close(); } // destroys it
    bool is_visible() const { return win_.is_visible(); }
    void bring_to_front() { win_.activate(); }
    Window* window() { return &win_; } // the parent of windows opened from it
    void set_parent(Window* parent) { win_.set_parent(parent); } // before show(), see Window
    void set_topmost(bool topmost) { win_.set_topmost(topmost); }

    // The colors, and the font that is wanted.
    void set_theme(const Theme& theme);
    const Theme& theme() const { return theme_; }
    int  shown_font_size() const { return static_cast<int>(win_.theme().font_size + 0.5f); }

    // The first form is the window itself, the others are dialogs over it. They belong to the caller.
    void  open(Form& form);
    void  close(Form& form);
    Form* top() { return forms_.empty() ? nullptr : forms_.back(); }
    void  refresh() { win_.invalidate(); }

    // For debugging: the cells' borders over the window, and in its lower line the sizes and the
    // cell under the mouse.
    void  show_grid(bool on) { grid_ = on; refresh(); }
    bool  grid_shown() const { return grid_; }

    // Before the forms: the key, with Alt, held down. True: it was for the window.
    std::function<bool(WPARAM, bool, bool)> on_key;
    std::function<void()>                   on_close;   // Alt+F4 and the taskbar; without it the window is destroyed
    std::function<void()>                   on_destroy;

    HWND     hwnd() const { return win_.hwnd(); }
    int      cols() const;
    int      rows() const;
    CellSize cell() const { return cell_; }
    const Screen& screen() const { return win_.screen(); } // from the last paint

private:
    void  fit();
    SIZE  fit_font(); // the size of the window
    void  show_cursor();

    Theme              theme_;
    std::vector<Form*> forms_;
    CellSize           cell_{};
    bool               shown_ = false;
    bool               cursor_on_ = true;
    bool               grid_ = false;
    bool               char_for_form_ = false; // the last key's character
    Window             win_; // last: its messages need the rest until it is destroyed
};

} // namespace farui

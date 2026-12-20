#pragma once

#include "farui/drop_list.h"
#include "farui/hotkey.h"
#include "farui/screen.h"
#include "farui/text_edit.h"
#include "farui/theme.h"
#include <windows.h>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace farui {

class Window;
struct WindowEvents;

// One control of a Form. Its place is in cells from the form's first inner cell.
struct Control {
    enum class Kind { Label, Text, Line, Check, Radio, Edit, Hotkey, Combo, Number, Progress, Button };

    Kind         kind = Kind::Label;
    int          id = 0;
    Cells        at{};
    std::wstring label;              // '&' is before its shortcut letter, but not in a Text
    wchar_t      letter = 0;         // another letter for it, in upper case
    bool         disabled = false;
    bool         checked = false;    // Check, Radio; Hotkey: it waits for a new one
    bool         is_default = false; // Button: Enter presses it from everywhere
    int          group = 0;          // Radio
    TextEdit     edit;               // Edit
    DropList     list;               // Combo
    farui::Hotkey hotkey{};          // Hotkey
    int          value = 0;          // Number
    int          min_v = 0;
    int          max_v = 100;
    int          step = 1;
    float        percent = 0.0f;     // Progress
    int          scroll = 0;         // Edit: columns moved to the left

    bool takes_focus() const;
};

// A Far dialog: a frame with a title and controls at columns and rows. It knows its own size, which
// follows from the controls, and does the focus, the keys and the mouse for them.
class Form {
public:
    std::wstring title;
    std::wstring hints;           // in the lower line
    std::wstring list_hints;      // there while a list is open
    bool         warning = false; // white on red
    bool         can_close = true; // has a cross
    int          min_cols = 0;    // inside the frame

    std::function<void(Control&)> on_change; // checked, chosen, typed, a step; a Combo also while its list is open
    std::function<void(Control&)> on_button;
    std::function<void()>         on_cancel; // Esc and [×]

    void clear(); // takes away the controls, for other ones

    // '&' in a label gives its letter to the next control, as in Far.
    Control& label(int x, int y, std::wstring text);
    Control& text(int x, int y, std::wstring text);             // as it is
    Control& line(int y, std::wstring text = {});               // from border to border
    Control& line(int x, int y, int w, std::wstring text = {}); // only there
    Control& check(int id, int x, int y, std::wstring text, bool checked);
    Control& radio(int id, int group, int x, int y, std::wstring text, bool checked);
    Control& edit(int id, int x, int y, int w, std::wstring text);
    // Space, Enter or a click, and the next keys are its new hotkey; Esc or a click elsewhere leaves the old one.
    Control& hotkey(int id, int x, int y, int w, Hotkey value);
    Control& combo(int id, int x, int y, int w, std::vector<std::wstring> items, int selected);
    Control& number(int id, int x, int y, int w, int value, int min_v, int max_v, int step = 1);
    Control& progress(int id, int x, int y, int w, float percent);
    Control& button(int id, int y, std::wstring text, bool is_default = false); // a row of them is centered

    Control& get(int id);
    Control* focused();
    void     set_focus(int id);
    void     choose_radio(Control& c);
    bool     list_open() const { return open_list_ != nullptr; }

    // Columns and rows with the frame.
    Cells size() const;
    Cells area() const { return area_; } // on the screen, from the last draw

    // The form in the middle of the screen. A dialog over another form has a margin and a shadow.
    void draw(Screen& screen, const Theme& theme, bool dialog, bool active, bool cursor_on);

    // True: the character that this key types is for the form's text.
    bool key(WPARAM vk, bool ctrl, bool alt, bool shift, bool repeat, HWND owner);
    void type(wchar_t ch);
    void press(int x, int y, bool shift, DWORD time);
    void move(int x, int y, bool down);
    void release(int x, int y);
    void hold();
    void wheel(int delta);
    void focus_lost();
    bool waits_for_hotkey(); // the next key is for that, whatever it does elsewhere
    Cells close_area() const;
    // What the window keeps in its place while its font changes: a cell on the screen.
    POINT anchor() const;

private:
    Control& add(Control::Kind kind, int id, Cells at, std::wstring text);
    void   place();
    Cells  on_screen(const Control& c) const;
    int    control_at(int x, int y) const;
    void   focus_by_arrow(WPARAM vk);
    void   activate(int index);
    void   open_list(Control& c);
    void   list_result(DropList::Result result);
    void   step_number(Control& c, int dir);
    void   changed(Control& c);
    void   draw_control(Screen& screen, const Theme& t, Control& c, bool focused, bool hovered, bool cursor_on);
    size_t text_index(const Control& c, int x) const;
    void   stop_waiting(int except);

    std::deque<Control> controls_; // references to them stay good
    int                 focus_ = -1;
    Control*            open_list_ = nullptr;
    Cells               area_{};
    // The mouse
    int             pressed_ = -1; // control
    int             held_dir_ = 0; // of the pressed Number
    TextEditMouse   edit_mouse_;
    bool            pressed_close_ = false;
    bool            pressed_row_ = false;
    ScrollBar::Part held_part_ = ScrollBar::Part::None;
    float           grab_ = 0.0f;
    POINT           press_at_{ -1, -1 };
    POINT           mouse_at_{ -1, -1 };
};

// The keys, characters and the mouse of a window that has a form: top() gives it. Without one they go
// on to the handlers that ev has already. The character of a key goes where the key went, so a key
// that opens or closes a dialog types nothing. before() sees every key first, but not
// one for a hotkey; true: it has used it.
void add_form_input(Window& win, WindowEvents& ev, std::function<Form*()> top,
                    std::function<bool(WPARAM vk, bool alt, bool repeat)> before = {});

// Far's message box: a text, maybe a line to type in, and one or two buttons.
struct Question {
    std::wstring title;
    std::wstring text{};            // one line is in the middle, several are at the left
    std::wstring ok = L"OK";
    std::wstring cancel{};          // empty: one button
    bool         warning = false;   // what it asks about is destructive
    bool         cancel_is_default = false;
    bool         has_input = false;
    TextEdit     input{};
    bool         letters = true;    // Y and N answer it

    enum Id { kOk = 1, kCancel, kInput };
};
// The form for it, in a window of so many columns. The form keeps its handlers.
void build_question(Form& form, const Question& q, int window_cols);

} // namespace farui

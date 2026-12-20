#pragma once

#include <windows.h>
#include <string>
#include <string_view>

namespace farui {

// One line of text being edited: the text, the caret and the selection. draw_text_edit shows it.
struct TextEdit {
    std::wstring text;
    size_t       caret = 0;
    size_t       anchor = 0; // the other end of the selection; at the caret when nothing is selected

    bool operator==(const TextEdit&) const = default;

    // New text with the caret at its end, or with its first `select` characters selected.
    void set(std::wstring new_text, size_t select = 0);

    size_t            sel_begin() const { return caret < anchor ? caret : anchor; }
    size_t            sel_end() const { return caret < anchor ? anchor : caret; }
    bool              has_selection() const { return caret != anchor; }
    std::wstring_view selected() const { return std::wstring_view(text).substr(sel_begin(), sel_end() - sel_begin()); }

    void move_to(size_t pos, bool extend = false);
    void select_word(size_t pos);
    // In place of the selection. Line ends at the end are dropped, other control characters become spaces.
    void insert(std::wstring_view added);

    // Arrows, Home, End, Backspace, Delete and the clipboard keys, as everywhere in Windows.
    // owner is the window that uses the clipboard. False: the key is not for a text.
    bool key(WPARAM vk, bool ctrl, bool shift, HWND owner);

private:
    size_t prev(size_t pos, bool word) const;
    size_t next(size_t pos, bool word) const;
    void   erase(size_t from, size_t to);
};

// The left button in a text: it puts the caret there, selects while it is held, and takes a whole
// word when it comes twice. at is the character under the mouse.
struct TextEditMouse {
    bool   selecting = false;
    DWORD  last_time = 0; // of the last press, 0: none that a second one could follow
    size_t last_at = 0;

    void press(TextEdit& edit, size_t at, bool shift, DWORD time);
    void drag(TextEdit& edit, size_t at) const { if (selecting) edit.move_to(at, true); }
};

} // namespace farui

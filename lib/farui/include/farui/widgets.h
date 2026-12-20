#pragma once

#include "farui/canvas.h"
#include "farui/screen.h"
#include "farui/scroll_bar.h"
#include "farui/text_edit.h"
#include "farui/theme.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What windows are made of, drawn on a Screen at columns and rows.

namespace farui {

constexpr POINT kNoMouse{ -1, -1 };

enum class Align { Left, Center, Right };

struct TabItem {
    std::wstring key_prefix; // e.g. "0", "1".."9"
    std::wstring label;      // e.g. "All", "Recent"
    int          accel_idx = -1; // optional char index in label highlighted in red
};

struct ListRow {
    wchar_t          mnemonic = 0; // left yellow char (letter or '1'..'9')
    std::wstring     title;
    std::wstring     detail;       // optional dim secondary text (e.g. compact path)
    std::wstring     tag;          // right-aligned tag (e.g. "<App>")
    std::vector<int> highlights;   // char indices in title highlighted in match_fg
    uint32_t         title_fg = 0; // optional per-row title RGB override (0 = theme.item_fg)
};

struct HotkeyEntry {
    std::wstring key;  // "---": desc is the title of a line
    std::wstring desc;
};

struct InfoRow {
    std::wstring label;
    std::wstring value;
    float        bar_pct = -1.0f; // 0..100 draws a progress bar with its percentage on a row of its own, <0 hides bar
};

struct TableColumn {
    std::wstring header;
    float        width_ratio = 0.25f; // fraction of table width
    Align        align = Align::Left;
};

struct TableRow {
    std::vector<std::wstring> cells;
};

// --- Frames and lines

struct FrameText {
    std::wstring_view title{};       // in the middle of the upper line
    std::wstring_view hints{};       // in the middle of the lower line
    std::wstring_view badge{};       // at the left end of the upper line
    std::wstring_view short_badge{}; // there instead where badge would push the title aside
    bool              close = false; // a cross at the right end, with a tint when the mouse is on it
    POINT             mouse = kNoMouse;
};

// Far's double frame around area, filled with the background. Returns the place of the cross.
Cells draw_frame(Screen& screen, const Theme& t, const Cells& area, const FrameText& text);
Cells frame_close_area(const Cells& area);
// The space around a dialog's frame and its shadow on what is behind it.
void  draw_dialog_margin(Screen& screen, const Theme& t, const Cells& frame);
constexpr int kDialogMarginX = 2, kDialogMarginY = 1;
constexpr int kDialogExtraCols = 6, kDialogExtraRows = 4; // a window needs so much more than a dialog's frame

// A line from border to border of the frame around area, or between two columns.
void draw_separator(Screen& screen, const Theme& t, const Cells& frame, int y, std::wstring_view title = {});
void draw_line(Screen& screen, const Theme& t, const Cells& at, std::wstring_view title = {});
void put_aligned(Screen& screen, const Cells& row, std::wstring_view text, Align align, uint32_t fg, uint32_t bg);

// Arrows, track and thumb, one column wide. Draws nothing when all rows are visible.
ScrollBar draw_scroll_bar(Screen& screen, const Theme& t, const Cells& at, int total, int visible, int top);

// --- The launcher's rows

void draw_text_input(Screen& screen, const Theme& t, const Cells& row, std::wstring_view prompt,
                     std::wstring_view query, std::wstring_view counter, bool show_cursor);

// Numbered tabs in the middle of the row. Where not all fit, the active one is in view.
// Returns their places.
std::vector<Cells> draw_tab_bar(Screen& screen, const Theme& t, const Cells& row,
                                const std::vector<TabItem>& tabs, int active_tab, int hovered_tab = -1);

void draw_list_view(Screen& screen, const Theme& t, const Cells& area, const std::vector<ListRow>& visible_rows,
                    int selected_in_view, int hovered_in_view, std::wstring_view empty_message, int detail_col);

// Two rows, beside a place of icon_cols columns for a picture.
void draw_status_bar(Screen& screen, const Theme& t, const Cells& area, std::wstring_view title,
                     std::wstring_view tag, std::wstring_view detail_line, int icon_cols);

// --- Lists

void draw_table_view(Screen& screen, const Theme& t, const Cells& area, const std::vector<TableColumn>& columns,
                     const std::vector<TableRow>& visible_rows, int selected_in_view, int hovered_in_view = -1);

// Labels on the left, values on the right, and bars. The size is what all rows need.
Cells key_value_list_size(const std::vector<InfoRow>& rows);
void  draw_key_value_list(Screen& screen, const Theme& t, const Cells& area, const std::vector<InfoRow>& rows);

Cells hotkeys_list_size(const std::vector<HotkeyEntry>& entries);
void  draw_hotkeys_list(Screen& screen, const Theme& t, const Cells& area, const std::vector<HotkeyEntry>& entries);

// --- Text

struct TextView {
    std::span<const std::wstring> lines{}; // from the first visible one
    int  first = 0;      // its index in the whole text
    int  skip_rows = 0;  // of that line, when it is wrapped
    int  found = -1;     // the index of the line to mark
    int  number_w = 0;   // the columns for line numbers, 0 = none
    bool wrap = false;
    std::function<uint32_t(const std::wstring&)> color{}; // of a line; without it all have the theme's
};
void draw_text_view(Screen& screen, const Theme& t, const Cells& area, const TextView& view);

// What is shown below, and on the right something that has just happened.
void draw_header_line(Screen& screen, const Theme& t, const Cells& row, std::wstring_view text, std::wstring_view news);

// "Find: text   [Line 12  Enter/F3:Next]"; found_line counts from 0 and is below 0 when there is none.
void draw_find_line(Screen& screen, const Theme& t, const Cells& row, std::wstring_view query, int found_line);

// Lines of at most `cells` columns: broken at '\n', between words, and inside a word that is longer.
std::vector<std::wstring> wrap_text(std::wstring_view text, int cells);

// --- Controls

// As in Far, the braces say which button is the default one ("{ OK }", the others are "[ Cancel ]")
// and the background says which one has the focus.
struct ButtonState {
    bool is_default = false;
    bool focused = false;
    bool hovered = false;
    bool disabled = false;
};

// Spaces around the label do not count. accel_fg is for the letter at accel_idx.
int  button_cells(std::wstring_view label);
void draw_button(Screen& screen, const Theme& t, int x, int y, std::wstring_view label,
                 const ButtonState& state, int accel_idx = -1, uint32_t accel_fg = 0);

struct EditState {
    bool focused = false;
    bool hovered = false;
    bool disabled = false;
    bool cursor_on = true;
};

// scroll is how many columns a text wider than the field is moved to the left; it is changed to
// keep the caret in view.
void   draw_text_edit(Screen& screen, const Theme& t, const Cells& at, const TextEdit& edit, int& scroll,
                      const EditState& state);
size_t text_edit_index_at(const Cells& at, const TextEdit& edit, int scroll, int x);

// Whole cells, rounded down so that the bar is full only at 100%: "█████░░░░░  42%".
void draw_progress(Screen& screen, const Theme& t, const Cells& at, float percent_0_to_100);

// What a dialog's focus order needs to know about one control.
struct FocusItem {
    int  group = 0;        // radio buttons of one group share a number, 0 = not a radio button
    bool selected = false; // of a radio button
    bool disabled = false;
};

// The control `dir` (1 or -1) from current, around the ends. As in Far, Tab (skip_groups) stops
// in a group of radio buttons only at the selected one, and the arrows stop at each.
int focus_next(std::span<const FocusItem> items, int current, int dir, bool skip_groups);

// A question or a message over a window, with one or two buttons.
struct ModalDialog {
    bool         open = false;
    bool         is_input = false; // if true, shows editable text input box
    bool         warning = false;  // white on red: what it asks about is destructive
    std::wstring title = L" CONFIRM ";
    std::wstring message;      // one line is in the middle, several are left-aligned
    TextEdit     input;
    std::wstring ok_label = L" OK ";
    std::wstring cancel_label; // empty -> single-button Alert
    static constexpr int kInput = -1;
    int          focused_btn = 0; // 0 = OK, 1 = Cancel, kInput = the text input box
    int          default_btn = 0; // the one in braces; it does not move with the focus

    // Makes a button the default one and gives it the focus; with is_input set, the input box has it.
    void set_default(int btn) {
        default_btn = btn;
        focused_btn = is_input ? kInput : btn;
    }
    // Moves the focus among the input box and the buttons that are there.
    void move_focus(int dir);

    // The columns and rows a window needs for it, when it has window_cols columns.
    Cells size(int window_cols) const;

    // Where the last draw has put things.
    Cells ok_area{};
    Cells cancel_area{};
    Cells input_area{};
    int   input_scroll = 0;

    void draw(Screen& screen, const Theme& theme, bool cursor_on = true, POINT mouse = kNoMouse);

private:
    std::vector<std::wstring> lines(int window_cols) const;
};

} // namespace farui

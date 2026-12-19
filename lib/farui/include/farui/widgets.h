#pragma once

#include "farui/canvas.h"
#include "farui/rect.h"
#include <cstdint>
#include <string>
#include <vector>

namespace farui {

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
    std::wstring key;
    std::wstring desc;
};

struct InfoRow {
    std::wstring label;
    std::wstring value;
    float        bar_pct = -1.0f; // 0..100 draws a retro progress bar, <0 hides bar
};

struct TableColumn {
    std::wstring header;
    float        width_ratio = 0.25f; // fraction of table width
    Align        align = Align::Left;
};

struct TableRow {
    std::vector<std::wstring> cells;
};

// --- Reusable Stateless / Light-State Widgets ---

void draw_text_input(Canvas& cv, const Rect& area,
                     std::wstring_view query, std::wstring_view counter = {},
                     std::wstring_view prompt = L">",
                     bool show_cursor = true);

// Draws numbered Far-style tabs and returns clickable hitboxes for each tab.
std::vector<Rect> draw_tab_bar(Canvas& cv, const Rect& area,
                               const std::vector<TabItem>& tabs,
                               int active_tab, int hovered_tab = -1);

void draw_list_view(Canvas& cv, const Rect& area,
                    const std::vector<ListRow>& visible_rows,
                    int selected_in_view, int hovered_in_view,
                    float row_h, std::wstring_view empty_message,
                    float detail_col = 260.0f);

void draw_table_view(Canvas& cv, const Rect& area,
                     const std::vector<TableColumn>& columns,
                     const std::vector<TableRow>& visible_rows,
                     int selected_in_view, int hovered_in_view,
                     float row_h);

void draw_key_value_list(Canvas& cv, const Rect& area,
                         const std::vector<InfoRow>& rows,
                         float label_width = 78.0f);

void draw_hotkeys_list(Canvas& cv, const Rect& area,
                       const std::vector<HotkeyEntry>& entries,
                       float key_width = 108.0f);

void draw_status_bar(Canvas& cv, const Rect& area,
                     std::wstring_view title, std::wstring_view tag,
                     std::wstring_view detail_line,
                     const IconPixels* icon = nullptr, uint64_t icon_id = 0,
                     bool reserve_icon_slot = true);

// Far-style console form controls: "[x] Label" and "(•) Label" with optional yellow accelerator char.
// Focus is shown on the mark alone, where Far has its cursor.
void draw_checkbox(Canvas& cv, const Rect& area, bool checked,
                   std::wstring_view label, int accel_idx = -1, bool focused = false,
                   bool disabled = false);

void draw_radio(Canvas& cv, const Rect& area, bool selected,
                std::wstring_view label, int accel_idx = -1, bool focused = false,
                bool disabled = false);

// As in Far, the braces say which button is the default one ("{ OK }", the others are "[ Cancel ]")
// and the background says which one has the focus.
struct ButtonState {
    bool is_default = false;
    bool focused = false;
    bool hovered = false;
    bool disabled = false;
};

// Width for draw_button's area. It is the same in every state. Spaces around the label do not count.
float button_width(Canvas& cv, std::wstring_view label);
void  draw_button(Canvas& cv, const Rect& area, std::wstring_view label,
                  const ButtonState& state = {}, int accel_idx = -1);

// Far-style progress bar of whole character cells, as high as area: "█████░░░░░  42%".
// Canvas::progress_bar is the thin one, for panels.
void draw_progress(Canvas& cv, const Rect& area, float percent_0_to_100, bool show_percent = true);

// Far-style centered modal confirm/alert overlay drawn on top of any window.
struct ModalDialog {
    bool         open = false;
    bool         is_input = false; // if true, shows editable text input box
    bool         warning = false;  // white on red: what it asks about is destructive
    std::wstring title = L" CONFIRM ";
    std::wstring message;      // several lines (\n) are set smaller, left-aligned and wrapped
    std::wstring input_text;
    std::wstring ok_label = L" OK ";
    std::wstring cancel_label; // empty -> single-button Alert
    int          focused_btn = 0; // 0 = OK, 1 = Cancel
    int          default_btn = 0; // the one in braces; it does not move with the focus

    // Makes a button the default one and gives it the focus.
    void set_default(int btn) { default_btn = focused_btn = btn; }

    Rect ok_rect{};
    Rect cancel_rect{};

    void draw(Canvas& cv, const Rect& window_bounds);
};

// Horizontal or vertical 2-pane Far split helper.
struct SplitPane {
    Rect first;
    Rect second;
    float divider_pos = 0.0f;

    static SplitPane horizontal(const Rect& area, float ratio = 0.5f, float gap = 2.0f);
    static SplitPane vertical(const Rect& area, float ratio = 0.5f, float gap = 2.0f);
};

} // namespace farui

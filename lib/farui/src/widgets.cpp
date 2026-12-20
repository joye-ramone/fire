#include "farui/widgets.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace farui {

namespace {

constexpr std::wstring_view kClose = L"[\u00D7]";

std::wstring_view trim_spaces(std::wstring_view sv) {
    while (!sv.empty() && sv.front() == L' ') sv.remove_prefix(1);
    while (!sv.empty() && sv.back() == L' ') sv.remove_suffix(1);
    return sv;
}

// A text in a line has one space on both sides.
std::wstring spaced(std::wstring_view text) {
    text = trim_spaces(text);
    return text.empty() ? std::wstring() : L" " + std::wstring(text) + L" ";
}

// text in the middle of `middle`, but inside `room`.
void put_in_line(Screen& screen, const Cells& middle, const Cells& room, std::wstring_view text, uint32_t fg, uint32_t bg) {
    int w = std::min(text_cells(text), room.w);
    if (w < 3) return;
    int x = std::clamp(middle.x + (middle.w - w) / 2, room.x, room.right() - w);
    screen.put(x, room.y, text, fg, bg, w);
}

uint32_t row_bg(const Theme& t, bool selected, bool hovered) {
    return selected ? t.sel_bg : (hovered ? t.hover_bg(t.bg) : t.bg);
}

} // namespace

// ---- Frames and lines

Cells frame_close_area(const Cells& area) {
    int w = static_cast<int>(kClose.size());
    return { area.right() - 2 - w, area.y, w, 1 };
}

Cells draw_frame(Screen& screen, const Theme& t, const Cells& area, const FrameText& text) {
    screen.fill(area, U' ', t.item_fg, t.bg);
    screen.frame(area, Frame::Double, t.border, t.bg);
    Cells top{ area.x + 1, area.y, area.w - 2, 1 };
    Cells room = top;

    std::wstring title = spaced(text.title), badge = spaced(text.badge);
    if (!badge.empty()) {
        int title_x = top.x + (top.w - text_cells(title)) / 2;
        if (!text.short_badge.empty() && top.x + 2 + text_cells(badge) > title_x) badge = spaced(text.short_badge);
        int end = screen.put(top.x + 1, top.y, badge, t.hint_fg, t.bg, top.w - 8);
        room = { end + 1, top.y, top.right() - end - 1, 1 };
    }
    Cells close{};
    if (text.close) {
        close = frame_close_area(area);
        bool hovered = close.contains(text.mouse.x, text.mouse.y);
        screen.put(close.x, close.y, kClose, t.border, hovered ? t.hover_bg(t.bg) : t.bg);
        room.w = close.x - 1 - room.x;
    }
    put_in_line(screen, top, room, title, t.title_fg, t.bg);
    Cells low{ area.x + 1, area.bottom() - 1, area.w - 2, 1 };
    put_in_line(screen, low, low, spaced(text.hints), t.hint_fg, t.bg);
    return close;
}

void draw_dialog_margin(Screen& screen, const Theme& t, const Cells& frame) {
    Cells outer = frame.inset(-kDialogMarginX, -kDialogMarginY);
    screen.shadow({ outer.right(), outer.y + 1, 2, outer.h });
    screen.shadow({ outer.x + 2, outer.bottom(), outer.w - 2, 1 });
    screen.fill(outer, U' ', t.item_fg, t.bg);
}

void draw_line(Screen& screen, const Theme& t, const Cells& at, std::wstring_view title) {
    screen.fill(at, U'\u2500', t.border, t.bg);
    put_in_line(screen, at, at, spaced(title), t.item_fg, t.bg);
}

void draw_separator(Screen& screen, const Theme& t, const Cells& frame, int y, std::wstring_view title) {
    draw_line(screen, t, { frame.x, y, frame.w, 1 }, title);
    screen.put_char(frame.x, y, U'\u255F', t.border, t.bg);
    screen.put_char(frame.right() - 1, y, U'\u2562', t.border, t.bg);
}

void put_aligned(Screen& screen, const Cells& row, std::wstring_view text, Align align, uint32_t fg, uint32_t bg) {
    int free = row.w - std::min(text_cells(text), row.w);
    int skip = align == Align::Left ? 0 : (align == Align::Right ? free : free / 2);
    screen.put(row.x + skip, row.y, text, fg, bg, row.w - skip);
}

ScrollBar draw_scroll_bar(Screen& screen, const Theme& t, const Cells& at, int total, int visible, int top) {
    if (visible <= 0 || total <= visible || at.h < 3) return {};
    Cells track{ at.x, at.y + 1, 1, at.h - 2 };
    auto part = [](int a, int b, int c) { return static_cast<int>(static_cast<int64_t>(a) * b / c); };
    int thumb_h = std::clamp(part(track.h, visible, total), 1, std::max(1, track.h - 1));
    int way = track.h - thumb_h, last = total - visible;
    top = std::clamp(top, 0, last);
    int thumb_y = static_cast<int>((static_cast<int64_t>(top) * way + last / 2) / last);
    if (top > 0 && top < last && way > 1) thumb_y = std::clamp(thumb_y, 1, way - 1); // the ends are the ends
    Cells thumb{ track.x, track.y + thumb_y, 1, thumb_h };
    screen.put_char(at.x, at.y, U'\u25B2', t.border, t.bg);
    screen.fill(track, U'\u2591', t.border, t.bg);
    screen.fill(thumb, U'\u2588', t.border, t.bg);
    screen.put_char(at.x, at.bottom() - 1, U'\u25BC', t.border, t.bg);
    auto rect = [](const Cells& c) {
        return Rect{ static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.w), static_cast<float>(c.h) };
    };
    return { rect({ at.x, at.y, 1, at.h }), rect(track), rect(thumb), total, visible, top };
}

// ---- The launcher's rows

void draw_text_input(Screen& screen, const Theme& t, const Cells& row, std::wstring_view prompt,
                     std::wstring_view query, std::wstring_view counter, bool show_cursor) {
    screen.fill(row, U' ', t.input_fg, t.input_bg);
    int x = screen.put(row.x + 1, row.y, prompt, t.prompt_fg, t.input_bg) + 1;
    int right = row.right() - 1;
    if (!counter.empty()) {
        int w = text_cells(counter);
        screen.put(right - w, row.y, counter, t.item_dim_fg, t.input_bg);
        right -= w + 2;
    }
    // What does not fit is out of view on the left: the cursor is at the end.
    int room = std::max(1, right - x - 1);
    while (text_cells(query) > room) query.remove_prefix(std::max<size_t>(1, text_index_at_cell(query, 1)));
    x = screen.put(x, row.y, query, t.input_fg, t.input_bg, room);
    if (show_cursor) screen.cursor(x, row.y);
}

std::vector<Cells> draw_tab_bar(Screen& screen, const Theme& t, const Cells& row,
                                const std::vector<TabItem>& tabs, int active_tab, int hovered_tab) {
    std::vector<Cells> places;
    places.reserve(tabs.size());
    int x = 0;
    for (const TabItem& tab : tabs) { // a space on both sides of the text
        int w = text_cells(tab.key_prefix) + text_cells(tab.label) + 2;
        places.push_back({ x, row.y, w, 1 });
        x += w;
    }
    int shift = row.x + std::max(0, (row.w - x) / 2);
    if (x > row.w && active_tab >= 0 && active_tab < static_cast<int>(tabs.size())) {
        shift -= std::max(0, places[active_tab].right() - row.w);
    }
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        const TabItem& tab = tabs[i];
        Cells& at = places[i];
        at.x += shift;
        if (at.x < row.x || at.right() > row.right()) {
            at = {};
            continue;
        }
        bool active = i == active_tab;
        uint32_t bg = row_bg(t, active, i == hovered_tab);
        screen.fill(at, U' ', t.item_fg, bg);
        int tx = screen.put(at.x + 1, at.y, tab.key_prefix, active ? t.sel_fg : t.prompt_fg, bg);
        int accel[] = { tab.accel_idx };
        screen.put_marked(tx, at.y, tab.label, accel, active ? t.title_fg : t.item_dim_fg,
                          active ? 0xFF7070 : 0xFF5555, bg);
    }
    return places;
}

void draw_list_view(Screen& screen, const Theme& t, const Cells& area, const std::vector<ListRow>& visible_rows,
                    int selected_in_view, int hovered_in_view, std::wstring_view empty_message, int detail_col) {
    if (visible_rows.empty()) {
        put_aligned(screen, { area.x + 1, area.y + area.h / 2, area.w - 2, 1 }, empty_message, Align::Center,
                    t.item_dim_fg, t.bg);
        return;
    }
    for (int i = 0; i < std::min(static_cast<int>(visible_rows.size()), area.h); ++i) {
        const ListRow& row = visible_rows[i];
        bool selected = i == selected_in_view;
        int y = area.y + i;
        uint32_t bg = row_bg(t, selected, i == hovered_in_view);
        uint32_t dim = selected ? t.sel_fg : t.item_dim_fg;
        uint32_t fg = selected ? t.sel_fg : (row.title_fg ? row.title_fg : t.item_fg);
        screen.fill({ area.x, y, area.w, 1 }, U' ', fg, bg);

        if (row.mnemonic != 0) screen.put(area.x + 1, y, std::wstring_view(&row.mnemonic, 1), t.match_fg, bg);
        int x = area.x + 3, right = area.right() - 1;
        if (!row.tag.empty()) {
            int w = std::min(text_cells(row.tag), std::max(0, (right - x) / 2));
            screen.put(right - w, y, row.tag, dim, bg, w);
            right -= w + 2;
        }
        int room = std::max(0, right - x), title_w = room;
        if (!row.detail.empty()) {
            int column = std::max(detail_col, std::min(text_cells(row.title), room * 65 / 100) + 2);
            if (room - column >= 5) { // enough to say something
                title_w = column - 2;
                screen.put(x + column, y, row.detail, dim, bg, room - column);
            }
        }
        screen.put_marked(x, y, row.title, row.highlights, fg, t.match_fg, bg, title_w);
    }
}

void draw_status_bar(Screen& screen, const Theme& t, const Cells& area, std::wstring_view title,
                     std::wstring_view tag, std::wstring_view detail_line, int icon_cols) {
    int x = area.x + 1 + icon_cols, room = area.right() - 1 - x;
    if (!title.empty()) {
        std::wstring line(title);
        if (!tag.empty()) line.append(L"   ").append(tag);
        screen.put(x, area.y, line, t.title_fg, t.bg, room);
    }
    screen.put(x, area.y + 1, detail_line, t.item_dim_fg, t.bg, room);
}

// ---- Lists

void draw_table_view(Screen& screen, const Theme& t, const Cells& area, const std::vector<TableColumn>& columns,
                     const std::vector<TableRow>& visible_rows, int selected_in_view, int hovered_in_view) {
    if (columns.empty() || area.h < 3) return;
    std::vector<Cells> at; // with a line before each but the first
    int x = area.x;
    for (size_t c = 0; c < columns.size(); ++c) {
        bool last = c + 1 == columns.size();
        int w = last ? area.right() - x : static_cast<int>(std::round(static_cast<float>(area.w) * columns[c].width_ratio));
        at.push_back({ c ? x + 1 : x, area.y, c ? w - 1 : w, 1 });
        x += w;
    }
    draw_line(screen, t, { area.x, area.y + 1, area.w, 1 });
    for (size_t c = 0; c < columns.size(); ++c) {
        put_aligned(screen, at[c].inset(1, 0), columns[c].header, Align::Center, t.title_fg, t.bg);
        if (c == 0) continue;
        screen.fill({ at[c].x - 1, area.y, 1, area.h }, U'\u2502', t.border, t.bg);
        screen.put_char(at[c].x - 1, area.y + 1, U'\u253C', t.border, t.bg);
    }
    for (int i = 0; i < std::min(static_cast<int>(visible_rows.size()), area.h - 2); ++i) {
        uint32_t bg = row_bg(t, i == selected_in_view, i == hovered_in_view);
        uint32_t fg = i == selected_in_view ? t.sel_fg : t.item_fg;
        for (size_t c = 0; c < columns.size(); ++c) {
            Cells cell = at[c];
            cell.y = area.y + 2 + i;
            screen.fill(cell, U' ', fg, bg);
            if (c >= visible_rows[i].cells.size()) continue;
            put_aligned(screen, cell.inset(1, 0), visible_rows[i].cells[c], columns[c].align, fg, bg);
        }
    }
}

Cells key_value_list_size(const std::vector<InfoRow>& rows) {
    Cells size;
    for (const InfoRow& row : rows) {
        size.w = std::max(size.w, text_cells(row.label) + 1 + text_cells(row.value));
        size.h += row.bar_pct >= 0.0f ? 2 : 1;
    }
    return size;
}

void draw_key_value_list(Screen& screen, const Theme& t, const Cells& area, const std::vector<InfoRow>& rows) {
    int y = area.y;
    for (const InfoRow& row : rows) {
        if (y >= area.bottom()) return;
        int x = screen.put(area.x, y, row.label, t.prompt_fg, t.bg, area.w) + 1;
        put_aligned(screen, { x, y, area.right() - x, 1 }, row.value, Align::Right, t.item_fg, t.bg);
        ++y;
        if (row.bar_pct < 0.0f) continue;
        if (y >= area.bottom()) return;
        draw_progress(screen, t, { area.x, y++, area.w, 1 }, row.bar_pct);
    }
}

static int hotkeys_key_width(const std::vector<HotkeyEntry>& entries) {
    int w = 0;
    for (const HotkeyEntry& e : entries) {
        if (e.key != L"---") w = std::max(w, text_cells(e.key));
    }
    return w + 1;
}

Cells hotkeys_list_size(const std::vector<HotkeyEntry>& entries) {
    Cells size{ 0, 0, 0, static_cast<int>(entries.size()) };
    for (const HotkeyEntry& e : entries) size.w = std::max(size.w, text_cells(e.desc));
    size.w += hotkeys_key_width(entries);
    return size;
}

void draw_hotkeys_list(Screen& screen, const Theme& t, const Cells& area, const std::vector<HotkeyEntry>& entries) {
    int desc = hotkeys_key_width(entries);
    for (int i = 0; i < std::min(static_cast<int>(entries.size()), area.h); ++i) {
        int y = area.y + i;
        if (entries[i].key == L"---") {
            draw_line(screen, t, { area.x, y, area.w, 1 }, entries[i].desc);
        } else {
            screen.put(area.x, y, entries[i].key, t.match_fg, t.bg, area.w);
            screen.put(area.x + desc, y, entries[i].desc, t.item_fg, t.bg, area.w - desc);
        }
    }
}

// ---- Text

void draw_text_view(Screen& screen, const Theme& t, const Cells& area, const TextView& view) {
    int text_x = area.x + (view.number_w > 0 ? view.number_w + 1 : 0);
    int room = area.right() - text_x;
    if (room <= 0) return;
    int y = area.y;
    for (size_t i = 0; i < view.lines.size() && y < area.bottom(); ++i) {
        const std::wstring& line = view.lines[i];
        int index = view.first + static_cast<int>(i);
        bool found = index == view.found;
        uint32_t bg = found ? t.sel_bg : t.bg;
        uint32_t fg = found ? t.sel_fg : (view.color ? view.color(line) : t.item_fg);
        std::wstring_view rest = line;
        bool first = true;
        for (int skip = i == 0 && view.wrap ? view.skip_rows : 0; skip > 0 && !rest.empty(); --skip) {
            rest.remove_prefix(text_index_at_cell(rest, std::max(2, room)));
            first = false;
        }
        do {
            screen.fill({ area.x, y, area.w, 1 }, U' ', fg, bg);
            if (first && view.number_w > 0) {
                put_aligned(screen, { area.x, y, view.number_w, 1 }, std::to_wstring(index + 1), Align::Right,
                            found ? t.sel_fg : t.item_dim_fg, bg);
            }
            first = false;
            std::wstring_view part = rest;
            if (view.wrap) part = rest.substr(0, text_index_at_cell(rest, std::max(2, room)));
            screen.put(text_x, y++, part, fg, bg, room);
            rest.remove_prefix(part.size());
        } while (!rest.empty() && y < area.bottom());
    }
}

void draw_header_line(Screen& screen, const Theme& t, const Cells& row, std::wstring_view text, std::wstring_view news) {
    screen.fill(row, U' ', t.prompt_fg, t.input_bg);
    int right = row.right() - 1;
    if (!news.empty()) {
        int w = text_cells(news);
        screen.put(right - w, row.y, news, t.match_fg, t.input_bg);
        right -= w + 2;
    }
    screen.put(row.x + 1, row.y, text, t.prompt_fg, t.input_bg, right - row.x - 1);
}

void draw_find_line(Screen& screen, const Theme& t, const Cells& row, std::wstring_view query, int found_line) {
    uint32_t bg = t.field_bg();
    screen.fill(row, U' ', t.match_fg, bg);
    int x = screen.put(row.x + 1, row.y, L"Find: ", t.prompt_fg, bg);
    x = screen.put(x, row.y, query, t.match_fg, bg, std::max(1, row.right() - 2 - x));
    screen.cursor(x, row.y);
    if (query.empty()) return;
    std::wstring info = found_line < 0 ? std::wstring(L"[No match]")
                                       : L"[Line " + std::to_wstring(found_line + 1) + L"  Enter/F3:Next]";
    x += 3;
    screen.put(x, row.y, info, t.item_dim_fg, bg, row.right() - 1 - x);
}

std::vector<std::wstring> wrap_text(std::wstring_view text, int cells) {
    cells = std::max(2, cells);
    std::vector<std::wstring> lines;
    for (size_t pos = 0; pos <= text.size();) {
        size_t end = std::min(text.find(L'\n', pos), text.size());
        std::wstring_view rest = text.substr(pos, end - pos);
        std::wstring line;
        while (!rest.empty()) {
            size_t sp = std::min(rest.find(L' '), rest.size());
            std::wstring_view word = rest.substr(0, sp);
            if (!line.empty() && text_cells(line) + 1 + text_cells(word) > cells) {
                lines.push_back(std::move(line));
                line.clear();
            }
            if (!line.empty()) line += L' ';
            while (text_cells(word) > cells) { // it is at the start of a line
                size_t fit = text_index_at_cell(word, cells);
                lines.emplace_back(word.substr(0, fit));
                word.remove_prefix(fit);
            }
            line.append(word);
            rest.remove_prefix(std::min(sp + 1, rest.size()));
        }
        lines.push_back(std::move(line));
        pos = end + 1;
    }
    return lines;
}

// ---- Controls

int button_cells(std::wstring_view label) {
    return text_cells(trim_spaces(label)) + 4; // "{ " and " }"
}

void draw_button(Screen& screen, const Theme& t, int x, int y, std::wstring_view label,
                 const ButtonState& state, int accel_idx, uint32_t accel_fg) {
    bool focused = state.focused && !state.disabled;
    uint32_t fg = state.disabled ? t.disabled_fg() : (focused ? t.focus_fg() : t.item_fg);
    uint32_t bg = focused ? t.focus_bg() : (state.hovered && !state.disabled ? t.hover_bg(t.bg) : t.bg);
    int accel[] = { accel_idx };
    x = screen.put(x, y, state.is_default ? L"{ " : L"[ ", fg, bg);
    x = screen.put_marked(x, y, trim_spaces(label), accel, fg, state.disabled ? fg : accel_fg, bg);
    screen.put(x, y, state.is_default ? L" }" : L" ]", fg, bg);
}

void draw_text_edit(Screen& screen, const Theme& t, const Cells& at, const TextEdit& edit, int& scroll,
                    const EditState& state) {
    uint32_t fg = state.disabled ? t.disabled_fg() : t.input_fg;
    uint32_t bg = state.hovered ? t.hover_bg(t.field_bg()) : t.field_bg();
    screen.fill(at, U' ', fg, bg);
    std::wstring_view text = edit.text;
    int caret = text_cells(text.substr(0, edit.caret));
    scroll = std::clamp(scroll, std::max(0, caret - at.w + 1), caret);
    scroll = std::min(scroll, std::max(0, text_cells(text) - at.w + 1)); // the caret has room after the text
    size_t first = text_index_at_cell(text, scroll);
    size_t end = text_index_at_cell(text, scroll + at.w);
    int x = at.x + text_cells(text.substr(0, first)) - scroll;
    auto part = [&](size_t from, size_t to, uint32_t pfg, uint32_t pbg) {
        from = std::clamp(from, first, end);
        to = std::clamp(to, first, end);
        if (from < to) x = screen.put(x, at.y, text.substr(from, to - from), pfg, pbg);
    };
    size_t sel_a = state.focused ? edit.sel_begin() : 0, sel_b = state.focused ? edit.sel_end() : 0;
    part(first, std::max(first, sel_a), fg, bg);
    part(sel_a, sel_b, t.focus_fg(), t.focus_bg());
    part(std::max(first, sel_b), end, fg, bg);
    if (state.focused && state.cursor_on) screen.cursor(at.x + caret - scroll, at.y);
}

size_t text_edit_index_at(const Cells& at, const TextEdit& edit, int scroll, int x) {
    return text_index_at_cell(edit.text, std::max(0, x - at.x + scroll));
}

void draw_progress(Screen& screen, const Theme& t, const Cells& at, float percent_0_to_100) {
    float pct = std::clamp(percent_0_to_100, 0.0f, 100.0f);
    int bar = std::max(0, at.w - 5);
    int full = static_cast<int>(static_cast<float>(bar) * pct / 100.0f);
    screen.fill({ at.x, at.y, full, 1 }, U'\u2588', t.item_fg, t.bg);
    screen.fill({ at.x + full, at.y, bar - full, 1 }, U'\u2591', t.item_dim_fg, t.bg);
    put_aligned(screen, { at.x + bar, at.y, at.w - bar, 1 }, std::to_wstring(static_cast<int>(pct)) + L"%",
                Align::Right, t.item_fg, t.bg);
}

int focus_next(std::span<const FocusItem> items, int current, int dir, bool skip_groups) {
    int n = static_cast<int>(items.size());
    for (int i = 1; i < n; ++i) {
        int at = (current + dir * i % n + n) % n;
        const FocusItem& it = items[at];
        if (it.disabled || (skip_groups && it.group != 0 && !it.selected)) continue;
        return at;
    }
    return current;
}

// ---- ModalDialog

void ModalDialog::move_focus(int dir) {
    int first = is_input ? kInput : 0;
    int count = (cancel_label.empty() ? 1 : 2) - first;
    focused_btn = first + (focused_btn - first + dir + count) % count;
}

std::vector<std::wstring> ModalDialog::lines(int window_cols) const {
    bool several = message.find(L'\n') != std::wstring::npos;
    return wrap_text(message, std::clamp(window_cols - kDialogExtraCols - 4, 16, several ? 66 : 56));
}

Cells ModalDialog::size(int window_cols) const {
    auto text = lines(window_cols);
    int buttons = button_cells(ok_label) + (cancel_label.empty() ? 0 : 1 + button_cells(cancel_label));
    int w = std::max({ is_input ? 50 : 30, buttons, text_cells(title) });
    for (const auto& line : text) w = std::max(w, text_cells(line));
    w = std::max(buttons, std::min(w, window_cols - kDialogExtraCols - 4));
    int rows = static_cast<int>(text.size()) + (is_input ? 1 : 0) + 2; // and the line and the buttons
    return { 0, 0, w + 4 + kDialogExtraCols, rows + 2 + kDialogExtraRows };
}

void ModalDialog::draw(Screen& screen, const Theme& theme, bool cursor_on, POINT mouse) {
    if (!open) return;
    const Theme t = warning ? theme.warning() : theme;
    auto text = lines(screen.cols());
    Cells sz = size(screen.cols());
    sz.w -= kDialogExtraCols;
    sz.h -= kDialogExtraRows;
    Cells box{ (screen.cols() - sz.w) / 2, (screen.rows() - sz.h) / 2, sz.w, sz.h };
    draw_dialog_margin(screen, t, box);
    draw_frame(screen, t, box, { .title = title });

    Cells row{ box.x + 2, box.y + 1, box.w - 4, 1 };
    Align align = text.size() > 1 || is_input ? Align::Left : Align::Center;
    for (const auto& line : text) {
        put_aligned(screen, row, line, align, t.item_fg, t.bg);
        ++row.y;
    }
    input_area = {};
    if (is_input) {
        input_area = row;
        draw_text_edit(screen, t, row, input, input_scroll,
                       { .focused = focused_btn == kInput, .hovered = row.contains(mouse.x, mouse.y), .cursor_on = cursor_on });
        ++row.y;
    }
    draw_separator(screen, t, box, row.y++);

    int ok_w = button_cells(ok_label), cancel_w = cancel_label.empty() ? 0 : button_cells(cancel_label);
    int all = ok_w + (cancel_w ? cancel_w + 1 : 0);
    ok_area = { row.x + (row.w - all) / 2, row.y, ok_w, 1 };
    cancel_area = cancel_w ? Cells{ ok_area.right() + 1, row.y, cancel_w, 1 } : Cells{};
    auto button = [&](int index, const Cells& at, std::wstring_view label) {
        if (at.empty()) return;
        draw_button(screen, t, at.x, at.y, label, { .is_default = default_btn == index, .focused = focused_btn == index,
                                                    .hovered = at.contains(mouse.x, mouse.y) });
    };
    button(0, ok_area, ok_label);
    button(1, cancel_area, cancel_label);
}

} // namespace farui

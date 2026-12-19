#include "farui/widgets.h"

#include <algorithm>
#include <cmath>

namespace farui {

void draw_text_input(Canvas& cv, const Rect& area,
                     std::wstring_view query, std::wstring_view counter,
                     std::wstring_view prompt, bool show_cursor) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    cv.fill_rect(area, t.input_bg);

    Rect inner = area.inset(8.0f * s, 0.0f);
    float prompt_w = std::max(20.0f * s, cv.measure_text_width(prompt, FontRole::Main) + 8.0f * s);
    Rect prompt_rc = inner.split_left(prompt_w);
    cv.text(prompt_rc, prompt, t.prompt_fg, FontRole::Main);

    if (!counter.empty()) {
        Rect cnt_rc = inner.split_right(110.0f * s, 6.0f * s);
        cv.text(cnt_rc, counter, t.item_dim_fg, FontRole::Small, Align::Right);
    }

    std::wstring disp;
    disp.reserve(query.size() + 1);
    disp.append(query);
    if (show_cursor) disp.push_back(L'_');
    cv.text(inner, disp, t.input_fg, FontRole::Main, Align::Left, true);
}

std::vector<Rect> draw_tab_bar(Canvas& cv, const Rect& area,
                               const std::vector<TabItem>& tabs,
                               int active_tab, int hovered_tab) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    std::vector<Rect> hitboxes;
    hitboxes.reserve(tabs.size());

    float hpad = std::round(6.0f * s);
    float gap = 2.0f * s;
    std::vector<float> text_widths;
    text_widths.reserve(tabs.size());
    float total_w = 0.0f;
    for (size_t ti = 0; ti < tabs.size(); ++ti) {
        std::wstring combined = tabs[ti].key_prefix + tabs[ti].label;
        float text_w = cv.measure_text_width(combined, FontRole::Small);
        text_widths.push_back(text_w);
        total_w += text_w + hpad * 2.0f;
        if (ti + 1 < tabs.size()) total_w += gap;
    }

    float tx = std::max(area.x + 8.0f * s, std::round(area.x + (area.w - total_w) * 0.5f));

    for (int ti = 0; ti < static_cast<int>(tabs.size()); ++ti) {
        const auto& tab = tabs[ti];
        float text_w = text_widths[ti];
        float tw = text_w + hpad * 2.0f;
        Rect trc{ tx, area.y + 1.0f * s, tw, std::max(1.0f, area.h - 2.0f * s) };
        hitboxes.push_back(trc);

        bool active = (ti == active_tab);
        if (active) {
            cv.fill_rect(trc, t.sel_bg);
        } else if (ti == hovered_tab) {
            cv.stroke_rect(trc, t.prompt_fg, 1.0f);
        }

        Rect text_rc{ std::round(tx + hpad), area.y, text_w + 4.0f, area.h };
        cv.text_prefix_accent(text_rc, tab.key_prefix, tab.label,
                              active ? t.sel_fg : t.prompt_fg,
                              active ? t.title_fg : t.item_dim_fg,
                              FontRole::Small, tab.accel_idx,
                              active ? 0xFF7070 : 0xFF5555);
        tx += tw + gap;
    }
    return hitboxes;
}

void draw_list_view(Canvas& cv, const Rect& area,
                    const std::vector<ListRow>& visible_rows,
                    int selected_in_view, int hovered_in_view,
                    float row_h, std::wstring_view empty_message,
                    float detail_col) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();

    if (visible_rows.empty()) {
        Rect rc{ area.x + 8.0f * s, area.y, std::max(40.0f, area.w - 16.0f * s), area.h };
        cv.text(rc, empty_message, t.item_dim_fg, FontRole::Main, Align::Center, true);
        return;
    }

    float mnemonic_w = 24.0f * s;
    float tag_w = 92.0f * s;
    float default_col_w = detail_col * s;

    for (int i = 0; i < static_cast<int>(visible_rows.size()); ++i) {
        const auto& row = visible_rows[i];
        bool is_sel = (i == selected_in_view);
        Rect row_rc{ area.x, area.y + i * row_h, area.w, row_h };

        if (is_sel) {
            cv.fill_rect(row_rc, t.sel_bg);
        }
        if (i == hovered_in_view) {
            cv.stroke_rect(row_rc, t.prompt_fg, 1.0f);
            cv.fill_rect({ row_rc.x, row_rc.y, std::round(3.0f * s), row_rc.h }, t.match_fg);
        }

        Rect inner = row_rc.inset(8.0f * s, 0.0f);
        Rect hk_rc = inner.split_left(mnemonic_w);
        if (row.mnemonic != 0) {
            wchar_t hk[2] = { row.mnemonic, 0 };
            cv.text(hk_rc, std::wstring_view(hk, 1), t.match_fg, FontRole::Main);
        }

        if (!row.tag.empty()) {
            Rect tag_rc = inner.split_right(tag_w, 8.0f * s);
            cv.text(tag_rc, row.tag, is_sel ? t.sel_fg : t.item_dim_fg, FontRole::Small, Align::Right);
        }

        uint32_t row_title_rgb = is_sel ? t.sel_fg : (row.title_fg ? row.title_fg : t.item_fg);
        if (!row.detail.empty()) {
            float gap = 14.0f * s;
            float title_w = cv.measure_text_width(row.title, FontRole::Main);
            float max_title_w = inner.w * 0.65f;
            float clamped_title_w = std::min(title_w, max_title_w);
            float col_end = std::max(default_col_w, clamped_title_w + gap);
            Rect title_rc{ inner.x, inner.y, std::min(inner.w, col_end - gap + 4.0f * s), inner.h };
            cv.text_highlighted(title_rc, row.title, row.highlights,
                                row_title_rgb, t.match_fg, FontRole::Main);
            float detail_x = std::round(inner.x + col_end);
            float detail_w = inner.right() - detail_x;
            if (detail_w >= 40.0f * s) {
                Rect detail_rc{ detail_x, inner.y, detail_w, inner.h };
                cv.text(detail_rc, row.detail, is_sel ? t.sel_fg : t.item_dim_fg,
                        FontRole::Small, Align::Left, true);
            }
        } else {
            cv.text_highlighted(inner, row.title, row.highlights,
                                row_title_rgb, t.match_fg, FontRole::Main);
        }
    }
}

void draw_table_view(Canvas& cv, const Rect& area,
                     const std::vector<TableColumn>& columns,
                     const std::vector<TableRow>& visible_rows,
                     int selected_in_view, int hovered_in_view,
                     float row_h) {
    if (columns.empty() || area.empty()) return;
    const auto& t = cv.theme();
    float s = cv.dpi_scale();

    Rect body = area;
    Rect hdr = body.split_top(row_h);
    cv.hline(area.left(), area.right(), hdr.bottom(), t.border);

    // Header cells + vertical column dividers
    float cx = area.x;
    for (size_t c = 0; c < columns.size(); ++c) {
        float cw = (c + 1 == columns.size()) ? (area.right() - cx) : std::round(area.w * columns[c].width_ratio);
        Rect cell{ cx + 6.0f * s, hdr.y, std::max(10.0f, cw - 12.0f * s), hdr.h };
        cv.text(cell, columns[c].header, t.title_fg, FontRole::Small, columns[c].align, true);
        if (c > 0) {
            cv.vline(cx, area.top(), area.bottom(), t.item_dim_fg);
        }
        cx += cw;
    }

    // Data rows
    for (int i = 0; i < static_cast<int>(visible_rows.size()); ++i) {
        float ry = body.y + 2.0f * s + i * row_h;
        if (ry + row_h > body.bottom() + 1.0f) break;
        bool is_sel = (i == selected_in_view);
        Rect row_rc{ area.x, ry, area.w, row_h };
        if (is_sel) cv.fill_rect(row_rc, t.sel_bg);
        if (i == hovered_in_view) cv.stroke_rect(row_rc, t.prompt_fg, 1.0f);

        float x = area.x;
        const auto& cells = visible_rows[i].cells;
        for (size_t c = 0; c < columns.size(); ++c) {
            float cw = (c + 1 == columns.size()) ? (area.right() - x) : std::round(area.w * columns[c].width_ratio);
            if (c < cells.size()) {
                Rect cell{ x + 6.0f * s, ry, std::max(10.0f, cw - 12.0f * s), row_h };
                cv.text(cell, cells[c], is_sel ? t.sel_fg : t.item_fg, FontRole::Small, columns[c].align, true);
            }
            x += cw;
        }
    }
}

void draw_key_value_list(Canvas& cv, const Rect& area,
                         const std::vector<InfoRow>& rows, float label_width) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    float row_h = std::round((t.font_size + 4.0f) * s);
    float bar_extra = std::round(10.0f * s);
    float lbl_w = std::round(label_width * s);
    float y = area.y;

    for (const auto& row : rows) {
        if (y + row_h > area.bottom() + 2.0f) break;
        Rect r{ area.x, y, area.w, row_h };
        Rect lrc = r.split_left(lbl_w);
        cv.text(lrc, row.label, t.prompt_fg, FontRole::Small, Align::Left);
        cv.text(r, row.value, t.item_fg, FontRole::Small, Align::Right, true);
        y += row_h;

        if (row.bar_pct >= 0.0f) {
            float bar_h = std::round(7.0f * s);
            cv.progress_bar({ area.x, std::round(y + 1.0f * s), area.w, bar_h },
                            row.bar_pct, t.border, t.item_dim_fg);
            y += bar_extra;
        }
    }
}

void draw_hotkeys_list(Canvas& cv, const Rect& area,
                       const std::vector<HotkeyEntry>& entries, float key_width) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    float row_h = std::round((t.font_size + 3.0f) * s);
    float kw = std::round(key_width * s);
    float y = area.y;

    for (const auto& hk : entries) {
        if (y + row_h > area.bottom() + 2.0f) break;
        if (hk.key == L"---") {
            cv.section_divider(area.left(), area.right(), y + row_h * 0.5f, hk.desc);
        } else {
            Rect r{ area.x, y, area.w, row_h };
            Rect krc = r.split_left(kw);
            cv.text(krc, hk.key, t.match_fg, FontRole::Small, Align::Left);
            cv.text(r, hk.desc, t.item_fg, FontRole::Small, Align::Left, true);
        }
        y += row_h;
    }
}

void draw_status_bar(Canvas& cv, const Rect& area,
                     std::wstring_view title, std::wstring_view tag,
                     std::wstring_view detail_line,
                     const IconPixels* icon, uint64_t icon_id,
                     bool reserve_icon_slot) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    Rect inner = area.inset(8.0f * s, 0.0f);

    if (reserve_icon_slot) {
        float icon_sz = std::round(32.0f * s);
        Rect icon_col = inner.split_left(icon_sz, 10.0f * s);
        float iy = std::round(icon_col.y + (icon_col.h - icon_sz) * 0.5f);
        cv.draw_icon({ icon_col.x, iy, icon_sz, icon_sz }, icon, icon_id);
    }

    float line_h = std::round(inner.h * 0.5f);
    Rect l1 = inner.split_top(line_h);
    Rect l2 = inner;

    if (!title.empty()) {
        std::wstring hdr(title);
        if (!tag.empty()) { hdr += L"   "; hdr.append(tag); }
        cv.text(l1, hdr, t.title_fg, FontRole::Small, Align::Left, true);
    }
    if (!detail_line.empty()) {
        cv.text(l2, detail_line, t.item_dim_fg, FontRole::Small, Align::Left, true);
    }
}

static std::wstring_view trim_spaces(std::wstring_view sv) {
    while (!sv.empty() && sv.front() == L' ') sv.remove_prefix(1);
    while (!sv.empty() && sv.back() == L' ') sv.remove_suffix(1);
    return sv;
}

// The accelerator's place as text_highlighted wants it, or nothing.
static std::vector<int> accel_highlight(std::wstring_view label, int accel_idx, int offset, bool disabled) {
    if (disabled || accel_idx < 0 || accel_idx >= static_cast<int>(label.size())) return {};
    return { offset + accel_idx };
}

static void draw_toggle(Canvas& cv, const Rect& area, std::wstring_view mark,
                        std::wstring_view label, int accel_idx, bool focused, bool disabled) {
    const auto& t = cv.theme();
    uint32_t fg = disabled ? t.disabled_fg() : t.item_fg;
    focused = focused && !disabled;

    Rect rest = area;
    Rect mark_rc = rest.split_left(cv.measure_text_width(mark, FontRole::Main),
                                   cv.measure_text_width(L" ", FontRole::Main));
    if (focused) {
        float h = std::min(area.h, std::round((t.font_size + 4.0f) * cv.dpi_scale()));
        cv.fill_rect({ mark_rc.x, std::round(area.y + (area.h - h) * 0.5f), mark_rc.w, h }, t.focus_bg());
    }
    cv.text(mark_rc, mark, focused ? t.focus_fg() : fg, FontRole::Main);
    cv.text_highlighted(rest, label, accel_highlight(label, accel_idx, 0, disabled), fg, t.match_fg, FontRole::Main);
}

void draw_checkbox(Canvas& cv, const Rect& area, bool checked,
                   std::wstring_view label, int accel_idx, bool focused, bool disabled) {
    draw_toggle(cv, area, checked ? L"[x]" : L"[ ]", label, accel_idx, focused, disabled);
}

void draw_radio(Canvas& cv, const Rect& area, bool selected,
                std::wstring_view label, int accel_idx, bool focused, bool disabled) {
    draw_toggle(cv, area, selected ? L"(\u2022)" : L"( )", label, accel_idx, focused, disabled);
}

static std::wstring button_text(std::wstring_view label, bool is_default) {
    std::wstring text = is_default ? L"{ " : L"[ ";
    text.append(trim_spaces(label));
    text.append(is_default ? L" }" : L" ]");
    return text;
}

float button_width(Canvas& cv, std::wstring_view label) {
    // Braces and brackets differ in width in a proportional font.
    return std::max(cv.measure_text_width(button_text(label, true), FontRole::Main),
                    cv.measure_text_width(button_text(label, false), FontRole::Main)) +
           16.0f * cv.dpi_scale();
}

void draw_button(Canvas& cv, const Rect& area, std::wstring_view label,
                 const ButtonState& state, int accel_idx) {
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    bool focused = state.focused && !state.disabled;

    float h = std::min(area.h, std::round((t.font_size + 6.0f) * s));
    Rect face{ area.x, std::round(area.y + (area.h - h) * 0.5f), area.w, h };
    if (focused) cv.fill_rect(face, t.focus_bg());
    if (state.hovered && !state.disabled) cv.stroke_rect(face, t.prompt_fg, 1.0f);

    std::wstring_view trimmed = trim_spaces(label);
    int leading = trimmed.empty() ? 0 : static_cast<int>(trimmed.data() - label.data());
    std::wstring text = button_text(label, state.is_default);
    float tw = cv.measure_text_width(text, FontRole::Main);
    float tx = std::round(face.x + std::max(0.0f, face.w - tw) * 0.5f);
    cv.text_highlighted({ tx, face.y, face.right() - tx, face.h }, text,
                        accel_highlight(trimmed, accel_idx - leading, 2, state.disabled),
                        state.disabled ? t.disabled_fg() : (focused ? t.focus_fg() : t.item_fg),
                        t.match_fg, FontRole::Main);
}

void draw_progress(Canvas& cv, const Rect& area, float percent_0_to_100, bool show_percent) {
    if (area.empty()) return;
    const auto& t = cv.theme();
    float pct = std::clamp(percent_0_to_100, 0.0f, 100.0f);
    Rect bar = area;
    if (show_percent) {
        std::wstring num = std::to_wstring(static_cast<int>(pct));
        Rect num_rc = bar.split_right(cv.measure_text_width(L" 100%", FontRole::Main));
        cv.text(num_rc, num + L"%", t.item_fg, FontRole::Main, Align::Right);
    }
    float cell = cv.measure_text_width(L"0", FontRole::Main);
    if (cell <= 0.0f) return;
    // Whole cells, rounded down: the bar is full only at 100%.
    float cells = std::floor(bar.w / cell);
    if (cells < 1.0f) return;
    float filled = std::floor(cells * pct / 100.0f);
    bar.w = cells * cell;
    cv.progress_bar(bar, filled / cells * 100.0f, t.item_fg, t.item_dim_fg);
}

// Breaks text into lines at '\n' and, where a line is too wide, between words.
static std::vector<std::wstring> wrap_lines(Canvas& cv, std::wstring_view text, float width, FontRole role) {
    std::vector<std::wstring> lines;
    for (size_t pos = 0; pos <= text.size();) {
        size_t end = std::min(text.find(L'\n', pos), text.size());
        std::wstring_view rest = text.substr(pos, end - pos);
        std::wstring line;
        while (!rest.empty()) {
            size_t sp = std::min(rest.find(L' '), rest.size());
            std::wstring word(rest.substr(0, sp));
            std::wstring longer = line.empty() ? word : line + L" " + word;
            if (!line.empty() && cv.measure_text_width(longer, role) > width) {
                lines.push_back(std::move(line));
                line = std::move(word);
            } else {
                line = std::move(longer);
            }
            rest.remove_prefix(std::min(sp + 1, rest.size()));
        }
        lines.push_back(std::move(line));
        pos = end + 1;
    }
    return lines;
}

void ModalDialog::draw(Canvas& cv, const Rect& window_bounds) {
    if (!open) return;
    const auto& t = cv.theme();
    float s = cv.dpi_scale();

    // Dim backdrop
    cv.fill_rect(window_bounds, 0x000000, 0.65f);

    const Theme window_theme = t; // t is the canvas's own: it changes with set_colors
    if (warning) cv.set_colors(window_theme.warning());

    bool several = !is_input && message.find(L'\n') != std::wstring::npos;
    float dw = std::min(window_bounds.w - 40.0f * s, std::round((several ? 660.0f : (is_input ? 540.0f : 460.0f)) * s));
    float dh = std::round((is_input ? 176.0f : 138.0f) * s);
    std::vector<std::wstring> lines;
    float line_h = std::round((t.font_size + 3.0f) * s);
    if (several) {
        float frame = std::round((t.font_size * 0.65f + 5.0f) * s) * 2.0f;
        lines = wrap_lines(cv, message, dw - frame - 20.0f * s, FontRole::Small);
        dh = std::min(window_bounds.h, std::round(frame + 56.0f * s + lines.size() * line_h));
    }
    Rect dlg{
        std::round(window_bounds.x + (window_bounds.w - dw) * 0.5f),
        std::round(window_bounds.y + (window_bounds.h - dh) * 0.5f),
        dw, dh
    };

    cv.fill_rect(dlg, t.bg);
    auto box = cv.double_box(dlg, title);
    Rect inner = box.inner.inset(10.0f * s, 8.0f * s);

    // Far Manager style horizontal divider above "{ OK }  [ Cancel ]" button strip
    Rect btn_row = inner.split_bottom(std::round(28.0f * s), 10.0f * s);
    cv.hline(box.inner.left(), box.inner.right(), btn_row.top() - 5.0f * s, t.border);

    if (is_input) {
        Rect lbl_rc = inner.split_top(std::round(24.0f * s), 6.0f * s);
        cv.text(lbl_rc, message, t.item_fg, FontRole::Small, Align::Left, true);
        Rect inp_rc = inner.split_top(std::round(30.0f * s));
        cv.fill_rect(inp_rc, t.input_bg);
        cv.stroke_rect(inp_rc, t.prompt_fg, 1.0f);
        cv.text(inp_rc.inset(8.0f * s, 0.0f), input_text + L"_", t.input_fg, FontRole::Main, Align::Left, true);
    } else if (several) {
        for (const auto& line : lines) {
            cv.text(inner.split_top(line_h), line, t.item_fg, FontRole::Small, Align::Left, true);
        }
    } else {
        cv.text(inner, message, t.item_fg, FontRole::Main, Align::Center, true);
    }

    // In an input dialog the text has the focus, not a button.
    auto state = [&](int btn) {
        return ButtonState{ .is_default = default_btn == btn, .focused = !is_input && focused_btn == btn };
    };
    float ok_w = button_width(cv, ok_label);
    if (cancel_label.empty()) {
        ok_rect = { std::round(btn_row.x + (btn_row.w - ok_w) * 0.5f), btn_row.y, ok_w, btn_row.h };
        cancel_rect = {};
        draw_button(cv, ok_rect, ok_label, { .is_default = true, .focused = !is_input });
    } else {
        float cn_w = button_width(cv, cancel_label);
        float gap = std::round(14.0f * s);
        float bx = std::round(btn_row.x + (btn_row.w - (ok_w + cn_w + gap)) * 0.5f);
        ok_rect     = { bx, btn_row.y, ok_w, btn_row.h };
        cancel_rect = { bx + ok_w + gap, btn_row.y, cn_w, btn_row.h };
        draw_button(cv, ok_rect, ok_label, state(0));
        draw_button(cv, cancel_rect, cancel_label, state(1));
    }
    if (warning) cv.set_colors(window_theme);
}

SplitPane SplitPane::horizontal(const Rect& area, float ratio, float gap) {
    float left_w = std::round(area.w * std::clamp(ratio, 0.1f, 0.9f));
    Rect r = area;
    Rect first = r.split_left(left_w, gap);
    return { first, r, first.right() + gap * 0.5f };
}

SplitPane SplitPane::vertical(const Rect& area, float ratio, float gap) {
    float top_h = std::round(area.h * std::clamp(ratio, 0.1f, 0.9f));
    Rect r = area;
    Rect first = r.split_top(top_h, gap);
    return { first, r, first.bottom() + gap * 0.5f };
}

} // namespace farui

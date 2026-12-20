#include "farui/form.h"
#include "farui/widgets.h"
#include "farui/window.h"

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <memory>
#include <utility>

namespace farui {

namespace {

constexpr int kPadX = 2; // the frame and one empty column
constexpr int kPadY = 1; // the frame

struct Label {
    std::wstring text;
    int          accel = -1; // index in text
};

Label parse(std::wstring_view with_mark) {
    Label out;
    for (wchar_t ch : with_mark) {
        if (ch == L'&' && out.accel < 0) out.accel = static_cast<int>(out.text.size());
        else out.text += ch;
    }
    return out;
}

wchar_t accel_letter(std::wstring_view with_mark) {
    Label l = parse(with_mark);
    return l.accel >= 0 && l.accel < static_cast<int>(l.text.size()) ? static_cast<wchar_t>(towupper(l.text[l.accel])) : 0;
}

int label_cells(std::wstring_view with_mark) {
    return text_cells(parse(with_mark).text);
}

int put_label(Screen& screen, int x, int y, std::wstring_view with_mark, uint32_t fg, uint32_t bg, uint32_t accel_fg,
              int max_cells = 1 << 20) {
    Label l = parse(with_mark);
    int end = screen.put(x, y, l.text, fg, bg, max_cells);
    if (l.accel >= 0 && l.accel < static_cast<int>(l.text.size())) {
        int at = x + text_cells(std::wstring_view(l.text).substr(0, l.accel));
        if (at < end) screen.put(at, y, std::wstring_view(l.text).substr(l.accel, 1), accel_fg, bg);
    }
    return end;
}

} // namespace

bool Control::takes_focus() const {
    return !disabled && kind != Kind::Label && kind != Kind::Text && kind != Kind::Line && kind != Kind::Progress;
}

// ---- Building

Control& Form::add(Control::Kind kind, int id, Cells at, std::wstring text) {
    Control& c = controls_.emplace_back();
    c.kind = kind;
    c.id = id;
    c.at = at;
    c.label = std::move(text);
    return c;
}

void Form::clear() {
    focus_lost(); // what is pressed or open is one of them
    controls_.clear();
    focus_ = -1;
}

Control& Form::text(int x, int y, std::wstring text) {
    int w = text_cells(text);
    return add(Control::Kind::Text, 0, { x, y, w, 1 }, std::move(text));
}

Control& Form::label(int x, int y, std::wstring text) {
    int w = label_cells(text);
    return add(Control::Kind::Label, 0, { x, y, w, 1 }, std::move(text));
}

Control& Form::line(int y, std::wstring text) {
    return add(Control::Kind::Line, 0, { 0, y, 0, 1 }, std::move(text));
}

Control& Form::line(int x, int y, int w, std::wstring text) {
    return add(Control::Kind::Line, 0, { x, y, w, 1 }, std::move(text));
}

Control& Form::check(int id, int x, int y, std::wstring text, bool checked) {
    int w = 4 + label_cells(text);
    Control& c = add(Control::Kind::Check, id, { x, y, w, 1 }, std::move(text));
    c.checked = checked;
    return c;
}

Control& Form::radio(int id, int group, int x, int y, std::wstring text, bool checked) {
    Control& c = check(id, x, y, std::move(text), checked);
    c.kind = Control::Kind::Radio;
    c.group = group;
    return c;
}

Control& Form::edit(int id, int x, int y, int w, std::wstring text) {
    Control& c = add(Control::Kind::Edit, id, { x, y, w, 1 }, {});
    c.edit.set(std::move(text));
    return c;
}

Control& Form::hotkey(int id, int x, int y, int w, Hotkey value) {
    Control& c = add(Control::Kind::Hotkey, id, { x, y, w, 1 }, {});
    c.hotkey = value;
    return c;
}

Control& Form::combo(int id, int x, int y, int w, std::vector<std::wstring> items, int selected) {
    Control& c = add(Control::Kind::Combo, id, { x, y, w, 1 }, {});
    c.list.items = std::move(items);
    c.list.selected = selected;
    return c;
}

Control& Form::number(int id, int x, int y, int w, int value, int min_v, int max_v, int step) {
    Control& c = add(Control::Kind::Number, id, { x, y, w, 1 }, {});
    c.value = value;
    c.min_v = min_v;
    c.max_v = max_v;
    c.step = step;
    return c;
}

Control& Form::progress(int id, int x, int y, int w, float percent) {
    Control& c = add(Control::Kind::Progress, id, { x, y, w, 1 }, {});
    c.percent = percent;
    return c;
}

Control& Form::button(int id, int y, std::wstring text, bool is_default) {
    int w = 4 + label_cells(text); // "{ " and " }"
    Control& c = add(Control::Kind::Button, id, { 0, y, w, 1 }, std::move(text));
    c.is_default = is_default;
    return c;
}

Control& Form::get(int id) {
    auto it = std::find_if(controls_.begin(), controls_.end(), [&](const Control& c) { return c.id == id; });
    return it == controls_.end() ? controls_.front() : *it;
}

Control* Form::focused() {
    if (focus_ < 0 || !controls_[focus_].takes_focus()) { // the first one, but the chosen one of radio buttons
        focus_ = -1;
        for (int i = 0; i < static_cast<int>(controls_.size()) && focus_ < 0; ++i) {
            const Control& c = controls_[i];
            if (c.takes_focus() && (c.kind != Control::Kind::Radio || c.checked)) focus_ = i;
        }
    }
    return focus_ < 0 ? nullptr : &controls_[focus_];
}

void Form::set_focus(int id) {
    for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
        if (controls_[i].id == id && controls_[i].takes_focus()) focus_ = i;
    }
}

void Form::choose_radio(Control& chosen) {
    for (Control& c : controls_) {
        if (c.kind == Control::Kind::Radio && c.group == chosen.group) c.checked = &c == &chosen;
    }
}

// ---- Places

Cells Form::size() const {
    int w = std::max(text_cells(title) + frame_close_area({}).w * 2 + 4, std::max(text_cells(hints), text_cells(list_hints)) + 2) - 2;
    w = std::max(w, min_cols);
    int h = 0;
    for (const Control& c : controls_) {
        h = std::max(h, c.at.bottom());
        if (c.kind == Control::Kind::Line) {
            w = std::max(w, c.at.x + std::max(c.at.w, label_cells(c.label) + 4));
        } else if (c.kind == Control::Kind::Button) {
            int row = -1;
            for (const Control& o : controls_) {
                if (o.kind == Control::Kind::Button && o.at.y == c.at.y) row += o.at.w + 1;
            }
            w = std::max(w, row);
        } else {
            w = std::max(w, c.at.right());
        }
    }
    return { 0, 0, w + kPadX * 2, h + kPadY * 2 };
}

// Buttons go to the middle of their row, with one space between them.
void Form::place() {
    int inner = area_.w - kPadX * 2;
    for (size_t i = 0; i < controls_.size(); ++i) {
        if (controls_[i].kind != Control::Kind::Button) continue;
        int y = controls_[i].at.y, before = 0, row = -1;
        for (size_t j = 0; j < controls_.size(); ++j) {
            const Control& o = controls_[j];
            if (o.kind != Control::Kind::Button || o.at.y != y) continue;
            if (j < i) before += o.at.w + 1;
            row += o.at.w + 1;
        }
        controls_[i].at.x = std::max(0, (inner - row) / 2) + before;
    }
}

Cells Form::on_screen(const Control& c) const {
    return { area_.x + kPadX + c.at.x, area_.y + kPadY + c.at.y, c.at.w, c.at.h };
}

Cells Form::close_area() const {
    return can_close ? frame_close_area(area_) : Cells{};
}

int Form::control_at(int x, int y) const {
    for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
        if (controls_[i].takes_focus() && on_screen(controls_[i]).contains(x, y)) return i;
    }
    return -1;
}

POINT Form::anchor() const {
    if (press_at_.x >= 0) return press_at_;
    if (focus_ < 0) return { area_.x, area_.y };
    Cells at = on_screen(controls_[focus_]);
    return { at.x, at.y };
}

// ---- Drawing

void Form::draw(Screen& screen, const Theme& theme, bool dialog, bool active, bool cursor_on) {
    const Theme t = warning ? theme.warning() : theme;
    Cells sz = size();
    if (!dialog) { // it is the window
        sz.w = std::max(sz.w, screen.cols());
        sz.h = std::max(sz.h, screen.rows());
    }
    area_ = { (screen.cols() - sz.w) / 2, (screen.rows() - sz.h) / 2, sz.w, sz.h };
    place();

    if (dialog) draw_dialog_margin(screen, t, area_);
    draw_frame(screen, t, area_, { .title = title, .hints = open_list_ && !list_hints.empty() ? list_hints : hints,
                                   .close = can_close, .mouse = active ? mouse_at_ : kNoMouse });

    const Control* focus = active ? focused() : nullptr;
    int over = active && !open_list_ ? control_at(mouse_at_.x, mouse_at_.y) : -1;
    if (pressed_ >= 0 && pressed_ != over) over = -1; // the mouse belongs to the pressed one
    for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
        draw_control(screen, t, controls_[i], &controls_[i] == focus, i == over, cursor_on);
    }
    if (focus) screen.set_focus(on_screen(*focus));
    if (open_list_) open_list_->list.draw_list(screen, t, on_screen(*open_list_));
}

void Form::draw_control(Screen& screen, const Theme& t, Control& c, bool focused, bool hovered, bool cursor_on) {
    Cells at = on_screen(c);
    uint32_t fg = c.disabled ? t.disabled_fg() : t.item_fg;
    uint32_t accel = c.disabled ? fg : t.match_fg;
    uint32_t field_fg = c.disabled ? t.disabled_fg() : t.input_fg;
    uint32_t back = hovered ? t.hover_bg(t.bg) : t.bg;
    uint32_t field_bg = hovered ? t.hover_bg(t.field_bg()) : t.field_bg();

    switch (c.kind) {
        case Control::Kind::Label:
            put_label(screen, at.x, at.y, c.label, fg, t.bg, accel);
            break;

        case Control::Kind::Text:
            screen.put(at.x, at.y, c.label, fg, t.bg);
            break;

        case Control::Kind::Line:
            if (c.at.w == 0) draw_separator(screen, t, area_, at.y, c.label); // joined to the frame
            else draw_line(screen, t, at, c.label);
            break;

        case Control::Kind::Check:
        case Control::Kind::Radio: {
            bool check = c.kind == Control::Kind::Check;
            std::wstring_view mark = check ? (c.checked ? L"[x]" : L"[ ]") : (c.checked ? L"(\u2022)" : L"( )");
            screen.fill(at, U' ', fg, back);
            screen.put(at.x, at.y, mark, focused ? t.focus_fg() : fg, focused ? t.focus_bg() : back);
            put_label(screen, at.x + 4, at.y, c.label, fg, back, accel);
            break;
        }

        case Control::Kind::Button: {
            Label l = parse(c.label);
            // Yellow cannot be read on the light focus of a warning.
            draw_button(screen, t, at.x, at.y, l.text,
                        { .is_default = c.is_default, .focused = focused, .hovered = hovered, .disabled = c.disabled },
                        l.accel, focused && warning ? t.focus_fg() : t.match_fg);
            break;
        }

        case Control::Kind::Edit:
            draw_text_edit(screen, t, at, c.edit, c.scroll,
                           { .focused = focused, .hovered = hovered, .disabled = c.disabled, .cursor_on = cursor_on });
            break;

        case Control::Kind::Hotkey: {
            uint32_t ffg = c.checked ? t.match_fg : (focused ? t.focus_fg() : field_fg);
            uint32_t bg = focused && !c.checked ? t.focus_bg() : field_bg;
            screen.fill(at, U' ', ffg, bg);
            screen.put(at.x, at.y, c.checked ? L"Press the new hotkey... (Esc: the old one)"
                                             : hotkey_text(c.hotkey) + L"   (Enter or click: another one)", ffg, bg, at.w);
            break;
        }

        case Control::Kind::Combo: {
            Cells field{ at.x, at.y, at.w - 1, 1 };
            uint32_t ffg = focused ? t.focus_fg() : field_fg, bg = focused ? t.focus_bg() : field_bg;
            screen.fill(field, U' ', ffg, bg);
            int item = c.list.current_item();
            if (c.list.is_open() && !c.list.find_text().empty()) {
                int x = screen.put(field.x, field.y, c.list.find_text(), t.match_fg, bg, field.w - 1);
                if (cursor_on) screen.cursor(x, field.y);
            } else if (item >= 0 && item < static_cast<int>(c.list.items.size())) {
                screen.put(field.x, field.y, c.list.items[item], ffg, bg, field.w);
            }
            screen.put_char(field.right(), at.y, U'\u2193', focused ? t.match_fg : fg, back);
            break;
        }

        case Control::Kind::Number: {
            Cells field = at.inset(2, 0); // "- 18 +"
            uint32_t ffg = focused ? t.focus_fg() : field_fg, bg = focused ? t.focus_bg() : field_bg;
            screen.fill(field, U' ', ffg, bg);
            put_aligned(screen, field, std::to_wstring(c.value), Align::Center, ffg, bg);
            screen.put_char(at.x, at.y, U'-', c.value > c.min_v ? accel : t.item_dim_fg, mouse_at_.x == at.x ? back : t.bg);
            screen.put_char(at.right() - 1, at.y, U'+', c.value < c.max_v ? accel : t.item_dim_fg, mouse_at_.x == at.right() - 1 ? back : t.bg);
            break;
        }

        case Control::Kind::Progress:
            draw_progress(screen, t, at, c.percent);
            break;
    }
}

// ---- What controls do

void Form::changed(Control& c) {
    if (on_change) on_change(c);
}

void Form::open_list(Control& c) {
    c.list.show();
    if (c.list.is_open()) open_list_ = &c;
}

void Form::list_result(DropList::Result result) {
    if (result == DropList::Result::None || !open_list_) return;
    Control& c = *open_list_;
    if (!c.list.is_open()) open_list_ = nullptr;
    changed(c);
}

void Form::step_number(Control& c, int dir) {
    int old = std::exchange(c.value, std::clamp(c.value + dir * c.step, c.min_v, c.max_v));
    if (c.value != old) changed(c);
}

bool Form::waits_for_hotkey() {
    const Control* c = focused();
    return c && c->kind == Control::Kind::Hotkey && c->checked;
}

void Form::activate(int index) {
    Control& c = controls_[index];
    switch (c.kind) {
        case Control::Kind::Check:
            c.checked = !c.checked;
            changed(c);
            break;
        case Control::Kind::Hotkey:
            c.checked = !c.checked;
            break;
        case Control::Kind::Radio:
            if (c.checked) break;
            choose_radio(c);
            changed(c);
            break;
        case Control::Kind::Combo:
            open_list(c);
            break;
        case Control::Kind::Number:
            step_number(c, 1);
            break;
        case Control::Kind::Button:
            if (on_button) on_button(c);
            break;
        default:
            break;
    }
}

// ---- Keys

// To the nearest control in that direction; after the last row, on to the first one.
void Form::focus_by_arrow(WPARAM vk) {
    bool vertical = vk == VK_UP || vk == VK_DOWN;
    int dir = (vk == VK_DOWN || vk == VK_RIGHT) ? 1 : -1;
    Cells from = controls_[focus_].at;
    auto search = [&](int from_y) {
        int best = -1, best_score = 1 << 30;
        for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
            const Control& c = controls_[i];
            if (i == focus_ || !c.takes_focus()) continue;
            int along = vertical ? (c.at.y - from_y) * dir : (c.at.x - from.x) * dir;
            if (along <= 0 || (!vertical && c.at.y != from.y)) continue;
            int beside = vertical ? std::max({ 0, c.at.x - from.x, from.x - c.at.right() + 1 }) : 0;
            int score = along * 1000 + beside;
            if (score < best_score) {
                best_score = score;
                best = i;
            }
        }
        return best;
    };
    int to = search(from.y);
    if (to < 0 && vertical) to = search(dir > 0 ? -1 : 1 << 12);
    if (to < 0 && !vertical) { // around the row
        for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
            const Control& c = controls_[i];
            if (c.takes_focus() && c.at.y == from.y && (to < 0 || (c.at.x - controls_[to].at.x) * dir < 0)) to = i;
        }
    }
    if (to >= 0) focus_ = to;
}

bool Form::key(WPARAM vk, bool ctrl, bool alt, bool shift, bool repeat, HWND owner) {
    press_at_ = { -1, -1 };
    if (open_list_) {
        bool closes = vk == VK_RETURN || vk == VK_ESCAPE || vk == VK_TAB || vk == VK_F4;
        if (repeat && closes) return false;
        auto result = open_list_->list.key(vk, alt);
        list_result(result);
        if (result == DropList::Result::None) return true;
        if (vk != VK_TAB) return false; // it takes the item and moves on
    }
    if (waits_for_hotkey()) {
        Control* c = focused();
        if (repeat) return false;
        if (vk == VK_ESCAPE) {
            c->checked = false;
        } else if (hotkey_from_key(vk, alt, c->hotkey)) {
            c->checked = false;
            changed(*c);
        }
        return false;
    }
    if (vk == VK_ESCAPE) {
        if (!repeat && on_cancel) on_cancel();
        return false;
    }
    Control* c = focused();
    if (!c) return false;
    using Kind = Control::Kind;

    if (c->kind == Kind::Edit && !alt) {
        std::wstring old = c->edit.text;
        if (c->edit.key(vk, ctrl, shift, owner)) {
            if (c->edit.text != old) changed(*c);
            return false;
        }
    }
    bool opens = c->kind == Kind::Combo &&
                 (vk == VK_F4 || ((vk == VK_DOWN || vk == VK_UP) && (ctrl || alt))); // Ctrl+Down in Far, Alt+Down in Windows
    if (opens) {
        if (!repeat) open_list(*c);
        return false;
    }

    auto focus_default = [&] {
        for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
            if (controls_[i].is_default && controls_[i].takes_focus()) focus_ = i;
        }
    };
    switch (vk) {
        case VK_TAB: {
            std::vector<FocusItem> items;
            for (const Control& o : controls_) {
                items.push_back({ .group = o.kind == Kind::Radio ? o.group : 0, .selected = o.checked,
                                  .disabled = !o.takes_focus() });
            }
            focus_ = focus_next(items, focus_, shift ? -1 : 1, true);
            return false;
        }
        case VK_UP:
        case VK_DOWN:
            focus_by_arrow(vk);
            return false;
        case VK_LEFT:
        case VK_RIGHT: {
            int dir = vk == VK_LEFT ? -1 : 1;
            if (c->kind == Kind::Number) {
                step_number(*c, dir);
            } else if (c->kind == Kind::Combo) {
                c->list.step(dir);
                changed(*c);
            } else {
                focus_by_arrow(vk);
            }
            return false;
        }
        case VK_HOME:
            focus_ = -1; // the first one
            return false;
        case VK_END:
        case VK_NEXT:
            focus_default();
            return false;
        case VK_RETURN:
            if (repeat) return false; // the Enter that opened this form must not answer it
            if (c->kind == Kind::Button || c->kind == Kind::Hotkey) {
                activate(focus_);
            } else {
                for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
                    if (controls_[i].is_default && controls_[i].takes_focus()) {
                        activate(i);
                        break;
                    }
                }
            }
            return false;
        case VK_SPACE:
            if (c->kind == Kind::Edit) return true;
            if (!repeat) activate(focus_);
            return false;
    }

    bool typing = c->kind == Kind::Edit && !alt;
    if (typing || ctrl || repeat) return typing;
    for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
        const Control& o = controls_[i];
        if (o.disabled || o.kind == Kind::Text || o.kind == Kind::Line || o.kind == Kind::Hotkey) continue;
        if (o.letter != vk && accel_letter(o.label) != vk) continue;
        if (o.kind == Kind::Label) { // for the control after it
            if (i + 1 < static_cast<int>(controls_.size()) && controls_[i + 1].takes_focus()) focus_ = i + 1;
        } else {
            focus_ = i;
            activate(i);
        }
        return false;
    }
    return false;
}

void Form::type(wchar_t ch) {
    if (open_list_) {
        list_result(open_list_->list.type(ch));
        return;
    }
    Control* c = focused();
    if (!c || c->kind != Control::Kind::Edit || ch < 32 || ch == 127) return;
    c->edit.insert(std::wstring_view(&ch, 1));
    changed(*c);
}

// ---- Mouse

size_t Form::text_index(const Control& c, int x) const {
    return text_edit_index_at(on_screen(c), c.edit, c.scroll, x);
}

void Form::stop_waiting(int except) {
    for (int i = 0; i < static_cast<int>(controls_.size()); ++i) {
        Control& c = controls_[i];
        if (c.kind != Control::Kind::Hotkey || !c.checked || i == except) continue;
        c.checked = false;
    }
}

void Form::press(int x, int y, bool shift, DWORD time) {
    TextEditMouse last = std::exchange(edit_mouse_, {});
    pressed_ = -1;
    held_dir_ = 0;
    pressed_row_ = pressed_close_ = false;
    held_part_ = ScrollBar::Part::None;
    press_at_ = { x, y };
    if (close_area().contains(x, y)) {
        pressed_close_ = true;
        return;
    }
    if (open_list_) {
        DropList& list = open_list_->list;
        float fx = x + 0.5f, fy = y + 0.5f;
        held_part_ = list.bar.part_at(fx, fy);
        if (held_part_ != ScrollBar::Part::None) {
            grab_ = fy - list.bar.thumb.y;
            list.scroll_to(list.bar.step(held_part_));
        } else if (list.list_rect.contains(fx, fy)) {
            pressed_row_ = true; // chosen on release
            list.hover(fx, fy);
        } else {
            list_result(list.cancel());
        }
        return;
    }
    int at = control_at(x, y);
    stop_waiting(at);
    if (at < 0) return;
    focus_ = pressed_ = at;
    Control& c = controls_[at];
    Cells rc = on_screen(c);
    if (c.kind == Control::Kind::Edit) {
        edit_mouse_ = last;
        edit_mouse_.press(c.edit, text_index(c, x), shift, time);
    } else if (c.kind == Control::Kind::Number) {
        held_dir_ = x == rc.x ? -1 : (x == rc.right() - 1 ? 1 : 0);
        if (held_dir_ != 0) step_number(c, held_dir_);
    } else if (c.kind != Control::Kind::Button) { // a button acts on release
        activate(at);
    }
}

void Form::move(int x, int y, bool down) {
    bool same_row = std::exchange(mouse_at_, POINT{ x, y }).y == y;
    if (!down) {
        held_dir_ = 0;
        pressed_ = -1;
        edit_mouse_.selecting = pressed_row_ = false;
        held_part_ = ScrollBar::Part::None;
        press_at_ = { -1, -1 };
    }
    if (open_list_) {
        DropList& list = open_list_->list;
        float fx = x + 0.5f, fy = y + 0.5f;
        if (held_part_ == ScrollBar::Part::None) list.hover(fx, fy);
        else if (held_part_ == ScrollBar::Part::Thumb && !same_row) list.scroll_to(list.bar.top_at(fy - grab_));
    } else if (edit_mouse_.selecting && pressed_ >= 0) {
        Control& c = controls_[pressed_];
        edit_mouse_.drag(c.edit, text_index(c, x));
    }
}

void Form::release(int x, int y) {
    held_dir_ = 0;
    edit_mouse_.selecting = false;
    press_at_ = { -1, -1 };
    held_part_ = ScrollBar::Part::None;
    int was = std::exchange(pressed_, -1);
    if (std::exchange(pressed_close_, false)) {
        if (close_area().contains(x, y) && on_cancel) on_cancel();
        return;
    }
    if (std::exchange(pressed_row_, false) && open_list_) {
        DropList& list = open_list_->list;
        if (list.row_at(x + 0.5f, y + 0.5f) < 0) return;
        list.hover(x + 0.5f, y + 0.5f);
        list_result(list.choose());
        return;
    }
    if (was >= 0 && controls_[was].kind == Control::Kind::Button && on_screen(controls_[was]).contains(x, y)) activate(was);
}

void Form::hold() {
    if (held_dir_ != 0 && pressed_ >= 0) {
        step_number(controls_[pressed_], held_dir_);
    } else if (open_list_ && held_part_ != ScrollBar::Part::None && held_part_ != ScrollBar::Part::Thumb) {
        DropList& list = open_list_->list;
        if (list.bar.part_at(mouse_at_.x + 0.5f, mouse_at_.y + 0.5f) == held_part_) list.scroll_to(list.bar.step(held_part_));
    }
}

void Form::wheel(int delta) {
    if (open_list_) open_list_->list.scroll_to(open_list_->list.scroll_top() + (delta < 0 ? 3 : -3));
}

void Form::focus_lost() {
    if (open_list_) list_result(open_list_->list.cancel());
    release(-1, -1);
    mouse_at_ = { -1, -1 };
}

// ---- In a window

void add_form_input(Window& win, WindowEvents& ev, std::function<Form*()> top,
                    std::function<bool(WPARAM, bool, bool)> before) {
    enum class CharFor { Window, Form, Nobody };
    auto char_for = std::make_shared<CharFor>(CharFor::Window);

    ev.on_keydown = [&win, top, before = std::move(before), char_for,
                     next = std::move(ev.on_keydown)](WPARAM vk, bool alt, bool repeat) {
        *char_for = CharFor::Nobody;
        Form* form = top();
        if (!form || !form->waits_for_hotkey()) {
            if (before && before(vk, alt, repeat)) return;
            form = top();
        }
        if (!form) {
            *char_for = CharFor::Window;
            if (next) next(vk, alt, repeat);
            return;
        }
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        // AltGr is Ctrl with Alt: it types characters, and is neither of them.
        bool alt_gr = ctrl && (GetKeyState(VK_MENU) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (form->key(vk, ctrl && !alt_gr, alt && !alt_gr, shift, repeat, win.hwnd())) *char_for = CharFor::Form;
        win.invalidate();
    };
    ev.on_char = [&win, top, char_for, next = std::move(ev.on_char)](wchar_t ch) {
        Form* form = top();
        if (form && *char_for == CharFor::Form) {
            form->type(ch);
            win.invalidate();
        } else if (!form && *char_for == CharFor::Window && next) {
            next(ch);
        }
    };
    ev.on_mouse_down = [&win, top, next = std::move(ev.on_mouse_down)](int x, int y, bool right, bool ctrl) {
        Form* form = top();
        if (!form) {
            if (next) next(x, y, right, ctrl);
        } else if (!right) {
            form->press(x, y, (GetKeyState(VK_SHIFT) & 0x8000) != 0, static_cast<DWORD>(GetMessageTime()));
            win.invalidate();
        }
    };
    ev.on_mouse_move = [&win, top, next = std::move(ev.on_mouse_move)](int x, int y) {
        Form* form = top();
        if (!form) {
            if (next) next(x, y);
            return;
        }
        form->move(x, y, win.is_mouse_down());
        win.invalidate();
    };
    ev.on_mouse_leave = [&win, top, next = std::move(ev.on_mouse_leave)]() {
        Form* form = top();
        if (!form) {
            if (next) next();
            return;
        }
        if (!win.is_mouse_down()) form->move(-1, -1, false);
        win.invalidate();
    };
    ev.on_mouse_up = [&win, top, next = std::move(ev.on_mouse_up)](int x, int y) {
        Form* form = top();
        if (!form) {
            if (next) next(x, y);
            return;
        }
        form->release(x, y);
        win.invalidate();
    };
    ev.on_mouse_hold = [&win, top, next = std::move(ev.on_mouse_hold)](int x, int y) {
        Form* form = top();
        if (!form) {
            if (next) next(x, y);
            return;
        }
        form->hold();
        win.invalidate();
    };
    ev.on_wheel = [&win, top, next = std::move(ev.on_wheel)](int delta) {
        Form* form = top();
        if (!form) {
            if (next) next(delta);
            return;
        }
        form->wheel(delta);
        win.invalidate();
    };
}

// ---- Questions

void build_question(Form& form, const Question& q, int window_cols) {
    form.clear();
    form.title = q.title;
    form.warning = q.warning;
    const bool several = q.text.find(L'\n') != std::wstring::npos;
    const int  room = std::max(16, window_cols - kDialogExtraCols - kPadX * 2);
    const auto lines = wrap_text(q.text, std::min(room, several ? 66 : 56));

    form.min_cols = std::min(room, q.has_input ? 50 : 30);
    int y = 0;
    std::vector<Control*> text;
    for (const auto& line : lines) text.push_back(&form.text(0, y++, line));
    Control* input = nullptr;
    if (q.has_input) {
        input = &form.edit(Question::kInput, 0, y++, 1, {});
        input->edit = q.input;
    }
    form.line(y++);
    Control& ok = form.button(Question::kOk, y, q.ok, !q.cancel_is_default);
    if (q.letters && !q.has_input) ok.letter = L'Y';
    if (!q.cancel.empty()) {
        Control& cancel = form.button(Question::kCancel, y, q.cancel, q.cancel_is_default);
        if (q.letters && !q.has_input) cancel.letter = L'N';
    }
    const int w = form.size().w - kPadX * 2;
    if (input) input->at.w = w;
    else if (text.size() == 1) text[0]->at.x = (w - text[0]->at.w) / 2;
    form.set_focus(q.has_input ? Question::kInput : (q.cancel_is_default ? Question::kCancel : Question::kOk));
}

} // namespace farui

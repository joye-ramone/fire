#include "farui/scroll_bar.h"
#include "farui/window.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace farui {

ScrollBar::Part ScrollBar::part_at(float x, float y) const {
    if (area.empty() || !area.contains(x, y)) return Part::None;
    if (y < track.top()) return Part::Up;
    if (y >= track.bottom()) return Part::Down;
    if (y < thumb.top()) return Part::PageUp;
    if (y >= thumb.bottom()) return Part::PageDown;
    return Part::Thumb;
}

int ScrollBar::clamp_top(int new_top) const {
    return std::clamp(new_top, 0, std::max(0, total - visible));
}

int ScrollBar::step(Part part) const {
    int page = std::max(1, visible - 1);
    switch (part) {
        case Part::Up:       return clamp_top(top - 1);
        case Part::Down:     return clamp_top(top + 1);
        case Part::PageUp:   return clamp_top(top - page);
        case Part::PageDown: return clamp_top(top + page);
        default:             return top;
    }
}

int ScrollBar::top_at(float thumb_y) const {
    float way = track.h - thumb.h;
    if (way <= 0.0f) return top;
    return clamp_top(static_cast<int>(std::round((thumb_y - track.y) / way * static_cast<float>(total - visible))));
}

void add_scrollbar_mouse(Window& win, WindowEvents& ev, ScrollBar& bar, std::function<void(int)> set_top) {
    struct Held {
        ScrollBar::Part part = ScrollBar::Part::None; // what the mouse was pressed on
        float           grab = 0.0f;                  // how far below the thumb's upper end
        int             row = 0;                      // where the mouse was
    };
    auto held = std::make_shared<Held>();

    auto go_to = [&bar, set_top = std::move(set_top)](int top) {
        top = bar.clamp_top(top);
        if (top == bar.top) return;
        bar.top = top; // the next paint sets the rest
        set_top(top);
    };
    auto step = [&bar, go_to](ScrollBar::Part part) { go_to(bar.step(part)); };

    ev.on_mouse_down = [&bar, held, step, next = std::move(ev.on_mouse_down)](int x, int y, bool right, bool ctrl) {
        float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f; // the middle of the cell
        auto part = bar.part_at(fx, fy);
        if (!right) held->part = part;
        if (part == ScrollBar::Part::None) {
            if (next) next(x, y, right, ctrl);
        } else if (!right) {
            held->grab = fy - bar.thumb.y;
            held->row = y;
            step(part);
        }
    };
    ev.on_mouse_move = [&win, &bar, held, go_to, next = std::move(ev.on_mouse_move)](int x, int y) {
        if (!win.is_mouse_down() || bar.area.empty()) held->part = ScrollBar::Part::None;
        if (held->part == ScrollBar::Part::None) {
            if (next) next(x, y);
        } else if (held->part == ScrollBar::Part::Thumb && std::exchange(held->row, y) != y) {
            go_to(bar.top_at(static_cast<float>(y) + 0.5f - held->grab));
        }
    };
    ev.on_mouse_up = [held, next = std::move(ev.on_mouse_up)](int x, int y) {
        if (std::exchange(held->part, ScrollBar::Part::None) == ScrollBar::Part::None && next) next(x, y);
    };
    ev.on_mouse_hold = [&bar, held, step, next = std::move(ev.on_mouse_hold)](int x, int y) {
        if (held->part == ScrollBar::Part::None) {
            if (next) next(x, y);
        } else if (bar.part_at(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) == held->part) {
            step(held->part); // paging ends when the thumb has come to the mouse
        }
    };
}

} // namespace farui

#pragma once

#include "farui/rect.h"
#include <functional>

namespace farui {

class Window;
struct WindowEvents;

// Where draw_scroll_bar drew a scrollbar, in cells. Empty when everything fits.
struct ScrollBar {
    Rect area{};
    Rect track{};
    Rect thumb{};
    int  total = 0;
    int  visible = 0;
    int  top = 0;

    enum class Part { None, Up, Down, PageUp, PageDown, Thumb };
    Part part_at(float x, float y) const;
    int  clamp_top(int new_top) const;
    // The first row after a press on part. On the track it is a page, and one row stays in view.
    int  step(Part part) const;
    // The first row when the thumb's upper end is dragged to thumb_y.
    int  top_at(float thumb_y) const;
};

// Gives a window's scrollbar the mouse: its arrows move by a row, the track by a page, both again
// while held down, and the thumb is dragged. Other mouse events go on to the handlers ev has now,
// so call it when they are set. set_top gets the new first row. bar is what the last paint returned.
void add_scrollbar_mouse(Window& win, WindowEvents& ev, ScrollBar& bar, std::function<void(int)> set_top);

} // namespace farui

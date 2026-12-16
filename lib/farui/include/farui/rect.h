#pragma once

#include <d2d1.h>
#include <algorithm>
#include <cmath>

namespace farui {

// Zero-allocation pixel-snapped rectangle slicer for Far-style TUI layouts.
struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    float left()   const { return x; }
    float top()    const { return y; }
    float right()  const { return x + w; }
    float bottom() const { return y + h; }
    bool  empty()  const { return w <= 0.0f || h <= 0.0f; }

    bool contains(float px, float py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }

    D2D1_RECT_F to_d2d() const {
        return D2D1::RectF(x, y, x + w, y + h);
    }

    Rect inset(float dx, float dy) const {
        return { x + dx, y + dy, std::max(0.0f, w - dx * 2.0f), std::max(0.0f, h - dy * 2.0f) };
    }
    Rect inset(float d) const { return inset(d, d); }

    // Slices `amount` pixels off an edge and shrinks `*this` in place.
    Rect split_top(float amount, float gap = 0.0f) {
        float take = std::min(amount, h);
        Rect out{ x, y, w, take };
        float adv = std::min(h, take + gap);
        y += adv;
        h -= adv;
        return out;
    }

    Rect split_bottom(float amount, float gap = 0.0f) {
        float take = std::min(amount, h);
        Rect out{ x, y + h - take, w, take };
        h = std::max(0.0f, h - take - gap);
        return out;
    }

    Rect split_left(float amount, float gap = 0.0f) {
        float take = std::min(amount, w);
        Rect out{ x, y, take, h };
        float adv = std::min(w, take + gap);
        x += adv;
        w -= adv;
        return out;
    }

    Rect split_right(float amount, float gap = 0.0f) {
        float take = std::min(amount, w);
        Rect out{ x + w - take, y, take, h };
        w = std::max(0.0f, w - take - gap);
        return out;
    }
};

} // namespace farui

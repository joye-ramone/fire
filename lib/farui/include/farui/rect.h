#pragma once

#include <d2d1.h>

namespace farui {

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
};

} // namespace farui

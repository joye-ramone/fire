#pragma once

namespace farui {

// What makes a window look like an old monitor. All from 0 (nothing) to 1.
struct Effects {
    // A window with only these still draws only when something in it changes.
    float scanlines = 0.0f; // darker lines between the lines of the picture
    float glow = 0.0f;      // light around what is bright
    float corners = 0.0f;   // darker corners
    float curve = 0.0f;     // curved glass; the mouse follows it
    float stripes = 0.0f;   // red, green and blue stripes
    float fringes = 0.0f;   // red and blue come apart toward the sides
    float shine = 0.0f;     // polished glass: light falls on it from above
    float frost = 0.0f;     // ice that grows from the edges
    float cracks = 0.0f;    // broken glass; Window::break_glass says where
    float shade = 0.0f;     // a soft shadow under dialogs and lists, instead of Far's flat one
    float bloom = 0.0f;     // the drawn lines are lit like neon, in their own color; not the text

    // With these it draws all the time while it is shown.
    float flicker = 0.0f;
    float band = 0.0f;      // a lighter band that moves down
    float noise = 0.0f;
    float wobble = 0.0f;    // the lines move sideways
    float flames = 0.0f;    // the frames and the other lines of box characters burn

    // With these it draws for a moment longer.
    float afterglow = 0.0f; // what was there fades out
    float switch_on = 0.0f; // the picture opens from a line when the window is shown; 1 takes a second
    float glint = 0.0f;     // light runs over what gets the focus
    float mouse_light = 0.0f; // the mouse is a lamp: lines and glass shine near it
    float ripple = 0.0f;    // a wave runs from where the mouse is pressed
    float trail = 0.0f;     // light stays behind the mouse
    float tilt = 0.0f;      // the picture leans to the mouse, like a card; the mouse follows it
    float lens = 0.0f;      // larger under the mouse
    float glide = 0.0f;     // the focus slides to its next place

    bool moving() const { return flicker > 0.0f || band > 0.0f || noise > 0.0f || wobble > 0.0f || flames > 0.0f; }
    bool follow_mouse() const { return mouse_light > 0.0f || trail > 0.0f || tilt > 0.0f || lens > 0.0f; }
    bool any() const {
        return moving() || scanlines > 0.0f || glow > 0.0f || corners > 0.0f || curve > 0.0f || stripes > 0.0f ||
               fringes > 0.0f || shine > 0.0f || frost > 0.0f || cracks > 0.0f || shade > 0.0f || bloom > 0.0f ||
               glint > 0.0f || follow_mouse() || ripple > 0.0f || glide > 0.0f || afterglow > 0.0f || switch_on > 0.0f;
    }
    bool operator==(const Effects&) const = default;

    static Effects crt() { return { .scanlines = 0.35f, .glow = 0.5f, .corners = 0.35f }; }
};

} // namespace farui

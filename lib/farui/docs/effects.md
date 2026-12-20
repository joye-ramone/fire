# Effects

farui can show a window through shaders: an old monitor, neon frames, flames, broken glass, light at
the mouse. Nothing is drawn differently for that. The window draws its characters as always, and the
effects work on the finished picture.

![Neon frames in the four themes](neon.png)

## Use them

Effects are a part of the theme. Every one is a strength from 0 (off) to 1:

```cpp
farui::Theme theme = farui::Theme::far_navy();
theme.effects = { .glow = 0.3f, .shade = 0.8f, .bloom = 0.8f };
window.set_theme(theme);
```

`Effects{}` switches them off, and the window is then drawn without Direct3D, as before.
`Effects::crt()` is a quiet old monitor.

- [examples/effects.cpp](../examples/effects.cpp) is a whole small program with six looks.
- [examples/controls.cpp](../examples/controls.cpp) has every effect: F4 sets the strengths, Shift+F6
  goes to the next look, F6 switches them on and off, F2 changes the colors.

```powershell
cmake -S . -B build -DFARUI_BUILD_EXAMPLES=ON
cmake --build build --target farui_effects farui_controls
```

Two effects can be played again: `Window::switch_on()`, and `Window::break_glass(x, y)`, where x and
y are parts of the window from 0 to 1.

## All of them

**Still.** The window draws again only when something in it changes.

| Field | What it does |
|---|---|
| `scanlines` | darker lines between the lines of the picture |
| `glow` | light around what is bright, also the text |
| `corners` | darker corners |
| `curve` | curved glass |
| `stripes` | red, green and blue stripes |
| `fringes` | red and blue come apart toward the sides |
| `shine` | polished glass with a cut edge |
| `frost` | ice that grows from the edges |
| `cracks` | broken glass; the cracks run for 0.3 s and then stand still |
| `shade` | a soft shadow under dialogs and lists, instead of Far's flat one |
| `bloom` | the frames and separators are lit like neon, in their own color; not the text |

**Moving.** The window draws about 60 times a second at most while it is shown.

| Field | What it does |
|---|---|
| `flicker`, `band`, `noise`, `wobble` | a monitor that is not well |
| `flames` | the frames and separators burn |

**For a moment.** It draws until they have ended, or until the light has come to the mouse.

| Field | What it does |
|---|---|
| `afterglow` | what was there fades out |
| `switch_on` | the picture opens from a line |
| `glint` | light runs over what gets the focus |
| `glide` | the focus slides to its next place |
| `ripple` | a wave runs from where the mouse is pressed |
| `mouse_light` | lines and glass shine near the mouse, and shadows fall away from it |
| `trail` | light stays behind the mouse |
| `tilt` | the picture leans to the mouse, like a card |
| `lens` | larger under the mouse |

For daily use, `shade`, `glint`, `glide` and a weak `bloom` or `ripple` (about 0.3) are quiet enough.
`cracks`, strong `frost`, `tilt` and `lens` are for show: they make text harder to read or to hit.

![Polished, frozen, smashed, and all at once](glass.png)

![A wave, a trail and the gliding focus; tilt; the lens; the dialog with every strength](mouse.png)

## Good to know

- **Without Direct3D 11** the window has no effects and Far's flat shadow. Nothing has to be checked.
- **The mouse** follows `curve` and `tilt`: a click lands on what is seen. It does not follow
  `cracks`, `ripple` and `lens`, which move the picture by a few pixels.
- **Flicker** is slow and weak on purpose. Strong flashing is dangerous for some people.
- **The build** needs `fxc` from the Windows SDK. The shaders become arrays in headers.

## How it works

```
Screen of characters ── Direct2D ──> picture ─┬─> glow, flames, bloom ──┐
                     └─ lines only ─> mask ───┘                         ├─> screen shader ──> window
focus, dialogs, mouse ────────────────────────────> Moment ─────────────┘
```

| File | What is in it |
|---|---|
| `include/farui/effects.h` | `Effects`, the strengths |
| `src/crt.hlsl` | all the shaders; `screen` puts everything together |
| `src/crt_screen.h`, `.cpp` | `CrtScreen` runs the shaders; `Moment` says where things are now |
| `src/canvas.cpp` | draws the picture and the mask, and moves the `Moment` on with the time |

The **mask** has the box characters in white on black. That is how flames and bloom find the lines
and leave the text alone.

## Add another one

1. Give it a field in `Effects`, and add it to `any()`. If it never stands still, add it to `moving()`
   too; if it follows the mouse, to `follow_mouse()`.
2. Add its value at the end of the `Crt` constants in `crt.hlsl` and of `Constants` in
   `crt_screen.cpp`, in the same order. The size must stay a multiple of 16; a `static_assert` has it.
3. Set the value in `CrtScreen::draw`, and use it in `screen` in `crt.hlsl`. With a strength of 0 the
   picture must stay exactly as it was. If it moves the picture, add it to the condition before
   `source.Load`.
4. If it needs the lines, add it to `Canvas::needs_lines()`. If it plays for a moment, start and end
   it in `Canvas::next_frame()`, so that the window comes to rest.
5. Add it to `kParts` in `examples/controls.cpp`, in its group, and look at it there.

## Use them without farui

`effects.h`, `crt.hlsl`, `crt_screen.h` and `crt_screen.cpp` need nothing else from farui. Another
program that draws with Direct2D, a terminal for example, can take them, with the shader commands
from `CMakeLists.txt`:

```cpp
auto screen = farui::CrtScreen::create(hwnd, width, height);
if (!screen) return false; // no Direct3D: draw on the window as before

// Draws on one of the textures with Direct2D.
auto draw_on = [&](Microsoft::WRL::ComPtr<IDXGISurface> surface, auto&& draw) {
    auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> target;
    if (!surface || FAILED(d2d->CreateDxgiSurfaceRenderTarget(surface.Get(), props, target.GetAddressOf()))) return false;
    target->BeginDraw();
    draw(target.Get());
    return SUCCEEDED(target->EndDraw());
};

farui::Effects effects{ .glow = 0.3f, .bloom = 0.8f };
if (!draw_on(screen->picture(), draw_text_and_lines)) return false;
if (!draw_on(screen->lines(), draw_lines_in_white)) return false; // only for flames, bloom and mouse_light

farui::Moment now;   // the time, the mouse, the focus, what is raised; all in pixels of the window
now.time = seconds;
screen->draw(effects, cell_height * 0.16f, scanline_height, cell_height * 1.5f, now);
return screen->show(); // false: the device is lost, make a new CrtScreen
```

The program does the rest itself: a timer while `effects.moving()`, `resize()` when the window
changes, and `seen_px()` for the mouse with `curve` and `tilt`.

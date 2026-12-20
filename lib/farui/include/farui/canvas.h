#pragma once

#include "farui/rect.h"
#include "farui/screen.h"
#include "farui/scroll_bar.h"
#include "farui/theme.h"
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace farui {

class CrtScreen;
struct Box;
struct Moment;

// One character of a Screen, in pixels.
struct CellSize {
    int w = 0;
    int h = 0;
    bool operator==(const CellSize&) const = default;
};

struct IconPixels {
    int                  width = 0;
    int                  height = 0;
    std::vector<uint8_t> bgra; // premultiplied BGRA32
};

// Shows a Screen in a window with Direct2D and DirectWrite, and the theme's effects with Direct3D.
class Canvas {
public:
    Canvas();
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool init_factories();
    bool ensure_target(HWND hwnd, const Theme& theme, float dpi_scale);
    void resize(int width, int height);
    void release();

    bool begin_draw(uint32_t clear_rgb);
    bool end_draw(); // false: nothing is shown as the device was lost, so draw again

    // The moving effects. After end_draw and after each next_frame: whether there is more to see.
    bool wants_frame() const;
    bool next_frame(); // the same picture a moment later; false: as with end_draw
    void switch_on() { switching_on_ = true; } // with the next picture
    void break_glass(float x, float y); // the same; x and y are parts of the window

    void ripple_at(POINT px);
    // For all that follows the mouse: the pixel the mouse is at, or that it has left.
    void point_at(POINT px);
    void point_away() { pointed_ = false; }

    bool has_effects() const { return crt_ != nullptr; } // what the theme has, as far as it can be drawn

    POINT under_glass(POINT px) const; // the pixel that the curved glass shows there

    // Cached solid color brush (returns reusable brush for any RGB hex)
    ID2D1SolidColorBrush* brush(uint32_t rgb, float alpha = 1.0f);
    float                 dpi_scale() const { return dpi_scale_; }
    const Theme&          theme() const { return theme_; }

    // Where the drawing starts in the window, in pixels.
    void set_origin(int x, int y);

    // A text screen, and the size of its characters.
    CellSize cell_size();
    void     draw_screen(const Screen& screen);
    // For debugging: the borders of all cells, and stronger ones at every tenth.
    void     draw_cell_grid(int cols, int rows, uint32_t rgb);

    // A picture over the screen. The last one is kept: icon_id changes when its pixels do.
    void draw_icon(const Rect& r, const IconPixels* pixels, uint64_t icon_id);

    static D2D1_COLOR_F color_from_rgb(uint32_t rgb, float alpha = 1.0f);

private:
    void release_target(); // all but the effects
    bool show_picture(bool changed);
    void draw_burning_lines();
    bool needs_lines() const {
        const Effects& e = theme_.effects;
        return e.flames > 0.0f || e.bloom > 0.0f || e.mouse_light > 0.0f;
    }
    bool lamp_settled() const;
    Box  cell_box(const Cells& c) const;
    void place(Moment& m) const; // the boxes and the focus, in pixels
    void follow_mouse(Moment& m, double passed);
    bool draw_cell_shape(char32_t ch, int x, int y, uint32_t rgb);

    Microsoft::WRL::ComPtr<ID2D1Factory>          d2d_factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwrite_factory_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget>     rt_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> window_rt_; // the same, without effects
    std::unique_ptr<CrtScreen>                    crt_;       // with effects, what rt_ draws on
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     font_cells_; // made by cell_size()
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  dyn_brush_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap>           icon_bmp_;
    uint64_t                                      icon_bmp_id_ = 0;

    struct LineCell {
        char32_t ch;
        int      x, y;
    };
    std::vector<LineCell> burning_; // the lines of the last screen, what it had raised, and where it starts
    std::vector<Cells>    raised_;
    Cells                 focus_{};
    POINT                 origin_{};

    Theme    theme_;
    bool     switching_on_ = false;
    double   switched_on_ = -1.0; // when, in seconds; and so on
    bool     glinting_ = false;
    double   glint_ = -1.0;
    Cells    came_from_{}; // where the focus was
    double   glide_ = -1.0;
    struct Wave {
        float  x, y;
        double at;
    };
    std::vector<Wave>       waves_;
    std::vector<POINTFLOAT> tail_;
    bool     pointed_ = false; // the lamp goes after the mouse
    POINTFLOAT mouse_{}, lamp_{};
    float    lit_ = 0.0f;
    bool     breaking_ = false;
    double   broken_ = -1.0;
    POINTFLOAT hit_{ 0.7f, 0.36f };
    double   last_frame_ = 0.0;
    double   last_change_ = -100.0;
    float    dpi_scale_ = 1.0f;
    CellSize cell_{};
    float    cell_spacing_ = 0.0f; // between letters, so that each is cell_.w wide
    bool     cells_mono_ = false; // every letter of the font is one cell wide
};

} // namespace farui

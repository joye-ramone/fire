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
#include <vector>

namespace farui {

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

// Shows a Screen in a window with Direct2D and DirectWrite.
class Canvas {
public:
    Canvas() = default;
    ~Canvas() { release(); }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool init_factories();
    bool ensure_target(HWND hwnd, const Theme& theme, float dpi_scale);
    void resize(int width, int height);
    void release();

    bool begin_draw(uint32_t clear_rgb);
    void end_draw(); // automatically releases on D2DERR_RECREATE_TARGET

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
    bool draw_cell_shape(char32_t ch, int x, int y, uint32_t rgb);

    Microsoft::WRL::ComPtr<ID2D1Factory>          d2d_factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwrite_factory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     font_cells_; // made by cell_size()
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  dyn_brush_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap>           icon_bmp_;
    uint64_t                                      icon_bmp_id_ = 0;

    Theme    theme_;
    float    dpi_scale_ = 1.0f;
    CellSize cell_{};
    float    cell_spacing_ = 0.0f; // between letters, so that each is cell_.w wide
    bool     cells_mono_ = false; // every letter of the font is one cell wide
};

} // namespace farui

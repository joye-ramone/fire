#pragma once

#include "farui/rect.h"
#include "farui/theme.h"
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace farui {

enum class FontRole { Main, Small };
enum class Align    { Left, Center, Right };

struct IconPixels {
    int                  width = 0;
    int                  height = 0;
    std::vector<uint8_t> bgra; // premultiplied BGRA32
};

// Direct2D / DirectWrite Far-style rendering canvas bound to an HWND.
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
    IDWriteTextFormat*    font(FontRole role) const;
    IDWriteInlineObject*  ellipsis(FontRole role) const;
    float                 dpi_scale() const { return dpi_scale_; }
    const Theme&          theme() const { return theme_; }
    // Other colors for what is drawn next. The font must be the same: that takes ensure_target.
    void                  set_colors(const Theme& theme) { theme_ = theme; }

    // Primitives
    void fill_rect(const Rect& r, uint32_t rgb, float alpha = 1.0f);
    void stroke_rect(const Rect& r, uint32_t rgb, float thickness = 1.0f);
    void hline(float x1, float x2, float y, uint32_t rgb, float thickness = 1.0f);
    void vline(float x, float y1, float y2, uint32_t rgb, float thickness = 1.0f);

    // Text
    float measure_text_width(std::wstring_view text, FontRole role = FontRole::Small);
    void  text(const Rect& r, std::wstring_view str, uint32_t rgb,
               FontRole role = FontRole::Main, Align align = Align::Left, bool clip_ellipsis = false);
    void  text_highlighted(const Rect& r, std::wstring_view str,
                           std::span<const int> highlight_indices,
                           uint32_t base_rgb, uint32_t match_rgb,
                           FontRole role = FontRole::Main);
    void  text_prefix_accent(const Rect& r, std::wstring_view prefix, std::wstring_view rest,
                             uint32_t prefix_rgb, uint32_t rest_rgb, FontRole role = FontRole::Small,
                             int accel_idx = -1, uint32_t accel_rgb = 0xFF5555);

    // Far Manager signature primitives
    struct BoxMetrics {
        Rect inner;      // usable interior inside double-line border
        Rect close_rect; // hitbox of [×] close button if enabled
        float b1 = 0.0f;
        float b2 = 0.0f;
        float border_mid = 0.0f;
    };
    BoxMetrics double_box(const Rect& outer, std::wstring_view title,
                          std::wstring_view bottom_hints = {},
                          bool show_close_btn = false, bool close_hovered = false,
                          std::wstring_view left_badge = {});
    void single_box(const Rect& r, std::wstring_view title = {});
    void section_divider(float x1, float x2, float y, std::wstring_view title = {},
                         std::wstring_view left_badge = {});
    void progress_bar(const Rect& r, float percent_0_to_100, uint32_t fill_rgb, uint32_t border_rgb);
    void scrollbar(float center_x, float top_y, float bottom_y,
                   int total_items, int visible_items, int scroll_top);

    // Cached single-slot bitmap helper (e.g. 32x32 selected-item icon)
    void draw_icon(const Rect& r, const IconPixels* pixels, uint64_t icon_id);

    static D2D1_COLOR_F color_from_rgb(uint32_t rgb, float alpha = 1.0f);

private:
    Microsoft::WRL::ComPtr<ID2D1Factory>          d2d_factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwrite_factory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     font_main_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     font_small_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject>   ellipsis_main_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject>   ellipsis_small_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  dyn_brush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  accent_brush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  accent2_brush_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap>           icon_bmp_;
    uint64_t                                      icon_bmp_id_ = 0;

    Theme theme_;
    float dpi_scale_ = 1.0f;
};

} // namespace farui

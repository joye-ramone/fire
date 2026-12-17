#include "farui/canvas.h"

#include <algorithm>
#include <cmath>

namespace farui {

D2D1_COLOR_F Canvas::color_from_rgb(uint32_t rgb, float alpha) {
    return D2D1::ColorF(
        ((rgb >> 16) & 0xFF) / 255.0f,
        ((rgb >> 8) & 0xFF) / 255.0f,
        (rgb & 0xFF) / 255.0f,
        alpha);
}

bool Canvas::init_factories() {
    if (!d2d_factory_) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_factory_.GetAddressOf()))) {
            return false;
        }
    }
    if (!dwrite_factory_) {
        if (FAILED(DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf())))) {
            return false;
        }
    }
    return true;
}

bool Canvas::ensure_target(HWND hwnd, const Theme& theme, float dpi_scale) {
    if (!init_factories()) return false;

    bool need_recreate = !rt_ ||
                         theme_.font_name != theme.font_name ||
                         std::fabs(theme_.font_size - theme.font_size) > 0.01f ||
                         std::fabs(dpi_scale_ - dpi_scale) > 0.01f;
    theme_ = theme;
    dpi_scale_ = dpi_scale;

    if (!need_recreate) return true;
    release();

    RECT rc{};
    GetClientRect(hwnd, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
        static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top)));

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;

    if (FAILED(d2d_factory_->CreateHwndRenderTarget(
            props, D2D1::HwndRenderTargetProperties(hwnd, size), rt_.GetAddressOf()))) {
        return false;
    }

    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (FAILED(rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_fg), dyn_brush_.GetAddressOf())) || !dyn_brush_) {
        release();
        return false;
    }
    rt_->CreateSolidColorBrush(color_from_rgb(theme_.match_fg), accent_brush_.GetAddressOf());
    rt_->CreateSolidColorBrush(color_from_rgb(0xFF5555), accent2_brush_.GetAddressOf());

    float s = dpi_scale_;
    dwrite_factory_->CreateTextFormat(
        theme_.font_name.c_str(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        theme_.font_size * s, L"en-us", font_main_.GetAddressOf());
    if (font_main_) {
        font_main_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        font_main_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        dwrite_factory_->CreateEllipsisTrimmingSign(font_main_.Get(), ellipsis_main_.GetAddressOf());
    }

    dwrite_factory_->CreateTextFormat(
        theme_.font_name.c_str(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        std::max(11.0f, theme_.font_size - 2.0f) * s, L"en-us", font_small_.GetAddressOf());
    if (font_small_) {
        font_small_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        font_small_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        dwrite_factory_->CreateEllipsisTrimmingSign(font_small_.Get(), ellipsis_small_.GetAddressOf());
    }

    return true;
}

void Canvas::resize(int width, int height) {
    if (rt_ && width > 0 && height > 0) {
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)));
    }
}

void Canvas::release() {
    icon_bmp_.Reset();
    icon_bmp_id_ = 0;
    accent2_brush_.Reset();
    accent_brush_.Reset();
    dyn_brush_.Reset();
    ellipsis_small_.Reset();
    ellipsis_main_.Reset();
    font_small_.Reset();
    font_main_.Reset();
    rt_.Reset();
}

bool Canvas::begin_draw(uint32_t clear_rgb) {
    if (!rt_) return false;
    rt_->BeginDraw();
    rt_->Clear(color_from_rgb(clear_rgb));
    return true;
}

void Canvas::end_draw() {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        release();
    }
}

ID2D1SolidColorBrush* Canvas::brush(uint32_t rgb, float alpha) {
    if (!dyn_brush_) return nullptr;
    dyn_brush_->SetColor(color_from_rgb(rgb, alpha));
    return dyn_brush_.Get();
}

IDWriteTextFormat* Canvas::font(FontRole role) const {
    return (role == FontRole::Main) ? font_main_.Get() : font_small_.Get();
}

IDWriteInlineObject* Canvas::ellipsis(FontRole role) const {
    return (role == FontRole::Main) ? ellipsis_main_.Get() : ellipsis_small_.Get();
}

void Canvas::fill_rect(const Rect& r, uint32_t rgb, float alpha) {
    if (rt_ && !r.empty()) rt_->FillRectangle(r.to_d2d(), brush(rgb, alpha));
}

void Canvas::stroke_rect(const Rect& r, uint32_t rgb, float thickness) {
    if (!rt_ || r.empty()) return;
    float half = thickness * 0.5f;
    rt_->DrawRectangle(D2D1::RectF(r.x + half, r.y + half, r.right() - half, r.bottom() - half),
                       brush(rgb), thickness);
}

void Canvas::hline(float x1, float x2, float y, uint32_t rgb, float thickness) {
    if (!rt_) return;
    float py = std::round(y) + 0.5f;
    rt_->DrawLine(D2D1::Point2F(x1, py), D2D1::Point2F(x2, py), brush(rgb), thickness);
}

void Canvas::vline(float x, float y1, float y2, uint32_t rgb, float thickness) {
    if (!rt_) return;
    float px = std::round(x) + 0.5f;
    rt_->DrawLine(D2D1::Point2F(px, y1), D2D1::Point2F(px, y2), brush(rgb), thickness);
}

float Canvas::measure_text_width(std::wstring_view str, FontRole role) {
    auto* fmt = font(role);
    if (!dwrite_factory_ || !fmt || str.empty()) return 0.0f;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
    dwrite_factory_->CreateTextLayout(str.data(), static_cast<UINT32>(str.size()),
                                      fmt, 4096.0f, 128.0f, tl.GetAddressOf());
    if (!tl) return 0.0f;
    DWRITE_TEXT_METRICS tm{};
    tl->GetMetrics(&tm);
    return std::ceil(tm.widthIncludingTrailingWhitespace);
}

void Canvas::text(const Rect& r, std::wstring_view str, uint32_t rgb,
                  FontRole role, Align align, bool clip_ellipsis) {
    auto* fmt = font(role);
    if (!rt_ || !fmt || str.empty() || r.empty()) return;

    if (clip_ellipsis && dwrite_factory_) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
        dwrite_factory_->CreateTextLayout(str.data(), static_cast<UINT32>(str.size()),
                                          fmt, r.w, r.h, tl.GetAddressOf());
        if (tl) {
            if (align == Align::Center) tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            else if (align == Align::Right) tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            tl->SetTrimming(&trim, ellipsis(role));
            rt_->DrawTextLayout(D2D1::Point2F(r.x, r.y), tl.Get(), brush(rgb));
        }
        return;
    }

    DWRITE_TEXT_ALIGNMENT prev = fmt->GetTextAlignment();
    if (align == Align::Center) fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    else if (align == Align::Right) fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    else fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

    rt_->DrawTextW(str.data(), static_cast<UINT32>(str.size()), fmt, r.to_d2d(), brush(rgb));
    fmt->SetTextAlignment(prev);
}

void Canvas::text_highlighted(const Rect& r, std::wstring_view str,
                              std::span<const int> highlight_indices,
                              uint32_t base_rgb, uint32_t match_rgb, FontRole role) {
    auto* fmt = font(role);
    if (!rt_ || !dwrite_factory_ || !fmt || str.empty() || r.empty()) return;

    Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
    dwrite_factory_->CreateTextLayout(str.data(), static_cast<UINT32>(str.size()),
                                      fmt, r.w, r.h, tl.GetAddressOf());
    if (!tl) return;

    DWRITE_TRIMMING trim{};
    trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    tl->SetTrimming(&trim, ellipsis(role));

    if (!highlight_indices.empty() && accent_brush_) {
        accent_brush_->SetColor(color_from_rgb(match_rgb));
        for (int pos : highlight_indices) {
            if (pos >= 0 && pos < static_cast<int>(str.size())) {
                DWRITE_TEXT_RANGE range{ static_cast<UINT32>(pos), 1 };
                tl->SetDrawingEffect(accent_brush_.Get(), range);
            }
        }
    }
    rt_->DrawTextLayout(D2D1::Point2F(r.x, r.y), tl.Get(), brush(base_rgb));
}

void Canvas::text_prefix_accent(const Rect& r, std::wstring_view prefix, std::wstring_view rest,
                                uint32_t prefix_rgb, uint32_t rest_rgb, FontRole role,
                                int accel_idx, uint32_t accel_rgb) {
    auto* fmt = font(role);
    if (!rt_ || !dwrite_factory_ || !fmt || r.empty()) return;

    std::wstring combined;
    combined.reserve(prefix.size() + rest.size());
    combined.append(prefix);
    combined.append(rest);
    if (combined.empty()) return;

    Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
    dwrite_factory_->CreateTextLayout(combined.c_str(), static_cast<UINT32>(combined.size()),
                                      fmt, r.w, r.h, tl.GetAddressOf());
    if (!tl) return;

    if (!prefix.empty() && accent_brush_) {
        accent_brush_->SetColor(color_from_rgb(prefix_rgb));
        DWRITE_TEXT_RANGE range{ 0, static_cast<UINT32>(prefix.size()) };
        tl->SetDrawingEffect(accent_brush_.Get(), range);
    }
    if (accel_idx >= 0 && accel_idx < static_cast<int>(rest.size()) && accent2_brush_) {
        accent2_brush_->SetColor(color_from_rgb(accel_rgb));
        DWRITE_TEXT_RANGE ar{ static_cast<UINT32>(prefix.size() + accel_idx), 1 };
        tl->SetDrawingEffect(accent2_brush_.Get(), ar);
    }
    rt_->DrawTextLayout(D2D1::Point2F(r.x, r.y), tl.Get(), brush(rest_rgb));
}

Canvas::BoxMetrics Canvas::double_box(const Rect& outer, std::wstring_view title,
                                      std::wstring_view bottom_hints,
                                      bool show_close_btn, bool close_hovered,
                                      std::wstring_view left_badge) {
    BoxMetrics m{};
    if (!rt_) return m;
    float s = dpi_scale_;
    float b1 = std::round((theme_.font_size * 0.65f) * s) + 0.5f;
    float b2 = b1 + std::round(3.0f * s);
    float border_mid = (b1 + b2) * 0.5f;

    m.b1 = b1;
    m.b2 = b2;
    m.border_mid = border_mid;
    m.inner = { outer.x + b2 + 1.0f, outer.y + b2 + 1.0f,
                std::max(0.0f, outer.w - (b2 + 1.0f) * 2.0f),
                std::max(0.0f, outer.h - (b2 + 1.0f) * 2.0f) };

    rt_->DrawRectangle(D2D1::RectF(outer.x + b1, outer.y + b1, outer.right() - b1, outer.bottom() - b1),
                       brush(theme_.border), 1.0f);
    rt_->DrawRectangle(D2D1::RectF(outer.x + b2, outer.y + b2, outer.right() - b2, outer.bottom() - b2),
                       brush(theme_.border), 1.0f);

    float box_h = std::round((theme_.font_size + 4.0f) * s);

    float left_limit = outer.x + b2 + 12.0f * s;
    float right_limit = outer.right() - b2 - 12.0f * s;

    if (!left_badge.empty()) {
        float lw = measure_text_width(left_badge, FontRole::Small);
        float lx = std::round(outer.x + b2 + 10.0f * s);
        float ly = std::round(outer.y + border_mid - box_h * 0.5f);
        fill_rect({ lx - 2.0f * s, outer.y, lw + 4.0f * s, b2 + 2.0f }, theme_.bg);
        text({ lx, ly, lw + 2.0f, box_h }, left_badge, theme_.hint_fg, FontRole::Small);
        left_limit = lx + lw + 10.0f * s;
    }

    if (show_close_btn) {
        static constexpr std::wstring_view kClose = L" [\u00D7] ";
        float cw = measure_text_width(kClose, FontRole::Small);
        float cx = std::round(outer.right() - b2 - cw - 10.0f * s);
        float cy = std::round(outer.y + border_mid - box_h * 0.5f);
        m.close_rect = { cx - 2.0f * s, outer.y, cw + 4.0f * s, b2 + 6.0f * s };
        fill_rect({ cx - 2.0f * s, outer.y, cw + 4.0f * s, b2 + 2.0f }, theme_.bg);
        if (close_hovered) {
            fill_rect({ cx + 2.0f * s, cy + 1.0f * s, cw - 4.0f * s, box_h - 2.0f * s }, theme_.sel_bg);
        }
        text({ cx, cy, cw + 2.0f, box_h }, kClose,
             close_hovered ? theme_.match_fg : theme_.border, FontRole::Small);
        right_limit = cx - 10.0f * s;
    }

    if (!title.empty() && right_limit > left_limit + 16.0f * s) {
        float max_tw = right_limit - left_limit;
        float raw_tw = measure_text_width(title, FontRole::Small);
        bool clipped = (raw_tw > max_tw);
        float tw = clipped ? max_tw : raw_tw;
        float tx = std::round(outer.x + (outer.w - tw) * 0.5f);
        tx = std::clamp(tx, left_limit, right_limit - tw);
        float ty = std::round(outer.y + border_mid - box_h * 0.5f);
        fill_rect({ tx - 4.0f * s, outer.y, tw + 8.0f * s, b2 + 2.0f }, theme_.bg);
        text({ tx, ty, tw + 2.0f, box_h }, title, theme_.title_fg, FontRole::Small, Align::Left, clipped);
    }

    if (!bottom_hints.empty()) {
        float b_left = outer.x + b2 + 12.0f * s;
        float b_right = outer.right() - b2 - 12.0f * s;
        float max_hw = std::max(0.0f, b_right - b_left);
        if (max_hw > 16.0f * s) {
            float raw_hw = measure_text_width(bottom_hints, FontRole::Small);
            bool clipped = (raw_hw > max_hw);
            float hw = clipped ? max_hw : raw_hw;
            float hx = std::round(outer.x + (outer.w - hw) * 0.5f);
            hx = std::clamp(hx, b_left, b_right - hw);
            float hy = std::round(outer.bottom() - border_mid - box_h * 0.5f);
            fill_rect({ hx - 4.0f * s, outer.bottom() - b2 - 2.0f, hw + 8.0f * s, b2 + 2.0f }, theme_.bg);
            text({ hx, hy, hw + 2.0f, box_h }, bottom_hints, theme_.hint_fg, FontRole::Small, Align::Left, clipped);
        }
    }

    return m;
}

void Canvas::single_box(const Rect& r, std::wstring_view title) {
    if (!rt_ || r.empty()) return;
    stroke_rect(r, theme_.border, 1.0f);
    if (!title.empty()) {
        float s = dpi_scale_;
        float box_h = std::round((theme_.font_size + 4.0f) * s);
        float tw = measure_text_width(title, FontRole::Small);
        float tx = std::round(r.x + (r.w - tw) * 0.5f);
        float ty = std::round(r.y - box_h * 0.5f + 0.5f);
        fill_rect({ tx - 4.0f * s, r.y - 2.0f, tw + 8.0f * s, 4.0f }, theme_.bg);
        text({ tx, ty, tw + 2.0f, box_h }, title, theme_.title_fg, FontRole::Small);
    }
}

void Canvas::section_divider(float x1, float x2, float y, std::wstring_view title,
                             std::wstring_view left_badge) {
    if (!rt_) return;
    float s = dpi_scale_;
    hline(x1, x2, y, theme_.border);
    float box_h = std::round((theme_.font_size + 4.0f) * s);

    if (!left_badge.empty()) {
        float bw = measure_text_width(left_badge, FontRole::Small);
        float bx = std::round(x1 + 6.0f * s);
        float by = std::round(y - box_h * 0.5f + 0.5f);
        fill_rect({ bx - 2.0f * s, y - 2.0f, bw + 4.0f * s, 4.0f }, theme_.bg);
        text({ bx, by, bw + 2.0f, box_h }, left_badge, theme_.item_dim_fg, FontRole::Small);
    }

    if (!title.empty()) {
        float tw = measure_text_width(title, FontRole::Small);
        float tx = std::round(x1 + ((x2 - x1) - tw) * 0.5f);
        float ty = std::round(y - box_h * 0.5f + 0.5f);
        fill_rect({ tx - 4.0f * s, y - 2.0f, tw + 8.0f * s, 4.0f }, theme_.bg);
        text({ tx, ty, tw + 2.0f, box_h }, title, theme_.item_fg, FontRole::Small);
    }
}

void Canvas::progress_bar(const Rect& r, float percent_0_to_100, uint32_t fill_rgb, uint32_t border_rgb) {
    if (!rt_ || r.empty()) return;
    float s = dpi_scale_;
    float pct = std::clamp(percent_0_to_100, 0.0f, 100.0f) / 100.0f;
    float fill_w = std::round(r.w * pct);

    // Classic Far Manager solid █ fill on left + checkerboard ░ dotted track on right
    if (fill_w > 0.0f) {
        fill_rect({ r.x, r.y, fill_w, r.h }, fill_rgb);
    }
    if (fill_w < r.w) {
        float dot = std::max(1.0f, std::round(1.0f * s));
        float pitch = dot * 2.0f;
        auto* dim_br = brush(border_rgb);
        int row_idx = 0;
        for (float py = r.y; py + dot <= r.bottom(); py += pitch, ++row_idx) {
            float x_off = (row_idx % 2 == 0) ? 0.0f : dot;
            for (float px = r.x + fill_w + x_off; px + dot <= r.right(); px += pitch) {
                rt_->FillRectangle(D2D1::RectF(px, py, px + dot, py + dot), dim_br);
            }
        }
    }
}

void Canvas::scrollbar(float center_x, float top_y, float bottom_y,
                       int total_items, int visible_items, int scroll_top) {
    if (!rt_ || total_items <= visible_items || visible_items <= 0 || bottom_y <= top_y) return;
    float s = dpi_scale_;
    float sb_w = std::round(7.0f * s);
    if (static_cast<int>(sb_w) % 2 == 0) sb_w += 1.0f;
    float sb_l = std::round(center_x - sb_w * 0.5f);
    float sb_r = sb_l + sb_w;

    // Punch out right double-line border behind scrollbar
    fill_rect({ sb_l - 1.0f, top_y, sb_w + 2.0f, bottom_y - top_y }, theme_.bg);

    int steps = std::max(3, static_cast<int>(std::round(sb_w * 0.5f)) + 1);
    float arrow_h = static_cast<float>(steps) * std::max(1.0f, std::round(1.5f * s));
    float step_h = arrow_h / static_cast<float>(steps);
    auto* border_br = brush(theme_.border);
    for (int k = 0; k < steps; ++k) {
        float half_w = (k + 0.5f) * (sb_w * 0.5f / static_cast<float>(steps));
        float uy0 = top_y + k * step_h;
        rt_->FillRectangle(D2D1::RectF(center_x - half_w, uy0, center_x + half_w, uy0 + step_h), border_br);
        float dy0 = bottom_y - (k + 1) * step_h;
        rt_->FillRectangle(D2D1::RectF(center_x - half_w, dy0, center_x + half_w, dy0 + step_h), border_br);
    }

    float track_top = std::round(top_y + arrow_h + 3.0f * s);
    float track_bot = std::round(bottom_y - arrow_h - 3.0f * s);
    float track_h = std::max(1.0f, track_bot - track_top);

    float dot = std::max(1.0f, std::round(1.0f * s));
    float pitch = dot * 2.0f;
    auto* dim_br = brush(theme_.item_dim_fg);
    int row_idx = 0;
    for (float y = track_top; y + dot <= track_bot; y += pitch, ++row_idx) {
        float x_off = (row_idx % 2 == 0) ? 0.0f : dot;
        for (float x = sb_l + x_off; x + dot <= sb_r; x += pitch) {
            rt_->FillRectangle(D2D1::RectF(x, y, x + dot, y + dot), dim_br);
        }
    }

    float total = static_cast<float>(total_items);
    float vis = static_cast<float>(visible_items);
    float thumb_h = std::max(14.0f * s, std::round(track_h * (vis / total)));
    float max_scroll = std::max(1.0f, total - vis);
    float frac = std::clamp(scroll_top / max_scroll, 0.0f, 1.0f);
    float thumb_y = std::round(track_top + frac * (track_h - thumb_h));
    fill_rect({ sb_l, thumb_y, sb_w, thumb_h }, theme_.border);
}

void Canvas::draw_icon(const Rect& r, const IconPixels* pixels, uint64_t icon_id) {
    if (!rt_) return;
    if (icon_id != icon_bmp_id_) {
        icon_bmp_.Reset();
        icon_bmp_id_ = icon_id;
        if (pixels && pixels->width > 0 && pixels->height > 0 &&
            pixels->bgra.size() == static_cast<size_t>(pixels->width * pixels->height * 4)) {
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            rt_->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(pixels->width), static_cast<UINT32>(pixels->height)),
                pixels->bgra.data(),
                static_cast<UINT32>(pixels->width * 4),
                bp,
                icon_bmp_.GetAddressOf());
        }
    }
    if (icon_bmp_) {
        rt_->DrawBitmap(icon_bmp_.Get(), r.to_d2d());
    }
}

} // namespace farui

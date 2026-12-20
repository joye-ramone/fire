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
    dyn_brush_.Reset();
    font_cells_.Reset();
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

void Canvas::set_origin(int x, int y) {
    if (rt_) rt_->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(x), static_cast<float>(y)));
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

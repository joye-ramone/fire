#include "farui/canvas.h"
#include "crt_screen.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace farui {

namespace {

double now_seconds() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

constexpr double kBreakSeconds = 0.3;
constexpr double kGlintSeconds = 0.45;

// How long it takes until the afterglow has become a third.
float afterglow_seconds(const Effects& e) {
    return 0.05f + 0.35f * std::min(e.afterglow, 1.0f);
}

} // namespace

Canvas::Canvas() = default;

Canvas::~Canvas() {
    release();
}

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
                         theme_.effects.any() != theme.effects.any() ||
                         theme_.font_name != theme.font_name ||
                         std::fabs(theme_.font_size - theme.font_size) > 0.01f ||
                         std::fabs(dpi_scale_ - dpi_scale) > 0.01f;
    theme_ = theme;
    dpi_scale_ = dpi_scale;

    if (!need_recreate) return true;
    release_target();

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = std::max<int>(1, rc.right - rc.left), h = std::max<int>(1, rc.bottom - rc.top);

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;

    if (!theme_.effects.any() || (crt_ && !crt_->resize(w, h))) crt_.reset();
    if (theme_.effects.any() && !crt_) crt_ = CrtScreen::create(hwnd, w, h);
    if (crt_) {
        props.pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
        auto picture = crt_->picture();
        if (!picture || FAILED(d2d_factory_->CreateDxgiSurfaceRenderTarget(picture.Get(), props, rt_.GetAddressOf()))) {
            crt_.reset();
            props.pixelFormat = D2D1::PixelFormat();
        }
    }
    if (!crt_) {
        D2D1_SIZE_U size = D2D1::SizeU(static_cast<UINT32>(w), static_cast<UINT32>(h));
        if (FAILED(d2d_factory_->CreateHwndRenderTarget(
                props, D2D1::HwndRenderTargetProperties(hwnd, size), window_rt_.GetAddressOf()))) {
            return false;
        }
        rt_ = window_rt_;
    }

    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (FAILED(rt_->CreateSolidColorBrush(color_from_rgb(theme_.item_fg), dyn_brush_.GetAddressOf())) || !dyn_brush_) {
        release();
        return false;
    }
    return true;
}

void Canvas::resize(int width, int height) {
    if (crt_) {
        release_target(); // ensure_target makes the next one as large as the window is then
    } else if (window_rt_ && width > 0 && height > 0) {
        window_rt_->Resize(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)));
    }
}

void Canvas::release() {
    release_target();
    crt_.reset();
}

void Canvas::release_target() {
    icon_bmp_.Reset();
    icon_bmp_id_ = 0;
    dyn_brush_.Reset();
    font_cells_.Reset();
    window_rt_.Reset();
    rt_.Reset();
}

bool Canvas::begin_draw(uint32_t clear_rgb) {
    if (!rt_) return false;
    rt_->BeginDraw();
    rt_->Clear(color_from_rgb(clear_rgb));
    return true;
}

bool Canvas::end_draw() {
    if (!rt_) return false;
    HRESULT hr = rt_->EndDraw();
    if (crt_ && SUCCEEDED(hr)) {
        draw_burning_lines();
        if (!show_picture(true)) hr = D2DERR_RECREATE_TARGET;
    }
    if (hr != D2DERR_RECREATE_TARGET) return true;
    release();
    return false;
}

// The same shapes as on the picture, in white. Without them nothing burns.
void Canvas::draw_burning_lines() {
    if (!needs_lines()) return;
    auto surface = crt_->lines();
    if (!surface) return;
    auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
    Microsoft::WRL::ComPtr<ID2D1RenderTarget>    target;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> white;
    if (FAILED(d2d_factory_->CreateDxgiSurfaceRenderTarget(surface.Get(), props, target.GetAddressOf())) ||
        FAILED(target->CreateSolidColorBrush(color_from_rgb(0xFFFFFF), white.GetAddressOf()))) {
        return;
    }
    std::swap(rt_, target); // draw_cell_shape draws on rt_
    std::swap(dyn_brush_, white);
    rt_->BeginDraw();
    rt_->Clear(color_from_rgb(0));
    set_origin(origin_.x, origin_.y);
    for (const LineCell& c : burning_) draw_cell_shape(c.ch, c.x * cell_.w, c.y * cell_.h, 0xFFFFFF);
    rt_->EndDraw(); // a lost device is noticed when the picture is shown
    std::swap(rt_, target);
    std::swap(dyn_brush_, white);
}

bool Canvas::show_picture(bool changed) {
    const Effects& e = theme_.effects;
    const double now = now_seconds();
    if (std::exchange(switching_on_, false) && e.switch_on > 0.0f) switched_on_ = now;
    if (std::exchange(breaking_, false) && e.cracks > 0.0f) broken_ = now;
    if (std::exchange(glinting_, false) && e.glint > 0.0f && !focus_.empty()) glint_ = now;
    if (changed) last_change_ = now;
    // What was on the screen starts to fade when it is gone, however long it has been there.
    const double passed = std::min(now - std::exchange(last_frame_, now), 0.05);

    Moment m;
    m.time = static_cast<float>(std::fmod(now, 64.0));
    m.fade = static_cast<float>(std::exp(-passed / afterglow_seconds(e)));
    m.hit_x = hit_.x;
    m.hit_y = hit_.y;
    place(m);
    if (glint_ >= 0.0) {
        m.glint = e.glint > 0.0f ? static_cast<float>(std::min(1.0, (now - glint_) / kGlintSeconds)) : 1.0f;
        if (m.glint >= 1.0f) glint_ = -1.0;
    }
    if (e.mouse_light > 0.0f) {
        if (lit_ <= 0.0f) lamp_ = mouse_; // it is lit where the mouse comes in
        const float to = pointed_ ? 1.0f : 0.0f;
        const float step = 1.0f - static_cast<float>(std::exp(-passed / 0.045));
        lamp_.x += (mouse_.x - lamp_.x) * step;
        lamp_.y += (mouse_.y - lamp_.y) * step;
        lit_ += (to - lit_) * step;
        if (lamp_settled()) {
            lamp_ = mouse_;
            lit_ = to;
        }
        m.lit = lit_;
        m.lamp_x = lamp_.x;
        m.lamp_y = lamp_.y;
    }
    if (broken_ >= 0.0) {
        m.broken = e.cracks > 0.0f ? static_cast<float>(std::min(1.0, (now - broken_) / kBreakSeconds)) : 1.0f;
        if (m.broken >= 1.0f) broken_ = -1.0;
    }
    if (switched_on_ >= 0.0) {
        m.power = e.switch_on > 0.0f ? static_cast<float>(std::min(1.0, (now - switched_on_) / std::min(e.switch_on, 1.0f))) : 1.0f;
        if (m.power >= 1.0f) switched_on_ = -1.0;
    }
    crt_->draw(e, static_cast<float>(cell_.h) * 0.16f, static_cast<int>(std::lround(dpi_scale_ * 2.0f)),
               static_cast<float>(cell_.h) * 1.5f, m);
    return crt_->show();
}

void Canvas::place(Moment& m) const {
    auto box = [&](const Cells& c) {
        return Box{ static_cast<float>(origin_.x + c.x * cell_.w), static_cast<float>(origin_.y + c.y * cell_.h),
                    static_cast<float>(origin_.x + c.right() * cell_.w), static_cast<float>(origin_.y + c.bottom() * cell_.h) };
    };
    m.focus = box(focus_);
    const size_t n = std::min<size_t>(raised_.size(), Moment::kBoxes);
    for (size_t i = 0; i < n; ++i) m.boxes[i] = box(raised_[raised_.size() - n + i]);
    m.box_count = static_cast<int>(n);
}

void Canvas::point_at(POINT px) {
    mouse_ = { static_cast<float>(px.x) + 0.5f, static_cast<float>(px.y) + 0.5f };
    pointed_ = true;
}

bool Canvas::lamp_settled() const {
    return std::fabs(lit_ - (pointed_ ? 1.0f : 0.0f)) < 0.01f &&
           (!pointed_ || (std::fabs(lamp_.x - mouse_.x) < 0.5f && std::fabs(lamp_.y - mouse_.y) < 0.5f));
}

void Canvas::break_glass(float x, float y) {
    hit_ = { x, y };
    breaking_ = true;
}

bool Canvas::wants_frame() const {
    if (!crt_ || !rt_) return false;
    const Effects& e = theme_.effects;
    return e.moving() || switched_on_ >= 0.0 || broken_ >= 0.0 || glint_ >= 0.0 ||
           (e.mouse_light > 0.0f && !lamp_settled()) ||
           (e.afterglow > 0.0f && last_frame_ - last_change_ < 5.0 * afterglow_seconds(e));
}

bool Canvas::next_frame() {
    if (!crt_ || !rt_) return false;
    if (show_picture(false)) return true;
    release();
    return false;
}

POINT Canvas::under_glass(POINT px) const {
    if (!crt_ || !rt_) return px;
    D2D1_SIZE_F size = rt_->GetSize();
    return curved_px(px, static_cast<int>(size.width), static_cast<int>(size.height), theme_.effects.curve);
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

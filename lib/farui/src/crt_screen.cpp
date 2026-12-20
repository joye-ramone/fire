#include "crt_screen.h"

#include "crt_bloom_across.h"
#include "crt_bloom_down.h"
#include "crt_bloom_lines.h"
#include "crt_blur_across.h"
#include "crt_blur_down.h"
#include "crt_burn.h"
#include "crt_corner.h"
#include "crt_screen_ps.h"
#include "crt_trail.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace farui {

using Microsoft::WRL::ComPtr;

namespace {

struct Constants { // cbuffer Crt
    float step_x, step_y, sigma, period;
    float scanlines, glow, corners, curve;
    float stripes, fringes_x, fringes_y, flicker;
    float band, noise, wobble, lines;
    float time, power, fade, flames;
    float flame_w, flame_h, shine, frost;
    float cracks, broken, hit_x, hit_y;
    float pixel_x, pixel_y, aspect, shade;
    float lamp_x, lamp_y, lit;
    int   box_count;
    Box   focus;
    Box   boxes[Moment::kBoxes];
    float falls[Moment::kBoxes][4];
    float glint_at, glint, ripple, trail;
    float lean_x, lean_y, lens, glide;
    Box   gliding;
    float waves[Moment::kWaves][4];
    float tail[Moment::kTail][4];
    float bloom_step_x, bloom_step_y, bloom_wide, bloom;
};
static_assert(sizeof(Constants) == 544);

constexpr float kMostCurve = 0.16f;

constexpr int kMostLosses = 3;
int           g_losses = 0; // of the device, since something was last shown

} // namespace

// How far the picture is turned: to the right and down, when the mouse is there.
static POINTFLOAT lean_of(const Effects& e, const Moment& now, int width, int height) {
    const float most = std::clamp(e.tilt, 0.0f, 1.0f) * std::clamp(now.lit, 0.0f, 1.0f) * 0.035f;
    auto side = [&](float at, int size) { return std::clamp(at / static_cast<float>(size) * 2.0f - 1.0f, -1.0f, 1.0f) * most; };
    return { side(now.lamp_x, width), side(now.lamp_y, height) };
}

POINT seen_px(POINT at, int width, int height, const Effects& effects, const Moment& now) {
    if (width <= 0 || height <= 0) return at;
    const float curve = std::clamp(effects.curve, 0.0f, 1.0f) * kMostCurve;
    const POINTFLOAT lean = lean_of(effects, now, width, height);
    if (curve <= 0.0f && lean.x == 0.0f && lean.y == 0.0f) return at;
    float x = (static_cast<float>(at.x) + 0.5f) / static_cast<float>(width) * 2.0f - 1.0f;
    float y = (static_cast<float>(at.y) + 0.5f) / static_cast<float>(height) * 2.0f - 1.0f;
    const float turn = 1.0f + x * lean.x + y * lean.y + std::fabs(lean.x) + std::fabs(lean.y);
    x *= turn;
    y *= turn;
    auto bend = [&](float other) { return 1.0f + curve * std::min(other * other, 2.0f); };
    const float bx = x * bend(y), by = y * bend(x);
    return { static_cast<LONG>(std::floor((bx * 0.5f + 0.5f) * static_cast<float>(width))),
             static_cast<LONG>(std::floor((by * 0.5f + 0.5f) * static_cast<float>(height))) };
}

struct Gpu {
    ComPtr<ID3D11Device>        device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactory>        factory;
    ComPtr<ID3D11VertexShader>  corner;
    ComPtr<ID3D11PixelShader>   blur_across, blur_down, burn, trail, screen, bloom_lines, bloom_across, bloom_down;
    ComPtr<ID3D11Buffer>        constants;
    ComPtr<ID3D11SamplerState>  sampler;

    static std::shared_ptr<Gpu> get();

private:
    bool create();
    static inline std::weak_ptr<Gpu> shared_;
};

std::shared_ptr<Gpu> Gpu::get() {
    static bool unusable = false;
    if (unusable || g_losses >= kMostLosses) return nullptr;
    if (auto gpu = shared_.lock(); gpu && gpu->device->GetDeviceRemovedReason() == S_OK) return gpu;
    auto gpu = std::make_shared<Gpu>();
    if (!gpu->create()) {
        unusable = g_losses == 0; // after a loss it may work again in a moment
        return nullptr;
    }
    shared_ = gpu;
    return gpu;
}

bool Gpu::create() {
    // Loaded only here, so a program without effects starts without it.
    static const auto create_device = [] {
        HMODULE dll = LoadLibraryExW(L"d3d11.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll ? reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(
                         reinterpret_cast<void*>(GetProcAddress(dll, "D3D11CreateDevice"))) : nullptr;
    }();
    if (!create_device) return false;

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    if (FAILED(create_device(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                             D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED,
                             levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                             device.GetAddressOf(), nullptr, context.GetAddressOf()))) {
        return false;
    }
    ComPtr<IDXGIDevice>  dxgi;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(adapter.GetAddressOf())) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf())))) {
        return false;
    }

    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(Constants);
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sample{};
    sample.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sample.ComparisonFunc = D3D11_COMPARISON_NEVER;
    return SUCCEEDED(device->CreateVertexShader(g_crt_corner, sizeof(g_crt_corner), nullptr, corner.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_blur_across, sizeof(g_crt_blur_across), nullptr, blur_across.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_blur_down, sizeof(g_crt_blur_down), nullptr, blur_down.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_burn, sizeof(g_crt_burn), nullptr, burn.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_bloom_lines, sizeof(g_crt_bloom_lines), nullptr, bloom_lines.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_bloom_across, sizeof(g_crt_bloom_across), nullptr, bloom_across.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_bloom_down, sizeof(g_crt_bloom_down), nullptr, bloom_down.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_trail, sizeof(g_crt_trail), nullptr, trail.GetAddressOf())) &&
           SUCCEEDED(device->CreatePixelShader(g_crt_screen_ps, sizeof(g_crt_screen_ps), nullptr, screen.GetAddressOf())) &&
           SUCCEEDED(device->CreateBuffer(&buffer, nullptr, constants.GetAddressOf())) &&
           SUCCEEDED(device->CreateSamplerState(&sample, sampler.GetAddressOf()));
}

std::unique_ptr<CrtScreen> CrtScreen::create(HWND hwnd, int width, int height) {
    auto made = std::make_unique<CrtScreen>();
    made->gpu_ = Gpu::get();
    if (!made->gpu_) return nullptr;
    made->w_ = std::max(1, width);
    made->h_ = std::max(1, height);

    // Not one of the newer flip models: after those the window could not be drawn without effects again.
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = static_cast<UINT>(made->w_);
    desc.BufferDesc.Height = static_cast<UINT>(made->h_);
    desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 1;
    desc.OutputWindow = hwnd;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    Gpu& gpu = *made->gpu_;
    if (FAILED(gpu.factory->CreateSwapChain(gpu.device.Get(), &desc, made->chain_.GetAddressOf()))) return nullptr;
    // Alt+Enter is a key like any other, not full screen.
    gpu.factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
    return made->make_layers() ? std::move(made) : nullptr;
}

bool CrtScreen::resize(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    if (width == w_ && height == h_) return true;
    w_ = width;
    h_ = height;
    gpu_->context->ClearState(); // it may still hold the old ones
    window_.Reset();
    picture_ = across_ = light_ = lines_ = heat_ = halo_[0] = halo_[1] = trail_[0] = trail_[1] = {};
    has_trail_ = false;
    return SUCCEEDED(chain_->ResizeBuffers(0, static_cast<UINT>(w_), static_cast<UINT>(h_), DXGI_FORMAT_UNKNOWN, 0)) &&
           make_layers();
}

bool CrtScreen::make(Layer& layer, int width, int height, DXGI_FORMAT format) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Device* device = gpu_->device.Get();
    return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, layer.texture.GetAddressOf())) &&
           SUCCEEDED(device->CreateRenderTargetView(layer.texture.Get(), nullptr, layer.target.GetAddressOf())) &&
           SUCCEEDED(device->CreateShaderResourceView(layer.texture.Get(), nullptr, layer.view.GetAddressOf()));
}

bool CrtScreen::make_layers() {
    ComPtr<ID3D11Texture2D> back;
    return SUCCEEDED(chain_->GetBuffer(0, IID_PPV_ARGS(back.GetAddressOf()))) &&
           SUCCEEDED(gpu_->device->CreateRenderTargetView(back.Get(), nullptr, window_.GetAddressOf())) &&
           make(picture_, w_, h_) && make(across_, (w_ + 1) / 2, (h_ + 1) / 2) && make(light_, (w_ + 1) / 2, (h_ + 1) / 2);
}

ComPtr<IDXGISurface> CrtScreen::picture() const {
    ComPtr<IDXGISurface> surface;
    picture_.texture.As(&surface);
    return surface;
}

ComPtr<IDXGISurface> CrtScreen::lines() {
    ComPtr<IDXGISurface> surface;
    if (!lines_.view && !(make(lines_, w_, h_) && make(heat_, (w_ + 1) / 2, (h_ + 1) / 2))) return surface;
    lines_.texture.As(&surface);
    return surface;
}

void CrtScreen::draw(const Effects& effects, float glow_px, int line_px, float flame_px, const Moment& now) {
    ID3D11DeviceContext* c = gpu_->context.Get();
    const int half_w = (w_ + 1) / 2, half_h = (h_ + 1) / 2;
    auto strength = [](float v) { return std::clamp(v, 0.0f, 1.0f); };
    Constants k{};
    k.step_x = 1.0f / static_cast<float>(half_w);
    k.step_y = 1.0f / static_cast<float>(half_h);
    k.sigma = std::max(0.5f, glow_px * 0.5f);
    k.period = static_cast<float>(std::max(2, line_px));
    k.scanlines = strength(effects.scanlines);
    k.glow = strength(effects.glow);
    k.corners = strength(effects.corners);
    const float pixel = static_cast<float>(k.period) * 0.5f; // what is one pixel without scaling
    k.curve = strength(effects.curve) * kMostCurve;
    k.stripes = strength(effects.stripes);
    k.fringes_x = strength(effects.fringes) * 3.0f * pixel / static_cast<float>(w_);
    k.fringes_y = k.fringes_x > 0.0f ? strength(effects.fringes) * pixel / static_cast<float>(h_) : 0.0f;
    k.flicker = strength(effects.flicker);
    k.band = strength(effects.band);
    k.noise = strength(effects.noise);
    k.wobble = strength(effects.wobble) * 3.0f * pixel / static_cast<float>(w_);
    k.lines = static_cast<float>(h_) / pixel;
    k.time = std::fmod(now.time, 64.0f); // all that moves starts again there without a jump, or is random
    k.power = strength(now.power);

    k.flames = lines_.view && heat_.view ? strength(effects.flames) : 0.0f;
    k.flame_h = std::max(1.0f, flame_px * (0.4f + 0.6f * k.flames)) / static_cast<float>(h_);
    k.flame_w = std::max(1.0f, flame_px * 0.6f) / static_cast<float>(w_);

    k.shine = strength(effects.shine);
    k.frost = strength(effects.frost);
    k.cracks = strength(effects.cracks);
    k.broken = strength(now.broken);
    k.hit_x = now.hit_x;
    k.hit_y = now.hit_y;
    k.pixel_x = pixel / static_cast<float>(w_);
    k.pixel_y = pixel / static_cast<float>(h_);
    k.aspect = static_cast<float>(w_) / static_cast<float>(h_);

    k.shade = strength(effects.shade);
    k.lit = lines_.view ? strength(effects.mouse_light) * strength(now.lit) : 0.0f;
    k.lamp_x = now.lamp_x / static_cast<float>(w_);
    k.lamp_y = now.lamp_y / static_cast<float>(h_);
    k.glint = strength(effects.glint);
    k.glint_at = strength(now.glint);
    auto scaled = [&](const Box& b) { return Box{ b.left / pixel, b.top / pixel, b.right / pixel, b.bottom / pixel }; };
    k.focus = scaled(now.focus);
    k.ripple = strength(effects.ripple);
    k.trail = strength(effects.trail);
    const POINTFLOAT lean = lean_of(effects, now, w_, h_);
    k.lean_x = lean.x;
    k.lean_y = lean.y;
    k.lens = strength(effects.lens) * strength(now.lit);
    k.glide = strength(effects.glide) * strength(now.glide);
    k.gliding = scaled(now.gliding);
    for (int i = 0; i < Moment::kWaves; ++i) {
        k.waves[i][0] = now.waves[i].x / pixel;
        k.waves[i][1] = now.waves[i].y / pixel;
        k.waves[i][2] = now.waves[i].age;
    }
    for (int i = 0; i < Moment::kTail; ++i) {
        k.tail[i][0] = now.tail[i].x / pixel;
        k.tail[i][1] = now.tail[i].y / pixel;
    }
    k.box_count = k.shade > 0.0f ? std::clamp(now.box_count, 0, Moment::kBoxes) : 0;
    for (int i = 0; i < k.box_count; ++i) {
        const Box& b = k.boxes[i] = scaled(now.boxes[i]);
        // Down to the right, or away from the lamp.
        float x = (b.left + b.right) * 0.5f - now.lamp_x / pixel, y = (b.top + b.bottom) * 0.5f - now.lamp_y / pixel;
        float far_by = std::max(1.0f, std::hypot(x, y)), fall = std::min(far_by * 0.15f, 16.0f);
        k.falls[i][0] = std::lerp(9.0f, x / far_by * fall, k.lit);
        k.falls[i][1] = std::lerp(11.0f, y / far_by * fall, k.lit);
    }

    const int  quarter_w = (w_ + 3) / 4, quarter_h = (h_ + 3) / 4;
    const auto fine = DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (effects.bloom > 0.0f && lines_.view &&
        (halo_[1].view || (make(halo_[0], quarter_w, quarter_h, fine) && make(halo_[1], quarter_w, quarter_h, fine)))) {
        k.bloom = strength(effects.bloom);
        k.bloom_step_x = 1.0f / static_cast<float>(quarter_w);
        k.bloom_step_y = 1.0f / static_cast<float>(quarter_h);
        k.bloom_wide = std::max(1.0f, glow_px * 0.5f);
    }

    const bool trails = effects.afterglow > 0.0f && (trail_[0].texture || (make(trail_[0], w_, h_) && make(trail_[1], w_, h_)));
    k.fade = trails && has_trail_ ? strength(now.fade) : 0.0f;
    has_trail_ = trails;

    c->ClearState(); // Direct2D and the other windows use the same device
    c->UpdateSubresource(gpu_->constants.Get(), 0, nullptr, &k, 0, 0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(gpu_->corner.Get(), nullptr, 0);
    c->PSSetConstantBuffers(0, 1, gpu_->constants.GetAddressOf());
    c->PSSetSamplers(0, 1, gpu_->sampler.GetAddressOf());

    auto pass = [&](ID3D11PixelShader* shader, ID3D11RenderTargetView* to, int w, int h,
                    ID3D11ShaderResourceView* from, ID3D11ShaderResourceView* light, ID3D11ShaderResourceView* heat = nullptr,
                    ID3D11ShaderResourceView* lines = nullptr, ID3D11ShaderResourceView* halo = nullptr) {
        ID3D11ShaderResourceView* none[5]{};
        c->PSSetShaderResources(0, 5, none); // the last target is a source now
        c->OMSetRenderTargets(1, &to, nullptr);
        ID3D11ShaderResourceView* views[5]{ from, light, heat, lines, halo };
        c->PSSetShaderResources(0, 5, views);
        D3D11_VIEWPORT view{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
        c->RSSetViewports(1, &view);
        c->PSSetShader(shader, nullptr, 0);
        c->Draw(3, 0);
    };
    ID3D11ShaderResourceView* shown = picture_.view.Get();
    if (trails) {
        std::swap(trail_[0], trail_[1]);
        pass(gpu_->trail.Get(), trail_[0].target.Get(), w_, h_, shown, trail_[1].view.Get());
        shown = trail_[0].view.Get();
    }
    if (k.glow > 0.0f) {
        pass(gpu_->blur_across.Get(), across_.target.Get(), half_w, half_h, shown, nullptr);
        pass(gpu_->blur_down.Get(), light_.target.Get(), half_w, half_h, across_.view.Get(), nullptr);
    }
    if (k.flames > 0.0f) pass(gpu_->burn.Get(), heat_.target.Get(), half_w, half_h, lines_.view.Get(), nullptr);
    if (k.bloom > 0.0f) {
        pass(gpu_->bloom_lines.Get(), halo_[0].target.Get(), quarter_w, quarter_h, picture_.view.Get(), nullptr, nullptr, lines_.view.Get());
        pass(gpu_->bloom_across.Get(), halo_[1].target.Get(), quarter_w, quarter_h, halo_[0].view.Get(), nullptr);
        pass(gpu_->bloom_down.Get(), halo_[0].target.Get(), quarter_w, quarter_h, halo_[1].view.Get(), nullptr);
    }
    pass(gpu_->screen.Get(), window_.Get(), w_, h_, shown, k.glow > 0.0f ? light_.view.Get() : nullptr,
         k.flames > 0.0f ? heat_.view.Get() : nullptr, k.lit > 0.0f || k.bloom > 0.0f ? lines_.view.Get() : nullptr,
         k.bloom > 0.0f ? halo_[0].view.Get() : nullptr);
    c->ClearState();
}

bool CrtScreen::show() {
    HRESULT hr = chain_->Present(0, 0);
    bool ok = SUCCEEDED(hr);
    g_losses = ok ? 0 : g_losses + 1;
    return ok;
}

} // namespace farui

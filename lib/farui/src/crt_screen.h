#pragma once

#include "farui/effects.h"
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <memory>

namespace farui {

struct Gpu;

struct Box { // in pixels
    float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
};

// Where the moving effects are, and what they are about. The host knows that, not the picture.
struct Moment {
    float time = 0.0f;  // in seconds
    float power = 1.0f; // 0: just switched on, 1: the whole picture
    float fade = 0.0f;  // how much of the last picture is still there
    float broken = 1.0f; // 0: the glass has just been hit, 1: the cracks are all there
    float hit_x = 0.7f, hit_y = 0.36f; // where, as a part of the window
    float lit = 0.0f; // the lamp at the mouse, and the pixel it is at
    float lamp_x = 0.0f, lamp_y = 0.0f;
    float glint = 1.0f; // on its way over the focus, from 0 to 1
    Box   focus{};
    static constexpr int kBoxes = 4;
    Box   boxes[kBoxes]{}; // what is raised, the highest last
    int   box_count = 0;
    float glide = 0.0f; // how bright the focus is on its way, and where it is
    Box   gliding{};
    struct Wave {
        float x = 0.0f, y = 0.0f;
        float age = 1.0f; // from 0 to 1
    };
    static constexpr int kWaves = 4;
    Wave  waves[kWaves]{};
    static constexpr int kTail = 8;
    POINTFLOAT tail[kTail]{}; // where the mouse is, and where it was
};

// Which pixel of the picture curved glass and tilt show at one of the window. For the mouse.
POINT seen_px(POINT at, int width, int height, const Effects& effects, const Moment& now);

// A window's picture on its way to the screen through the shaders in crt.hlsl. All windows share
// one Direct3D device, which is there only while a window has effects.
class CrtScreen {
public:
    // Nothing when Direct3D cannot be used: then the window does without effects.
    static std::unique_ptr<CrtScreen> create(HWND hwnd, int width, int height);

    bool resize(int width, int height); // the old picture must not be in use any more
    Microsoft::WRL::ComPtr<IDXGISurface> picture() const; // to draw on
    Microsoft::WRL::ComPtr<IDXGISurface> lines(); // for flames, bloom and mouse_light: the drawn lines, white on black

    // glow_px is how far the glow reaches, line_px the height of a scanline, and flame_px of a flame.
    void draw(const Effects& effects, float glow_px, int line_px, float flame_px, const Moment& now = {});
    bool show(); // false: the device is lost

private:
    struct Layer {
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          texture;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   target;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    };
    bool make(Layer& layer, int width, int height, DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM);
    bool make_layers();

    std::shared_ptr<Gpu>                           gpu_;
    Microsoft::WRL::ComPtr<IDXGISwapChain>         chain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> window_;
    Layer                                          picture_;
    Layer                                          across_, light_; // the glow, half as large
    Layer                                          lines_, heat_; // what burns, and the flames, half as large
    Layer                                          halo_[2]; // the bloom, a quarter as large, in finer steps than colors have
    Layer                                          trail_[2]; // the picture with its afterglow, and the last one
    bool                                           has_trail_ = false;
    int                                            w_ = 0, h_ = 0;
};

} // namespace farui

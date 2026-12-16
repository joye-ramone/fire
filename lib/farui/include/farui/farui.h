#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace farui {

struct Theme {
    std::wstring font_name   = L"Consolas";
    float        font_size   = 18.0f;
    uint32_t     bg          = 0x000000;
    uint32_t     border      = 0xD8D8D8;
    uint32_t     title_fg    = 0xFFFF55;
    uint32_t     input_bg    = 0x0A0A14;
    uint32_t     input_fg    = 0xFFFFFF;
    uint32_t     prompt_fg   = 0x55FFFF;
    uint32_t     item_fg     = 0xE8E8E8;
    uint32_t     item_dim_fg = 0x788898;
    uint32_t     sel_bg      = 0x1E64E8;
    uint32_t     sel_fg      = 0xFFFFFF;
    uint32_t     match_fg    = 0xFFFF55;
    uint32_t     hint_fg     = 0xA8B8C8;
};

struct TabItem {
    std::wstring key_prefix; // e.g. "0", "1".."9"
    std::wstring label;      // e.g. "All", "Recent"
};

struct ListRow {
    wchar_t          mnemonic = 0; // left yellow char (letter or '1'..'9')
    std::wstring     title;
    std::wstring     tag;          // right-aligned tag (e.g. "<App>")
    std::vector<int> highlights;   // char indices in title highlighted in match_fg
};

struct HotkeyEntry {
    std::wstring key;
    std::wstring desc;
};

struct InfoRow {
    std::wstring label;       // left column (e.g. "CPU", "RAM", "C:")
    std::wstring value;       // right text (e.g. "38%", "14.2/32 GB")
    float        bar_pct = -1.0f; // 0..100 draws a retro progress bar, <0 hides bar
};

struct IconPixels {
    int                  width = 0;
    int                  height = 0;
    std::vector<uint8_t> bgra; // premultiplied BGRA32
};

struct ViewModel {
    std::wstring             title;         // centered top border cutout
    std::wstring             query;         // input bar text
    std::wstring             counter;       // right of input bar (e.g. "12/180")
    std::wstring             breadcrumb;    // if non-empty, replaces tab strip
    std::vector<TabItem>     tabs;
    int                      active_tab = 0;
    std::vector<ListRow>     visible_rows;  // rows currently in viewport
    int                      selected_in_view = 0;
    int                      total_items = 0;
    int                      scroll_top = 0;
    int                      max_visible = 14;
    std::wstring             empty_message = L"No matching items";
    std::wstring             status_text;   // bottom status bar
    std::wstring             hints_text;    // centered bottom border cutout
    bool                     show_hotkeys = false;
    std::wstring             hotkeys_title = L" HOTKEYS ";
    std::vector<HotkeyEntry> hotkeys;
    bool                     show_sysinfo = false;
    std::wstring             sysinfo_title = L" SYSINFO ";
    std::vector<InfoRow>     sysinfo_rows;
    std::wstring             preview_title;
    std::wstring             preview_sub;
    const IconPixels*        preview_icon = nullptr; // optional 32x32 BGRA icon
    uint64_t                 preview_icon_id = 0;    // changes when icon bitmap changes
};

struct Callbacks {
    std::function<void(wchar_t)>                        on_char;
    std::function<void(WPARAM, bool, bool)>             on_keydown;
    std::function<void(int)>                            on_tab_click;
    std::function<void(int, bool, bool)>                on_row_click; // (row_in_view, right_btn, ctrl)
    std::function<void(int)>                            on_row_hover; // (row_in_view)
    std::function<void(int)>                            on_wheel;
    std::function<void()>                               on_focus_lost;
    std::function<void()>                               on_close;
    std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)> on_message;
};

// Reusable Far Manager–style Win32 + Direct2D/DirectWrite popup window.
class PopupWindow {
public:
    PopupWindow() = default;
    ~PopupWindow();
    PopupWindow(const PopupWindow&) = delete;
    PopupWindow& operator=(const PopupWindow&) = delete;

    bool create(HINSTANCE hinst, const wchar_t* class_name, const wchar_t* title, Callbacks cb);
    void configure(const Theme& theme, int width, int max_visible);
    void show_centered(const ViewModel& vm);
    void hide();
    void update_view(const ViewModel& vm);
    void invalidate();
    void invalidate_sysinfo();

    HWND hwnd() const { return hwnd_; }
    bool is_visible() const { return visible_; }

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK help_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK info_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    bool init_d2d();
    void release_d2d();
    void update_size();
    void update_help_window();
    void update_info_window();
    void render();
    void render_help();
    void render_info();

    static D2D1_COLOR_F color_from_rgb(uint32_t rgb, float a = 1.0f);

    HINSTANCE    hinst_ = nullptr;
    HWND         hwnd_ = nullptr;
    HWND         help_hwnd_ = nullptr;
    HWND         info_hwnd_ = nullptr;
    bool         visible_ = false;
    Theme        theme_;
    int          base_width_ = 1040;
    int          max_visible_ = 14;
    Callbacks    cb_;
    ViewModel    vm_;

    // Direct2D / DirectWrite resources
    Microsoft::WRL::ComPtr<ID2D1Factory>          d2d_factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwrite_factory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> help_rt_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> info_rt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     font_main_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     font_small_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject>   ellipsis_main_;
    Microsoft::WRL::ComPtr<IDWriteInlineObject>   ellipsis_small_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_bg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_border_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_title_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_input_bg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_input_fg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_prompt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_item_fg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_dim_fg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_sel_bg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_sel_fg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_match_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  brush_hint_;

    // Help window brushes
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  hbrush_bg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  hbrush_border_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  hbrush_title_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  hbrush_key_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  hbrush_desc_;

    // Right-side SysInfo window brushes
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_bg_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_border_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_title_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_label_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_val_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_bar_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>  ibrush_dim_;

    // Main window cached 32x32 selected-item icon bitmap
    Microsoft::WRL::ComPtr<ID2D1Bitmap>           status_icon_bmp_;
    uint64_t                                      status_icon_bmp_id_ = 0;

    // Cached layout metrics
    float dpi_scale_ = 1.0f;
    int   win_w_ = 1040;
    int   win_h_ = 460;
    int   help_w_ = 0;
    int   help_h_ = 0;
    bool  help_visible_ = false;
    int   help_x_ = 0;
    int   help_y_ = 0;
    int   info_w_ = 0;
    int   info_h_ = 0;
    bool  info_visible_ = false;
    int   info_x_ = 0;
    int   info_y_ = 0;
    float row_h_ = 27.0f;
    float input_h_ = 34.0f;
    float tab_h_ = 24.0f;
    float status_h_ = 24.0f;
    std::vector<D2D1_RECT_F> tab_rects_;
    D2D1_RECT_F close_rect_{};
    int   hovered_row_ = -1;
    int   hovered_tab_ = -1;
    bool  hovered_close_ = false;
    POINT last_mouse_pt_{-1, -1};
    bool  tracking_mouse_ = false;
};

} // namespace farui

#pragma once

#include "farui/widgets.h"
#include "farui/window.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace fire {

// Far Manager F3-style Quick File Viewer (Text / WIC Picture / Binary Hex dump).
// Loads files asynchronously on a background thread so Fire never blocks on slow I/O.
class FileViewerWindow {
public:
    FileViewerWindow();
    ~FileViewerWindow();

    void open(HINSTANCE hinst,
              const farui::Theme& theme,
              const std::wstring& file_path,
              std::function<void()> on_close = nullptr,
              bool topmost = false);
    // Docked non-activating Far Ctrl+Q Quick View side panel synced with Fire selection
    void open_side_panel(HINSTANCE hinst,
                         const farui::Theme& theme,
                         HWND anchor_hwnd,
                         const std::wstring& file_path,
                         bool topmost = true);
    void set_file(const std::wstring& file_path);
    void reposition_beside(HWND anchor_hwnd);
    void close();
    bool is_open() const { return win_.is_visible(); }

private:
    enum class ViewKind { Loading, Text, Image, Hex, Error };

    struct SharedState {
        std::mutex               mtx;
        std::atomic<bool>        alive{true};
        uint64_t                 load_gen = 0;
        ViewKind                 kind = ViewKind::Loading;
        uint64_t                 file_size = 0;
        bool                     truncated = false;
        std::vector<std::wstring> text_lines;
        std::vector<std::wstring> hex_lines;
        farui::IconPixels        image_pixels;
        uint32_t                 orig_img_w = 0;
        uint32_t                 orig_img_h = 0;
        uint64_t                 image_id = 0;
        std::wstring             error_msg;
    };

    void start_load();
    void draw(farui::Screen& screen, const farui::Theme& t);
    void paint_image(farui::Canvas& cv);
    void on_scroll(int top) { scroll_top_ = top; win_.invalidate(); }
    void on_keydown(WPARAM vk);
    void on_char(wchar_t ch);
    void jump_find_match(int dir);
    void copy_all_text();

    farui::Window win_;
    farui::Theme  theme_;
    bool          created_ = false;
    farui::Cells  close_area_{};
    farui::Cells  image_area_{}; // empty when no image is shown
    POINT         mouse_ = farui::kNoMouse;
    std::function<void()> on_close_;

    std::wstring file_path_;
    std::wstring file_name_;
    std::shared_ptr<SharedState> state_;

    int   scroll_top_ = 0;
    farui::ScrollBar scroll_bar_{};
    int   last_view_lines_ = 24;
    bool  show_line_nums_ = true;
    bool  wrap_lines_ = false;
    bool  force_hex_ = false;
    float img_zoom_ = 1.0f;
    bool  find_open_ = false;
    std::wstring find_query_;
    int   find_match_line_ = -1;
    std::wstring toast_;
    std::chrono::steady_clock::time_point toast_until_{};
};

} // namespace fire

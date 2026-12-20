#pragma once

#include "farui/text_viewer.h"
#include "farui/widgets.h"
#include "farui/window.h"
#include <atomic>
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
              farui::Window* parent = nullptr, // gets the focus back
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
    void on_keydown(WPARAM vk);
    bool shows_image() const;
    void attach_text(farui::WindowEvents& ev);

    farui::Window win_;
    farui::Theme  theme_;
    bool          created_ = false;
    farui::Cells  image_area_{}; // empty when no image is shown

    std::wstring file_path_;
    std::wstring file_name_;
    std::shared_ptr<SharedState> state_;

    farui::TextViewer text_;
    bool  show_line_nums_ = true;
    bool  force_hex_ = false;
    float img_zoom_ = 1.0f;
};

} // namespace fire

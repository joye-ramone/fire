#pragma once

#include "farui/text_viewer.h"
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

// Far-styled non-interactive command output viewer (resizable WindowMode::App).
// Streams stdout/stderr asynchronously via Win32 pipe + Job Object (clean process-tree kill).
class ConsoleWindow {
public:
    ConsoleWindow();
    ~ConsoleWindow();

    void open(HINSTANCE hinst,
              const farui::Theme& theme,
              const std::wstring& title,
              const std::wstring& command_line,
              const std::wstring& workdir = L"",
              farui::Window* parent = nullptr, // gets the focus back
              bool topmost = false,
              std::function<void()> on_close = nullptr); // also when it is opened again for something else
    void close();
    bool is_open() const { return win_.is_visible(); }

private:
    // Shared state owned via shared_ptr so detached reader threads can never UAF on destruction.
    struct SharedState {
        std::mutex               mtx;
        std::atomic<bool>        alive{true};
        uint64_t                 run_gen = 0;
        HANDLE                   job_handle = nullptr;
        std::vector<std::wstring> lines;
        std::wstring              partial_line;
        bool                      running = false;
        bool                      stopped_by_user = false;
        uint32_t                  exit_code = 0;
        double                    elapsed_sec = 0.0;
        std::chrono::steady_clock::time_point start_time{};
    };

    void start_process();
    void stop_process();
    static void append_chunk(SharedState& st, uint64_t gen, const std::string& bytes);
    static void on_process_done(SharedState& st, uint64_t gen, uint32_t exit_code);

    void draw(farui::Screen& screen, const farui::Theme& t);
    void on_keydown(WPARAM vk);

    farui::Window win_;
    farui::Theme  theme_;
    bool          created_ = false;
    std::function<void()> on_close_;

    std::wstring title_;
    std::wstring command_line_;
    std::wstring workdir_;

    std::shared_ptr<SharedState> state_;

    farui::TextViewer text_;
    int  saved_w_ = 0; // of the window when it was closed, in pixels
    int  saved_h_ = 0;
};

} // namespace fire

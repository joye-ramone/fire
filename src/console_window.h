#pragma once

#include "farui/window.h"
#include "farui/theme.h"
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
              std::function<void()> on_close = nullptr,
              bool topmost = false);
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
    void copy_all_output();
    static void append_chunk(SharedState& st, uint64_t gen, const std::string& bytes);
    static void on_process_done(SharedState& st, uint64_t gen, uint32_t exit_code);

    void paint(farui::Canvas& cv, const farui::Rect& bounds);
    void on_keydown(WPARAM vk);
    void on_char(wchar_t ch);
    void jump_find_match(int dir);

    farui::Window win_;
    farui::Theme  theme_;
    bool          created_ = false;
    farui::Rect   close_rc_{};
    bool          close_hovered_ = false;
    std::function<void()> on_close_;

    std::wstring title_;
    std::wstring command_line_;
    std::wstring workdir_;

    std::shared_ptr<SharedState> state_;

    int  scroll_top_ = 0;
    bool auto_scroll_ = true;
    int  last_view_lines_ = 20;
    bool wrap_lines_ = false;
    bool find_open_ = false;
    std::wstring find_query_;
    int  find_match_line_ = -1;
    int  saved_w_ = 1160;
    int  saved_h_ = 700;
    std::wstring toast_;
    std::chrono::steady_clock::time_point toast_until_{};
};

} // namespace fire

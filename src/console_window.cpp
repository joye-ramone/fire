#include "console_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

namespace fire {

namespace {

constexpr UINT   kMsgConsoleUpdate  = WM_APP + 60;
constexpr UINT   kTimerConsoleTick  = 201;
constexpr size_t kMaxConsoleLines   = 5000;
constexpr size_t kMaxPartialLineLen = 4096;

std::wstring decode_console_chunk(const std::string& raw) {
    if (raw.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (n <= 0) {
        cp = CP_OEMCP;
        flags = 0;
        n = MultiByteToWideChar(cp, flags, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    }
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(cp, flags, raw.data(), static_cast<int>(raw.size()), out.data(), n);
    return out;
}

std::wstring strip_ansi(const std::wstring& s) {
    if (s.find(L'\x1B') == std::wstring::npos) return s;
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\x1B' && i + 1 < s.size()) {
            if (s[i + 1] == L'[') {
                i += 2;
                while (i < s.size() && !(s[i] >= L'@' && s[i] <= L'~')) ++i;
                continue;
            }
            if (s[i + 1] == L']') {
                i += 2;
                while (i < s.size() && s[i] != L'\x07') {
                    if (s[i] == L'\x1B' && i + 1 < s.size() && s[i + 1] == L'\\') { ++i; break; }
                    ++i;
                }
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

} // namespace

ConsoleWindow::ConsoleWindow() : state_(std::make_shared<SharedState>()) {}

ConsoleWindow::~ConsoleWindow() {
    state_->alive.store(false);
    stop_process();
}

void ConsoleWindow::open(HINSTANCE hinst,
                         const farui::Theme& theme,
                         const std::wstring& title,
                         const std::wstring& command_line,
                         const std::wstring& workdir,
                         std::function<void()> on_close,
                         bool topmost) {
    theme_ = theme;
    title_ = title;
    command_line_ = command_line;
    workdir_ = workdir;
    on_close_ = std::move(on_close);

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_draw = [this](farui::Screen& screen, const farui::Theme& t) { draw(screen, t); };
        ev.on_keydown = [this](WPARAM vk, bool, bool) { on_keydown(vk); };
        ev.on_char = [this](wchar_t ch) { on_char(ch); };
        ev.on_mouse_leave = [this]() { mouse_ = farui::kNoMouse; win_.invalidate(); };
        ev.on_mouse_move = [this](int x, int y) { mouse_ = { x, y }; win_.invalidate(); };
        ev.on_mouse_down = [this](int x, int y, bool right, bool) {
            if (!right && close_area_.contains(x, y)) close();
        };
        ev.on_wheel = [this](int delta) {
            int step = 3;
            int total = 0;
            {
                std::lock_guard<std::mutex> lock(state_->mtx);
                total = static_cast<int>(state_->lines.size()) + (state_->partial_line.empty() ? 0 : 1);
            }
            int max_scroll = std::max(0, total - last_view_lines_);
            if (delta < 0) {
                scroll_top_ = std::min(max_scroll, scroll_top_ + step);
                if (scroll_top_ >= max_scroll) auto_scroll_ = true;
            } else if (delta > 0) {
                scroll_top_ = std::max(0, scroll_top_ - step);
                auto_scroll_ = false;
            }
            win_.invalidate();
        };
        ev.on_message = [this](UINT msg, WPARAM wp, LPARAM, LRESULT& out) {
            if (msg == WM_CLOSE) { close(); out = 0; return true; }
            if (msg == kMsgConsoleUpdate) {
                if (auto_scroll_) {
                    std::lock_guard<std::mutex> lock(state_->mtx);
                    int total = static_cast<int>(state_->lines.size()) + (state_->partial_line.empty() ? 0 : 1);
                    scroll_top_ = std::max(0, total - last_view_lines_);
                }
                win_.invalidate();
                out = 0;
                return true;
            }
            if (msg == WM_TIMER && wp == kTimerConsoleTick) {
                bool still_running = false;
                {
                    std::lock_guard<std::mutex> lock(state_->mtx);
                    still_running = state_->running;
                    if (still_running) {
                        state_->elapsed_sec = std::chrono::duration<double>(
                            std::chrono::steady_clock::now() - state_->start_time).count();
                    }
                }
                if (!still_running) KillTimer(win_.hwnd(), kTimerConsoleTick);
                win_.invalidate();
                out = 0;
                return true;
            }
            return false;
        };

        farui::add_scrollbar_mouse(win_, ev, scroll_bar_, [this](int top) {
            scroll_top_ = top;
            auto_scroll_ = top >= scroll_bar_.total - scroll_bar_.visible; // at the end, it follows the output
            win_.invalidate();
        });

        if (!win_.create(hinst, L"FireConsoleWindowClass", L"Fire Console",
                         farui::WindowMode::App, 1160, 700, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    win_.move_to_cursor_monitor();
    float s = win_.dpi_scale();
    SIZE size = win_.whole_cells(saved_w_ > 0 ? saved_w_ : static_cast<int>(std::round(1160.0f * s)),
                                 saved_h_ > 0 ? saved_h_ : static_cast<int>(std::round(700.0f * s)));
    win_.show_centered(size.cx, size.cy, 0.08f);
    find_open_ = false;
    find_query_.clear();
    find_match_line_ = -1;
    start_process();
}

void ConsoleWindow::close() {
    if (win_.hwnd()) {
        saved_w_ = win_.width();
        saved_h_ = win_.height();
        KillTimer(win_.hwnd(), kTimerConsoleTick);
    }
    stop_process();
    win_.hide();
    auto cb = std::move(on_close_);
    on_close_ = nullptr;
    if (cb) cb();
}

void ConsoleWindow::stop_process() {
    HANDLE job = nullptr;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        ++state_->run_gen;
        job = state_->job_handle;
        state_->job_handle = nullptr;
        if (state_->running) {
            state_->running = false;
            state_->stopped_by_user = true;
            state_->elapsed_sec = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - state_->start_time).count();
        }
    }
    // Terminating the job closes the child's write end of the pipe, unblocking ReadFile cleanly.
    // The reader thread owns closing h_read so we never close a handle in active ReadFile use.
    if (job) {
        TerminateJobObject(job, 1);
        CloseHandle(job);
    }
}

void ConsoleWindow::start_process() {
    stop_process();

    uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        gen = ++state_->run_gen;
        state_->lines.clear();
        state_->partial_line.clear();
        state_->running = true;
        state_->stopped_by_user = false;
        state_->exit_code = 0;
        state_->elapsed_sec = 0.0;
        state_->start_time = std::chrono::steady_clock::now();
    }
    scroll_top_ = 0;
    auto_scroll_ = true;
    toast_.clear();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE h_read = nullptr;
    HANDLE h_write = nullptr;
    if (!CreatePipe(&h_read, &h_write, &sa, 0)) {
        std::lock_guard<std::mutex> lock(state_->mtx);
        state_->lines.push_back(L"[Error] Failed to create output pipe.");
        state_->running = false;
        win_.invalidate();
        return;
    }
    SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    // Redirect stdin to NUL so any CLI prompt receives immediate EOF instead of hanging
    HANDLE h_nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &sa, OPEN_EXISTING, 0, nullptr);
    SetEnvironmentVariableW(L"GIT_TERMINAL_PROMPT", L"0");

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = h_write;
    si.hStdError = h_write;
    si.hStdInput = (h_nul != INVALID_HANDLE_VALUE) ? h_nul : GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = command_line_;
    const wchar_t* wd = workdir_.empty() ? nullptr : workdir_.c_str();

    BOOL ok = CreateProcessW(
        nullptr, cmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr, wd, &si, &pi);

    CloseHandle(h_write);
    if (h_nul != INVALID_HANDLE_VALUE) CloseHandle(h_nul);

    if (!ok) {
        DWORD err = GetLastError();
        CloseHandle(h_read);
        if (job) CloseHandle(job);
        std::lock_guard<std::mutex> lock(state_->mtx);
        state_->lines.push_back(L"[Error] Failed to start process (Win32 error " + std::to_wstring(err) + L").");
        state_->lines.push_back(L"Command: " + command_line_);
        state_->running = false;
        state_->exit_code = err;
        win_.invalidate();
        return;
    }

    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        state_->job_handle = job;
    }

    if (win_.hwnd()) {
        SetTimer(win_.hwnd(), kTimerConsoleTick, 200, nullptr);
    }

    HWND target_hwnd = win_.hwnd();
    HANDLE proc = pi.hProcess;
    auto st = state_;

    std::thread([st, gen, h_read, proc, target_hwnd]() {
        char buf[4096];
        DWORD nread = 0;
        while (ReadFile(h_read, buf, sizeof(buf), &nread, nullptr) && nread > 0) {
            if (!st->alive.load()) break;
            append_chunk(*st, gen, std::string(buf, nread));
            if (target_hwnd && st->alive.load()) {
                PostMessageW(target_hwnd, kMsgConsoleUpdate, 0, 0);
            }
        }
        CloseHandle(h_read); // reader thread exclusively owns h_read

        WaitForSingleObject(proc, 3000);
        DWORD code = 0;
        GetExitCodeProcess(proc, &code);
        CloseHandle(proc);

        if (st->alive.load()) {
            on_process_done(*st, gen, code);
            if (target_hwnd && st->alive.load()) {
                PostMessageW(target_hwnd, kMsgConsoleUpdate, 0, 0);
            }
        }
    }).detach();
}

void ConsoleWindow::append_chunk(SharedState& st, uint64_t gen, const std::string& bytes) {
    std::wstring w = strip_ansi(decode_console_chunk(bytes));
    if (w.empty()) return;

    std::lock_guard<std::mutex> lock(st.mtx);
    if (gen != st.run_gen) return;

    for (size_t i = 0; i < w.size(); ++i) {
        wchar_t ch = w[i];
        if (ch == L'\r') {
            if (i + 1 < w.size() && w[i + 1] == L'\n') {
                st.lines.push_back(std::move(st.partial_line));
                st.partial_line.clear();
                ++i;
            } else {
                st.partial_line.clear();
            }
        } else if (ch == L'\n') {
            st.lines.push_back(std::move(st.partial_line));
            st.partial_line.clear();
        } else if (ch == L'\t') {
            st.partial_line.append(L"    ");
        } else if (ch >= 0x20) {
            st.partial_line.push_back(ch);
            if (st.partial_line.size() >= kMaxPartialLineLen) {
                st.lines.push_back(std::move(st.partial_line));
                st.partial_line.clear();
            }
        }
    }

    if (st.lines.size() > kMaxConsoleLines) {
        size_t drop = st.lines.size() - kMaxConsoleLines;
        st.lines.erase(st.lines.begin(), st.lines.begin() + static_cast<ptrdiff_t>(drop));
    }
}

void ConsoleWindow::on_process_done(SharedState& st, uint64_t gen, uint32_t exit_code) {
    HANDLE job = nullptr;
    {
        std::lock_guard<std::mutex> lock(st.mtx);
        if (gen != st.run_gen) return;
        if (!st.partial_line.empty()) {
            st.lines.push_back(std::move(st.partial_line));
            st.partial_line.clear();
        }
        st.running = false;
        st.exit_code = exit_code;
        st.elapsed_sec = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - st.start_time).count();
        job = st.job_handle;
        st.job_handle = nullptr;
    }
    if (job) CloseHandle(job);
}

void ConsoleWindow::copy_all_output() {
    std::wstring all;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        for (const auto& ln : state_->lines) {
            all.append(ln);
            all.append(L"\r\n");
        }
        if (!state_->partial_line.empty()) all.append(state_->partial_line);
    }
    if (all.empty()) return;

    if (OpenClipboard(win_.hwnd())) {
        EmptyClipboard();
        size_t bytes = (all.size() + 1) * sizeof(wchar_t);
        HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hmem) {
            void* dst = GlobalLock(hmem);
            if (dst) {
                memcpy(dst, all.c_str(), bytes);
                GlobalUnlock(hmem);
                if (!SetClipboardData(CF_UNICODETEXT, hmem)) {
                    GlobalFree(hmem);
                }
            } else {
                GlobalFree(hmem);
            }
        }
        CloseClipboard();
        toast_ = L"Copied to clipboard";
        toast_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        win_.invalidate();
    }
}

void ConsoleWindow::on_char(wchar_t ch) {
    if (!find_open_) return;
    if (ch >= 32 && ch != 127) {
        find_query_.push_back(ch);
        jump_find_match(0);
        win_.invalidate();
    }
}

void ConsoleWindow::jump_find_match(int dir) {
    if (find_query_.empty()) {
        find_match_line_ = -1;
        return;
    }
    std::wstring qlo = find_query_;
    for (auto& c : qlo) c = static_cast<wchar_t>(towlower(c));

    std::lock_guard<std::mutex> lock(state_->mtx);
    int n = static_cast<int>(state_->lines.size());
    if (n == 0) { find_match_line_ = -1; return; }

    auto matches_at = [&](int idx) -> bool {
        const auto& ln = state_->lines[idx];
        if (ln.size() < qlo.size()) return false;
        std::wstring lo = ln;
        for (auto& c : lo) c = static_cast<wchar_t>(towlower(c));
        return lo.find(qlo) != std::wstring::npos;
    };

    int start = (find_match_line_ < 0 || find_match_line_ >= n) ? 0 : find_match_line_;
    if (dir > 0) start = (start + 1) % n;
    else if (dir < 0) start = (start - 1 + n) % n;

    for (int step = 0; step < n; ++step) {
        int idx = (dir < 0) ? ((start - step + n) % n) : ((start + step) % n);
        if (matches_at(idx)) {
            find_match_line_ = idx;
            auto_scroll_ = false;
            scroll_top_ = std::max(0, idx - last_view_lines_ / 3);
            return;
        }
    }
    find_match_line_ = -1;
}

void ConsoleWindow::on_keydown(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (ctrl && vk == 'F') {
        find_open_ = !find_open_;
        if (!find_open_) find_match_line_ = -1;
        win_.invalidate();
        return;
    }

    if (find_open_) {
        if (vk == VK_ESCAPE) {
            find_open_ = false;
            find_match_line_ = -1;
            win_.invalidate();
            return;
        }
        if (vk == VK_BACK) {
            if (!find_query_.empty()) {
                find_query_.pop_back();
                jump_find_match(0);
                win_.invalidate();
            }
            return;
        }
        if (vk == VK_RETURN || vk == VK_F3) {
            jump_find_match(shift ? -1 : 1);
            win_.invalidate();
            return;
        }
        return;
    }

    if (vk == VK_ESCAPE) {
        close();
        return;
    }

    if (vk == VK_F3 && !find_query_.empty()) {
        jump_find_match(shift ? -1 : 1);
        win_.invalidate();
        return;
    }

    if (!ctrl && vk == 'W') {
        wrap_lines_ = !wrap_lines_;
        toast_ = wrap_lines_ ? L"Wrap: ON" : L"Wrap: OFF";
        toast_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1200);
        win_.invalidate();
        return;
    }

    if (ctrl && vk == 'C') {
        bool is_running = false;
        {
            std::lock_guard<std::mutex> lock(state_->mtx);
            is_running = state_->running;
        }
        if (is_running && !shift) {
            stop_process();
            {
                std::lock_guard<std::mutex> lock(state_->mtx);
                state_->lines.push_back(L"^C  [Stopped by user]");
            }
            win_.invalidate();
        } else {
            copy_all_output();
        }
        return;
    }

    if (vk == VK_F5 || (!ctrl && vk == 'R')) {
        start_process();
        return;
    }

    int total = 0;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        total = static_cast<int>(state_->lines.size()) + (state_->partial_line.empty() ? 0 : 1);
    }
    int max_scroll = std::max(0, total - last_view_lines_);

    switch (vk) {
        case VK_UP:
            scroll_top_ = std::max(0, scroll_top_ - 1);
            auto_scroll_ = false;
            win_.invalidate();
            break;
        case VK_DOWN:
            scroll_top_ = std::min(max_scroll, scroll_top_ + 1);
            if (scroll_top_ >= max_scroll) auto_scroll_ = true;
            win_.invalidate();
            break;
        case VK_PRIOR:
            scroll_top_ = std::max(0, scroll_top_ - last_view_lines_);
            auto_scroll_ = false;
            win_.invalidate();
            break;
        case VK_NEXT:
            scroll_top_ = std::min(max_scroll, scroll_top_ + last_view_lines_);
            if (scroll_top_ >= max_scroll) auto_scroll_ = true;
            win_.invalidate();
            break;
        case VK_HOME:
            scroll_top_ = 0;
            auto_scroll_ = false;
            win_.invalidate();
            break;
        case VK_END:
            scroll_top_ = max_scroll;
            auto_scroll_ = true;
            win_.invalidate();
            break;
    }
}

// The rows: frame, the command, line, the output, what is searched for, frame.
void ConsoleWindow::draw(farui::Screen& screen, const farui::Theme& t) {
    const farui::Cells all{ 0, 0, screen.cols(), screen.rows() };
    const farui::Cells text{ 2, 3, all.w - 4, std::max(1, all.h - 4 - (find_open_ ? 1 : 0)) };
    const int vis = last_view_lines_ = text.h;

    bool is_running = false;
    bool stopped = false;
    uint32_t code = 0;
    double secs = 0.0;
    int total = 0;
    std::vector<std::wstring> vis_lines;

    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        is_running = state_->running;
        stopped = state_->stopped_by_user;
        code = state_->exit_code;
        secs = state_->elapsed_sec;

        int full_cnt = static_cast<int>(state_->lines.size());
        bool has_partial = !state_->partial_line.empty();
        total = full_cnt + (has_partial ? 1 : 0);
        int max_scroll = std::max(0, total - vis);
        if (auto_scroll_) scroll_top_ = max_scroll;
        else scroll_top_ = std::clamp(scroll_top_, 0, max_scroll);

        vis_lines.reserve(static_cast<size_t>(vis));
        for (int i = 0; i < vis; ++i) {
            int idx = scroll_top_ + i;
            if (idx >= total) break;
            if (idx < full_cnt) vis_lines.push_back(state_->lines[idx]);
            else vis_lines.push_back(state_->partial_line);
        }
    }

    wchar_t time_buf[32]{};
    swprintf_s(time_buf, L"%.1fs", secs);

    std::wstring status_tag;
    if (is_running) {
        status_tag = L" [RUNNING " + std::wstring(time_buf) + L"]";
    } else if (stopped) {
        status_tag = L" [STOPPED " + std::wstring(time_buf) + L"]";
    } else {
        status_tag = L" [EXIT " + std::to_wstring(code) + L" \u00B7 " + std::wstring(time_buf) + L"]";
    }

    std::wstring box_title = L" CONSOLE: " + title_ + status_tag + L" ";
    std::wstring hints = is_running
        ? L" Ctrl+C:Stop  Ctrl+F:Find  W:Wrap  F5/R:Re-run  Esc:Close "
        : L" Ctrl+C:Copy  Ctrl+F:Find  W:Wrap  F5/R:Re-run  Esc:Close ";

    close_area_ = draw_frame(screen, t, all, { .title = box_title, .hints = hints, .close = true, .mouse = mouse_ });
    std::wstring command = workdir_ + L"> " + command_line_;
    bool toast = !toast_.empty() && std::chrono::steady_clock::now() < toast_until_;
    draw_header_line(screen, t, { 1, 1, all.w - 2, 1 }, command, toast ? toast_ : std::wstring());
    draw_separator(screen, t, all, 2);

    if (total == 0) {
        put_aligned(screen, { text.x, text.y + text.h / 2, text.w, 1 }, is_running ? L"Running..." : L"(no output)",
                    farui::Align::Center, t.item_dim_fg, t.bg);
    } else {
        draw_text_view(screen, t, text, {
            .lines = vis_lines, .first = scroll_top_, .found = find_match_line_, .wrap = wrap_lines_,
            .color = [&t](const std::wstring& line) {
                bool bad = line.rfind(L"[Error]", 0) == 0 || line.rfind(L"^C", 0) == 0;
                return bad ? 0xFF6666u : t.item_fg;
            } });
    }
    if (find_open_) draw_find_line(screen, t, { 1, text.bottom(), all.w - 2, 1 }, find_query_, find_match_line_);
    scroll_bar_ = draw_scroll_bar(screen, t, { all.w - 1, text.y, 1, text.h }, total, vis, scroll_top_);
}

} // namespace fire

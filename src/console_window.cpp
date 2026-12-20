#include "console_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>
#include <utility>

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
                         farui::Window* parent,
                         bool topmost,
                         std::function<void()> on_close) {
    if (auto cb = std::exchange(on_close_, nullptr)) cb(); // what it has shown until now ends here
    theme_ = theme;
    title_ = title;
    command_line_ = command_line;
    workdir_ = workdir;
    on_close_ = std::move(on_close);

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_draw = [this](farui::Screen& screen, const farui::Theme& t) { draw(screen, t); };
        ev.on_keydown = [this](WPARAM vk, bool, bool) { on_keydown(vk); };
        ev.on_close = [this]() { close(); };
        ev.on_message = [this](UINT msg, WPARAM wp, LPARAM, LRESULT& out) {
            if (msg == kMsgConsoleUpdate) {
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

        text_.follows = true;
        text_.line_color = [](const std::wstring& line, const farui::Theme& t) {
            bool bad = line.rfind(L"[Error]", 0) == 0 || line.rfind(L"^C", 0) == 0;
            return bad ? 0xFF6666u : t.item_fg;
        };
        text_.attach(win_, ev, [this](const farui::TextViewer::Read& read) {
            std::lock_guard<std::mutex> lock(state_->mtx);
            auto& lines = state_->lines;
            auto& partial = state_->partial_line;
            if (partial.empty()) {
                read(lines);
                return;
            }
            lines.push_back(std::move(partial)); // for now: it is not at its end yet
            read(lines);
            partial = std::move(lines.back());
            lines.pop_back();
        });

        if (!win_.create(hinst, L"FireConsoleWindowClass", L"Fire Console",
                         farui::WindowMode::App, 1160, 700, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    win_.set_parent(parent);
    win_.move_to_cursor_monitor();
    float s = win_.dpi_scale();
    SIZE size = win_.whole_cells(saved_w_ > 0 ? saved_w_ : static_cast<int>(std::round(1160.0f * s)),
                                 saved_h_ > 0 ? saved_h_ : static_cast<int>(std::round(700.0f * s)));
    win_.show_centered(size.cx, size.cy, 0.08f);
    text_.reset();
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
    if (auto cb = std::exchange(on_close_, nullptr)) cb();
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
    text_.to_start();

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

void ConsoleWindow::on_keydown(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (ctrl && !shift && vk == 'C' && !text_.finding()) { // stops what is running, otherwise it copies
        bool is_running = false;
        {
            std::lock_guard<std::mutex> lock(state_->mtx);
            is_running = state_->running;
        }
        if (is_running) {
            stop_process();
            {
                std::lock_guard<std::mutex> lock(state_->mtx);
                state_->lines.push_back(L"^C  [Stopped by user]");
            }
            win_.invalidate();
            return;
        }
    }
    if (text_.key(vk)) return;
    if (vk == VK_ESCAPE) close();
    else if (vk == VK_F5 || (!ctrl && vk == 'R')) start_process();
}

void ConsoleWindow::draw(farui::Screen& screen, const farui::Theme& t) {
    bool is_running = false;
    bool stopped = false;
    bool empty = false;
    uint32_t code = 0;
    double secs = 0.0;
    {
        std::lock_guard<std::mutex> lock(state_->mtx);
        is_running = state_->running;
        stopped = state_->stopped_by_user;
        empty = state_->lines.empty() && state_->partial_line.empty();
        code = state_->exit_code;
        secs = state_->elapsed_sec;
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

    win_.draw_frame(screen, t, { .title = box_title, .hints = hints, .close = true });
    text_.draw(screen, t, workdir_ + L"> " + command_line_);
    if (!empty) return;
    const farui::Cells& area = text_.text_area();
    put_aligned(screen, { area.x, area.y + area.h / 2, area.w, 1 }, is_running ? L"Running..." : L"(no output)",
                farui::Align::Center, t.item_dim_fg, t.bg);
}

} // namespace fire

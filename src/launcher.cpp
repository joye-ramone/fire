#include "launcher.h"
#include "calc.h"

#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <powrprof.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cwctype>
#include <fstream>
#include <sstream>

namespace fire {

namespace {

void copy_text_to_clipboard(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* dst = GlobalLock(mem);
        if (dst) {
            memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

std::wstring lower_ext(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return {};
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext;
}

static bool get_audio_endpoint(EDataFlow flow, ERole role, Microsoft::WRL::ComPtr<IAudioEndpointVolume>& ep) {
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(enumerator.GetAddressOf())))) {
        return false;
    }
    Microsoft::WRL::ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(flow, role, device.GetAddressOf()))) {
        return false;
    }
    return SUCCEEDED(device->Activate(
        __uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
        reinterpret_cast<void**>(ep.GetAddressOf())));
}

} // namespace

VolumeState get_system_volume() {
    VolumeState st;
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> ep;
    if (!get_audio_endpoint(eRender, eConsole, ep)) return st;

    float level = 0.0f;
    BOOL muted = FALSE;
    if (SUCCEEDED(ep->GetMasterVolumeLevelScalar(&level))) {
        st.percent = static_cast<int>(std::lround(level * 100.0f));
    }
    if (SUCCEEDED(ep->GetMute(&muted))) {
        st.muted = (muted != FALSE);
    }
    return st;
}

VolumeState adjust_system_volume(int delta_percent, bool toggle_mute) {
    VolumeState st;
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> ep;
    if (!get_audio_endpoint(eRender, eConsole, ep)) return st;

    BOOL muted = FALSE;
    ep->GetMute(&muted);

    if (toggle_mute) {
        muted = !muted;
        ep->SetMute(muted, nullptr);
    }

    float level = 0.0f;
    if (SUCCEEDED(ep->GetMasterVolumeLevelScalar(&level))) {
        if (delta_percent != 0) {
            // Unmute automatically when stepping volume up
            if (delta_percent > 0 && muted) {
                muted = FALSE;
                ep->SetMute(FALSE, nullptr);
            }
            float next = std::clamp(level + (delta_percent / 100.0f), 0.0f, 1.0f);
            ep->SetMasterVolumeLevelScalar(next, nullptr);
            level = next;
        }
        st.percent = static_cast<int>(std::lround(level * 100.0f));
    }
    st.muted = (muted != FALSE);
    return st;
}

int get_mic_mute() {
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> ep;
    if (!get_audio_endpoint(eCapture, eCommunications, ep) &&
        !get_audio_endpoint(eCapture, eConsole, ep)) {
        return -1;
    }
    BOOL muted = FALSE;
    if (FAILED(ep->GetMute(&muted))) return -1;
    return muted ? 1 : 0;
}

int toggle_mic_mute() {
    int cur = get_mic_mute();
    if (cur < 0) return -1;
    BOOL target = (cur == 0) ? TRUE : FALSE;

    // Apply to both Communications and Console default capture endpoints if present.
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> ep_comm, ep_cons;
    if (get_audio_endpoint(eCapture, eCommunications, ep_comm)) {
        ep_comm->SetMute(target, nullptr);
    }
    if (get_audio_endpoint(eCapture, eConsole, ep_cons)) {
        ep_cons->SetMute(target, nullptr);
    }
    return target ? 1 : 0;
}

bool is_autostart_enabled() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    bool exists = (RegQueryValueExW(hkey, L"FireLauncher", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS);
    RegCloseKey(hkey);
    return exists;
}

bool toggle_autostart() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE | KEY_READ, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    bool now_enabled = false;
    if (is_autostart_enabled()) {
        RegDeleteValueW(hkey, L"FireLauncher");
        now_enabled = false;
    } else {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring val = L"\"" + std::wstring(exe) + L"\"";
        RegSetValueExW(hkey, L"FireLauncher", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        now_enabled = true;
    }
    RegCloseKey(hkey);
    return now_enabled;
}

void send_ctrl_v() {
    Sleep(40); // allow previous window to regain focus after Fire hides
    INPUT inputs[4]{};
    inputs[0].type = INPUT_KEYBOARD; inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD; inputs[1].ki.wVk = 'V';
    inputs[2].type = INPUT_KEYBOARD; inputs[2].ki.wVk = 'V';        inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3].type = INPUT_KEYBOARD; inputs[3].ki.wVk = VK_CONTROL; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, inputs, sizeof(INPUT));
}

// Minimal COM declaration for Windows IPolicyConfig (used to switch default audio output device).
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

static const CLSID CLSID_CPolicyConfigClient = {
    0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}
};

bool set_default_audio_output(const std::wstring& device_id) {
    Microsoft::WRL::ComPtr<IPolicyConfig> cfg;
    if (FAILED(CoCreateInstance(CLSID_CPolicyConfigClient, nullptr, CLSCTX_ALL,
                                __uuidof(IPolicyConfig), reinterpret_cast<void**>(cfg.GetAddressOf())))) {
        return false;
    }
    HRESULT hr1 = cfg->SetDefaultEndpoint(device_id.c_str(), eConsole);
    cfg->SetDefaultEndpoint(device_id.c_str(), eMultimedia);
    cfg->SetDefaultEndpoint(device_id.c_str(), eCommunications);
    return SUCCEEDED(hr1);
}

std::wstring get_notes_path() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) path = path.substr(0, slash + 1);
    return path + L"fire_notes.md";
}

void append_quick_note(const std::wstring& note_text) {
    std::wstring path = get_notes_path();
    auto now = std::time(nullptr);
    std::tm tm_val{};
    localtime_s(&tm_val, &now);
    wchar_t ts[32]{};
    wcsftime(ts, 32, L"%Y-%m-%d %H:%M", &tm_val);

    std::wstring line = L"- [" + std::wstring(ts) + L"] " + note_text + L"\r\n";
    int len = WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return;
    std::string utf8(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), utf8.data(), len, nullptr, nullptr);

    std::ofstream f(path, std::ios::binary | std::ios::app);
    if (f.is_open()) f.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
}

static BOOL CALLBACK collect_monitors_cb(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<HMONITOR>*>(lp);
    list->push_back(hmon);
    return TRUE;
}

bool tile_window(HWND target, const std::wstring& mode) {
    if (!target || !IsWindow(target)) return false;

    if (mode == L"tile:topmost") {
        LONG ex = GetWindowLongW(target, GWL_EXSTYLE);
        bool is_top = (ex & WS_EX_TOPMOST) != 0;
        SetWindowPos(target, is_top ? HWND_NOTOPMOST : HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetForegroundWindow(target);
        return true;
    }

    if (mode == L"tile:max") {
        ShowWindow(target, IsZoomed(target) ? SW_RESTORE : SW_MAXIMIZE);
        SetForegroundWindow(target);
        return true;
    }

    HMONITOR cur_mon = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(cur_mon, &mi)) return false;

    RECT wa = mi.rcWork;
    int mw = wa.right - wa.left;
    int mh = wa.bottom - wa.top;

    if (mode == L"tile:nextmon") {
        std::vector<HMONITOR> mons;
        EnumDisplayMonitors(nullptr, nullptr, &collect_monitors_cb, reinterpret_cast<LPARAM>(&mons));
        if (mons.size() < 2) return false;
        size_t idx = 0;
        for (size_t i = 0; i < mons.size(); ++i) {
            if (mons[i] == cur_mon) { idx = (i + 1) % mons.size(); break; }
        }
        MONITORINFO nmi{};
        nmi.cbSize = sizeof(nmi);
        if (!GetMonitorInfoW(mons[idx], &nmi)) return false;

        bool was_max = (IsZoomed(target) != FALSE);
        RECT wr{};
        GetWindowRect(target, &wr);
        int ww = std::min<int>(wr.right - wr.left, nmi.rcWork.right - nmi.rcWork.left);
        int wh = std::min<int>(wr.bottom - wr.top, nmi.rcWork.bottom - nmi.rcWork.top);
        int nx = nmi.rcWork.left + ((nmi.rcWork.right - nmi.rcWork.left) - ww) / 2;
        int ny = nmi.rcWork.top + ((nmi.rcWork.bottom - nmi.rcWork.top) - wh) / 2;
        ShowWindow(target, SW_RESTORE);
        SetWindowPos(target, nullptr, nx, ny, ww, wh, SWP_NOZORDER);
        if (was_max) ShowWindow(target, SW_MAXIMIZE);
        SetForegroundWindow(target);
        return true;
    }

    int x = wa.left, y = wa.top, w = mw, h = mh;
    if (mode == L"tile:left") {
        w = mw / 2;
    } else if (mode == L"tile:right") {
        x = wa.left + mw / 2;
        w = mw - mw / 2;
    } else if (mode == L"tile:top") {
        h = mh / 2;
    } else if (mode == L"tile:bottom") {
        y = wa.top + mh / 2;
        h = mh - mh / 2;
    } else if (mode == L"tile:center") {
        w = static_cast<int>(mw * 0.75f);
        h = static_cast<int>(mh * 0.80f);
        x = wa.left + (mw - w) / 2;
        y = wa.top + (mh - h) / 2;
    } else {
        return false;
    }

    ShowWindow(target, SW_RESTORE);
    SetWindowPos(target, nullptr, x, y, w, h, SWP_NOZORDER);
    SetForegroundWindow(target);
    return true;
}

SpecialAction execute_item(const Item& item, bool run_as_admin, int volume_step) {
    if (item.target == L"fire:config") return SpecialAction::OpenConfig;
    if (item.target == L"fire:reload") return SpecialAction::Reload;
    if (item.target == L"fire:exit")   return SpecialAction::Exit;
    if (item.target == L"fire:autostart") {
        toggle_autostart();
        return SpecialAction::KeepOpen;
    }

    // Calculator result or Clipboard history item -> copy to clipboard
    if (item.kind == SourceKind::Calc || item.kind == SourceKind::Clip) {
        copy_text_to_clipboard(item.target);
        return SpecialAction::None;
    }

    // Snippets, built-in generators & clipboard transforms -> copy to clipboard
    if (item.kind == SourceKind::Snippet || item.kind == SourceKind::Transform) {
        if (item.target == L"gen:uuid") {
            GUID g{};
            if (SUCCEEDED(CoCreateGuid(&g))) {
                wchar_t buf[64]{};
                swprintf_s(buf, L"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                           g.Data1, g.Data2, g.Data3,
                           g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                           g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
                copy_text_to_clipboard(buf);
            }
            return SpecialAction::None;
        }
        if (item.target == L"gen:unix") {
            using namespace std::chrono;
            auto sec = duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
            copy_text_to_clipboard(std::to_wstring(sec));
            return SpecialAction::None;
        }
        if (item.target == L"gen:iso") {
            auto now = std::time(nullptr);
            std::tm tm_val{};
            localtime_s(&tm_val, &now);
            wchar_t buf[64]{};
            wcsftime(buf, 64, L"%Y-%m-%dT%H:%M:%S", &tm_val);
            copy_text_to_clipboard(buf);
            return SpecialAction::None;
        }
        if (item.target.rfind(L"tf:", 0) == 0) {
            std::wstring clip_text;
            if (OpenClipboard(nullptr)) {
                HANDLE h = GetClipboardData(CF_UNICODETEXT);
                if (h) {
                    const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(h));
                    if (ptr) {
                        clip_text.assign(ptr);
                        GlobalUnlock(h);
                    }
                }
                CloseClipboard();
            }
            if (auto out = apply_text_transform(item.target, clip_text)) {
                copy_text_to_clipboard(*out);
            }
            return SpecialAction::None;
        }
        copy_text_to_clipboard(item.target);
        return SpecialAction::None;
    }

    // Audio output device switcher -> set default playback device & keep open
    if (item.kind == SourceKind::Audio) {
        set_default_audio_output(item.target);
        return SpecialAction::KeepOpen;
    }

    // Running process or listening port -> terminate PID and refresh
    if ((item.kind == SourceKind::Proc || item.kind == SourceKind::Port) && item.pid != 0) {
        HANDLE hproc = OpenProcess(PROCESS_TERMINATE, FALSE, item.pid);
        if (hproc) {
            TerminateProcess(hproc, 1);
            CloseHandle(hproc);
        }
        return SpecialAction::RefreshProcs;
    }

    // Windows Service -> start or stop via elevated sc.exe
    if (item.kind == SourceKind::Service) {
        bool stop = (item.target.rfind(L"svc:stop:", 0) == 0);
        bool start = (item.target.rfind(L"svc:start:", 0) == 0);
        if (stop || start) {
            std::wstring svc_name = item.target.substr(stop ? 9 : 10);
            std::wstring args = std::wstring(stop ? L"stop \"" : L"start \"") + svc_name + L"\"";
            ShellExecuteW(nullptr, L"runas", L"sc.exe", args.c_str(), nullptr, SW_HIDE);
        }
        return SpecialAction::None;
    }

    // Repo folder: Enter opens Explorer, Ctrl+Enter opens Windows Terminal in repo
    if (item.kind == SourceKind::Repo) {
        if (run_as_admin) {
            std::wstring wt_args = L"-d \"" + item.target + L"\"";
            ShellExecuteW(nullptr, L"open", L"wt.exe", wt_args.c_str(), item.target.c_str(), SW_SHOWNORMAL);
        } else {
            ShellExecuteW(nullptr, L"open", item.target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        return SpecialAction::None;
    }

    // Open Window Switcher -> restore & activate
    if (item.kind == SourceKind::Window && item.hwnd_val != 0) {
        HWND target_hwnd = reinterpret_cast<HWND>(item.hwnd_val);
        if (IsWindow(target_hwnd)) {
            if (IsIconic(target_hwnd)) {
                ShowWindow(target_hwnd, SW_RESTORE);
            }
            SetForegroundWindow(target_hwnd);
        }
        return SpecialAction::None;
    }

    // Built-in System / Power actions
    if (item.kind == SourceKind::System) {
        if (item.target == L"sys:lock") {
            LockWorkStation();
            return SpecialAction::None;
        }
        if (item.target == L"sys:sleep") {
            SetSuspendState(FALSE, FALSE, FALSE);
            return SpecialAction::None;
        }
        if (item.target == L"sys:signout") {
            ExitWindowsEx(EWX_LOGOFF, 0);
            return SpecialAction::None;
        }
        if (item.target == L"sys:restart") {
            ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE);
            return SpecialAction::None;
        }
        if (item.target == L"sys:shutdown") {
            ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE);
            return SpecialAction::None;
        }
        if (item.target == L"sys:emptybin") {
            SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI);
            return SpecialAction::None;
        }
        if (item.target == L"sys:volup") {
            adjust_system_volume(volume_step, false);
            return SpecialAction::KeepOpen;
        }
        if (item.target == L"sys:voldown") {
            adjust_system_volume(-volume_step, false);
            return SpecialAction::KeepOpen;
        }
        if (item.target == L"sys:volmute") {
            adjust_system_volume(0, true);
            return SpecialAction::KeepOpen;
        }
        if (item.target == L"sys:micmute") {
            toggle_mic_mute();
            return SpecialAction::KeepOpen;
        }
        if (item.target == L"sys:autostart") {
            toggle_autostart();
            return SpecialAction::KeepOpen;
        }
    }

    if (item.kind == SourceKind::Shell) {
        execute_shell_command(item.target, run_as_admin);
        return SpecialAction::None;
    }

    // Scripts from [folders]: run .ps1 via PowerShell cleanly
    if (item.kind == SourceKind::Tool) {
        std::wstring ext = lower_ext(item.target);
        if (ext == L".ps1") {
            std::wstring ps_args = L"-NoExit -ExecutionPolicy Bypass -File \"" + item.target + L"\"";
            // Multi-launch commands separated by ";;" (e.g. "wt.exe ;; notepad.exe")
    std::wstring full_cmd = item.args.empty() ? item.target : (item.target + L" " + item.args);
    if (full_cmd.find(L";;") != std::wstring::npos) {
        size_t start = 0;
        while (start < full_cmd.size()) {
            size_t sep = full_cmd.find(L";;", start);
            std::wstring part = (sep == std::wstring::npos) ? full_cmd.substr(start) : full_cmd.substr(start, sep - start);
            size_t s0 = 0; while (s0 < part.size() && iswspace(part[s0])) ++s0;
            size_t s1 = part.size(); while (s1 > s0 && iswspace(part[s1 - 1])) --s1;
            part = part.substr(s0, s1 - s0);
            if (!part.empty()) {
                size_t sp = part.find(L' ');
                std::wstring t = (sp == std::wstring::npos) ? part : part.substr(0, sp);
                std::wstring a = (sp == std::wstring::npos) ? L"" : part.substr(sp + 1);
                ShellExecuteW(nullptr, run_as_admin ? L"runas" : L"open",
                              t.c_str(), a.empty() ? nullptr : a.c_str(), nullptr, SW_SHOWNORMAL);
            }
            if (sep == std::wstring::npos) break;
            start = sep + 2;
        }
        return SpecialAction::None;
    }

    const wchar_t* verb = run_as_admin ? L"runas" : L"open";
            ShellExecuteW(nullptr, verb, L"powershell.exe", ps_args.c_str(),
                          item.workdir.empty() ? nullptr : item.workdir.c_str(), SW_SHOWNORMAL);
            return SpecialAction::None;
        }
    }

    // Multi-launch commands separated by ";;" (e.g. "wt.exe ;; notepad.exe")
    std::wstring full_cmd = item.args.empty() ? item.target : (item.target + L" " + item.args);
    if (full_cmd.find(L";;") != std::wstring::npos) {
        size_t start = 0;
        while (start < full_cmd.size()) {
            size_t sep = full_cmd.find(L";;", start);
            std::wstring part = (sep == std::wstring::npos) ? full_cmd.substr(start) : full_cmd.substr(start, sep - start);
            size_t s0 = 0; while (s0 < part.size() && iswspace(part[s0])) ++s0;
            size_t s1 = part.size(); while (s1 > s0 && iswspace(part[s1 - 1])) --s1;
            part = part.substr(s0, s1 - s0);
            if (!part.empty()) {
                size_t sp = part.find(L' ');
                std::wstring t = (sp == std::wstring::npos) ? part : part.substr(0, sp);
                std::wstring a = (sp == std::wstring::npos) ? L"" : part.substr(sp + 1);
                ShellExecuteW(nullptr, run_as_admin ? L"runas" : L"open",
                              t.c_str(), a.empty() ? nullptr : a.c_str(), nullptr, SW_SHOWNORMAL);
            }
            if (sep == std::wstring::npos) break;
            start = sep + 2;
        }
        return SpecialAction::None;
    }

    const wchar_t* verb = run_as_admin ? L"runas" : L"open";
    const wchar_t* args = item.args.empty() ? nullptr : item.args.c_str();
    const wchar_t* dir  = item.workdir.empty() ? nullptr : item.workdir.c_str();

    ShellExecuteW(nullptr, verb, item.target.c_str(), args, dir, SW_SHOWNORMAL);
    return SpecialAction::None;
}

void execute_shell_command(const std::wstring& cmd, bool run_as_admin) {
    if (cmd.empty()) return;
    std::wstring args = L"/k " + cmd;
    const wchar_t* verb = run_as_admin ? L"runas" : L"open";
    ShellExecuteW(nullptr, verb, L"cmd.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

} // namespace fire

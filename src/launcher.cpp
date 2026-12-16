#include "launcher.h"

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

SpecialAction execute_item(const Item& item, bool run_as_admin, int volume_step) {
    if (item.target == L"fire:config") return SpecialAction::OpenConfig;
    if (item.target == L"fire:reload") return SpecialAction::Reload;
    if (item.target == L"fire:exit")   return SpecialAction::Exit;

    // Calculator result or Clipboard history item -> copy to clipboard
    if (item.kind == SourceKind::Calc || item.kind == SourceKind::Clip) {
        copy_text_to_clipboard(item.target);
        return SpecialAction::None;
    }

    // Snippets & built-in generators -> copy to clipboard
    if (item.kind == SourceKind::Snippet) {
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
        copy_text_to_clipboard(item.target);
        return SpecialAction::None;
    }

    // Running process -> terminate PID and refresh process list
    if (item.kind == SourceKind::Proc && item.pid != 0) {
        HANDLE hproc = OpenProcess(PROCESS_TERMINATE, FALSE, item.pid);
        if (hproc) {
            TerminateProcess(hproc, 1);
            CloseHandle(hproc);
        }
        return SpecialAction::RefreshProcs;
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
            const wchar_t* verb = run_as_admin ? L"runas" : L"open";
            ShellExecuteW(nullptr, verb, L"powershell.exe", ps_args.c_str(),
                          item.workdir.empty() ? nullptr : item.workdir.c_str(), SW_SHOWNORMAL);
            return SpecialAction::None;
        }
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

#include "config.h"
#include "ui.h"

#include <windows.h>
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    // Crisp per-monitor HiDPI rendering.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Single-instance check: if already running, hand foreground rights and pop open existing window.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\FireLauncherSingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(L"FireLauncherWindowClass", nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(existing, &pid);
            if (pid != 0) {
                AllowSetForegroundWindow(pid);
            }
            PostMessageW(existing, WM_APP + 11, 0, 0);
        }
        CloseHandle(mutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    bool created = false;
    bool restart = false;
    {
        fire::LauncherWindow app;
        created = app.create(hinst, fire::get_config_path());
        if (created) {
            // Show immediately on launch so the user sees it right away.
            app.show_popup();
            app.start_updates();

            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            restart = app.restart_wanted();
        }
    }

    CoUninitialize();
    if (mutex) CloseHandle(mutex);

    // After an update the new fire.exe is in this one's place. It starts only now, when
    // this one has given up its window, its hotkey and the mutex.
    wchar_t exe[MAX_PATH]{};
    if (restart && GetModuleFileNameW(nullptr, exe, MAX_PATH) < MAX_PATH) {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return created ? 0 : 1;
}

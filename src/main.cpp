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

    fire::LauncherWindow app;
    if (!app.create(hinst, fire::get_config_path())) {
        CoUninitialize();
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    // Show immediately on launch so the user sees it right away.
    app.show_popup();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}

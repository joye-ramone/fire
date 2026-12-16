#include "sysinfo.h"

#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <cwctype>

namespace fire {

namespace {

uint64_t ft_to_u64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::wstring format_gb(uint64_t bytes) {
    double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
    wchar_t buf[32]{};
    if (gb >= 100.0) swprintf_s(buf, L"%.0f GB", gb);
    else swprintf_s(buf, L"%.1f GB", gb);
    return buf;
}

std::wstring get_kb_layout_code() {
    HKL hkl = GetKeyboardLayout(0);
    LANGID lang = LOWORD(reinterpret_cast<uintptr_t>(hkl));
    wchar_t buf[16]{};
    if (GetLocaleInfoW(MAKELCID(lang, SORT_DEFAULT), LOCALE_SISO639LANGNAME, buf, 16) > 0) {
        std::wstring s(buf);
        for (auto& c : s) c = static_cast<wchar_t>(towupper(c));
        return s;
    }
    return L"--";
}

} // namespace

void SysInfoSampler::refresh_disks() {
    if (!static_info_init_) {
        static_info_init_ = true;
        wchar_t hbuf[128]{};
        DWORD hlen = static_cast<DWORD>(std::size(hbuf));
        if (GetComputerNameW(hbuf, &hlen) && hlen > 0) host_name_.assign(hbuf, hlen);

        wchar_t ubuf[128]{};
        DWORD ulen = static_cast<DWORD>(std::size(ubuf));
        if (GetUserNameW(ubuf, &ulen) && ulen > 1) user_name_.assign(ubuf, ulen - 1);

        HANDLE tok = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            TOKEN_ELEVATION elev{};
            DWORD cb = 0;
            if (GetTokenInformation(tok, TokenElevation, &elev, sizeof(elev), &cb) && elev.TokenIsElevated) {
                user_name_ += L" [Adm]";
            }
            CloseHandle(tok);
        }
    }

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth > 0) {
        wchar_t dbuf[48]{};
        if (dm.dmDisplayFrequency > 1) {
            swprintf_s(dbuf, L"%lux%lu %luHz", dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency);
        } else {
            swprintf_s(dbuf, L"%lux%lu", dm.dmPelsWidth, dm.dmPelsHeight);
        }
        display_info_ = dbuf;
    }

    disks_.clear();
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26 && disks_.size() < 3; ++i) {
        if ((mask & (1u << i)) == 0) continue;
        wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;

        ULARGE_INTEGER avail{}, total{}, free_b{};
        if (GetDiskFreeSpaceExW(root, &avail, &total, &free_b) && total.QuadPart > 0) {
            float used = 100.0f * static_cast<float>(total.QuadPart - free_b.QuadPart) /
                         static_cast<float>(total.QuadPart);
            DiskInfo d;
            d.label = std::wstring(1, root[0]) + L":";
            d.free_text = format_gb(free_b.QuadPart) + L" free";
            d.used_pct = std::clamp(used, 0.0f, 100.0f);
            disks_.push_back(std::move(d));
        }
    }
}

float SysInfoSampler::sample_cpu_percent() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) return last_cpu_;

    uint64_t ci = ft_to_u64(idle);
    uint64_t ck = ft_to_u64(kernel);
    uint64_t cu = ft_to_u64(user);

    if (has_cpu_prev_) {
        uint64_t di = ci - prev_idle_;
        uint64_t dk = ck - prev_kernel_;
        uint64_t du = cu - prev_user_;
        uint64_t total = dk + du;
        if (total > 0) {
            float busy = 100.0f * static_cast<float>(total - di) / static_cast<float>(total);
            last_cpu_ = std::clamp(busy, 0.0f, 100.0f);
        }
    }
    prev_idle_ = ci;
    prev_kernel_ = ck;
    prev_user_ = cu;
    has_cpu_prev_ = true;
    return last_cpu_;
}

std::vector<farui::InfoRow> SysInfoSampler::sample(const VolumeState& vol,
                                                   int mic_muted,
                                                   int64_t timer_rem_sec,
                                                   const std::wstring& timer_lbl) {
    std::vector<farui::InfoRow> rows;
    rows.reserve(20);

    // 0. Host & User
    if (!host_name_.empty()) rows.push_back({ L"Host", host_name_, -1.0f });
    if (!user_name_.empty()) rows.push_back({ L"User", user_name_, -1.0f });

    // 1. Live Clock & Date
    auto now = std::time(nullptr);
    std::tm tm_val{};
    localtime_s(&tm_val, &now);
    wchar_t tbuf[32]{}, dbuf[32]{};
    wcsftime(tbuf, 32, L"%H:%M:%S", &tm_val);
    wcsftime(dbuf, 32, L"%Y-%m-%d", &tm_val);
    rows.push_back({ L"Time", tbuf, -1.0f });
    rows.push_back({ L"Date", dbuf, -1.0f });

    // 2. CPU %
    float cpu = sample_cpu_percent();
    wchar_t cpubuf[32]{};
    swprintf_s(cpubuf, L"%.0f%%", cpu);
    rows.push_back({ L"CPU", cpubuf, cpu });

    // 3. RAM
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
        uint64_t used = ms.ullTotalPhys - ms.ullAvailPhys;
        double used_gb = static_cast<double>(used) / (1024.0 * 1024.0 * 1024.0);
        double tot_gb  = static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
        wchar_t rambuf[48]{};
        swprintf_s(rambuf, L"%.1f/%.0f GB", used_gb, tot_gb);
        rows.push_back({ L"RAM", rambuf, static_cast<float>(ms.dwMemoryLoad) });
    }

    // 3b. Commit Charge & Running Processes/Threads (single fast kernel call)
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if (GetPerformanceInfo(&pi, sizeof(pi)) && pi.CommitLimit > 0) {
        double used_gb = (static_cast<double>(pi.CommitTotal) * pi.PageSize) / (1024.0 * 1024.0 * 1024.0);
        double lim_gb  = (static_cast<double>(pi.CommitLimit) * pi.PageSize) / (1024.0 * 1024.0 * 1024.0);
        float pct = std::clamp(static_cast<float>(100.0 * pi.CommitTotal / pi.CommitLimit), 0.0f, 100.0f);
        wchar_t cbuf[48]{};
        swprintf_s(cbuf, L"%.1f/%.0f GB", used_gb, lim_gb);
        rows.push_back({ L"Commit", cbuf, pct });

        wchar_t pbuf[48]{};
        swprintf_s(pbuf, L"%lu / %.1fk thr", pi.ProcessCount, pi.ThreadCount / 1000.0);
        rows.push_back({ L"Procs", pbuf, -1.0f });
    }

    // 4. Uptime
    uint64_t up_sec = GetTickCount64() / 1000;
    uint64_t days = up_sec / 86400;
    uint64_t hrs  = (up_sec % 86400) / 3600;
    uint64_t mins = (up_sec % 3600) / 60;
    wchar_t upbuf[48]{};
    if (days > 0) swprintf_s(upbuf, L"%llud %02llu:%02llu", days, hrs, mins);
    else          swprintf_s(upbuf, L"%02llu:%02llu", hrs, mins);
    rows.push_back({ L"Uptime", upbuf, -1.0f });

    // 5. Fixed Drives Free Space
    for (const auto& d : disks_) {
        rows.push_back({ d.label, d.free_text, d.used_pct });
    }

    // 6. Audio & Mic
    if (vol.percent >= 0) {
        std::wstring vstr = vol.muted ? L"MUTED" : (std::to_wstring(vol.percent) + L"%");
        rows.push_back({ L"Audio", vstr, -1.0f });
    }
    if (mic_muted >= 0) {
        rows.push_back({ L"Mic", mic_muted == 1 ? L"MUTED" : L"LIVE", -1.0f });
    }

    // 7. Display, Keyboard Layout & Fire RAM
    if (!display_info_.empty()) {
        rows.push_back({ L"Display", display_info_, -1.0f });
    }
    rows.push_back({ L"Layout", get_kb_layout_code(), -1.0f });

    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        wchar_t fbuf[32]{};
        swprintf_s(fbuf, L"%.1f MB", pmc.WorkingSetSize / (1024.0 * 1024.0));
        rows.push_back({ L"Fire", fbuf, -1.0f });
    }

    // 8. Battery (laptops only)
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps) && sps.BatteryFlag != 128 && sps.BatteryLifePercent <= 100) {
        std::wstring bstr = std::to_wstring(sps.BatteryLifePercent) + L"%";
        if (sps.ACLineStatus == 1) bstr += L" AC";
        rows.push_back({ L"Battery", bstr, static_cast<float>(sps.BatteryLifePercent) });
    }

    // 9. Active Countdown Timer
    if (timer_rem_sec > 0) {
        wchar_t tmbuf[64]{};
        swprintf_s(tmbuf, L"%02lld:%02lld %s", timer_rem_sec / 60, timer_rem_sec % 60, timer_lbl.c_str());
        rows.push_back({ L"Timer", tmbuf, -1.0f });
    }

    return rows;
}

static std::optional<farui::IconPixels> hicon_to_bgra(HICON hicon) {
    if (!hicon) return std::nullopt;
    constexpr int kSz = 32;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kSz;
    bmi.bmiHeader.biHeight = -kSz;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(nullptr);
    HDC memdc = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);

    std::optional<farui::IconPixels> result;
    if (dib && bits) {
        HGDIOBJ old = SelectObject(memdc, dib);
        memset(bits, 0, kSz * kSz * 4);
        DrawIconEx(memdc, 0, 0, hicon, kSz, kSz, 0, nullptr, DI_NORMAL);
        SelectObject(memdc, old);

        farui::IconPixels px;
        px.width = kSz;
        px.height = kSz;
        px.bgra.resize(kSz * kSz * 4);
        memcpy(px.bgra.data(), bits, kSz * kSz * 4);

        bool any_alpha = false;
        for (size_t i = 0; i < px.bgra.size(); i += 4) {
            if (px.bgra[i + 3] != 0) { any_alpha = true; break; }
        }
        for (size_t i = 0; i < px.bgra.size(); i += 4) {
            uint8_t a = any_alpha ? px.bgra[i + 3] : ((px.bgra[i] | px.bgra[i + 1] | px.bgra[i + 2]) ? 255 : 0);
            px.bgra[i + 0] = static_cast<uint8_t>((px.bgra[i + 0] * a) / 255);
            px.bgra[i + 1] = static_cast<uint8_t>((px.bgra[i + 1] * a) / 255);
            px.bgra[i + 2] = static_cast<uint8_t>((px.bgra[i + 2] * a) / 255);
            px.bgra[i + 3] = a;
        }
        result = std::move(px);
    }

    if (dib) DeleteObject(dib);
    DeleteDC(memdc);
    ReleaseDC(nullptr, screen);
    return result;
}

static std::optional<farui::IconPixels> extract_dll_icon(const wchar_t* dll, int index) {
    HICON hicon = nullptr;
    if (ExtractIconExW(dll, index, &hicon, nullptr, 1) > 0 && hicon) {
        auto res = hicon_to_bgra(hicon);
        DestroyIcon(hicon);
        return res;
    }
    return std::nullopt;
}

static std::optional<farui::IconPixels> extract_shell_item_icon(const std::wstring& parsing_name) {
    Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(parsing_name.c_str(), nullptr,
                                           IID_PPV_ARGS(factory.GetAddressOf())))) {
        return std::nullopt;
    }
    HBITMAP hbmp = nullptr;
    SIZE sz{32, 32};
    if (FAILED(factory->GetImage(sz, SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK, &hbmp)) || !hbmp) {
        return std::nullopt;
    }

    BITMAP bm{};
    std::optional<farui::IconPixels> result;
    if (GetObjectW(hbmp, sizeof(bm), &bm) > 0 && bm.bmWidth > 0 && bm.bmHeight > 0) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = bm.bmWidth;
        bmi.bmiHeader.biHeight = -bm.bmHeight;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        farui::IconPixels px;
        px.width = bm.bmWidth;
        px.height = bm.bmHeight;
        px.bgra.resize(static_cast<size_t>(bm.bmWidth) * static_cast<size_t>(bm.bmHeight) * 4);

        HDC dc = GetDC(nullptr);
        if (GetDIBits(dc, hbmp, 0, static_cast<UINT>(bm.bmHeight), px.bgra.data(), &bmi, DIB_RGB_COLORS) > 0) {
            bool any_alpha = false;
            for (size_t i = 0; i < px.bgra.size(); i += 4) {
                if (px.bgra[i + 3] != 0) { any_alpha = true; break; }
            }
            for (size_t i = 0; i < px.bgra.size(); i += 4) {
                uint8_t a = any_alpha ? px.bgra[i + 3] : 255;
                px.bgra[i + 0] = static_cast<uint8_t>((px.bgra[i + 0] * a) / 255);
                px.bgra[i + 1] = static_cast<uint8_t>((px.bgra[i + 1] * a) / 255);
                px.bgra[i + 2] = static_cast<uint8_t>((px.bgra[i + 2] * a) / 255);
                px.bgra[i + 3] = a;
            }
            result = std::move(px);
        }
        ReleaseDC(nullptr, dc);
    }
    DeleteObject(hbmp);
    return result;
}

std::optional<farui::IconPixels> extract_icon_bgra(const std::wstring& path) {
    if (path.empty()) return std::nullopt;

    // 1. Fire internal actions -> our embedded Fire icon
    if (path.rfind(L"fire:", 0) == 0) {
        HICON ico = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
        if (ico) {
            auto res = hicon_to_bgra(ico);
            DestroyIcon(ico);
            return res;
        }
        return std::nullopt;
    }

    // 1b. Open Window (hwnd:<uintptr>) -> WM_GETICON / class icon / process exe icon
    if (path.rfind(L"hwnd:", 0) == 0) {
        HWND hw = nullptr;
        try {
            hw = reinterpret_cast<HWND>(static_cast<uintptr_t>(std::stoull(path.substr(5))));
        } catch (...) {
            return std::nullopt;
        }
        if (!hw || !IsWindow(hw)) return std::nullopt;

        auto query_win_icon = [&](WPARAM icon_type) -> HICON {
            DWORD_PTR res = 0;
            if (SendMessageTimeoutW(hw, WM_GETICON, icon_type, 0,
                                    SMTO_ABORTIFHUNG, 50, &res) && res) {
                return reinterpret_cast<HICON>(res);
            }
            return nullptr;
        };

        HICON ico = query_win_icon(ICON_BIG);
        if (!ico) ico = query_win_icon(ICON_SMALL2);
        if (!ico) ico = query_win_icon(ICON_SMALL);
        if (!ico) ico = reinterpret_cast<HICON>(GetClassLongPtrW(hw, GCLP_HICON));
        if (!ico) ico = reinterpret_cast<HICON>(GetClassLongPtrW(hw, GCLP_HICONSM));
        if (ico) {
            // Owned by target window/class — do NOT DestroyIcon!
            return hicon_to_bgra(ico);
        }

        // Fallback: extract icon from the window's owning process executable
        DWORD pid = 0;
        GetWindowThreadProcessId(hw, &pid);
        if (pid) {
            HANDLE hproc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hproc) {
                wchar_t exe_buf[MAX_PATH * 2]{};
                DWORD len = static_cast<DWORD>(std::size(exe_buf));
                bool ok = QueryFullProcessImageNameW(hproc, 0, exe_buf, &len) && len > 0;
                CloseHandle(hproc);
                if (ok) {
                    SHFILEINFOW sfi{};
                    if (SHGetFileInfoW(exe_buf, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
                        auto res = hicon_to_bgra(sfi.hIcon);
                        DestroyIcon(sfi.hIcon);
                        return res;
                    }
                }
            }
        }
        return std::nullopt;
    }

    // 2. Windows Settings (ms-settings:*) -> native Settings gear icon
    if (path.rfind(L"ms-settings:", 0) == 0) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(L"C:\\Windows\\ImmersiveControlPanel\\SystemSettings.exe", 0,
                           &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
            auto res = hicon_to_bgra(sfi.hIcon);
            DestroyIcon(sfi.hIcon);
            return res;
        }
        return extract_dll_icon(L"shell32.dll", 316);
    }

    // 3. Built-in System / Audio / Power actions
    if (path.rfind(L"sys:", 0) == 0) {
        if (path.rfind(L"sys:vol", 0) == 0 || path == L"sys:micmute") {
            return extract_dll_icon(L"shell32.dll", 168);
        }
        if (path == L"sys:lock")     return extract_dll_icon(L"shell32.dll", 47);
        if (path == L"sys:emptybin") return extract_dll_icon(L"shell32.dll", 31);
        return extract_dll_icon(L"shell32.dll", 27); // sleep / restart / shutdown / signout
    }

    // 4. UWP Store Apps & Special Folders (shell:AppsFolder\..., shell:Downloads, ...)
    if (path.rfind(L"shell:", 0) == 0) {
        return extract_shell_item_icon(path);
    }

    // 5. Web URLs / Bookmarks
    if (path.rfind(L"http://", 0) == 0 || path.rfind(L"https://", 0) == 0) {
        return extract_dll_icon(L"shell32.dll", 13);
    }

    // 6. Filesystem paths OR bare executables/tools in PATH (wt.exe, cmd.exe, ncpa.cpl, devmgmt.msc)
    std::wstring resolved = path;
    if (path.find(L'\\') == std::wstring::npos && path.find(L'/') == std::wstring::npos) {
        wchar_t found[MAX_PATH]{};
        if (SearchPathW(nullptr, path.c_str(), L".exe", MAX_PATH, found, nullptr) > 0) {
            resolved = found;
        }
    }

    SHFILEINFOW sfi{};
    if (!SHGetFileInfoW(resolved.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) || !sfi.hIcon) {
        return std::nullopt;
    }
    auto res = hicon_to_bgra(sfi.hIcon);
    DestroyIcon(sfi.hIcon);
    return res;
}

} // namespace fire

#include "sysinfo.h"

#include <windows.h>
#include <shellapi.h>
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
    rows.reserve(12);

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

    // 7. Keyboard Layout
    rows.push_back({ L"Layout", get_kb_layout_code(), -1.0f });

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

std::optional<farui::IconPixels> extract_icon_bgra(const std::wstring& path) {
    if (path.empty()) return std::nullopt;

    SHFILEINFOW sfi{};
    if (!SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) || !sfi.hIcon) {
        return std::nullopt;
    }

    constexpr int kSz = 32;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kSz;
    bmi.bmiHeader.biHeight = -kSz; // top-down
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
        DrawIconEx(memdc, 0, 0, sfi.hIcon, kSz, kSz, 0, nullptr, DI_NORMAL);
        SelectObject(memdc, old);

        farui::IconPixels px;
        px.width = kSz;
        px.height = kSz;
        px.bgra.resize(kSz * kSz * 4);
        memcpy(px.bgra.data(), bits, kSz * kSz * 4);

        // Premultiply alpha for Direct2D D2D1_ALPHA_MODE_PREMULTIPLIED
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
    DestroyIcon(sfi.hIcon);
    return result;
}

} // namespace fire

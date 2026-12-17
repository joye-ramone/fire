#include "sources.h"
#include "config.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <dwmapi.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace fs = std::filesystem;

namespace fire {

namespace {


std::wstring to_lower_str(const std::wstring& s) {
    std::wstring r = s;
    for (auto& ch : r) ch = static_cast<wchar_t>(towlower(ch));
    return r;
}

// Voidtools Everything IPC protocol structs (wire-compatible on x86 & x64).
constexpr DWORD kEverythingCopyDataQueryW = 2;
constexpr DWORD kEverythingIpcItemFolder  = 0x00000001;

#pragma pack(push, 1)
struct EverythingIpcQueryW {
    DWORD reply_hwnd;
    DWORD reply_copydata_message;
    DWORD search_flags;
    DWORD offset;
    DWORD max_results;
    wchar_t search_string[1];
};

struct EverythingIpcItemW {
    DWORD flags;
    DWORD filename_offset;
    DWORD path_offset;
};

struct EverythingIpcListW {
    DWORD totfolders;
    DWORD totfiles;
    DWORD totitems;
    DWORD numfolders;
    DWORD numfiles;
    DWORD numitems;
    DWORD offset;
    EverythingIpcItemW items[1];
};
#pragma pack(pop)

struct WinEnumCtx {
    HWND self_hwnd;
    const AppConfig* config;
    std::vector<Item>* out;
};

BOOL CALLBACK enum_windows_cb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<WinEnumCtx*>(lp);
    if (hwnd == ctx->self_hwnd || !IsWindowVisible(hwnd)) return TRUE;

    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_TOOLWINDOW) != 0) return TRUE;

    // Skip cloaked UWP background windows
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return TRUE;
    }

    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return TRUE;

    std::wstring title(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hwnd, title.data(), len + 1);
    if (title == L"Program Manager") return TRUE;

    Item item;
    item.title = std::move(title);
    item.target = L"hwnd:" + std::to_wstring(reinterpret_cast<uintptr_t>(hwnd));
    item.kind = SourceKind::Window;
    item.hwnd_val = reinterpret_cast<uintptr_t>(hwnd);

    if (!is_excluded(*ctx->config, item)) {
        ctx->out->push_back(std::move(item));
    }
    return TRUE;
}


} // namespace

std::vector<Item> enumerate_open_windows(HWND self_hwnd, const AppConfig& config) {
    std::vector<Item> out;
    if (!config.enable_windows) return out;
    WinEnumCtx ctx{self_hwnd, &config, &out};
    EnumWindows(&enum_windows_cb, reinterpret_cast<LPARAM>(&ctx));
    return out;
}

std::vector<Item> enumerate_processes(const AppConfig& config) {
    std::vector<Item> out;
    if (!config.enable_processes) return out;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;

    DWORD self_pid = GetCurrentProcessId();
    struct ProcRow {
        std::wstring name;
        std::wstring exe_path;
        DWORD        pid;
        size_t       mem_mb;
    };
    std::vector<ProcRow> rows;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4 || pe.th32ProcessID == self_pid) continue;
            size_t mem_mb = 0;
            std::wstring exe_path;
            HANDLE hproc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pe.th32ProcessID);
            if (!hproc) {
                hproc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            }
            if (hproc) {
                PROCESS_MEMORY_COUNTERS pmc{};
                if (GetProcessMemoryInfo(hproc, &pmc, sizeof(pmc))) {
                    mem_mb = pmc.WorkingSetSize / (1024 * 1024);
                }
                wchar_t path_buf[MAX_PATH * 2]{};
                DWORD path_len = static_cast<DWORD>(std::size(path_buf));
                if (QueryFullProcessImageNameW(hproc, 0, path_buf, &path_len) && path_len > 0) {
                    exe_path.assign(path_buf, path_len);
                }
                CloseHandle(hproc);
            }
            rows.push_back(ProcRow{pe.szExeFile, std::move(exe_path), pe.th32ProcessID, mem_mb});
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    std::sort(rows.begin(), rows.end(), [](const ProcRow& a, const ProcRow& b) {
        if (a.mem_mb != b.mem_mb) return a.mem_mb > b.mem_mb;
        return a.name < b.name;
    });

    out.reserve(rows.size());
    for (const auto& r : rows) {
        Item item;
        item.title = r.name + L"  [" + std::to_wstring(r.mem_mb) + L" MB \u00B7 PID " + std::to_wstring(r.pid) + L"]";
        item.target = L"Kill PID " + std::to_wstring(r.pid) + L" (" + r.name + L")";
        item.workdir = r.exe_path;
        item.subtitle = r.exe_path.empty() ? item.target : r.exe_path;
        item.keywords = L"kill proc " + r.name + (r.exe_path.empty() ? L"" : (L" " + r.exe_path));
        item.kind = SourceKind::Proc;
        item.pid = r.pid;
        if (!is_excluded(config, item)) {
            out.push_back(std::move(item));
        }
    }
    return out;
}

std::vector<Item> enumerate_listening_ports(const AppConfig& config) {
    std::vector<Item> out;
    struct PortEntry {
        uint16_t port = 0;
        DWORD    pid = 0;
        bool     ipv6 = false;
    };
    std::vector<PortEntry> entries;
    std::unordered_set<uint64_t> seen;

    auto collect_table = [&](ULONG family) {
        DWORD sz = 0;
        if (GetExtendedTcpTable(nullptr, &sz, TRUE, family, TCP_TABLE_OWNER_PID_LISTENER, 0) != ERROR_INSUFFICIENT_BUFFER || sz == 0) {
            return;
        }
        std::vector<uint8_t> buf(sz);
        if (GetExtendedTcpTable(buf.data(), &sz, TRUE, family, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) {
            return;
        }
        if (family == AF_INET) {
            const auto* tbl = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buf.data());
            for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
                const auto& r = tbl->table[i];
                uint16_t port = ntohs(static_cast<u_short>(r.dwLocalPort));
                uint64_t key = (static_cast<uint64_t>(port) << 32) | r.dwOwningPid;
                if (seen.insert(key).second) entries.push_back({ port, r.dwOwningPid, false });
            }
        } else {
            const auto* tbl = reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(buf.data());
            for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
                const auto& r = tbl->table[i];
                uint16_t port = ntohs(static_cast<u_short>(r.dwLocalPort));
                uint64_t key = (static_cast<uint64_t>(port) << 32) | r.dwOwningPid;
                if (seen.insert(key).second) entries.push_back({ port, r.dwOwningPid, true });
            }
        }
    };

    collect_table(AF_INET);
    collect_table(AF_INET6);

    std::sort(entries.begin(), entries.end(), [](const PortEntry& a, const PortEntry& b) {
        if (a.port != b.port) return a.port < b.port;
        return a.pid < b.pid;
    });

    out.reserve(entries.size());
    for (const auto& e : entries) {
        std::wstring exe_path;
        std::wstring exe_name = (e.pid == 4) ? L"System" : (L"PID " + std::to_wstring(e.pid));
        if (e.pid != 0 && e.pid != 4) {
            HANDLE hproc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.pid);
            if (hproc) {
                wchar_t pbuf[MAX_PATH * 2]{};
                DWORD plen = static_cast<DWORD>(std::size(pbuf));
                if (QueryFullProcessImageNameW(hproc, 0, pbuf, &plen) && plen > 0) {
                    exe_path.assign(pbuf, plen);
                    exe_name = fs::path(exe_path).filename().wstring();
                }
                CloseHandle(hproc);
            }
        }

        Item item;
        item.title = L":" + std::to_wstring(e.port) + L"  " + exe_name + L"  [PID " + std::to_wstring(e.pid) + L"]";
        item.target = L"Kill PID " + std::to_wstring(e.pid) + L" on :" + std::to_wstring(e.port) + L" (" + exe_name + L")";
        item.workdir = exe_path;
        item.subtitle = exe_path.empty() ? item.target : exe_path;
        item.keywords = L"port tcp listen " + std::to_wstring(e.port) + L" " + exe_name;
        item.kind = SourceKind::Port;
        item.pid = e.pid;
        if (!is_excluded(config, item)) {
            out.push_back(std::move(item));
        }
    }
    return out;
}

std::vector<Item> enumerate_services(const AppConfig& config) {
    std::vector<Item> out;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return out;

    DWORD bytes_needed = 0, svc_count = 0, resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
                          nullptr, 0, &bytes_needed, &svc_count, &resume, nullptr);
    if (bytes_needed > 0) {
        std::vector<uint8_t> buf(bytes_needed);
        resume = 0;
        if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
                                  buf.data(), bytes_needed, &bytes_needed, &svc_count, &resume, nullptr)) {
            const auto* svcs = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
            struct SvcRow {
                std::wstring name;
                std::wstring display;
                bool         running = false;
            };
            std::vector<SvcRow> rows;
            rows.reserve(svc_count);
            for (DWORD i = 0; i < svc_count; ++i) {
                bool run = (svcs[i].ServiceStatusProcess.dwCurrentState == SERVICE_RUNNING);
                rows.push_back({
                    svcs[i].lpServiceName ? svcs[i].lpServiceName : L"",
                    svcs[i].lpDisplayName ? svcs[i].lpDisplayName : L"",
                    run
                });
            }
            std::sort(rows.begin(), rows.end(), [](const SvcRow& a, const SvcRow& b) {
                if (a.running != b.running) return a.running > b.running;
                return to_lower_str(a.display) < to_lower_str(b.display);
            });

            out.reserve(rows.size());
            for (const auto& r : rows) {
                Item item;
                item.title = (r.running ? L"[Running] " : L"[Stopped] ") + r.display + L" (" + r.name + L")";
                item.target = (r.running ? L"svc:stop:" : L"svc:start:") + r.name;
                item.subtitle = r.running ? (L"Stop service: " + r.name) : (L"Start service: " + r.name);
                item.keywords = L"svc service daemon " + r.name + L" " + r.display + (r.running ? L" running stop" : L" stopped start");
                item.kind = SourceKind::Service;
                if (!is_excluded(config, item)) {
                    out.push_back(std::move(item));
                }
            }
        }
    }
    CloseServiceHandle(scm);
    return out;
}

std::vector<Item> enumerate_audio_outputs() {
    std::vector<Item> out;
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(enumerator.GetAddressOf())))) {
        return out;
    }

    std::wstring default_id;
    Microsoft::WRL::ComPtr<IMMDevice> def_dev;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, def_dev.GetAddressOf()))) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(def_dev->GetId(&id)) && id) {
            default_id = id;
            CoTaskMemFree(id);
        }
    }

    Microsoft::WRL::ComPtr<IMMDeviceCollection> col;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, col.GetAddressOf()))) {
        return out;
    }

    UINT count = 0;
    col->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Microsoft::WRL::ComPtr<IMMDevice> dev;
        if (FAILED(col->Item(i, dev.GetAddressOf()))) continue;

        LPWSTR raw_id = nullptr;
        if (FAILED(dev->GetId(&raw_id)) || !raw_id) continue;
        std::wstring dev_id(raw_id);
        CoTaskMemFree(raw_id);

        static constexpr PROPERTYKEY kPkeyFriendlyName = {
            {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14
        };
        std::wstring friendly = dev_id;
        Microsoft::WRL::ComPtr<IPropertyStore> props;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.GetAddressOf()))) {
            PROPVARIANT pv{};
            PropVariantInit(&pv);
            if (SUCCEEDED(props->GetValue(kPkeyFriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                friendly = pv.pwszVal;
            }
            PropVariantClear(&pv);
        }

        bool is_def = (dev_id == default_id);
        Item item;
        item.title = is_def ? (L"* " + friendly + L"  [Active]") : friendly;
        item.target = dev_id;
        item.subtitle = is_def ? L"Current default playback device" : L"Set as default playback device";
        item.keywords = L"audio sound output speaker headphones " + friendly;
        item.kind = SourceKind::Audio;
        out.push_back(std::move(item));
    }
    return out;
}

std::vector<Item> browse_filesystem_path(const std::wstring& path_query, const AppConfig& config) {
    std::vector<Item> out;
    if (path_query.size() < 2) return out;

    // Normalize '/' to '\'
    std::wstring norm = path_query;
    for (auto& c : norm) if (c == L'/') c = L'\\';

    fs::path dir;
    std::wstring filter;
    size_t last_sep = norm.find_last_of(L'\\');
    if (last_sep == std::wstring::npos) return out;

    dir = fs::path(norm.substr(0, last_sep + 1));
    filter = to_lower_str(norm.substr(last_sep + 1));

    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return out;

    std::vector<Item> dirs;
    std::vector<Item> files;
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        fs::path p = it->path();
        std::wstring name = p.filename().wstring();
        if (name.empty()) continue;
        if (!filter.empty() && to_lower_str(name).find(filter) == std::wstring::npos) continue;

        bool is_dir = it->is_directory(ec);
        Item item;
        item.title = is_dir ? (name + L"\\") : name;
        item.target = p.wstring();
        item.workdir = is_dir ? p.wstring() : p.parent_path().wstring();
        item.subtitle = p.wstring();
        item.keywords = is_dir ? L"folder dir" : L"file";
        item.kind = SourceKind::File;
        item.is_folder = is_dir;
        if (is_excluded(config, item)) continue;

        if (is_dir) dirs.push_back(std::move(item));
        else files.push_back(std::move(item));
        if (dirs.size() + files.size() >= 150) break;
    }

    auto by_name = [](const Item& a, const Item& b) { return to_lower_str(a.title) < to_lower_str(b.title); };
    std::sort(dirs.begin(), dirs.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);

    out.reserve(dirs.size() + files.size());
    for (auto& d : dirs) out.push_back(std::move(d));
    for (auto& f : files) out.push_back(std::move(f));
    return out;
}

bool is_everything_available() {
    return FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION", nullptr) != nullptr;
}

bool query_everything_async(HWND reply_hwnd, const std::wstring& query, int max_results) {
    HWND everything_hwnd = FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION", nullptr);
    if (!everything_hwnd) return false;

    size_t query_chars = query.size();
    size_t buf_bytes = sizeof(EverythingIpcQueryW) + query_chars * sizeof(wchar_t);
    std::vector<uint8_t> buf(buf_bytes, 0);

    auto* q = reinterpret_cast<EverythingIpcQueryW*>(buf.data());
    q->reply_hwnd = static_cast<DWORD>(reinterpret_cast<uintptr_t>(reply_hwnd));
    q->reply_copydata_message = kEverythingReplyId;
    q->search_flags = 0;
    q->offset = 0;
    q->max_results = static_cast<DWORD>(max_results);
    if (!query.empty()) {
        memcpy(q->search_string, query.data(), query_chars * sizeof(wchar_t));
    }
    q->search_string[query_chars] = L'\0';

    COPYDATASTRUCT cds{};
    cds.dwData = kEverythingCopyDataQueryW;
    cds.cbData = static_cast<DWORD>(buf.size());
    cds.lpData = buf.data();

    DWORD_PTR result = 0;
    LRESULT ok = SendMessageTimeoutW(
        everything_hwnd,
        WM_COPYDATA,
        reinterpret_cast<WPARAM>(reply_hwnd),
        reinterpret_cast<LPARAM>(&cds),
        SMTO_ABORTIFHUNG | SMTO_NORMAL,
        50,
        &result);
    return ok != 0;
}

std::vector<Item> parse_everything_reply(const COPYDATASTRUCT* cds, const AppConfig& config, uint32_t* out_total) {
    if (out_total) *out_total = 0;
    std::vector<Item> results;
    if (!cds || cds->dwData != kEverythingReplyId || !cds->lpData) return results;
    if (cds->cbData < sizeof(EverythingIpcListW)) return results;

    const auto* base = static_cast<const uint8_t*>(cds->lpData);
    const auto* list = reinterpret_cast<const EverythingIpcListW*>(base);
    if (out_total) *out_total = list->totitems;

    DWORD count = list->numitems;
    if (count > static_cast<DWORD>(config.everything_max)) {
        count = static_cast<DWORD>(config.everything_max);
    }

    results.reserve(count);
    for (DWORD i = 0; i < count; ++i) {
        size_t item_end = offsetof(EverythingIpcListW, items) + (static_cast<size_t>(i) + 1) * sizeof(EverythingIpcItemW);
        if (item_end > cds->cbData) break;
        const auto& entry = list->items[i];
        if (entry.filename_offset >= cds->cbData || entry.path_offset >= cds->cbData) continue;

        size_t max_name_ch = (cds->cbData - entry.filename_offset) / sizeof(wchar_t);
        size_t max_path_ch = (cds->cbData - entry.path_offset) / sizeof(wchar_t);
        const wchar_t* raw_name = reinterpret_cast<const wchar_t*>(base + entry.filename_offset);
        const wchar_t* raw_path = reinterpret_cast<const wchar_t*>(base + entry.path_offset);
        std::wstring name(raw_name, wcsnlen(raw_name, max_name_ch));
        std::wstring path(raw_path, wcsnlen(raw_path, max_path_ch));

        std::wstring full_path = path;
        if (!full_path.empty() && full_path.back() != L'\\' && full_path.back() != L'/') {
            full_path.push_back(L'\\');
        }
        full_path += name;

        Item item;
        item.title = std::move(name);
        item.subtitle = std::move(path);
        item.target = full_path;
        item.kind = SourceKind::File;
        item.is_folder = (entry.flags & kEverythingIpcItemFolder) != 0;
        if (item.is_folder) {
            item.keywords = L"folder dir directory";
        }

        if (!is_excluded(config, item)) {
            results.push_back(std::move(item));
        }
    }

    return results;
}

bool open_everything_window(const std::wstring& search_query) {
    std::wstring exe_path;
    HWND ev_hwnd = FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION", nullptr);
    if (ev_hwnd) {
        DWORD pid = 0;
        GetWindowThreadProcessId(ev_hwnd, &pid);
        if (pid) {
            HANDLE hproc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hproc) {
                wchar_t buf[MAX_PATH * 2]{};
                DWORD len = static_cast<DWORD>(std::size(buf));
                if (QueryFullProcessImageNameW(hproc, 0, buf, &len) && len > 0) {
                    exe_path.assign(buf, len);
                }
                CloseHandle(hproc);
            }
        }
    }

    if (exe_path.empty()) {
        static constexpr const wchar_t* kDefaults[] = {
            L"C:\\Program Files\\Everything\\Everything.exe",
            L"C:\\Program Files\\Everything 1.5a\\Everything64.exe",
            L"C:\\Program Files (x86)\\Everything\\Everything.exe",
        };
        std::error_code ec;
        for (const wchar_t* p : kDefaults) {
            if (fs::exists(p, ec)) { exe_path = p; break; }
        }
    }
    if (exe_path.empty()) exe_path = L"Everything.exe";

    std::wstring args;
    if (!search_query.empty()) {
        // Escape embedded quotes for Everything -s "<query>"
        std::wstring escaped;
        escaped.reserve(search_query.size() + 8);
        for (wchar_t c : search_query) {
            if (c == L'"') escaped += L"\\\"";
            else escaped.push_back(c);
        }
        args = L"-s \"" + escaped + L"\"";
    }

    HINSTANCE res = ShellExecuteW(nullptr, L"open", exe_path.c_str(),
                                  args.empty() ? nullptr : args.c_str(),
                                  nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<uintptr_t>(res) > 32;
}

} // namespace fire

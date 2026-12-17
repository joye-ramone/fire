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

bool query_everything_async(HWND reply_hwnd, const std::wstring& query, int max_results, uint32_t offset) {
    HWND everything_hwnd = FindWindowW(L"EVERYTHING_TASKBAR_NOTIFICATION", nullptr);
    if (!everything_hwnd) return false;

    size_t query_chars = query.size();
    size_t buf_bytes = sizeof(EverythingIpcQueryW) + query_chars * sizeof(wchar_t);
    std::vector<uint8_t> buf(buf_bytes, 0);

    auto* q = reinterpret_cast<EverythingIpcQueryW*>(buf.data());
    q->reply_hwnd = static_cast<DWORD>(reinterpret_cast<uintptr_t>(reply_hwnd));
    q->reply_copydata_message = kEverythingReplyId;
    q->search_flags = 0;
    q->offset = offset;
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
        250,
        &result);
    return ok != 0;
}

std::vector<Item> parse_everything_reply(const COPYDATASTRUCT* cds, const AppConfig& config,
                                         uint32_t* out_total, uint32_t* out_raw_count) {
    if (out_total) *out_total = 0;
    if (out_raw_count) *out_raw_count = 0;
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
    if (out_raw_count) *out_raw_count = count;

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

std::vector<Item> enumerate_env_vars(const AppConfig& config) {
    std::vector<Item> out;
    LPWCH block = GetEnvironmentStringsW();
    if (!block) return out;

    std::vector<std::pair<std::wstring, std::wstring>> pairs;
    for (const wchar_t* p = block; *p != L'\0'; p += wcslen(p) + 1) {
        if (*p == L'=') continue; // skip internal "=C:" drive entries
        const wchar_t* eq = wcschr(p, L'=');
        if (!eq || eq == p) continue;
        pairs.emplace_back(std::wstring(p, static_cast<size_t>(eq - p)), std::wstring(eq + 1));
    }
    FreeEnvironmentStringsW(block);

    std::sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) {
        return to_lower_str(a.first) < to_lower_str(b.first);
    });

    for (const auto& [k, v] : pairs) {
        Item item;
        item.title = k;
        item.target = v;
        item.subtitle = k + L"=" + v;
        item.keywords = v;
        item.kind = SourceKind::Env;
        if (!is_excluded(config, item)) out.push_back(std::move(item));

        if (_wcsicmp(k.c_str(), L"PATH") == 0 && !v.empty()) {
            std::wstringstream ps(v);
            std::wstring seg;
            int idx = 0;
            while (std::getline(ps, seg, L';')) {
                if (seg.empty()) continue;
                Item pi;
                pi.title = L"PATH[" + std::to_wstring(idx++) + L"]";
                pi.target = seg;
                pi.subtitle = seg;
                pi.keywords = L"path env " + seg;
                pi.kind = SourceKind::Env;
                if (!is_excluded(config, pi)) out.push_back(std::move(pi));
            }
        }
    }
    return out;
}

std::vector<Item> enumerate_network_info(const AppConfig& config) {
    std::vector<Item> out;
    ULONG buf_len = 16384;
    std::vector<uint8_t> buf(buf_len);
    ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
    ULONG res = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                     reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &buf_len);
    if (res == ERROR_BUFFER_OVERFLOW) {
        buf.resize(buf_len);
        res = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &buf_len);
    }
    if (res != NO_ERROR) return out;

    auto format_sockaddr = [](const SOCKET_ADDRESS& sa) -> std::wstring {
        if (!sa.lpSockaddr) return {};
        wchar_t ip[64]{};
        if (sa.lpSockaddr->sa_family == AF_INET) {
            auto* a4 = reinterpret_cast<const sockaddr_in*>(sa.lpSockaddr);
            if (InetNtopW(AF_INET, &a4->sin_addr, ip, 64)) return ip;
        } else if (sa.lpSockaddr->sa_family == AF_INET6) {
            auto* a6 = reinterpret_cast<const sockaddr_in6*>(sa.lpSockaddr);
            if (InetNtopW(AF_INET6, &a6->sin6_addr, ip, 64)) return ip;
        }
        return {};
    };

    auto add_net = [&](const std::wstring& title, const std::wstring& val,
                       const std::wstring& desc, const std::wstring& kw) {
        if (val.empty()) return;
        Item it;
        it.title = title;
        it.target = val;
        it.subtitle = desc;
        it.keywords = kw + L" " + val + L" " + desc;
        it.kind = SourceKind::Net;
        if (!is_excluded(config, it)) out.push_back(std::move(it));
    };

    for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (a->OperStatus != IfOperStatusUp) continue;

        std::wstring fname = a->FriendlyName ? a->FriendlyName : L"Adapter";
        std::wstring desc = a->Description ? a->Description : fname;

        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            std::wstring ip = format_sockaddr(u->Address);
            if (ip.empty()) continue;
            bool v4 = (u->Address.lpSockaddr->sa_family == AF_INET);
            add_net(fname + (v4 ? L" (IPv4)" : L" (IPv6)"), ip, desc,
                    v4 ? L"ip ipv4 address local lan wifi ethernet" : L"ip ipv6 address");
        }
        for (auto* gw = a->FirstGatewayAddress; gw; gw = gw->Next) {
            std::wstring ip = format_sockaddr(gw->Address);
            if (!ip.empty()) {
                add_net(fname + L" (Gateway)", ip, desc, L"gateway router default ip");
            }
        }
        int dns_idx = 0;
        for (auto* dns = a->FirstDnsServerAddress; dns && dns_idx < 3; dns = dns->Next) {
            std::wstring ip = format_sockaddr(dns->Address);
            if (!ip.empty() && ip.rfind(L"fec0:", 0) != 0) {
                add_net(fname + L" (DNS)", ip, desc, L"dns nameserver ip");
                ++dns_idx;
            }
        }
        if (a->PhysicalAddressLength == 6) {
            wchar_t mac[32]{};
            swprintf_s(mac, L"%02X:%02X:%02X:%02X:%02X:%02X",
                       a->PhysicalAddress[0], a->PhysicalAddress[1], a->PhysicalAddress[2],
                       a->PhysicalAddress[3], a->PhysicalAddress[4], a->PhysicalAddress[5]);
            add_net(fname + L" (MAC)", mac, desc, L"mac hardware physical address");
        }
    }
    return out;
}

std::vector<Item> enumerate_recent_files(const AppConfig& config) {
    std::vector<Item> out;
    PWSTR raw_path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &raw_path)) || !raw_path) {
        return out;
    }
    fs::path recent_dir(raw_path);
    CoTaskMemFree(raw_path);

    std::error_code ec;
    if (!fs::exists(recent_dir, ec) || !fs::is_directory(recent_dir, ec)) return out;

    struct LnkEntry {
        fs::path         path;
        fs::file_time_type mtime;
    };
    std::vector<LnkEntry> lnks;
    for (auto it = fs::directory_iterator(recent_dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        fs::path p = it->path();
        if (to_lower_str(p.extension().wstring()) != L".lnk") continue;
        auto mt = it->last_write_time(ec);
        if (!ec) lnks.push_back({std::move(p), mt});
    }

    std::sort(lnks.begin(), lnks.end(), [](const LnkEntry& a, const LnkEntry& b) {
        return a.mtime > b.mtime;
    });

    Microsoft::WRL::ComPtr<IShellLinkW> sl;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(sl.GetAddressOf())))) {
        return out;
    }
    Microsoft::WRL::ComPtr<IPersistFile> pf;
    if (FAILED(sl.As(&pf))) return out;

    std::unordered_set<std::wstring> seen;
    for (const auto& entry : lnks) {
        if (out.size() >= 60) break;
        if (FAILED(pf->Load(entry.path.c_str(), STGM_READ))) continue;

        wchar_t target_buf[MAX_PATH]{};
        if (FAILED(sl->GetPath(target_buf, MAX_PATH, nullptr, SLGP_RAWPATH)) || !target_buf[0]) continue;
        // Skip UNC/network paths to avoid stalls on offline shares
        if (target_buf[0] == L'\\' && target_buf[1] == L'\\') continue;

        fs::path tp(target_buf);
        std::wstring key = to_lower_str(tp.wstring());
        if (seen.contains(key)) continue;
        if (!fs::exists(tp, ec)) continue;
        seen.insert(key);

        bool is_dir = fs::is_directory(tp, ec);
        std::wstring name = tp.filename().wstring();
        if (name.empty()) name = tp.wstring();

        Item item;
        item.title = name;
        item.target = tp.wstring();
        item.workdir = is_dir ? tp.wstring() : tp.parent_path().wstring();
        item.subtitle = tp.wstring();
        item.keywords = is_dir ? L"recent folder dir" : L"recent file";
        item.kind = SourceKind::File;
        item.is_folder = is_dir;
        if (!is_excluded(config, item)) out.push_back(std::move(item));
    }
    return out;
}

std::vector<Item> enumerate_symbols() {
    struct SymDef {
        const wchar_t* sym;
        const wchar_t* name;
        const wchar_t* kw;
    };
    static constexpr SymDef kSyms[] = {
        { L"\u2192", L"Right Arrow",       L"arrow right next to ->" },
        { L"\u2190", L"Left Arrow",        L"arrow left back <-" },
        { L"\u2191", L"Up Arrow",          L"arrow up" },
        { L"\u2193", L"Down Arrow",        L"arrow down" },
        { L"\u2194", L"Left-Right Arrow",  L"arrow both <-> bidirectional" },
        { L"\u21D2", L"Double Right Arrow",L"implies arrow =>" },
        { L"\u21D4", L"Double Left-Right", L"iff equivalent <=>" },
        { L"\u21B5", L"Return / Enter",    L"enter newline crlf" },
        { L"\u2713", L"Check Mark",        L"check ok yes done tick" },
        { L"\u2714", L"Heavy Check Mark",  L"check ok yes done bold" },
        { L"\u2717", L"Ballot X / Cross",  L"cross no fail cancel x" },
        { L"\u26A0", L"Warning Sign",      L"warn alert caution triangle" },
        { L"\u2605", L"Black Star",        L"star favorite rating" },
        { L"\u2606", L"White Star",        L"star outline favorite" },
        { L"\u2014", L"Em Dash",           L"dash long -- emdash" },
        { L"\u2013", L"En Dash",           L"dash range - endash" },
        { L"\u2022", L"Bullet",            L"bullet dot list point" },
        { L"\u00B7", L"Middle Dot",        L"dot interpunct sep" },
        { L"\u2026", L"Ellipsis",          L"dots three ..." },
        { L"\u00BB", L"Right Guillemet",   L"chevron quote >> submenu" },
        { L"\u00AB", L"Left Guillemet",    L"chevron quote <<" },
        { L"\u00A7", L"Section Sign",      L"section legal paragraph" },
        { L"\u00B6", L"Pilcrow",           L"paragraph mark" },
        { L"\u00A9", L"Copyright",         L"copyright (c)" },
        { L"\u00AE", L"Registered",        L"registered (r)" },
        { L"\u2122", L"Trademark",         L"trademark tm" },
        { L"\u00B1", L"Plus-Minus",        L"plus minus +- tolerance" },
        { L"\u00D7", L"Multiplication",    L"times multiply x cross" },
        { L"\u00F7", L"Division",          L"divide slash" },
        { L"\u2248", L"Approximately",     L"approx almost equal ~=" },
        { L"\u2260", L"Not Equal",         L"neq != not equal" },
        { L"\u2264", L"Less or Equal",     L"le <= less equal" },
        { L"\u2265", L"Greater or Equal",  L"ge >= greater equal" },
        { L"\u221E", L"Infinity",          L"infinity inf forever" },
        { L"\u221A", L"Square Root",       L"sqrt root radical" },
        { L"\u00B0", L"Degree",            L"degree temp celsius fahrenheit angle" },
        { L"\u00B5", L"Micro (mu)",        L"micro mu us um" },
        { L"\u03C0", L"Pi",                L"pi greek 3.14" },
        { L"\u0394", L"Delta",             L"delta diff change triangle" },
        { L"\u03A3", L"Sigma (Sum)",       L"sigma sum total" },
        { L"\u03A9", L"Omega (Ohm)",       L"omega ohm resistance" },
        { L"\u03BB", L"Lambda",            L"lambda func" },
        { L"\u00B2", L"Superscript 2",     L"squared power 2 ^2" },
        { L"\u00B3", L"Superscript 3",     L"cubed power 3 ^3" },
        { L"\u00BD", L"One Half (1/2)",    L"half fraction 0.5" },
        { L"\u20AC", L"Euro",              L"euro eur currency money" },
        { L"\u00A3", L"Pound Sterling",    L"pound gbp currency money" },
        { L"\u00A5", L"Yen / Yuan",        L"yen jpy cny currency money" },
        { L"\u20B4", L"Hryvnia",           L"hryvnia uah currency money" },
        { L"\u2318", L"Command Key",       L"cmd mac apple key" },
        { L"\u2325", L"Option Key",        L"alt option key" },
        { L"\u21E7", L"Shift Key",         L"shift key" },
    };

    std::vector<Item> out;
    out.reserve(std::size(kSyms));
    for (const auto& s : kSyms) {
        Item it;
        it.title = std::wstring(s.sym) + L"   " + s.name;
        it.target = s.sym;
        it.subtitle = std::wstring(s.name) + L"   (Enter: Copy  Ctrl+Enter: Paste)";
        it.keywords = std::wstring(s.name) + L" " + s.kw;
        it.kind = SourceKind::Symbol;
        out.push_back(std::move(it));
    }
    return out;
}

} // namespace fire

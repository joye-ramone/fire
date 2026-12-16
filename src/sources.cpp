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

// --- FolderWatcher ---

FolderWatcher::~FolderWatcher() {
    clear();
}

void FolderWatcher::clear() {
    for (HANDLE h : handles_) {
        if (h && h != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(h);
        }
    }
    handles_.clear();
}

void FolderWatcher::reset(const std::vector<std::wstring>& folders) {
    clear();
    for (const auto& dir : folders) {
        std::error_code ec;
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) continue;
        HANDLE h = FindFirstChangeNotificationW(
            dir.c_str(),
            TRUE, // watch subtree
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME);
        if (h && h != INVALID_HANDLE_VALUE) {
            handles_.push_back(h);
        }
    }
}

bool FolderWatcher::poll_changed() {
    bool changed = false;
    for (HANDLE h : handles_) {
        if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
            changed = true;
            // Drain any queued notifications
            while (FindNextChangeNotification(h) && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {}
        }
    }
    return changed;
}

namespace {

std::wstring to_lower_str(const std::wstring& s) {
    std::wstring r = s;
    for (auto& ch : r) ch = static_cast<wchar_t>(towlower(ch));
    return r;
}

void add_windows_settings(std::vector<Item>& out, const AppConfig& config) {
    struct SettingDef {
        const wchar_t* title;
        const wchar_t* uri;
        const wchar_t* keywords;
    };

    static constexpr SettingDef kSettings[] = {
        { L"Settings: System",                L"ms-settings:system",                 L"system windows settings pc config" },
        { L"Settings: Display",               L"ms-settings:display",                L"monitor screen resolution scaling dpi refresh rate hz hdr brightness night light dual multi" },
        { L"Settings: Sound",                 L"ms-settings:sound",                  L"audio volume speakers headphones microphone mic output input playback recording" },
        { L"Settings: Volume Mixer",          L"ms-settings:apps-volume",            L"audio sound mixer per app volume mute" },
        { L"Settings: Notifications",         L"ms-settings:notifications",          L"alerts banners toast dnd do not disturb focus" },
        { L"Settings: Power & Battery",       L"ms-settings:powersleep",             L"sleep hibernate battery screen timeout turn off lid power plan" },
        { L"Settings: Storage",               L"ms-settings:storagesense",           L"disk space cleanup temp free space drives full storage" },
        { L"Settings: Multitasking",          L"ms-settings:multitasking",           L"snap windows alt tab virtual desktop split" },
        { L"Settings: Clipboard",             L"ms-settings:clipboard",              L"copy paste history sync" },
        { L"Settings: Remote Desktop",        L"ms-settings:remotedesktop",          L"rdp mstsc remote connect" },
        { L"Settings: About PC",              L"ms-settings:about",                  L"specs cpu ram version build os rename pc computer name hardware" },

        { L"Settings: Bluetooth & Devices",   L"ms-settings:bluetooth",              L"bt wireless headphones earbuds mouse pair connect devices" },
        { L"Settings: Printers & Scanners",   L"ms-settings:printers",               L"print scan fax queue" },
        { L"Settings: Mouse",                 L"ms-settings:mousetouchpad",          L"pointer cursor speed sensitivity scroll wheel buttons" },
        { L"Settings: Touchpad",              L"ms-settings:devices-touchpad",       L"trackpad gestures tap scroll" },
        { L"Settings: Typing & Keyboard",     L"ms-settings:typing",                 L"keyboard spellcheck autocorrect touch" },
        { L"Settings: USB",                   L"ms-settings:usb",                    L"ports devices thunderbolt" },

        { L"Settings: Network & Internet",    L"ms-settings:network",                L"internet connection status wifi ethernet ip dns" },
        { L"Settings: Wi-Fi",                 L"ms-settings:network-wifi",           L"wifi wireless wlan ssid password hotspot network" },
        { L"Settings: Ethernet",              L"ms-settings:network-ethernet",       L"lan cable wired ip address dns dhcp mac" },
        { L"Settings: VPN",                   L"ms-settings:network-vpn",            L"tunnel proxy wireguard openvpn" },
        { L"Settings: Proxy",                 L"ms-settings:network-proxy",          L"http socks pac server network" },
        { L"Settings: Advanced Network",      L"ms-settings:network-advancedsettings", L"adapters reset firewall sharing network" },

        { L"Settings: Personalization",       L"ms-settings:personalization",        L"appearance look theme style desktop" },
        { L"Settings: Background Wallpaper",  L"ms-settings:personalization-background", L"desktop image photo picture wallpaper" },
        { L"Settings: Colors & Dark Mode",    L"ms-settings:colors",                 L"dark light mode theme accent transparency night" },
        { L"Settings: Themes",                L"ms-settings:themes",                 L"sounds cursor icon desktop theme" },
        { L"Settings: Lock Screen",           L"ms-settings:lockscreen",             L"login wallpaper screensaver timeout" },
        { L"Settings: Start Menu",            L"ms-settings:personalization-start",  L"pins folders recommendations" },
        { L"Settings: Taskbar",               L"ms-settings:taskbar",                L"tray icons autohide alignment clock search" },
        { L"Settings: Fonts",                 L"ms-settings:fonts",                  L"typeface monospace install font" },

        { L"Settings: Installed Apps",        L"ms-settings:appsfeatures",           L"uninstall remove delete app apps programs software add remove bloatware" },
        { L"Settings: Default Apps",          L"ms-settings:defaultapps",            L"browser file associations open with extensions" },
        { L"Settings: Startup Apps",          L"ms-settings:startupapps",            L"boot autostart login autorun startup" },
        { L"Settings: Optional Features",     L"ms-settings:optionalfeatures",       L"openssh wsl hyper-v features install" },

        { L"Settings: Accounts",              L"ms-settings:yourinfo",               L"user profile microsoft local account avatar" },
        { L"Settings: Sign-in Options",       L"ms-settings:signinoptions",          L"pin password hello fingerprint face lock login security" },

        { L"Settings: Date & Time",           L"ms-settings:dateandtime",            L"clock timezone time zone sync ntp calendar" },
        { L"Settings: Language & Region",     L"ms-settings:regionlanguage",         L"keyboard layout input method locale currency format" },
        { L"Settings: Gaming / Game Mode",    L"ms-settings:gaming-gamemode",        L"xbox fps gamebar performance" },

        { L"Settings: Privacy & Security",    L"ms-settings:privacy",                L"permissions camera webcam mic microphone location telemetry" },
        { L"Settings: Windows Security",      L"ms-settings:windowsdefender",        L"antivirus defender firewall virus threat scan protection" },
        { L"Settings: For Developers",        L"ms-settings:developers",             L"developer mode sudo symlink powershell execution policy" },
        { L"Settings: Windows Update",        L"ms-settings:windowsupdate",          L"patch upgrade update check restart" },
        { L"Settings: Recovery",              L"ms-settings:recovery",               L"reset reinstall factory troubleshoot safe mode uefi bios" },
        { L"Settings: Activation",            L"ms-settings:activation",             L"license key product serial windows" },

        // Classic Control Panel & Admin MMC tools
        { L"Control Panel",                   L"control.exe",                        L"classic settings cpl control" },
        { L"Control: Network Adapters",       L"ncpa.cpl",                           L"ethernet wifi ip dns adapter nic ipv4" },
        { L"Control: Programs & Features",    L"appwiz.cpl",                         L"uninstall remove delete classic software programs add remove" },
        { L"Control: Sound (Classic)",        L"mmsys.cpl",                          L"audio playback recording devices speakers mic" },
        { L"Control: System Properties",      L"sysdm.cpl",                          L"computer name domain env environment variables path pagefile" },
        { L"Admin: Event Viewer",             L"eventvwr.msc",                       L"logs crash errors system events diagnostics" },
        { L"Admin: Task Scheduler",           L"taskschd.msc",                       L"cron schedule jobs startup automation" },
        { L"Admin: Computer Management",      L"compmgmt.msc",                       L"users groups disks services shares" },
        { L"Admin: Performance Monitor",      L"perfmon.msc",                        L"cpu memory stats counters" },
        { L"Admin: Group Policy Editor",      L"gpedit.msc",                         L"policy gpo local policy" },
        { L"Admin: Windows Firewall",         L"wf.msc",                             L"firewall ports inbound outbound rules security" },
        { L"Admin: Resource Monitor",         L"resmon.exe",                         L"cpu ram disk network handles monitor" },
        { L"Admin: System Information",       L"msinfo32.exe",                       L"specs hardware bios motherboard cpu ram" },
        { L"Admin: Disk Cleanup",             L"cleanmgr.exe",                       L"temp free space clean disk storage" },
        { L"Admin: System Configuration",     L"msconfig.exe",                       L"boot safe mode startup services" },
    };

    for (const auto& s : kSettings) {
        Item item;
        item.title = s.title;
        item.subtitle = s.uri;
        item.target = s.uri;
        item.keywords = s.keywords;
        item.kind = SourceKind::Setting;
        if (!is_excluded(config, item)) {
            out.push_back(std::move(item));
        }
    }
}

void add_system_actions(std::vector<Item>& out, const AppConfig& config) {
    struct SysDef {
        const wchar_t* title;
        const wchar_t* target;
        const wchar_t* keywords;
        const wchar_t* subtitle; // optional; defaults to target
    };

    static constexpr SysDef kSys[] = {
        { L"System: Volume Up",          L"sys:volup",    L"audio sound louder increase raise vol speaker", nullptr },
        { L"System: Volume Down",        L"sys:voldown",  L"audio sound quieter decrease lower vol speaker", nullptr },
        { L"System: Volume Mute/Unmute", L"sys:volmute",  L"audio sound silence quiet toggle vol speaker", nullptr },
        { L"System: Mic Mute/Unmute",    L"sys:micmute",  L"microphone mic audio voice talk silence toggle", nullptr },
        { L"System: Lock PC",            L"sys:lock",     L"lock screen workstation away afk", nullptr },
        { L"System: Sleep PC",           L"sys:sleep",    L"suspend standby hibernate sleep", nullptr },
        { L"System: Sign Out",           L"sys:signout",  L"logoff logout signout switch user", nullptr },
        { L"System: Restart PC",         L"sys:restart",  L"reboot restart reset pc computer", nullptr },
        { L"System: Shut Down PC",       L"sys:shutdown", L"shutdown shut down power off turn off halt", nullptr },
        { L"System: Empty Recycle Bin",   L"sys:emptybin",  L"trash garbage bin clean delete empty clear", nullptr },
        { L"Fire: Start on Login",        L"fire:autostart",    L"autostart boot startup login autorun", nullptr },
        { L"Fire: Settings",              L"fire:settings_ui",  L"fire config options theme hotkey dialog preferences settings", nullptr },
        { L"Fire: Open Quick Notes",      L"fire:open_notes",   L"fire notes markdown notepad journal", nullptr },
        { L"Fire: Quick Note",            L"fire:prompt_note",  L"fire note append markdown journal", L"fire:note <note>   (append timestamped line to fire_notes.md)" },
        { L"Fire: Countdown Timer",       L"fire:prompt_timer", L"fire timer countdown alarm minutes seconds", L"fire:timer <sec|min|hr> [label]   (e.g. 30s, 5m, 1h tea)" },
        { L"Tile: Left Half",             L"tile:left",     L"window snap align split move half left", nullptr },
        { L"Tile: Right Half",            L"tile:right",    L"window snap align split move half right", nullptr },
        { L"Tile: Top Half",              L"tile:top",      L"window snap align split move half top", nullptr },
        { L"Tile: Bottom Half",           L"tile:bottom",   L"window snap align split move half bottom", nullptr },
        { L"Tile: Center 75%",            L"tile:center",   L"window snap align center resize middle", nullptr },
        { L"Tile: Maximize / Restore",    L"tile:max",      L"window snap fullscreen zoom maximize restore", nullptr },
        { L"Tile: Next Monitor",          L"tile:nextmon",  L"window move screen display monitor swap", nullptr },
        { L"Tile: Toggle Always On Top",  L"tile:topmost",  L"window pin float stay on top topmost", nullptr },
    };

    for (const auto& s : kSys) {
        Item item;
        item.title = s.title;
        if (wcscmp(s.target, L"sys:volup") == 0) {
            item.title += L" (+" + std::to_wstring(config.volume_step) + L"%)";
        } else if (wcscmp(s.target, L"sys:voldown") == 0) {
            item.title += L" (-" + std::to_wstring(config.volume_step) + L"%)";
        }
        item.subtitle = s.subtitle ? s.subtitle : s.target;
        item.target = s.target;
        item.keywords = s.keywords;
        item.kind = (wcsncmp(s.target, L"fire:", 5) == 0) ? SourceKind::Fire : SourceKind::System;
        if (!is_excluded(config, item)) {
            out.push_back(std::move(item));
        }
    }
}

void scan_tool_folder(const FolderRule& rule,
                      std::vector<Item>& out,
                      const AppConfig& config) {
    std::error_code ec;
    fs::path root(rule.path);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) return;

    auto opts = fs::directory_options::skip_permission_denied;
    for (auto it = fs::recursive_directory_iterator(root, opts, ec);
         !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (rule.max_depth >= 0 && it.depth() >= rule.max_depth) {
            it.disable_recursion_pending();
        }
        if (!it->is_regular_file(ec)) continue;

        const fs::path p = it->path();
        std::wstring ext = to_lower_str(p.extension().wstring());
        if (!rule.extensions.empty()) {
            if (std::find(rule.extensions.begin(), rule.extensions.end(), ext) == rule.extensions.end()) {
                continue;
            }
        } else if (ext != L".exe" && ext != L".bat" && ext != L".cmd" &&
                   ext != L".ps1" && ext != L".lnk" && ext != L".py" && ext != L".ahk") {
            continue;
        }

        std::wstring title = p.stem().wstring();
        if (title.empty()) continue;

        Item item;
        item.title = title;
        item.target = p.wstring();
        item.workdir = p.parent_path().wstring();
        item.subtitle = p.filename().wstring();
        item.keywords = p.parent_path().filename().wstring() + L" " + ext;
        item.kind = SourceKind::Tool;

        if (!is_excluded(config, item)) {
            out.push_back(std::move(item));
        }
    }
}

void scan_start_menu_folder(const KNOWNFOLDERID& folder_id,
                            std::vector<Item>& out,
                            std::unordered_set<std::wstring>& seen,
                            const AppConfig& config) {
    PWSTR raw_path = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder_id, 0, nullptr, &raw_path)) || !raw_path) {
        return;
    }
    fs::path root(raw_path);
    CoTaskMemFree(raw_path);

    std::error_code ec;
    if (!fs::exists(root, ec)) return;

    auto opts = fs::directory_options::skip_permission_denied;
    for (auto it = fs::recursive_directory_iterator(root, opts, ec);
         !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;

        const fs::path p = it->path();
        std::wstring ext = to_lower_str(p.extension().wstring());
        if (ext != L".lnk" && ext != L".exe" && ext != L".appref-ms") continue;

        std::wstring title = p.stem().wstring();
        if (title.empty()) continue;

        std::wstring key = to_lower_str(title);
        if (seen.contains(key)) continue;

        Item item;
        item.title = title;
        item.target = p.wstring();
        item.subtitle = p.parent_path().filename().wstring();
        item.kind = SourceKind::App;

        if (!is_excluded(config, item)) {
            seen.insert(key);
            out.push_back(std::move(item));
        }
    }
}

void scan_uwp_apps(std::vector<Item>& out,
                   std::unordered_set<std::wstring>& seen,
                   const AppConfig& config) {
    Microsoft::WRL::ComPtr<IShellItem> apps_folder;
    if (FAILED(SHGetKnownFolderItem(
            FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr,
            IID_PPV_ARGS(apps_folder.GetAddressOf())))) {
        return;
    }

    Microsoft::WRL::ComPtr<IEnumShellItems> enumerator;
    if (FAILED(apps_folder->BindToHandler(
            nullptr, BHID_EnumItems,
            IID_PPV_ARGS(enumerator.GetAddressOf())))) {
        return;
    }

    Microsoft::WRL::ComPtr<IShellItem> child;
    while (enumerator->Next(1, child.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        PWSTR name = nullptr;
        PWSTR parsing = nullptr;
        if (SUCCEEDED(child->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) &&
            SUCCEEDED(child->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &parsing))) {
            std::wstring title(name);
            std::wstring aumid(parsing);
            CoTaskMemFree(name);
            CoTaskMemFree(parsing);

            if (title.empty() || aumid.empty()) continue;
            std::wstring key = to_lower_str(title);
            if (seen.contains(key)) continue;

            Item item;
            item.title = title;
            item.target = L"shell:AppsFolder\\" + aumid;
            item.subtitle = L"Store App";
            item.kind = SourceKind::App;

            if (!is_excluded(config, item)) {
                seen.insert(key);
                out.push_back(std::move(item));
            }
        } else {
            if (name) CoTaskMemFree(name);
            if (parsing) CoTaskMemFree(parsing);
        }
    }
}

void scan_app_paths_key(HKEY root_key,
                        std::vector<Item>& out,
                        std::unordered_set<std::wstring>& seen,
                        const AppConfig& config) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(root_key, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths",
                      0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return;
    }

    wchar_t subname[256]{};
    for (DWORD idx = 0;; ++idx) {
        DWORD name_len = 256;
        if (RegEnumKeyExW(hkey, idx, subname, &name_len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY sub = nullptr;
        if (RegOpenKeyExW(hkey, subname, 0, KEY_READ, &sub) != ERROR_SUCCESS) continue;

        wchar_t exe_path[MAX_PATH]{};
        DWORD cb = sizeof(exe_path);
        DWORD type = 0;
        if (RegQueryValueExW(sub, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(exe_path), &cb) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && exe_path[0] != L'\0') {
            wchar_t expanded[MAX_PATH]{};
            ExpandEnvironmentStringsW(exe_path, expanded, MAX_PATH);
            std::wstring target(expanded);
            // Strip surrounding quotes if present
            if (target.size() >= 2 && target.front() == L'"' && target.back() == L'"') {
                target = target.substr(1, target.size() - 2);
            }

            fs::path p(target);
            std::wstring title = fs::path(subname).stem().wstring();
            std::wstring key = to_lower_str(title);
            std::error_code ec;
            if (!title.empty() && !seen.contains(key) && fs::exists(p, ec)) {
                Item item;
                item.title = title;
                item.target = target;
                item.subtitle = L"App Path";
                item.kind = SourceKind::App;
                if (!is_excluded(config, item)) {
                    seen.insert(key);
                    out.push_back(std::move(item));
                }
            }
        }
        RegCloseKey(sub);
    }
    RegCloseKey(hkey);
}

void add_quick_folders_and_drives(std::vector<Item>& out, const AppConfig& config) {
    struct FolderDef {
        const wchar_t* title;
        const wchar_t* target;
        const wchar_t* kw;
    };
    static constexpr FolderDef kQuick[] = {
        { L"Folder: Downloads",     L"shell:Downloads",        L"dir path downloads" },
        { L"Folder: Desktop",       L"shell:Desktop",          L"dir path desktop" },
        { L"Folder: Documents",     L"shell:Personal",         L"dir path docs" },
        { L"Folder: Startup",       L"shell:Startup",          L"dir autostart boot" },
        { L"Folder: AppData",       L"shell:AppData",          L"dir roaming config" },
        { L"Folder: Local AppData", L"shell:Local AppData",    L"dir local config" },
        { L"Folder: Recycle Bin",   L"shell:RecycleBinFolder", L"trash bin" },
    };
    for (const auto& f : kQuick) {
        Item item;
        item.title = f.title;
        item.target = f.target;
        item.subtitle = f.target;
        item.keywords = f.kw;
        item.kind = SourceKind::Tool;
        if (!is_excluded(config, item)) out.push_back(std::move(item));
    }

    // Mounted logical drives (C:\, D:\, F:\, ...)
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1u << i)) == 0) continue;
        wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
        UINT dtype = GetDriveTypeW(root);
        if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE && dtype != DRIVE_REMOTE) continue;

        wchar_t vol_name[128]{};
        GetVolumeInformationW(root, vol_name, 128, nullptr, nullptr, nullptr, nullptr, 0);

        Item item;
        item.title = std::wstring(L"Drive ") + root;
        if (vol_name[0] != L'\0') {
            item.title += L" (" + std::wstring(vol_name) + L")";
        }
        item.target = root;
        item.subtitle = root;
        item.keywords = L"disk volume drive";
        item.kind = SourceKind::Tool;
        if (!is_excluded(config, item)) out.push_back(std::move(item));
    }
}

void scan_ssh_config(std::vector<Item>& out, const AppConfig& config) {
    if (!config.enable_ssh) return;
    PWSTR profile = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &profile)) || !profile) return;
    fs::path ssh_cfg = fs::path(profile) / L".ssh" / L"config";
    CoTaskMemFree(profile);

    std::ifstream f(ssh_cfg, std::ios::binary);
    if (!f.is_open()) return;
    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring content = utf8_to_wide(raw);

    std::wstringstream ss(content);
    std::wstring line;
    std::unordered_set<std::wstring> seen;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        size_t p = 0;
        while (p < line.size() && iswspace(line[p])) ++p;
        if (p >= line.size() || line[p] == L'#') continue;

        std::wstringstream ls(line.substr(p));
        std::wstring kw;
        ls >> kw;
        if (to_lower_str(kw) != L"host") continue;

        std::wstring host;
        while (ls >> host) {
            if (host.find(L'*') != std::wstring::npos || host.find(L'?') != std::wstring::npos) continue;
            std::wstring key = to_lower_str(host);
            if (seen.contains(key)) continue;
            seen.insert(key);

            Item item;
            item.title = L"SSH: " + host;
            item.target = L"wt.exe";
            item.args = L"ssh " + host;
            item.subtitle = L"wt.exe ssh " + host;
            item.keywords = L"ssh server remote terminal " + host;
            item.kind = SourceKind::Ssh;
            if (!is_excluded(config, item)) out.push_back(std::move(item));
        }
    }
}

std::wstring read_git_branch(const fs::path& repo_dir) {
    std::error_code ec;
    fs::path dot_git = repo_dir / L".git";
    fs::path head_path;
    if (fs::is_directory(dot_git, ec)) {
        head_path = dot_git / L"HEAD";
    } else if (fs::is_regular_file(dot_git, ec)) {
        // Git worktree / submodule pointer: "gitdir: <path>"
        std::ifstream gf(dot_git, std::ios::binary);
        std::string gline;
        if (gf.is_open() && std::getline(gf, gline)) {
            while (!gline.empty() && (gline.back() == '\r' || gline.back() == '\n' || gline.back() == ' ')) gline.pop_back();
            if (gline.rfind("gitdir:", 0) == 0) {
                std::string rel = gline.substr(7);
                while (!rel.empty() && rel.front() == ' ') rel.erase(rel.begin());
                fs::path gp = utf8_to_wide(rel);
                if (gp.is_relative()) gp = repo_dir / gp;
                head_path = gp / L"HEAD";
            }
        }
    }
    if (head_path.empty()) return {};

    std::ifstream hf(head_path, std::ios::binary);
    std::string line;
    if (!hf.is_open() || !std::getline(hf, line)) return {};
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();

    constexpr const char* kRefPrefix = "ref: refs/heads/";
    if (line.rfind(kRefPrefix, 0) == 0) {
        return utf8_to_wide(line.substr(16));
    }
    if (line.size() >= 7) {
        return utf8_to_wide(line.substr(0, 7)); // detached HEAD short SHA
    }
    return {};
}

void scan_repo_folders(std::vector<Item>& out, const AppConfig& config) {
    for (const auto& parent : config.repo_folders) {
        std::error_code ec;
        fs::path root(parent);
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;
        for (const auto& entry : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_directory(ec)) continue;
            fs::path p = entry.path();
            std::wstring name = p.filename().wstring();
            if (name.empty() || name[0] == L'.') continue;

            std::wstring branch = read_git_branch(p);

            Item item;
            item.title = name;
            item.target = p.wstring();
            item.workdir = p.wstring();
            item.subtitle = branch; // git branch name (empty if not a git repo)
            item.keywords = L"repo git project folder " + parent;
            if (!branch.empty()) item.keywords += L" " + branch;
            item.kind = SourceKind::Repo;
            if (!is_excluded(config, item)) out.push_back(std::move(item));
        }
    }
}

void add_snippets_and_generators(std::vector<Item>& out, const AppConfig& config) {
    // Built-in instant generators
    struct GenDef {
        const wchar_t* title;
        const wchar_t* target;
        const wchar_t* kw;
    };
    static constexpr GenDef kGens[] = {
        { L"Generate UUID / GUID",        L"gen:uuid",       L"guid uuid random id copy" },
        { L"Copy Timestamp (ISO-8601)",   L"gen:iso",        L"date time now utc copy" },
        { L"Copy Timestamp (Unix Epoch)", L"gen:unix",       L"epoch seconds time now copy" },
        { L"Clip: Pretty-Print JSON",     L"tf:json_pretty", L"transform format json beautify indent clip" },
        { L"Clip: Minify JSON",           L"tf:json_min",    L"transform compact json minify clip" },
        { L"Clip: Base64 Encode",         L"tf:b64_enc",     L"transform base64 encode b64 clip" },
        { L"Clip: Base64 Decode",         L"tf:b64_dec",     L"transform base64 decode b64 clip" },
        { L"Clip: URL Encode",            L"tf:url_enc",     L"transform url percent encode clip" },
        { L"Clip: URL Decode",            L"tf:url_dec",     L"transform url percent decode clip" },
        { L"Clip: UPPERCASE",             L"tf:upper",       L"transform upper uppercase caps clip" },
        { L"Clip: lowercase",             L"tf:lower",       L"transform lower lowercase clip" },
        { L"Clip: Strip Newlines",        L"tf:strip",       L"transform strip newlines whitespace single line clip" },
        { L"Clip: SHA-256 Hash",          L"tf:sha256",      L"transform hash sha256 checksum digest clip" },
    };
    for (const auto& g : kGens) {
        Item item;
        item.title = g.title;
        item.target = g.target;
        item.subtitle = (wcsncmp(g.target, L"tf:", 3) == 0)
                            ? L"Transforms clipboard text (Enter: Copy  Ctrl+Enter: Paste)"
                            : L"Copies to clipboard";
        item.keywords = g.kw;
        item.kind = (wcsncmp(g.target, L"tf:", 3) == 0) ? SourceKind::Transform : SourceKind::Snippet;
        if (!is_excluded(config, item)) out.push_back(std::move(item));
    }

    for (const auto& s : config.snippets) {
        if (!is_excluded(config, s)) out.push_back(s);
    }
}

// Lightweight JSON string extractor for Chromium Bookmarks files (Chrome, Edge, Brave).
static std::string unescape_json_str(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            ++i;
            switch (raw[i]) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back(' '); break;
                case 't':  out.push_back(' '); break;
                default:   out.push_back(raw[i]); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

static bool extract_json_field(const std::string& s, size_t pos, std::string& val_out, size_t& end_out) {
    size_t colon = s.find(':', pos);
    if (colon == std::string::npos) return false;
    size_t q1 = s.find('"', colon + 1);
    if (q1 == std::string::npos) return false;
    size_t i = q1 + 1;
    while (i < s.size()) {
        if (s[i] == '\\') { i += 2; continue; }
        if (s[i] == '"') {
            val_out = unescape_json_str(s.substr(q1 + 1, i - q1 - 1));
            end_out = i + 1;
            return true;
        }
        ++i;
    }
    return false;
}

void scan_chromium_bookmarks_file(const fs::path& file_path,
                                  const std::wstring& browser_name,
                                  std::vector<Item>& out,
                                  std::unordered_set<std::wstring>& seen_urls,
                                  const AppConfig& config) {
    std::ifstream f(file_path, std::ios::binary);
    if (!f.is_open()) return;
    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    size_t pos = 0;
    std::string last_name;
    while (pos < raw.size()) {
        size_t npos = raw.find("\"name\"", pos);
        size_t upos = raw.find("\"url\"", pos);
        if (npos == std::string::npos && upos == std::string::npos) break;

        if (npos != std::string::npos && (upos == std::string::npos || npos < upos)) {
            size_t next = npos + 6;
            std::string val;
            if (extract_json_field(raw, npos + 6, val, next)) {
                last_name = std::move(val);
            }
            pos = next;
        } else {
            size_t next = upos + 5;
            std::string url;
            if (extract_json_field(raw, upos + 5, url, next) && !url.empty() && !last_name.empty()) {
                std::wstring wurl = utf8_to_wide(url);
                std::wstring wname = utf8_to_wide(last_name);
                if (!seen_urls.contains(wurl) &&
                    (wurl.rfind(L"http://", 0) == 0 || wurl.rfind(L"https://", 0) == 0)) {
                    Item item;
                    item.title = wname;
                    item.target = wurl;
                    item.subtitle = wurl;
                    item.keywords = L"bookmark web " + browser_name;
                    item.kind = SourceKind::Bookmark;
                    if (!is_excluded(config, item)) {
                        seen_urls.insert(wurl);
                        out.push_back(std::move(item));
                    }
                }
            }
            pos = next;
        }
    }
}

void scan_browser_bookmarks(std::vector<Item>& out, const AppConfig& config) {
    if (!config.enable_bookmarks) return;
    PWSTR local_app = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local_app)) || !local_app) return;
    fs::path root(local_app);
    CoTaskMemFree(local_app);

    struct BrowserDef { const wchar_t* name; const wchar_t* rel; };
    static constexpr BrowserDef kBrowsers[] = {
        { L"Chrome", L"Google\\Chrome\\User Data\\Default\\Bookmarks" },
        { L"Edge",   L"Microsoft\\Edge\\User Data\\Default\\Bookmarks" },
        { L"Brave",  L"BraveSoftware\\Brave-Browser\\User Data\\Default\\Bookmarks" },
    };

    std::unordered_set<std::wstring> seen_urls;
    for (const auto& b : kBrowsers) {
        std::error_code ec;
        fs::path p = root / b.rel;
        if (fs::exists(p, ec)) {
            scan_chromium_bookmarks_file(p, b.name, out, seen_urls, config);
        }
    }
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

// Enriches user [commands] (and built-in Windows tools) with rich search synonyms
// so queries like "env", "partitions", "drivers", "registry", "daemons", "rdp" hit reliably.
void enrich_builtin_keywords(Item& item) {
    struct SynonymEntry {
        const wchar_t* match;
        const wchar_t* synonyms;
    };
    static constexpr SynonymEntry kDict[] = {
        { L"wt.exe",                    L"terminal console shell cli bash prompt" },
        { L"taskmgr.exe",               L"processes cpu ram memory performance kill monitor tasks" },
        { L"cmd.exe",                   L"command prompt dos bat shell terminal console" },
        { L"powershell.exe",            L"ps1 shell terminal script pwsh" },
        { L"pwsh.exe",                  L"powershell ps1 shell terminal script" },
        { L"notepad.exe",               L"text editor notes scratch pad" },
        { L"regedit.exe",               L"registry editor keys hkey hklm hkcu" },
        { L"devmgmt.msc",               L"device manager hardware drivers usb pci gpu audio" },
        { L"services.msc",              L"services daemons background stop start restart" },
        { L"diskmgmt.msc",              L"disk management partitions format drive letter volume shrink extend ssd hdd" },
        { L"editenvironmentvariables",  L"env path system variables environment" },
        { L"sysdm.cpl",                 L"system properties computer name domain env path variables" },
        { L"mstsc.exe",                 L"rdp remote desktop connect" },
        { L"explorer.exe",              L"file manager files folders" },
        { L"calc.exe",                  L"calculator math" },
        { L"mspaint.exe",               L"paint draw image edit" },
        { L"snippingtool.exe",          L"screenshot capture snip screen" },
        { L"fire:config",               L"ini settings edit config fire.ini" },
        { L"fire:reload",               L"refresh rescan index reload" },
        { L"fire:exit",                 L"quit close stop exit" },
    };

    std::wstring hay = to_lower_str(item.target + L" " + item.args);
    for (const auto& e : kDict) {
        if (hay.find(e.match) != std::wstring::npos) {
            if (!item.keywords.empty()) item.keywords.push_back(L' ');
            item.keywords += e.synonyms;
            break;
        }
    }
}

} // namespace

std::vector<Item> build_static_index(const AppConfig& config) {
    std::vector<Item> items;
    items.reserve(512);

    // 0. Built-in drill-down category menus + custom [menu:Name] submenus
    auto add_group = [&](const std::wstring& title, const std::wstring& target, const std::wstring& kw) {
        Item g;
        g.title = title + L" \u00BB"; // Far-style '»'
        g.subtitle = L"Open submenu";
        g.target = target;
        g.keywords = kw;
        g.kind = SourceKind::Group;
        if (!is_excluded(config, g)) {
            items.push_back(std::move(g));
        }
    };

    for (size_t i = 0; i < config.custom_menus.size(); ++i) {
        const auto& m = config.custom_menus[i];
        add_group(m.name, L"fire:menu:" + std::to_wstring(i), L"menu submenu group " + m.name);
    }
    if (config.enable_settings) {
        add_group(L"Windows Settings", L"fire:scope:settings", L"settings control panel admin");
    }
    if (config.enable_system) {
        add_group(L"System & Audio", L"fire:scope:system", L"volume mic power lock sleep restart shutdown");
        add_group(L"Audio Output Devices", L"fire:scope:audio", L"sound speakers headphones output switch device");
    }
    if (!config.tool_folders.empty()) {
        add_group(L"Tools Folder", L"fire:scope:tools", L"tools scripts folder");
    }
    if (config.enable_windows) {
        add_group(L"Open Windows", L"fire:scope:windows", L"switch window tab");
        add_group(L"Window Tiling", L"fire:scope:tile", L"tile snap left right center monitor topmost");
    }
    if (config.enable_apps || config.enable_uwp) {
        add_group(L"Installed Apps", L"fire:scope:apps", L"programs applications start menu");
    }
    if (config.enable_clipboard) {
        add_group(L"Clipboard History", L"fire:scope:clip", L"clip copy paste history");
    }
    if (config.enable_processes) {
        add_group(L"Process List", L"fire:scope:procs", L"kill task process pid ram");
        add_group(L"Listening Ports", L"fire:scope:ports", L"tcp port netstat listen kill server localhost");
    }
    if (config.enable_system) {
        add_group(L"Windows Services", L"fire:scope:services", L"svc service daemon start stop restart");
    }
    if (config.enable_everything && is_everything_available()) {
        add_group(L"Everything Search", L"fire:scope:files", L"everything search disk files folders");
    }

    // 1. Custom commands & Snippets/Generators
    for (auto c : config.custom_items) {
        enrich_builtin_keywords(c);
        if (c.target.rfind(L"fire:", 0) == 0) c.kind = SourceKind::Fire;
        if (!is_excluded(config, c)) {
            items.push_back(std::move(c));
        }
    }
    add_snippets_and_generators(items, config);

    // 2. Custom tool folders ([folders]), Repos ([repos]), SSH, Quick Folders
    for (const auto& rule : config.folder_rules) {
        scan_tool_folder(rule, items, config);
    }
    scan_repo_folders(items, config);
    scan_ssh_config(items, config);
    add_quick_folders_and_drives(items, config);

    // 3. Start Menu + App Paths + UWP/Store apps
    std::unordered_set<std::wstring> seen_apps;
    if (config.enable_apps) {
        scan_start_menu_folder(FOLDERID_Programs, items, seen_apps, config);
        scan_start_menu_folder(FOLDERID_CommonPrograms, items, seen_apps, config);
        scan_app_paths_key(HKEY_LOCAL_MACHINE, items, seen_apps, config);
        scan_app_paths_key(HKEY_CURRENT_USER, items, seen_apps, config);
    }
    if (config.enable_uwp) {
        scan_uwp_apps(items, seen_apps, config);
    }

    // 4. Windows Settings & Classic Admin tools
    if (config.enable_settings) {
        add_windows_settings(items, config);
    }

    // 5. System / Power actions
    if (config.enable_system) {
        add_system_actions(items, config);
    }

    // 6. Browser bookmarks (Chrome / Edge / Brave)
    scan_browser_bookmarks(items, config);

    return items;
}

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
        item.title = r.name + L"  [" + std::to_wstring(r.mem_mb) + L" MB · PID " + std::to_wstring(r.pid) + L"]";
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
    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        fs::path p = entry.path();
        std::wstring name = p.filename().wstring();
        if (name.empty()) continue;
        if (!filter.empty() && to_lower_str(name).find(filter) == std::wstring::npos) continue;

        bool is_dir = entry.is_directory(ec);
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
        const auto& entry = list->items[i];
        if (entry.filename_offset >= cds->cbData || entry.path_offset >= cds->cbData) continue;

        const wchar_t* name = reinterpret_cast<const wchar_t*>(base + entry.filename_offset);
        const wchar_t* path = reinterpret_cast<const wchar_t*>(base + entry.path_offset);

        std::wstring full_path(path);
        if (!full_path.empty() && full_path.back() != L'\\' && full_path.back() != L'/') {
            full_path.push_back(L'\\');
        }
        full_path += name;

        Item item;
        item.title = name;
        item.subtitle = path;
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

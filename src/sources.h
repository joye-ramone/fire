#pragma once

#include "types.h"
#include <windows.h>
#include <string>
#include <vector>

namespace fire {

// Custom reply_copydata_message ID for Everything WM_COPYDATA responses.
constexpr DWORD kEverythingReplyId = 0x46495245; // 'FIRE'

// Zero-CPU directory change detector using FindFirstChangeNotificationW.
// Call poll_changed() when opening the popup to detect if any watched folder changed.
class FolderWatcher {
public:
    FolderWatcher() = default;
    ~FolderWatcher();
    FolderWatcher(const FolderWatcher&) = delete;
    FolderWatcher& operator=(const FolderWatcher&) = delete;

    void reset(const std::vector<std::wstring>& folders);
    bool poll_changed();

private:
    void clear();
    std::vector<HANDLE> handles_;
};

// Builds the full static index (Custom + Tool Folders + Start Menu + UWP + Settings + Admin + System).
std::vector<Item> build_static_index(const AppConfig& config);

// Enumerates currently open top-level application windows (excluding `self_hwnd`).
std::vector<Item> enumerate_open_windows(HWND self_hwnd, const AppConfig& config);

// Enumerates running processes sorted by memory usage (descending).
std::vector<Item> enumerate_processes(const AppConfig& config);

// Enumerates listening TCP ports (IPv4 + IPv6) with owning process & PID.
std::vector<Item> enumerate_listening_ports(const AppConfig& config);

// Enumerates Windows Win32 services (Running first, then Stopped).
std::vector<Item> enumerate_services(const AppConfig& config);

// Enumerates active audio output devices (speakers, headphones, monitors).
std::vector<Item> enumerate_audio_outputs();

// Enumerates environment variables and individual PATH entries (env:).
std::vector<Item> enumerate_env_vars(const AppConfig& config);

// Enumerates active network adapters, IPv4/IPv6 addresses, gateways, DNS, and MACs (net:).
std::vector<Item> enumerate_network_info(const AppConfig& config);

// Enumerates recently opened Windows files/folders from %APPDATA%\Microsoft\Windows\Recent (recent:).
std::vector<Item> enumerate_recent_files(const AppConfig& config);

// Returns built-in Unicode & technical symbols table (sym:).
std::vector<Item> enumerate_symbols();

// Lists entries in a filesystem directory matching `path_query` (e.g. "C:\Windows\sy").
std::vector<Item> browse_filesystem_path(const std::wstring& path_query, const AppConfig& config);

// Returns true if Voidtools Everything is currently running and accepting IPC queries.
bool is_everything_available();

// Sends a non-blocking IPC search query to Voidtools Everything (if running).
bool query_everything_async(HWND reply_hwnd, const std::wstring& query, int max_results, uint32_t offset = 0);

// Parses a WM_COPYDATA reply from Everything into File Items (filtered by config.exclude_patterns).
std::vector<Item> parse_everything_reply(const COPYDATASTRUCT* cds, const AppConfig& config,
                                         uint32_t* out_total = nullptr, uint32_t* out_raw_count = nullptr);

// Opens/activates the Voidtools Everything GUI window, optionally pre-filled with `search_query`.
bool open_everything_window(const std::wstring& search_query);

} // namespace fire

#pragma once

#include "console_window.h"
#include "file_viewer.h"
#include "farui/farui.h"
#include "ghupdate/update.h"
#include "history.h"
#include "settings_dialog.h"
#include "sources.h"
#include "sysinfo.h"
#include "tetris.h"
#include "types.h"
#include <windows.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace fire {

enum class ScopeFilter {
    All,      // Visual pos 0 ('0All', F10)
    Recent,   // Visual pos 1 ('1Recent', F1 — default on open)
    Custom,   // Visual pos 2 ('2Commands', F2)
    Tools,    // Visual pos 3 ('3Tools', F3)
    Apps,     // Visual pos 4 ('4Apps', F4)
    Windows,  // Visual pos 5 ('5Win', F5)
    Settings, // Visual pos 6 ('6Settings', F6)
    Clip,     // Visual pos 7 ('7Clip', F7)
    Procs,    // Visual pos 8 ('8Procs', F8)
    Files,    // Visual pos 9 ('9Files', F9)
    System,   // Drill-down only ("System & Audio »")
    Audio,    // Drill-down only ("Audio Output Devices »")
    Tile,     // Drill-down only ("Window Tiling »")
    Ports,       // Drill-down / "port:" ("Listening Ports »")
    Services,    // Drill-down / "svc:" ("Windows Services »")
    Env,         // Type filter "env:" (Environment Variables & PATH)
    Net,         // Type filter "net:" / "ip:" (Network adapters, IPs, DNS, MAC)
    RecentFiles, // Type filter "recent:" (Windows Recent files/folders)
    Symbols,     // Type filter "sym:" (Unicode & technical symbols)
};

enum class ActiveMode {
    None,  // Normal launcher (prompt '>')
    Shell, // Alt+? — Shell runner (prompt '?')
    Calc,  // Alt+= — Calculator & Unit Converter (prompt '=')
    Path,  // Alt+\ — Live Path Browser (prompt '\')
};

class LauncherWindow {
public:
    LauncherWindow() = default;
    ~LauncherWindow();

    bool create(HINSTANCE hinst, const std::wstring& config_path);
    void show_popup();
    void hide_popup();
    void toggle_popup();
    void reload_all();
    void open_config();
    void open_settings_dialog();
    void open_tetris();
    void start_updates();
    bool restart_wanted() const { return restart_; }
    void register_global_hotkey();
    void unregister_global_hotkey();

    HWND hwnd() const { return win_.hwnd(); }
    bool is_visible() const { return win_.is_visible(); }

private:
    farui::ViewModel build_view_model() const;
    void sync_view();

    void rebuild_matches(bool preserve_scroll = false);
    void trigger_everything_if_needed();
    void maybe_load_more_everything();
    void start_async_index();
    void start_async_procs();
    void start_async_ports();
    void start_async_services();
    void start_async_recent_files();
    void start_async_path(const std::wstring& path_q);
    void start_async_icon(const std::wstring& path);
    void start_prewarm_recent_icons();
    void refresh_sysinfo();
    void capture_clipboard_text();
    void record_shell_history(const std::wstring& cmd);
    void record_calc_history(const std::wstring& expr, const std::wstring& val);
    void open_quick_actions();
    void close_quick_actions();
    void execute_quick_action(const Item& act_item);
    void pop_nav_state();
    bool everything_active() const { return config_.enable_everything && everything_available_; }
    int  visible_tab_count() const;
    void rebuild_cached_tabs();
    void run_selected(bool ctrl_mod);
    void execute_confirmed_item(const Item& item, bool ctrl_mod);
    void on_char(wchar_t ch);
    void on_keydown(WPARAM vk, bool is_syskey, bool is_repeat);
    bool on_window_message(UINT msg, WPARAM wp, LPARAM lp, LRESULT& out);
    void add_tray_icon();
    void remove_tray_icon();
    void show_tray_menu();
    void open_modal(std::wstring title, std::wstring message, std::wstring ok_label, std::wstring cancel_label);
    void close_modal(bool ok);
    void drop_modal();

    // Newer versions of Fire (ui_updates.cpp)
    void check_for_updates();
    void on_update();
    void check_updates_if_due();
    void show_update_waiting();
    void show_update_result();
    void set_notice(std::wstring text, std::wstring button, bool is_error = false);
    void on_notice_click(bool button);
    void accept_update(bool from_notice);
    void restart();

    farui::PopupWindow win_;
    bool               hotkey_registered_ = false;
    std::wstring       config_path_;
    AppConfig          config_;

    // Data & State
    HistoryStore             history_;
    ModeHistory              mode_history_;
    FolderWatcher            folder_watcher_;
    std::vector<Item>        static_items_;
    std::vector<Item>        window_items_;
    std::vector<Item>        clip_items_;
    std::vector<Item>        proc_items_;
    std::vector<Item>        port_items_;
    std::vector<Item>        service_items_;
    std::vector<Item>        env_items_;
    std::vector<Item>        net_items_;
    std::vector<Item>        recent_file_items_;
    std::vector<Item>        symbol_items_;
    std::vector<Item>        audio_items_;
    std::vector<Item>        path_items_;
    std::vector<Item>        everything_items_;
    std::wstring             everything_query_;
    std::wstring             pending_everything_query_;
    uint32_t                 everything_total_ = 0;
    uint32_t                 everything_raw_loaded_ = 0;
    uint32_t                 pending_everything_offset_ = 0;
    bool                     everything_loading_more_ = false;
    int                      everything_filter_idx_ = 0; // 0=All, 1=Files, 2=Folders, 3..8=Groups
    bool                     everything_available_ = false;
    Item                     shell_item_;
    Item                     calc_item_;
    Item                     web_item_;
    Item                     note_item_;
    Item                     timer_item_;
    Item                     tetris_item_;
    std::vector<MatchResult> matches_;

    // Cached UI data (avoids rebuilding static vectors on every keystroke/hover)
    std::vector<farui::TabItem>     cached_tabs_;
    std::vector<farui::HotkeyEntry> cached_hotkeys_;
    int                             cached_vol_pct_ = -1;
    bool                            cached_vol_muted_ = false;
    int                             cached_mic_muted_ = -1;
    bool                            cached_autostart_ = false;
    const Item*                     last_status_item_ = nullptr;

    // Active countdown timer state
    int64_t      timer_end_sec_ = 0;
    std::wstring timer_label_;
    int          pending_timer_sec_ = 0;
    std::wstring pending_timer_label_;

    // Interaction state
    struct NavState {
        ScopeFilter  scope = ScopeFilter::Recent;
        int          active_menu_idx = -1;
        std::wstring query;
        int          selected = 0;
        int          scroll_top = 0;
    };
    std::vector<NavState> nav_stack_;
    std::wstring      query_;
    std::wstring      saved_query_;
    int               saved_selected_ = 0;
    int               saved_scroll_top_ = 0;
    ScopeFilter       scope_ = ScopeFilter::Recent;
    ActiveMode        active_mode_ = ActiveMode::None;
    int               active_menu_idx_ = -1;
    bool              action_mode_ = false;
    Item              action_target_;
    std::vector<Item> action_items_;
    int               selected_ = 0;
    int               scroll_top_ = 0;

    // Async I/O worker state (never blocks UI thread on slow disks/network drives)
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::mutex        async_mtx_;
    uint64_t          index_gen_ = 0;
    uint64_t          proc_gen_ = 0;
    uint64_t          port_gen_ = 0;
    uint64_t          service_gen_ = 0;
    uint64_t          recent_gen_ = 0;
    uint64_t          path_gen_ = 0;
    bool              indexing_ = false;
    bool              procs_loading_ = false;
    bool              ports_loading_ = false;
    bool              services_loading_ = false;
    bool              recent_loading_ = false;
    std::wstring      last_path_query_;
    std::vector<Item> pending_static_items_;
    std::vector<Item> pending_proc_items_;
    std::vector<Item> pending_port_items_;
    std::vector<Item> pending_service_items_;
    std::vector<Item> pending_recent_file_items_;
    std::vector<Item> pending_path_items_;

    // Right-side SysInfo + async 32x32 selected-item icon cache
    SysInfoSampler                 sysinfo_;
    std::vector<farui::InfoRow>    cached_sysinfo_rows_;
    struct CachedIcon {
        uint64_t          id = 0;
        farui::IconPixels pixels;
    };
    std::unordered_map<std::wstring, CachedIcon> icon_cache_;
    uint64_t                       next_icon_id_ = 1;
    uint64_t                       icon_gen_ = 0;
    std::wstring                   pending_icon_path_;
    std::wstring                   ready_icon_path_;
    farui::IconPixels              ready_icon_pixels_;
    std::vector<std::pair<std::wstring, farui::IconPixels>> ready_prewarm_icons_;
    bool                           prewarm_done_ = false;
    const farui::IconPixels*       current_icon_ptr_ = nullptr;
    uint64_t                       current_icon_id_ = 0;

    // Previously focused window (for Window Tiling) + confirmation/input modal
    HWND               prev_fg_hwnd_ = nullptr;
    farui::ModalDialog confirm_dialog_;
    Item               pending_confirm_item_;
    bool               pending_confirm_ctrl_ = false;
    std::function<void(const std::wstring&)> modal_on_ok_;
    std::function<void()>                    modal_on_no_; // its other button, not Esc
    bool               modal_takes_letters_ = true;        // Y and N answer it

    std::unique_ptr<ghupdate::Updater> updater_;
    farui::Notice      notice_;
    bool               update_waited_for_ = false; // the open dialog waits for updater_
    bool               updating_ = false;          // updater_ installs, it does not only look
    bool               update_tried_ = false;      // what it said last was about installing
    bool               restart_ = false;

    HINSTANCE          hinst_ = nullptr;
    TetrisWindow       tetris_;
    SettingsDialog     settings_dlg_;
    ConsoleWindow      console_win_;
    FileViewerWindow   viewer_win_;
    FileViewerWindow   quick_view_;
    bool               quick_view_open_ = false;
    std::wstring       pending_qv_path_;
    bool               console_keep_fire_open_ = false;
};

// Shared UI helpers used by ui.cpp and ui_actions.cpp
farui::Theme to_farui_theme(const AppConfig& cfg);
inline constexpr UINT kTimerCountdownId = 102;
inline constexpr UINT kTimerUpdates = 107;
inline constexpr UINT kMsgUpdate = WM_APP + 20;

} // namespace fire

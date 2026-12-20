#pragma once

#include "farui/effects.h"
#include "farui/hotkey.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fire {

enum class SourceKind {
    Group,    // Drill-down submenu / category
    App,
    Setting,
    Custom,
    Tool,     // Indexed from [folders] (e.g. C:\tools)
    File,     // Everything IPC / Live Path Browser
    Window,   // Open top-level window switcher
    Clip,     // Clipboard history
    Proc,     // Running process (Enter terminates)
    Port,      // Listening TCP port (Enter terminates owning process)
    Service,   // Windows service (Enter starts/stops)
    Snippet,   // Text snippet / generator (Enter copies)
    Transform, // Clipboard text/hash transform (tf:)
    Fire,      // Fire built-in commands (Settings, Reload, Notes, Timer, Tetris)
    Repo,      // Git repo / project folder
    Ssh,      // ~/.ssh/config host
    Audio,    // Audio output device switcher
    Bookmark, // Chrome / Edge / Brave bookmark
    Calc,     // Quick calculator (Enter copies result)
    Web,      // Web search template ([web])
    System,   // Power / audio / system actions
    Shell,    // Raw '> cmd'
    Env,      // Environment variable / PATH entry (env:)
    Net,      // Network adapter / IP / DNS info (net:)
    Symbol,   // Unicode & technical symbols (sym:)
};

inline const wchar_t* source_tag(SourceKind kind) {
    switch (kind) {
        case SourceKind::Group:    return L"<Menu>";
        case SourceKind::App:      return L"<App>";
        case SourceKind::Setting:  return L"<Setting>";
        case SourceKind::Custom:   return L"<Custom>";
        case SourceKind::Tool:     return L"<Tool>";
        case SourceKind::File:     return L"<File>";
        case SourceKind::Window:   return L"<Window>";
        case SourceKind::Clip:     return L"<Clip>";
        case SourceKind::Proc:     return L"<Proc>";
        case SourceKind::Port:      return L"<Port>";
        case SourceKind::Service:   return L"<Svc>";
        case SourceKind::Snippet:   return L"<Snip>";
        case SourceKind::Transform: return L"<Tf>";
        case SourceKind::Fire:      return L"<Fire>";
        case SourceKind::Repo:      return L"<Repo>";
        case SourceKind::Ssh:      return L"<SSH>";
        case SourceKind::Audio:    return L"<Audio>";
        case SourceKind::Bookmark: return L"<Web>";
        case SourceKind::Calc:     return L"<Calc>";
        case SourceKind::Web:      return L"<Web>";
        case SourceKind::System:   return L"<System>";
        case SourceKind::Shell:    return L"<Cmd>";
        case SourceKind::Env:      return L"<Env>";
        case SourceKind::Net:      return L"<Net>";
        case SourceKind::Symbol:   return L"<Sym>";
    }
    return L"";
}

struct WebSearchDef {
    std::wstring prefix;   // e.g. "g", "gh"
    std::wstring name;     // e.g. "Google", "GitHub"
    std::wstring url_tmpl; // e.g. "https://www.google.com/search?q={q}"
};

struct Item {
    std::wstring title;
    std::wstring subtitle;   // path, URI, or command preview
    std::wstring target;     // executable, ms-settings: URI, file path, URL, or shell command
    std::wstring args;       // optional arguments
    std::wstring workdir;    // optional working directory
    std::wstring keywords;   // extra searchable terms
    SourceKind   kind = SourceKind::App;
    bool         is_folder = false; // for SourceKind::File (Everything / Path Browser)
    bool         pinned = false;    // for SourceKind::Clip (pinned clips stay at top)
    wchar_t      hotkey = 0; // optional Far-style single-key mnemonic
    int          frecency = 0;
    int          rating_bonus = 0; // precomputed from [ratings]
    int64_t      last_used = 0;    // precomputed from fire_history.tsv
    uintptr_t    hwnd_val = 0; // for SourceKind::Window
    uint32_t     pid = 0;      // for SourceKind::Proc
};

inline const wchar_t* item_tag(const Item& it) {
    if (it.kind == SourceKind::File && it.is_folder) return L"<Folder>";
    if (it.kind == SourceKind::Clip && it.pinned) return L"<Pin>";
    return source_tag(it.kind);
}

struct MatchResult {
    const Item*      item = nullptr;
    int              score = 0;
    std::vector<int> matched_indices; // character positions in item->title to highlight in yellow
};

struct Theme {
    uint32_t bg             = 0x000000; // classic Far black
    uint32_t border         = 0xD8D8D8; // crisp double-line border
    uint32_t title_fg       = 0xFFFF55; // yellow border title
    uint32_t input_bg       = 0x0A0A14;
    uint32_t input_fg       = 0xFFFFFF;
    uint32_t prompt_fg      = 0x55FFFF; // cyan prompt '>'
    uint32_t item_fg        = 0xE8E8E8;
    uint32_t item_dim_fg    = 0x788898; // subtitle / tags
    uint32_t sel_bg         = 0x1E64E8; // Far Manager bright blue selection bar
    uint32_t sel_fg         = 0xFFFFFF;
    uint32_t match_fg       = 0xFFFF55; // Far Manager yellow highlight / mnemonic
    uint32_t hint_fg        = 0xA8B8C8; // bottom border hints
};

struct RatingRule {
    std::wstring pattern;
    int          delta = 0;
};

enum class ColorScope { File, Folder, Any };

struct ColorRule {
    ColorScope                scope = ColorScope::File;
    std::vector<std::wstring> masks; // e.g. "*.exe", "*.ps1", "_*", "*"
    uint32_t                  rgb = 0;
};

struct CustomMenu {
    std::wstring      name;
    std::vector<Item> items;
};

struct FolderRule {
    std::wstring              path;
    std::vector<std::wstring> extensions; // lowercase with dot, e.g. ".exe"; empty = default list
    int                       max_depth = -1; // -1 = unlimited recursion
};

struct RepoRule {
    std::wstring path;
    int          max_depth = 1; // 1 = direct subfolders; use "path | depth=2" for nested groups
};

// What fire.ini and the Settings dialog take as a font size.
inline constexpr int kMinFontSize = 10;
inline constexpr int kMaxFontSize = 36;

struct EffectSettings {
    bool           crt = false; // an old monitor, and how strong it is
    farui::Effects crt_strength = farui::Effects::crt();
    bool           soft_shade = false;
    bool           focus_glint = false;
    bool           mouse_light = false;

    farui::Effects wanted() const {
        farui::Effects e = crt ? crt_strength : farui::Effects{};
        if (soft_shade) e.shade = 0.8f;
        if (focus_glint) e.glint = 0.7f;
        if (mouse_light) e.mouse_light = 0.7f;
        return e;
    }
};

struct AppConfig {
    std::wstring font_name     = L"Consolas";
    float        font_size     = 18.0f;
    int          width         = 1040;
    int          max_visible   = 14;
    int          detail_col    = 260;    // default X offset (px) for middle detail column
    farui::Hotkey hotkey{ MOD_ALT, VK_SPACE }; // shows and hides Fire
    std::wstring editor;                 // optional favorite editor for Quick Actions (e.g. "code", "notepad++")
    std::wstring file_manager;           // optional favorite file manager (e.g. "far.exe", "totalcmd64.exe")
    bool         enable_apps       = true;
    bool         enable_uwp        = true;
    bool         enable_settings   = true;
    bool         enable_system     = true;
    bool         enable_windows    = true;
    bool         enable_calc       = true;
    bool         enable_clipboard  = true;
    bool         enable_processes  = true;
    bool         enable_ssh        = true;
    bool         enable_bookmarks  = true;
    bool         enable_everything = true;
    bool         show_hotkeys      = true;
    bool         show_sysinfo      = true;
    bool         show_selected_icon = true;
    bool         always_on_top     = true;
    bool         enable_tab_prefixes = true;
    EffectSettings effects;
    std::optional<bool> check_updates; // look for a new version once a day; not set: ask
    int          everything_max    = 200;
    int          everything_min_len = 2;
    int          volume_step       = 5;
    Theme        theme;

    std::vector<std::wstring> exclude_patterns;
    std::vector<RatingRule>   rating_rules; // [ratings] pattern = +/-score
    std::vector<ColorRule>    color_rules;  // [colors] mask1;mask2 = RRGGBB
    std::vector<std::wstring> tool_folders; // paths for FolderWatcher
    std::vector<FolderRule>   folder_rules; // parsed [folders] rules with optional ext/depth filters
    std::vector<RepoRule>     repo_rules;   // [repos] git repo roots with optional depth=N
    std::vector<Item>         favorite_paths; // [paths] favorite start folders for Alt+\ Path Mode
    std::vector<WebSearchDef> web_searches;
    std::vector<Item>         custom_items;
    std::vector<Item>         snippets;     // [snippets]
    std::vector<CustomMenu>   custom_menus; // [menu:Name] sections
};

} // namespace fire

#include "ui.h"
#include "calc.h"
#include "config.h"
#include "fuzzy.h"
#include "launcher.h"
#include "sources.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fire {

namespace {

constexpr wchar_t kWndClassName[]    = L"FireLauncherWindowClass";
constexpr int     kHotkeyId          = 1;
constexpr UINT    kMsgTray           = WM_APP + 10;
constexpr UINT    kMsgShowPopup      = WM_APP + 11;
constexpr UINT    kMsgIndexReady     = WM_APP + 12;
constexpr UINT    kMsgPathReady      = WM_APP + 13;
constexpr UINT    kMsgProcsReady     = WM_APP + 14;
constexpr UINT    kMsgIconReady      = WM_APP + 15;
constexpr UINT    kMsgIconsPrewarmed = WM_APP + 16;
constexpr UINT    kMsgPortsReady     = WM_APP + 17;
constexpr UINT    kMsgServicesReady  = WM_APP + 18;
constexpr UINT    kTimerEverything   = 101;
constexpr UINT    kTimerCountdown    = 102;
constexpr UINT    kTimerPathBrowse   = 103;
constexpr UINT    kTimerSysInfo      = 104;
constexpr UINT    kTimerIconDebounce = 105;
constexpr int     kScopeCount        = 10;

constexpr UINT kCmdTrayOpen      = 2001;
constexpr UINT kCmdTraySettings  = 2002;
constexpr UINT kCmdTrayConfig    = 2003;
constexpr UINT kCmdTrayReload    = 2004;
constexpr UINT kCmdTrayAutostart = 2005;
constexpr UINT kCmdTrayExit      = 2006;

const wchar_t* tab_label(ScopeFilter scope) {
    switch (scope) {
        case ScopeFilter::Recent:   return L"Recent";
        case ScopeFilter::Custom:   return L"Commands";
        case ScopeFilter::Tools:    return L"Tools";
        case ScopeFilter::Apps:     return L"Apps";
        case ScopeFilter::Windows:  return L"Win";
        case ScopeFilter::Settings: return L"Settings";
        case ScopeFilter::Clip:     return L"Clip";
        case ScopeFilter::Procs:    return L"Procs";
        case ScopeFilter::Files:    return L"Everything";
        case ScopeFilter::All:      return L"All";
        case ScopeFilter::System:   return L"System";
        case ScopeFilter::Audio:    return L"Audio";
        case ScopeFilter::Tile:     return L"Tiling";
        case ScopeFilter::Ports:    return L"Ports";
        case ScopeFilter::Services: return L"Services";
    }
    return L"Recent";
}

const wchar_t* scope_title(ScopeFilter scope, bool is_shell) {
    if (is_shell) return L" FIRE: SHELL ";
    switch (scope) {
        case ScopeFilter::Recent:   return L" FIRE: RECENT ";
        case ScopeFilter::Custom:   return L" FIRE: COMMANDS ";
        case ScopeFilter::Tools:    return L" FIRE: TOOLS ";
        case ScopeFilter::Apps:     return L" FIRE: APPS ";
        case ScopeFilter::Windows:  return L" FIRE: WINDOWS ";
        case ScopeFilter::Settings: return L" FIRE: SETTINGS ";
        case ScopeFilter::Clip:     return L" FIRE: CLIPBOARD ";
        case ScopeFilter::Procs:    return L" FIRE: PROCESSES ";
        case ScopeFilter::Files:    return L" FIRE: EVERYTHING ";
        case ScopeFilter::All:      return L" FIRE: ALL ";
        case ScopeFilter::System:   return L" FIRE: SYSTEM ";
        case ScopeFilter::Audio:    return L" FIRE: AUDIO OUTPUTS ";
        case ScopeFilter::Tile:     return L" FIRE: WINDOW TILING ";
        case ScopeFilter::Ports:    return L" FIRE: LISTENING PORTS ";
        case ScopeFilter::Services: return L" FIRE: WINDOWS SERVICES ";
    }
    return L" FIRE ";
}

bool is_live_path_query(const std::wstring& q) {
    return q.size() >= 3 && iswalpha(q[0]) && q[1] == L':' && (q[2] == L'\\' || q[2] == L'/');
}

// Red-highlighted 1-char shortcut letter inside each tab's label (for symmetric "<char> <query>" prefixes)
int tab_accel_idx(ScopeFilter s) {
    switch (s) {
        case ScopeFilter::All:      return 1; // A[l]l     -> "l <q>"
        case ScopeFilter::Recent:   return 0; // [R]ecent  -> "r <q>"
        case ScopeFilter::Custom:   return 2; // Co[m]mands -> "m <q>"
        case ScopeFilter::Tools:    return 0; // [T]ools   -> "t <q>"
        case ScopeFilter::Apps:     return 0; // [A]pps    -> "a <q>"
        case ScopeFilter::Windows:  return 0; // [W]in     -> "w <q>"
        case ScopeFilter::Settings: return 0; // [S]ettings -> "s <q>"
        case ScopeFilter::Clip:     return 0; // [C]lip    -> "c <q>"
        case ScopeFilter::Procs:    return 0; // [P]rocs   -> "p <q>"
        case ScopeFilter::Files:    return 0; // [E]verything -> "e <q>"
        default:                    return -1;
    }
}

// Matches symmetric 1-char tab prefixes ("l/r/m/t/a/w/s/c/p/e <query>").
// Returns number of prefix characters to strip (0 if no match).
size_t match_tab_prefix(const std::wstring& q, bool ev_active, ScopeFilter& out_scope) {
    if (q.size() >= 2 && q[1] == L' ') {
        wchar_t ch = static_cast<wchar_t>(towlower(q[0]));
        switch (ch) {
            case L'l': out_scope = ScopeFilter::All;      return 2;
            case L'r': out_scope = ScopeFilter::Recent;   return 2;
            case L'm': out_scope = ScopeFilter::Custom;   return 2;
            case L't': out_scope = ScopeFilter::Tools;    return 2;
            case L'a': out_scope = ScopeFilter::Apps;     return 2;
            case L'w': out_scope = ScopeFilter::Windows;  return 2;
            case L's': out_scope = ScopeFilter::Settings; return 2;
            case L'c': out_scope = ScopeFilter::Clip;     return 2;
            case L'p': out_scope = ScopeFilter::Procs;    return 2;
            case L'e':
                if (ev_active) { out_scope = ScopeFilter::Files; return 2; }
                return 0;
            default: break;
        }
    }
    return 0;
}

struct EverythingFilterDef {
    const wchar_t* label;
    const wchar_t* prefix;
};

static constexpr EverythingFilterDef kEverythingFilters[] = {
    { L"ALL",        L"" },
    { L"FILES",      L"file: " },
    { L"FOLDERS",    L"folder: " },
    { L"AUDIO",      L"ext:aac;ac3;aif;aifc;aiff;au;cda;dts;fla;flac;it;m1a;m2a;m3u;m4a;mid;midi;mka;mod;mp2;mp3;mpa;ogg;opus;ra;rmi;snd;spc;umx;voc;wav;wma;xm " },
    { L"COMPRESSED", L"ext:7z;ace;arj;bz2;cab;gz;gzip;jar;rar;tar;tgz;xz;z;zip;zst " },
    { L"DOCUMENT",   L"ext:c;chm;cpp;csv;cxx;doc;docm;docx;dot;dotm;dotx;h;hpp;htm;html;hxx;ini;java;json;log;lua;md;mht;mhtml;odt;pdf;potx;potm;ppam;ppsm;ppsx;pps;ppt;pptm;pptx;py;rtf;sldm;sldx;thmx;txt;vsd;wpd;wps;wri;xlam;xls;xlsb;xlsm;xlsx;xltm;xltx;xml;yaml;yml " },
    { L"EXECUTABLE", L"ext:bat;cmd;exe;msi;msp;ps1;scr " },
    { L"PICTURE",    L"ext:ani;bmp;gif;ico;jpe;jpeg;jpg;pcx;png;psd;svg;tga;tif;tiff;webp;wmf " },
    { L"VIDEO",      L"ext:3g2;3gp;3gp2;3gpp;amr;amv;asf;avi;bdmv;bik;d2v;divx;drc;dsa;dsm;dss;dsv;evo;f4v;flc;fli;flic;flv;hdmov;ifo;ivf;m1v;m2p;m2t;m2ts;m2v;m4b;m4p;m4v;mkv;mp2v;mp4;mp4v;mpe;mpeg;mpg;mpls;mpv2;mpv4;mov;mts;ogm;ogv;pss;pva;qt;ram;ratdvd;rm;rmm;rmvb;roq;rpm;smil;smk;swf;tp;tpr;ts;vob;vp6;webm;wm;wmp;wmv " },
};
static constexpr int kEverythingFilterCount = static_cast<int>(std::size(kEverythingFilters));

std::wstring build_everything_query(const std::wstring& raw_q, int filter_idx) {
    int idx = (filter_idx >= 0 && filter_idx < kEverythingFilterCount) ? filter_idx : 0;
    const wchar_t* pfx = kEverythingFilters[idx].prefix;
    if (!pfx[0]) return raw_q;
    return std::wstring(pfx) + raw_q;
}

std::wstring icon_key_for_item(const Item& it) {
    if (it.kind == SourceKind::Clip || it.kind == SourceKind::Calc ||
        it.kind == SourceKind::Snippet || it.kind == SourceKind::Transform) {
        return L"";
    }
    if (it.kind == SourceKind::Proc || it.kind == SourceKind::Port) {
        return it.workdir; // full exe path
    }
    if (it.target.empty()) return L"";
    if (it.target.rfind(L"ms-settings:", 0) == 0) return L"ms-settings:";
    if (it.target.rfind(L"http://", 0) == 0 || it.target.rfind(L"https://", 0) == 0) return L"https://";
    if (it.target.rfind(L"fire:", 0) == 0) return L"fire:";
    return it.target;
}

std::wstring read_git_origin_url(const std::filesystem::path& repo_dir) {
    std::error_code ec;
    std::filesystem::path cfg_path = repo_dir / L".git" / L"config";
    if (!std::filesystem::is_regular_file(cfg_path, ec)) return {};

    std::ifstream f(cfg_path, std::ios::binary);
    if (!f.is_open()) return {};

    std::string line;
    bool in_origin = false;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        if (s >= line.size() || line[s] == '#' || line[s] == ';') continue;
        std::string t = line.substr(s);

        if (t.front() == '[') {
            in_origin = (t.find("remote \"origin\"") != std::string::npos);
            continue;
        }
        if (in_origin) {
            size_t eq = t.find('=');
            if (eq != std::string::npos) {
                std::string k = t.substr(0, eq);
                while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                if (k == "url") {
                    std::string u = t.substr(eq + 1);
                    size_t us = 0;
                    while (us < u.size() && (u[us] == ' ' || u[us] == '\t')) ++us;
                    u = u.substr(us);
                    // Convert SSH URLs to browser HTTPS URLs
                    if (u.rfind("git@", 0) == 0) {
                        size_t colon = u.find(':');
                        if (colon != std::string::npos) {
                            u = "https://" + u.substr(4, colon - 4) + "/" + u.substr(colon + 1);
                        }
                    } else if (u.rfind("ssh://git@", 0) == 0) {
                        u = "https://" + u.substr(10);
                    }
                    if (u.size() > 4 && u.compare(u.size() - 4, 4, ".git") == 0) {
                        u.erase(u.size() - 4);
                    }
                    if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0) {
                        return utf8_to_wide(u);
                    }
                }
            }
        }
    }
    return {};
}

bool copy_path_to_clipboard_hdrop(HWND owner, const std::wstring& path) {
    if (path.empty()) return false;
    size_t bytes = sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!hmem) return false;
    auto* df = static_cast<DROPFILES*>(GlobalLock(hmem));
    if (!df) { GlobalFree(hmem); return false; }
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    auto* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(df) + sizeof(DROPFILES));
    memcpy(dst, path.c_str(), path.size() * sizeof(wchar_t));
    dst[path.size()] = L'\0';
    dst[path.size() + 1] = L'\0';
    GlobalUnlock(hmem);

    if (!OpenClipboard(owner)) { GlobalFree(hmem); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, hmem)) {
        CloseClipboard();
        GlobalFree(hmem);
        return false;
    }
    CloseClipboard();
    return true;
}

std::vector<std::wstring> get_clipboard_hdrop_paths(HWND owner) {
    std::vector<std::wstring> out;
    if (!IsClipboardFormatAvailable(CF_HDROP)) return out;
    if (!OpenClipboard(owner)) return out;
    HDROP hdrop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (hdrop) {
        UINT count = DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
        out.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
            if (len > 0) {
                std::wstring p(len, L'\0');
                DragQueryFileW(hdrop, i, p.data(), len + 1);
                out.push_back(std::move(p));
            }
        }
    }
    CloseClipboard();
    return out;
}

// Compacts a long Windows path in the middle using "\...\" while preserving
// the drive/leading folder and trailing parent/filename segments.
std::wstring compact_middle_path(const std::wstring& path, size_t max_chars) {
    if (path.size() <= max_chars || max_chars < 12) return path;

    std::vector<std::wstring_view> segs;
    size_t pos = 0;
    while (pos <= path.size()) {
        size_t sep = path.find_first_of(L"\\/", pos);
        if (sep == std::wstring::npos) {
            if (pos < path.size()) segs.emplace_back(path.data() + pos, path.size() - pos);
            break;
        }
        if (sep > pos) segs.emplace_back(path.data() + pos, sep - pos);
        pos = sep + 1;
    }

    if (segs.size() <= 2) {
        size_t keep_l = (max_chars - 3) / 2;
        size_t keep_r = max_chars - 3 - keep_l;
        return path.substr(0, keep_l) + L"..." + path.substr(path.size() - keep_r);
    }

    static constexpr std::wstring_view kMid = L"\\...\\";
    std::wstring prefix(segs.front());
    std::wstring suffix(segs.back());

    if (prefix.size() + kMid.size() + suffix.size() >= max_chars) {
        size_t avail = (max_chars > prefix.size() + kMid.size() + 4)
            ? (max_chars - prefix.size() - kMid.size()) : 4;
        if (suffix.size() > avail) {
            suffix = suffix.substr(suffix.size() - avail);
        }
        return prefix + std::wstring(kMid) + suffix;
    }

    size_t l = 1;
    size_t r = segs.size() - 2;
    bool take_left = true;
    while (l <= r) {
        bool progressed = false;
        if (take_left) {
            size_t add = 1 + segs[l].size();
            if (prefix.size() + add + kMid.size() + suffix.size() <= max_chars) {
                prefix.push_back(L'\\');
                prefix.append(segs[l]);
                ++l;
                progressed = true;
            }
        } else {
            size_t add = segs[r].size() + 1;
            if (prefix.size() + kMid.size() + add + suffix.size() <= max_chars) {
                suffix.insert(0, 1, L'\\');
                suffix.insert(0, segs[r]);
                --r;
                progressed = true;
            }
        }
        take_left = !take_left;
        if (!progressed) {
            // Try the other side once before stopping
            if (take_left && l <= r) {
                size_t add = 1 + segs[l].size();
                if (prefix.size() + add + kMid.size() + suffix.size() <= max_chars) {
                    prefix.push_back(L'\\');
                    prefix.append(segs[l]);
                    ++l;
                    continue;
                }
            } else if (!take_left && l <= r) {
                size_t add = segs[r].size() + 1;
                if (prefix.size() + kMid.size() + add + suffix.size() <= max_chars) {
                    suffix.insert(0, 1, L'\\');
                    suffix.insert(0, segs[r]);
                    --r;
                    continue;
                }
            }
            break;
        }
    }

    if (l > r) return path; // all segments fit
    return prefix + std::wstring(kMid) + suffix;
}

int parse_duration_seconds(const std::wstring& tok) {
    if (tok.size() < 2) return 0;
    wchar_t unit = static_cast<wchar_t>(towlower(tok.back()));
    int mult = 0;
    if (unit == L's') mult = 1;
    else if (unit == L'm') mult = 60;
    else if (unit == L'h') mult = 3600;
    else return 0;
    try {
        int val = std::stoi(tok.substr(0, tok.size() - 1));
        return (val > 0 && val <= 86400) ? val * mult : 0;
    } catch (...) {
        return 0;
    }
}

int64_t now_epoch_sec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

farui::Theme to_farui_theme(const AppConfig& cfg) {
    farui::Theme t;
    t.font_name   = cfg.font_name;
    t.font_size   = cfg.font_size;
    t.bg          = cfg.theme.bg;
    t.border      = cfg.theme.border;
    t.title_fg    = cfg.theme.title_fg;
    t.input_bg    = cfg.theme.input_bg;
    t.input_fg    = cfg.theme.input_fg;
    t.prompt_fg   = cfg.theme.prompt_fg;
    t.item_fg     = cfg.theme.item_fg;
    t.item_dim_fg = cfg.theme.item_dim_fg;
    t.sel_bg      = cfg.theme.sel_bg;
    t.sel_fg      = cfg.theme.sel_fg;
    t.match_fg    = cfg.theme.match_fg;
    t.hint_fg     = cfg.theme.hint_fg;
    return t;
}

} // namespace

LauncherWindow::~LauncherWindow() {
    alive_->store(false);
    if (hwnd()) RemoveClipboardFormatListener(hwnd());
    unregister_global_hotkey();
    remove_tray_icon();
}

bool LauncherWindow::create(HINSTANCE hinst, const std::wstring& config_path) {
    hinst_ = hinst;
    config_path_ = config_path;

    farui::Callbacks cb;
    cb.on_char = [this](wchar_t ch) { on_char(ch); };
    cb.on_keydown = [this](WPARAM vk, bool is_sys, bool is_rep) { on_keydown(vk, is_sys, is_rep); };
    cb.on_tab_click = [this](int ti) {
        if (active_mode_ != ActiveMode::None) return;
        if (ti < 0 || ti >= visible_tab_count()) return;
        nav_stack_.clear();
        active_menu_idx_ = -1;
        action_mode_ = false;
        scope_ = static_cast<ScopeFilter>(ti);
        if (scope_ == ScopeFilter::Procs) start_async_procs();
        selected_ = 0;
        scroll_top_ = 0;
        trigger_everything_if_needed();
        rebuild_matches();
        sync_view();
    };
    cb.on_row_click = [this](int row_in_view, bool right_btn, bool ctrl) {
        int idx = scroll_top_ + row_in_view;
        if (idx >= 0 && idx < static_cast<int>(matches_.size())) {
            selected_ = idx;
            if (right_btn && !action_mode_) open_quick_actions();
            else if (!right_btn) run_selected(ctrl);
        }
    };
    cb.on_row_hover = [this](int row_in_view) {
        int idx = scroll_top_ + row_in_view;
        if (idx >= 0 && idx < static_cast<int>(matches_.size()) && idx != selected_) {
            selected_ = idx;
            sync_view();
        } else {
            win_.invalidate();
        }
    };
    cb.on_wheel = [this](int delta) {
        if (delta < 0) on_keydown(VK_DOWN, false, true);
        else if (delta > 0) on_keydown(VK_UP, false, true);
    };
    cb.on_focus_lost = [this]() { hide_popup(); };
    cb.on_close = [this]() { hide_popup(); };
    cb.on_modal_click = [this](bool ok) {
        if (!confirm_dialog_.open) return;
        confirm_dialog_.open = false;
        if (ok) {
            Item it = pending_confirm_item_;
            bool ctrl = pending_confirm_ctrl_;
            execute_confirmed_item(it, ctrl);
        } else {
            sync_view();
        }
    };
    cb.on_message = [this](UINT msg, WPARAM wp, LPARAM lp, LRESULT& out) {
        return on_window_message(msg, wp, lp, out);
    };

    if (!win_.create(hinst, kWndClassName, L"Fire", std::move(cb))) {
        return false;
    }

    AddClipboardFormatListener(hwnd());
    add_tray_icon();

    reload_all();
    capture_clipboard_text();
    return true;
}

int LauncherWindow::visible_tab_count() const {
    return everything_active() ? kScopeCount : (kScopeCount - 1);
}

void LauncherWindow::rebuild_cached_tabs() {
    int count = visible_tab_count();
    cached_tabs_.clear();
    cached_tabs_.reserve(static_cast<size_t>(count));
    for (int ti = 0; ti < count; ++ti) {
        auto sc = static_cast<ScopeFilter>(ti);
        int acc = config_.enable_tab_prefixes ? tab_accel_idx(sc) : -1;
        cached_tabs_.push_back(farui::TabItem{std::to_wstring(ti), tab_label(sc), acc});
    }
    cached_hotkeys_.clear();
    std::wstring hk_lbl = format_hotkey(config_.hotkey_mods, config_.hotkey_vk);
    // Block 1: Pure Hotkeys
    cached_hotkeys_.push_back({ hk_lbl.empty() ? L"Alt+Space" : hk_lbl, L"Toggle Fire" });
    cached_hotkeys_.push_back({ everything_active() ? L"F1..F9" : L"F1..F8",
                                everything_active() ? L"Tabs 1..9" : L"Tabs 1..8" });
    cached_hotkeys_.push_back({ L"F10",        L"0All tab" });
    cached_hotkeys_.push_back({ L"Left/Right", L"Switch tab" });
    if (config_.enable_tab_prefixes) {
        cached_hotkeys_.push_back({ L"<red> <q>",  L"Tab prefix" });
    }
    cached_hotkeys_.push_back({ L"Tab",        L"Complete" });
    cached_hotkeys_.push_back({ L"Alt+1..9",   L"Quick run" });
    cached_hotkeys_.push_back({ L"Alt+A..Z",   L"Mnemonic" });
    cached_hotkeys_.push_back({ L"Enter",      L"Run / Open" });
    cached_hotkeys_.push_back({ L"Ctrl+Enter", L"Admin / Paste" });
    cached_hotkeys_.push_back({ L"Ctrl+K",     L"Actions" });
    cached_hotkeys_.push_back({ L"F11",        L"Reload Index" });
    cached_hotkeys_.push_back({ L"F12",        L"Fire Settings" });
    cached_hotkeys_.push_back({ L"Shift+F12",  L"Edit fire.ini" });
    cached_hotkeys_.push_back({ L"Ctrl+H / I", L"Help / Info" });
    cached_hotkeys_.push_back({ L"Esc",        L"Back / Hide" });

    // Block 2: Unique Modes (explicit Alt shortcuts)
    cached_hotkeys_.push_back({ L"---",         L" Modes " });
    cached_hotkeys_.push_back({ L"Alt+?",       L"Shell (+hist)" });
    cached_hotkeys_.push_back({ L"Alt+=",       L"Calc / Units" });
    cached_hotkeys_.push_back({ L"Alt+\\",      L"Path browse" });

    // Block 3: Type Filters (<type>:)
    cached_hotkeys_.push_back({ L"---",         L" Filters " });
    cached_hotkeys_.push_back({ L"fire:",       L"Fire / Note" });
    cached_hotkeys_.push_back({ L"web:/ssh:",   L"Web / SSH" });
    cached_hotkeys_.push_back({ L"repo:/snip:", L"Repo / Snip" });
    cached_hotkeys_.push_back({ L"tf:",         L"Clip xform" });
    cached_hotkeys_.push_back({ L"port:/svc:",  L"Ports / Svc" });
}

void LauncherWindow::reload_all() {
    unregister_global_hotkey();
    config_ = load_config(config_path_);
    history_.load(get_history_path());
    clip_items_ = load_clipboard_history(get_clipboard_history_path());
    mode_history_ = load_mode_history(get_modes_history_path());
    folder_watcher_.reset(config_.tool_folders);
    everything_items_.clear();
    everything_query_.clear();
    pending_everything_query_.clear();
    everything_total_ = 0;
    everything_available_ = config_.enable_everything && is_everything_available();
    if (!everything_active() && scope_ == ScopeFilter::Files) {
        scope_ = ScopeFilter::Recent;
    }
    rebuild_cached_tabs();
    register_global_hotkey();

    win_.configure(to_farui_theme(config_), config_.width, config_.max_visible);
    win_.set_topmost(config_.always_on_top);

    // Seed immediate in-memory custom items so Fire is usable at 0ms while disk/UWP index runs in background
    if (static_items_.empty()) {
        static_items_ = config_.custom_items;
        history_.apply_to_items(static_items_);
        for (auto& it : static_items_) it.rating_bonus = compute_rating_bonus(config_, it);
    }
    start_async_index();
    rebuild_matches();
    if (is_visible()) sync_view();
}

void LauncherWindow::start_async_index() {
    uint64_t gen = ++index_gen_;
    indexing_ = true;
    AppConfig cfg_copy = config_;
    HWND target_hwnd = hwnd();
    auto alive = alive_;

    std::thread([this, gen, cfg = std::move(cfg_copy), target_hwnd, alive]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<Item> built = build_static_index(cfg);
        CoUninitialize();

        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            if (gen != index_gen_) return;
            pending_static_items_ = std::move(built);
        }
        PostMessageW(target_hwnd, kMsgIndexReady, static_cast<WPARAM>(gen), 0);
    }).detach();
}

void LauncherWindow::start_async_procs() {
    uint64_t gen = ++proc_gen_;
    procs_loading_ = true;
    AppConfig cfg_copy = config_;
    HWND target_hwnd = hwnd();
    auto alive = alive_;

    std::thread([this, gen, cfg = std::move(cfg_copy), target_hwnd, alive]() {
        std::vector<Item> built = enumerate_processes(cfg);
        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            if (gen != proc_gen_) return;
            pending_proc_items_ = std::move(built);
        }
        PostMessageW(target_hwnd, kMsgProcsReady, static_cast<WPARAM>(gen), 0);
    }).detach();
}

void LauncherWindow::start_async_ports() {
    uint64_t gen = ++port_gen_;
    ports_loading_ = true;
    AppConfig cfg_copy = config_;
    HWND target_hwnd = hwnd();
    auto alive = alive_;

    std::thread([this, gen, cfg = std::move(cfg_copy), target_hwnd, alive]() {
        std::vector<Item> built = enumerate_listening_ports(cfg);
        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            if (gen != port_gen_) return;
            pending_port_items_ = std::move(built);
        }
        PostMessageW(target_hwnd, kMsgPortsReady, static_cast<WPARAM>(gen), 0);
    }).detach();
}

void LauncherWindow::start_async_services() {
    uint64_t gen = ++service_gen_;
    services_loading_ = true;
    AppConfig cfg_copy = config_;
    HWND target_hwnd = hwnd();
    auto alive = alive_;

    std::thread([this, gen, cfg = std::move(cfg_copy), target_hwnd, alive]() {
        std::vector<Item> built = enumerate_services(cfg);
        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            if (gen != service_gen_) return;
            pending_service_items_ = std::move(built);
        }
        PostMessageW(target_hwnd, kMsgServicesReady, static_cast<WPARAM>(gen), 0);
    }).detach();
}

void LauncherWindow::start_async_path(const std::wstring& path_q) {
    uint64_t gen = ++path_gen_;
    AppConfig cfg_copy = config_;
    HWND target_hwnd = hwnd();
    auto alive = alive_;

    std::thread([this, gen, q = path_q, cfg = std::move(cfg_copy), target_hwnd, alive]() {
        std::vector<Item> built = browse_filesystem_path(q, cfg);
        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            if (gen != path_gen_) return;
            pending_path_items_ = std::move(built);
        }
        PostMessageW(target_hwnd, kMsgPathReady, static_cast<WPARAM>(gen), 0);
    }).detach();
}

void LauncherWindow::open_config() {
    hide_popup();
    ShellExecuteW(nullptr, L"open", config_path_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void LauncherWindow::open_settings_dialog() {
    hide_popup();
    settings_dlg_.open(
        hinst_, config_path_, config_, to_farui_theme(config_),
        [this]() { reload_all(); },
        [this]() { open_config(); });
}

void LauncherWindow::open_tetris() {
    hide_popup();
    tetris_.open(hinst_, to_farui_theme(config_));
}

void LauncherWindow::register_global_hotkey() {
    if (!hwnd() || hotkey_registered_) return;
    if (RegisterHotKey(hwnd(), kHotkeyId, config_.hotkey_mods | MOD_NOREPEAT, config_.hotkey_vk)) {
        hotkey_registered_ = true;
    }
}

void LauncherWindow::unregister_global_hotkey() {
    if (hwnd() && hotkey_registered_) {
        UnregisterHotKey(hwnd(), kHotkeyId);
        hotkey_registered_ = false;
    }
}

void LauncherWindow::add_tray_icon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd();
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kMsgTray;
    HICON ico = static_cast<HICON>(LoadImageW(
        GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    nid.hIcon = ico ? ico : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"Fire Launcher (Alt+Space)");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void LauncherWindow::remove_tray_icon() {
    if (!hwnd()) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd();
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void LauncherWindow::show_tray_menu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kCmdTrayOpen,     L"Open Fire");
    AppendMenuW(menu, MF_STRING, kCmdTraySettings, L"Fire Settings (F12)");
    AppendMenuW(menu, MF_STRING, kCmdTrayConfig,   L"Edit fire.ini (Shift+F12)");
    AppendMenuW(menu, MF_STRING, kCmdTrayReload,   L"Reload Index (F11)");
    UINT auto_flags = MF_STRING | (is_autostart_enabled() ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, auto_flags, kCmdTrayAutostart, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdTrayExit,     L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd());
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd(), nullptr);
    DestroyMenu(menu);

    switch (cmd) {
        case kCmdTrayOpen:      show_popup(); break;
        case kCmdTraySettings:  open_settings_dialog(); break;
        case kCmdTrayConfig:    open_config(); break;
        case kCmdTrayReload:    reload_all(); break;
        case kCmdTrayAutostart: toggle_autostart(); break;
        case kCmdTrayExit:      PostQuitMessage(0); break;
    }
}

void LauncherWindow::show_popup() {
    // Capture the previously active window before Fire takes focus (used by Window Tiling commands)
    HWND fg = GetForegroundWindow();
    if (fg && fg != hwnd()) prev_fg_hwnd_ = fg;

    if (folder_watcher_.poll_changed()) {
        start_async_index(); // non-blocking background refresh
    }
    bool ev_now = config_.enable_everything && is_everything_available();
    if (ev_now != everything_available_) {
        everything_available_ = ev_now;
        rebuild_cached_tabs();
    }
    last_status_item_ = nullptr;
    current_icon_ptr_ = nullptr;
    current_icon_id_ = 0;
    confirm_dialog_.open = false;

    nav_stack_.clear();
    query_.clear();
    scope_ = ScopeFilter::Recent;
    active_mode_ = ActiveMode::None;
    active_menu_idx_ = -1;
    action_mode_ = false;
    action_items_.clear();
    everything_items_.clear();
    everything_query_.clear();
    pending_everything_query_.clear();
    everything_total_ = 0;
    window_items_ = enumerate_open_windows(hwnd(), config_);
    proc_items_.clear();
    port_items_.clear();
    service_items_.clear();
    selected_ = 0;
    scroll_top_ = 0;
    rebuild_matches();

    if (config_.show_sysinfo) {
        sysinfo_.refresh_disks();
        refresh_sysinfo();
        SetTimer(hwnd(), kTimerSysInfo, 1000, nullptr);
    }
    win_.show_centered(build_view_model());
    sync_view();
}

void LauncherWindow::hide_popup() {
    KillTimer(hwnd(), kTimerEverything);
    KillTimer(hwnd(), kTimerPathBrowse);
    KillTimer(hwnd(), kTimerSysInfo);
    KillTimer(hwnd(), kTimerIconDebounce);
    win_.hide();
}

void LauncherWindow::refresh_sysinfo() {
    VolumeState vs = get_system_volume();
    cached_vol_pct_ = vs.percent;
    cached_vol_muted_ = vs.muted;
    cached_mic_muted_ = get_mic_mute();
    int64_t rem = (timer_end_sec_ > 0) ? std::max<int64_t>(0, timer_end_sec_ - now_epoch_sec()) : 0;
    cached_sysinfo_rows_ = sysinfo_.sample(vs, cached_mic_muted_, rem, timer_label_);
}

void LauncherWindow::start_async_icon(const std::wstring& path) {
    uint64_t gen = ++icon_gen_;
    HWND target_hwnd = hwnd();
    auto alive = alive_;

    std::thread([this, gen, p = path, target_hwnd, alive]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto px = extract_icon_bgra(p);
        CoUninitialize();

        if (!alive->load() || !px) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            if (gen != icon_gen_) return;
            ready_icon_path_ = p;
            ready_icon_pixels_ = std::move(*px);
        }
        PostMessageW(target_hwnd, kMsgIconReady, static_cast<WPARAM>(gen), 0);
    }).detach();
}

void LauncherWindow::start_prewarm_recent_icons() {
    if (!config_.show_selected_icon || prewarm_done_) return;
    prewarm_done_ = true;

    std::vector<const Item*> recents;
    for (const auto& it : static_items_) {
        if (it.last_used > 0) recents.push_back(&it);
    }
    std::sort(recents.begin(), recents.end(), [](const Item* a, const Item* b) {
        return a->last_used > b->last_used;
    });

    std::vector<std::wstring> keys;
    keys.reserve(12);
    for (const Item* it : recents) {
        if (keys.size() >= 12) break;
        std::wstring key = icon_key_for_item(*it);
        if (key.empty() || icon_cache_.contains(key)) continue;
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            keys.push_back(std::move(key));
        }
    }
    if (keys.empty()) return;

    HWND target_hwnd = hwnd();
    auto alive = alive_;
    std::thread([this, keys = std::move(keys), target_hwnd, alive]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<std::pair<std::wstring, farui::IconPixels>> loaded;
        loaded.reserve(keys.size());
        for (const auto& k : keys) {
            if (!alive->load()) break;
            if (auto px = extract_icon_bgra(k)) {
                loaded.emplace_back(k, std::move(*px));
            }
        }
        CoUninitialize();

        if (!alive->load() || loaded.empty()) return;
        {
            std::lock_guard<std::mutex> lock(async_mtx_);
            ready_prewarm_icons_ = std::move(loaded);
        }
        PostMessageW(target_hwnd, kMsgIconsPrewarmed, 0, 0);
    }).detach();
}

void LauncherWindow::toggle_popup() {
    if (is_visible()) hide_popup();
    else show_popup();
}

void LauncherWindow::sync_view() {
    // Refresh Core Audio / Autostart status only when selection enters such an item
    const Item* sel = (!matches_.empty() && selected_ >= 0 && selected_ < static_cast<int>(matches_.size()))
        ? matches_[selected_].item : nullptr;
    if (sel != last_status_item_) {
        last_status_item_ = sel;
        if (sel && sel->target.rfind(L"sys:vol", 0) == 0) {
            VolumeState vs = get_system_volume();
            cached_vol_pct_ = vs.percent;
            cached_vol_muted_ = vs.muted;
        } else if (sel && sel->target == L"sys:micmute") {
            cached_mic_muted_ = get_mic_mute();
        } else if (sel && (sel->target == L"fire:autostart" || sel->target == L"sys:autostart")) {
            cached_autostart_ = is_autostart_enabled();
        }

        // Resolve or debounce async 32x32 icon extraction for selected item
        KillTimer(hwnd(), kTimerIconDebounce);
        current_icon_ptr_ = nullptr;
        current_icon_id_ = 0;
        pending_icon_path_.clear();
        if (config_.show_selected_icon && sel) {
            std::wstring icon_key = icon_key_for_item(*sel);
            if (!icon_key.empty()) {
                auto it = icon_cache_.find(icon_key);
                if (it != icon_cache_.end()) {
                    current_icon_ptr_ = &it->second.pixels;
                    current_icon_id_ = it->second.id;
                } else {
                    pending_icon_path_ = icon_key;
                    SetTimer(hwnd(), kTimerIconDebounce, 40, nullptr);
                }
            }
        }
    }
    win_.update_view(build_view_model());
}

farui::ViewModel LauncherWindow::build_view_model() const {
    farui::ViewModel vm;

    // Header title (with live audio / autostart / timer badges)
    bool is_shell = (active_mode_ == ActiveMode::Shell);
    bool is_calc  = (active_mode_ == ActiveMode::Calc);
    bool is_path  = (active_mode_ == ActiveMode::Path);
    vm.title = is_path ? L" FIRE: PATH BROWSER "
             : (is_calc ? L" FIRE: CALCULATOR " : scope_title(scope_, is_shell));
    if (action_mode_) {
        vm.title = L" FIRE: ACTIONS ";
    } else if (active_menu_idx_ >= 0 && active_menu_idx_ < static_cast<int>(config_.custom_menus.size())) {
        vm.title = L" FIRE: " + config_.custom_menus[active_menu_idx_].name + L" ";
    } else if (active_mode_ == ActiveMode::None && scope_ == ScopeFilter::Files) {
        int fi = (everything_filter_idx_ >= 0 && everything_filter_idx_ < kEverythingFilterCount)
                     ? everything_filter_idx_ : 0;
        vm.title = L" FIRE: EVERYTHING [" + std::wstring(kEverythingFilters[fi].label) + L"] ";
    } else if (indexing_) {
        vm.title = vm.title.substr(0, vm.title.size() - 1) + L" [INDEXING...] ";
    } else if (timer_end_sec_ > 0) {
        int64_t rem = std::max<int64_t>(0, timer_end_sec_ - now_epoch_sec());
        wchar_t tbuf[32]{};
        swprintf_s(tbuf, L" [TIMER %02lld:%02lld]", rem / 60, rem % 60);
        vm.title = vm.title.substr(0, vm.title.size() - 1) + tbuf + L" ";
    }
    if (!matches_.empty() && selected_ >= 0 && selected_ < static_cast<int>(matches_.size())) {
        const Item* sel = matches_[selected_].item;
        if (sel && sel->target.rfind(L"sys:vol", 0) == 0 && cached_vol_pct_ >= 0) {
            vm.title = cached_vol_muted_
                ? (L" FIRE [VOL " + std::to_wstring(cached_vol_pct_) + L"% MUTED] ")
                : (L" FIRE [VOL " + std::to_wstring(cached_vol_pct_) + L"%] ");
        } else if (sel && sel->target == L"sys:micmute" && cached_mic_muted_ >= 0) {
            vm.title = (cached_mic_muted_ == 1) ? L" FIRE [MIC MUTED] " : L" FIRE [MIC LIVE] ";
        } else if (sel && (sel->target == L"fire:autostart" || sel->target == L"sys:autostart")) {
            vm.title = cached_autostart_ ? L" FIRE [AUTOSTART: ON] " : L" FIRE [AUTOSTART: OFF] ";
        }
    }

    if (is_shell) {
        vm.prompt = L"?";
    } else if (is_calc) {
        vm.prompt = L"=";
    } else if (is_path) {
        vm.prompt = L"\\";
    } else {
        vm.prompt = L">";
    }
    vm.query = query_;
    if (active_mode_ == ActiveMode::None && scope_ == ScopeFilter::Files) {
        if (query_.empty()) {
            vm.counter.clear();
        } else {
            uint32_t tot = std::max<uint32_t>(everything_total_, static_cast<uint32_t>(matches_.size()));
            vm.counter = std::to_wstring(matches_.size()) + L"/" + std::to_wstring(tot);
        }
    } else {
        vm.counter = std::to_wstring(matches_.size()) + L"/" +
                     std::to_wstring(static_items_.size() + everything_items_.size());
    }

    if (action_mode_) {
        vm.breadcrumb = L"\u00AB Back (Esc/Bksp)   Actions for: " + action_target_.title;
    } else if (is_shell) {
        vm.breadcrumb = L"\u00AB Back (Esc/Bksp)   [SHELL MODE]  Run command via cmd.exe /k";
    } else if (is_calc) {
        vm.breadcrumb = L"\u00AB Back (Esc/Bksp)   [CALC & UNITS]  23*47 \u00B7 0xff+0b10 \u00B7 100 km to mi \u00B7 4096 mb to gb";
    } else if (is_path) {
        vm.breadcrumb = L"\u00AB Back (Esc/Bksp)   [PATH BROWSER]  Browse filesystem live";
    } else if (active_menu_idx_ >= 0 && active_menu_idx_ < static_cast<int>(config_.custom_menus.size())) {
        vm.breadcrumb = L"\u00AB Back (Esc/Bksp)   [" + config_.custom_menus[active_menu_idx_].name + L"]";
    } else {
        vm.tabs = cached_tabs_;
        ScopeFilter eff = scope_;
        if (config_.enable_tab_prefixes) match_tab_prefix(query_, everything_active(), eff);
        vm.active_tab = static_cast<int>(eff);
    }

    int vis = std::min(static_cast<int>(matches_.size()) - scroll_top_, config_.max_visible);
    if (vis > 0) {
        bool live_path = is_live_path_query(query_);
        size_t max_path_chars = static_cast<size_t>(std::max(28, (config_.width - 380) / 9));
        vm.visible_rows.reserve(static_cast<size_t>(vis));
        for (int i = 0; i < vis; ++i) {
            const auto& m = matches_[scroll_top_ + i];
            const Item& it = *m.item;
            farui::ListRow row;
            row.mnemonic = (it.hotkey != 0) ? it.hotkey : (i < 9 ? static_cast<wchar_t>(L'1' + i) : 0);
            row.title = it.title;
            if (it.kind == SourceKind::Repo && !it.target.empty()) {
                std::wstring cp = compact_middle_path(it.target, max_path_chars);
                row.detail = it.subtitle.empty() ? cp : (L"[" + it.subtitle + L"]  " + cp);
            } else if ((it.kind == SourceKind::Tool ||
                        (it.kind == SourceKind::File && !live_path)) && !it.target.empty() &&
                       it.title.find(it.target) == std::wstring::npos) {
                row.detail = compact_middle_path(it.target, max_path_chars);
            } else if ((it.kind == SourceKind::Proc || it.kind == SourceKind::Port) && !it.workdir.empty()) {
                row.detail = compact_middle_path(it.workdir, max_path_chars);
            }
            row.tag = item_tag(it);
            row.highlights = m.matched_indices;
            vm.visible_rows.push_back(std::move(row));
        }
    }

    vm.selected_in_view = selected_ - scroll_top_;
    vm.total_items = static_cast<int>(matches_.size());
    vm.scroll_top = scroll_top_;
    vm.max_visible = config_.max_visible;

    if (is_shell) {
        vm.empty_message = L"Type a shell command to run (e.g. ipconfig /all)...";
    } else if (is_calc) {
        vm.empty_message = L"Type math or unit conversion (e.g. 100 km to mi, 4096 mb to gb)...";
    } else if (is_path) {
        vm.empty_message = L"No matching files or folders in this directory";
    } else if (scope_ == ScopeFilter::Files && query_.empty()) {
        int fi = (everything_filter_idx_ >= 0 && everything_filter_idx_ < kEverythingFilterCount)
                     ? everything_filter_idx_ : 0;
        vm.empty_message = L"Type to search Everything [" + std::wstring(kEverythingFilters[fi].label) +
                           L"]  (Ctrl+F: Filter   Ctrl+O: Open Everything)";
    } else if (scope_ == ScopeFilter::Recent && query_.empty()) {
        vm.empty_message = L"No recent items yet — type to search All, or press F2..F10";
    } else {
        vm.empty_message = L"No matching commands";
    }

    if (!matches_.empty() && selected_ >= 0 && selected_ < static_cast<int>(matches_.size())) {
        const Item* sel = matches_[selected_].item;
        if (sel) {
            if (sel->kind == SourceKind::Window) {
                vm.status_text = L"Switch to window: " + sel->title;
            } else if (sel->kind == SourceKind::Calc) {
                vm.status_text = sel->subtitle + L"   (Enter: Copy)";
            } else if (sel->kind == SourceKind::Clip || sel->kind == SourceKind::Snippet ||
                       sel->kind == SourceKind::Transform) {
                vm.status_text = sel->subtitle + L"   (Enter: Copy  Ctrl+Enter: Paste)";
            } else if (sel->kind == SourceKind::Repo) {
                std::wstring br = sel->subtitle.empty() ? L"" : (L"[" + sel->subtitle + L"]  ");
                vm.status_text = br + sel->target + L"   (Enter: Explorer  Ctrl+Enter: Terminal  Ctrl+K: Git)";
            } else if (sel->kind == SourceKind::Proc || sel->kind == SourceKind::Port) {
                vm.status_text = sel->workdir.empty() ? sel->target : sel->workdir;
            } else if (sel->kind == SourceKind::Service || sel->kind == SourceKind::Fire) {
                vm.status_text = !sel->subtitle.empty() ? sel->subtitle : sel->target;
            } else {
                vm.status_text = sel->target;
                if (!sel->args.empty()) vm.status_text += L" " + sel->args;
            }
        }
    }

    if (action_mode_) {
        vm.hints_text = L" Enter:Apply  Esc/Bksp:Back ";
    } else if (is_shell) {
        vm.hints_text = L" Enter:Run  Ctrl+Enter:Admin  Tab:Complete  Esc:Clear ";
    } else if (is_calc) {
        vm.hints_text = L" Enter:Copy Result  Tab:Complete  Esc:Clear ";
    } else if (is_path) {
        vm.hints_text = L" Enter:Open/Browse  Ctrl+Enter:Terminal  Tab:Complete  Esc:Clear ";
    } else if (active_menu_idx_ >= 0) {
        vm.hints_text = L" Enter:Run  Ctrl+Enter:Admin  Ctrl+K:Actions  Esc/Bksp:Back ";
    } else if (scope_ == ScopeFilter::Files) {
        vm.hints_text = L" Enter:Open  Ctrl+F:Filter  Ctrl+O:Open Everything  Ctrl+K:Actions  Esc:Close ";
    } else if (scope_ == ScopeFilter::Procs || scope_ == ScopeFilter::Ports) {
        vm.hints_text = L" Enter:Kill Process  F11:Refresh  Esc:Back ";
    } else if (scope_ == ScopeFilter::Services) {
        vm.hints_text = L" Enter:Start/Stop Service  Esc:Back ";
    } else if (scope_ == ScopeFilter::Clip) {
        vm.hints_text = L" Enter:Copy  Ctrl+Enter:Paste  Esc:Close ";
    } else if (scope_ == ScopeFilter::Windows) {
        vm.hints_text = L" Enter:Switch Window  Esc:Close ";
    } else if (scope_ == ScopeFilter::Tools) {
        vm.hints_text = L" Enter:Run/Open  Ctrl+Enter:Admin/Terminal  Ctrl+K:Actions  Esc:Close ";
    } else if (scope_ == ScopeFilter::Settings || scope_ == ScopeFilter::System ||
               scope_ == ScopeFilter::Audio || scope_ == ScopeFilter::Tile) {
        vm.hints_text = L" Enter:Open/Apply  Esc:Back ";
    } else {
        vm.hints_text = L" Enter:Run  Ctrl+Enter:Admin  Ctrl+K:Actions  F12:Settings  Esc:Close ";
    }

    vm.show_hotkeys = config_.show_hotkeys;
    vm.hotkeys_title = L" HOTKEYS ";
    vm.hotkeys = cached_hotkeys_;

    vm.show_sysinfo = config_.show_sysinfo;
    vm.sysinfo_title = L" SYSINFO ";
    vm.sysinfo_rows = cached_sysinfo_rows_;
    if (!matches_.empty() && selected_ >= 0 && selected_ < static_cast<int>(matches_.size())) {
        const Item* sel = matches_[selected_].item;
        if (sel) {
            vm.preview_title = sel->title;
            vm.preview_sub = item_tag(*sel);
            if (config_.show_selected_icon && current_icon_ptr_) {
                vm.preview_icon = current_icon_ptr_;
                vm.preview_icon_id = current_icon_id_;
            }
        }
    }
    vm.modal = confirm_dialog_;
    return vm;
}

void LauncherWindow::rebuild_matches() {
    matches_.clear();

    if (action_mode_) {
        for (const auto& act : action_items_) {
            if (auto m = match_item(query_, act)) matches_.push_back(std::move(*m));
        }
        if (selected_ >= static_cast<int>(matches_.size())) {
            selected_ = std::max(0, static_cast<int>(matches_.size()) - 1);
        }
        scroll_top_ = 0;
        return;
    }

    ScopeFilter effective_scope = scope_;
    std::wstring q = query_;

    // Unique Mode 3: Live filesystem path browser (Alt+\) — non-blocking background scan
    if (active_mode_ == ActiveMode::Path) {
        if (is_live_path_query(q)) {
            if (q != last_path_query_) {
                last_path_query_ = q;
                SetTimer(hwnd(), kTimerPathBrowse, 40, nullptr);
            }
            for (const auto& item : path_items_) {
                matches_.push_back(MatchResult{&item, 500, {}});
            }
        } else {
            last_path_query_.clear();
            KillTimer(hwnd(), kTimerPathBrowse);
            // Show [paths] favorite start folders first, then local drives
            auto ptok = split_query_tokens(q);
            for (size_t i = 0; i < config_.favorite_paths.size(); ++i) {
                if (auto m = match_item_tokens(ptok, config_.favorite_paths[i])) {
                    if (q.empty()) m->score = 2000 - static_cast<int>(i);
                    matches_.push_back(std::move(*m));
                }
            }
            for (const auto& item : static_items_) {
                if (item.kind == SourceKind::Tool && item.keywords.find(L"drive") != std::wstring::npos) {
                    if (auto m = match_item_tokens(ptok, item)) {
                        if (q.empty()) m->score = 500;
                        matches_.push_back(std::move(*m));
                    }
                }
            }
        }
        if (selected_ >= static_cast<int>(matches_.size())) {
            selected_ = std::max(0, static_cast<int>(matches_.size()) - 1);
        }
        scroll_top_ = 0;
        return;
    } else {
        last_path_query_.clear();
        KillTimer(hwnd(), kTimerPathBrowse);
    }

    // Unique Mode 1: Shell (Alt+?) with persistent command history
    if (active_mode_ == ActiveMode::Shell) {
        std::wstring cmd = q;
        while (!cmd.empty() && cmd[0] == L' ') cmd.erase(cmd.begin());
        if (!cmd.empty()) {
            shell_item_.title = L"Run: " + cmd;
            shell_item_.subtitle = L"cmd.exe /k";
            shell_item_.target = cmd;
            shell_item_.kind = SourceKind::Shell;
            matches_.push_back(MatchResult{&shell_item_, 10000, {}});
        }
        auto sh_tokens = split_query_tokens(cmd);
        for (size_t i = 0; i < mode_history_.shell_items.size(); ++i) {
            const auto& hi = mode_history_.shell_items[i];
            if (!cmd.empty() && hi.target == cmd) continue;
            if (auto m = match_item_tokens(sh_tokens, hi)) {
                if (cmd.empty()) m->score = 5000 - static_cast<int>(i);
                matches_.push_back(std::move(*m));
            }
        }
        selected_ = 0;
        scroll_top_ = 0;
        return;
    }

    // Unique Mode 2: Calculator & Unit Converter (Alt+=) with persistent calc history
    if (active_mode_ == ActiveMode::Calc) {
        std::wstring expr = q;
        while (!expr.empty() && expr[0] == L' ') expr.erase(expr.begin());
        if (!expr.empty()) {
            if (auto res = eval_math_ex(expr, true)) {
                calc_item_.title = L"= " + res->value;
                calc_item_.subtitle = res->details;
                calc_item_.target = res->value;
                calc_item_.kind = SourceKind::Calc;
                matches_.push_back(MatchResult{&calc_item_, 10000, {}});
            }
        }
        auto c_tokens = split_query_tokens(expr);
        for (size_t i = 0; i < mode_history_.calc_items.size(); ++i) {
            const auto& ci = mode_history_.calc_items[i];
            if (auto m = match_item_tokens(c_tokens, ci)) {
                if (expr.empty()) m->score = 5000 - static_cast<int>(i);
                matches_.push_back(std::move(*m));
            }
        }
        selected_ = 0;
        scroll_top_ = 0;
        return;
    }

    // Hidden Easter Egg: type "tetris", "play tetris", or "fire:tetris"
    if (q.size() == 6 || q.size() == 11) {
        std::wstring lo = q;
        for (auto& c : lo) c = static_cast<wchar_t>(towlower(c));
        if (lo == L"tetris" || lo == L"play tetris" || lo == L"fire:tetris") {
            tetris_item_.title = L"Play Fire Tetris";
            tetris_item_.subtitle = L"Secret Far-style arcade mode";
            tetris_item_.target = L"fire:tetris";
            tetris_item_.kind = SourceKind::Fire;
            matches_.push_back(MatchResult{&tetris_item_, 9900, {}});
        }
    }

    // Fire built-in Quick Note ("fire:note <note>" or "note <note>") and Timer ("fire:timer <sec|min|hr> [label]" or "timer 5m")
    std::wstring fire_sub = q;
    bool has_fire_pfx = false;
    if (fire_sub.size() >= 5 && towlower(fire_sub[0]) == L'f' && towlower(fire_sub[1]) == L'i' &&
        towlower(fire_sub[2]) == L'r' && towlower(fire_sub[3]) == L'e' && fire_sub[4] == L':') {
        has_fire_pfx = true;
        fire_sub = fire_sub.substr(5);
        while (!fire_sub.empty() && fire_sub[0] == L' ') fire_sub.erase(fire_sub.begin());
    }
    std::wstring fire_sub_lo = fire_sub;
    for (auto& c : fire_sub_lo) c = static_cast<wchar_t>(towlower(c));

    bool is_note_exact = (fire_sub_lo == L"note");
    bool is_note_with_arg = (fire_sub_lo.size() >= 5 && fire_sub_lo.compare(0, 5, L"note ") == 0);
    if (is_note_with_arg || (has_fire_pfx && is_note_exact)) {
        std::wstring body = is_note_with_arg ? fire_sub.substr(5) : L"";
        while (!body.empty() && body[0] == L' ') body.erase(body.begin());
        if (body.empty()) {
            note_item_.title = L"Fire: Quick Note <note>";
            note_item_.subtitle = L"fire:note <note>   (type note text and press Enter to append to fire_notes.md)";
            note_item_.target = L"fire:prompt_note";
        } else {
            note_item_.title = L"Note: " + body;
            note_item_.subtitle = L"Append to " + get_notes_path();
            note_item_.target = L"fire:note:" + body;
        }
        note_item_.kind = SourceKind::Fire;
        matches_.push_back(MatchResult{&note_item_, 9800, {}});
        selected_ = 0;
        scroll_top_ = 0;
        return;
    }

    pending_timer_sec_ = 0;
    pending_timer_label_.clear();
    bool is_timer_exact = (fire_sub_lo == L"timer");
    bool is_timer_with_arg = (fire_sub_lo.size() >= 6 && fire_sub_lo.compare(0, 6, L"timer ") == 0);
    if (is_timer_with_arg || (has_fire_pfx && is_timer_exact)) {
        std::wstring rest = is_timer_with_arg ? fire_sub.substr(6) : L"";
        while (!rest.empty() && rest[0] == L' ') rest.erase(rest.begin());
        size_t sp2 = rest.find(L' ');
        std::wstring dur_tok = (sp2 == std::wstring::npos) ? rest : rest.substr(0, sp2);
        std::wstring lbl = (sp2 == std::wstring::npos) ? L"Timer" : rest.substr(sp2 + 1);
        while (!lbl.empty() && lbl[0] == L' ') lbl.erase(lbl.begin());
        int secs = dur_tok.empty() ? 0 : parse_duration_seconds(dur_tok);
        if (secs > 0) {
            pending_timer_sec_ = secs;
            pending_timer_label_ = lbl.empty() ? L"Timer" : lbl;
            timer_item_.title = L"Start Timer: " + dur_tok + L" (" + pending_timer_label_ + L")";
            timer_item_.subtitle = L"Starts " + dur_tok + L" countdown (" + pending_timer_label_ + L") — alerts when done";
            timer_item_.target = L"fire:start_timer";
        } else {
            timer_item_.title = L"Fire: Countdown Timer <sec|min|hr> [label]";
            timer_item_.subtitle = dur_tok.empty()
                ? L"fire:timer <sec|min|hr> [label]   (e.g. 30s, 5m, 1h tea)"
                : (L"Invalid duration \"" + dur_tok + L"\" — use e.g. 30s, 5m, 1h");
            timer_item_.target = L"fire:prompt_timer";
        }
        timer_item_.kind = SourceKind::Fire;
        matches_.push_back(MatchResult{&timer_item_, 9800, {}});
        selected_ = 0;
        scroll_top_ = 0;
        return;
    }

    // Inline quick calculator in normal mode (no mode switch, only when expression has an operator/unit)
    if (config_.enable_calc && !q.empty()) {
        if (auto res = eval_math_ex(q, false)) {
            calc_item_.title = L"= " + res->value;
            calc_item_.subtitle = res->details;
            calc_item_.target = res->value;
            calc_item_.kind = SourceKind::Calc;
            matches_.push_back(MatchResult{&calc_item_, 10000, {}});
        }
    }

    size_t sp = q.find(L' ');
    if (sp != std::wstring::npos && sp > 0 && sp + 1 < q.size()) {
        std::wstring pfx = q.substr(0, sp);
        for (auto& ch : pfx) ch = static_cast<wchar_t>(towlower(ch));
        std::wstring rest = q.substr(sp + 1);
        for (const auto& ws : config_.web_searches) {
            if (ws.prefix == pfx) {
                std::wstring url = ws.url_tmpl;
                std::wstring enc = url_encode_utf8(rest);
                size_t ph = url.find(L"{q}");
                if (ph != std::wstring::npos) url.replace(ph, 3, enc);
                else url += enc;
                web_item_.title = ws.name + L": " + rest;
                web_item_.subtitle = url;
                web_item_.target = url;
                web_item_.kind = SourceKind::Web;
                matches_.push_back(MatchResult{&web_item_, 9500, {}});
                break;
            }
        }
    }

    std::optional<SourceKind> kind_filter;
    if (size_t tp_len = config_.enable_tab_prefixes ? match_tab_prefix(q, everything_active(), effective_scope) : 0; tp_len > 0) {
        q = q.substr(tp_len);
        if (effective_scope == ScopeFilter::Procs && proc_items_.empty() && !procs_loading_) {
            start_async_procs();
        }
    } else if (size_t colon = q.find(L':'); colon >= 2 && colon <= 10) {
        // Tag-style type filters: "web: q", "repo: q", "ssh: q", "snip: q", "menu: q", etc.
        std::wstring pfx = q.substr(0, colon);
        bool alpha_only = true;
        for (auto& ch : pfx) {
            if (!iswalpha(ch)) { alpha_only = false; break; }
            ch = static_cast<wchar_t>(towlower(ch));
        }
        if (alpha_only) {
            bool matched_pfx = true;
            if (pfx == L"web" || pfx == L"bm" || pfx == L"bookmark" || pfx == L"bookmarks") {
                kind_filter = SourceKind::Bookmark;
            } else if (pfx == L"repo" || pfx == L"repos" || pfx == L"git") {
                kind_filter = SourceKind::Repo;
            } else if (pfx == L"ssh") {
                kind_filter = SourceKind::Ssh;
            } else if (pfx == L"snip" || pfx == L"snippet" || pfx == L"snippets") {
                kind_filter = SourceKind::Snippet;
            } else if (pfx == L"menu" || pfx == L"menus") {
                kind_filter = SourceKind::Group;
            } else if (pfx == L"tool" || pfx == L"tools") {
                kind_filter = SourceKind::Tool;
            } else if (pfx == L"app" || pfx == L"apps") {
                kind_filter = SourceKind::App;
            } else if (pfx == L"cmd" || pfx == L"custom") {
                kind_filter = SourceKind::Custom;
            } else if (pfx == L"set" || pfx == L"setting" || pfx == L"settings") {
                kind_filter = SourceKind::Setting;
            } else if (pfx == L"sys" || pfx == L"system") {
                kind_filter = SourceKind::System;
            } else if (pfx == L"win" || pfx == L"window") {
                effective_scope = ScopeFilter::Windows;
            } else if (pfx == L"clip") {
                effective_scope = ScopeFilter::Clip;
            } else if (pfx == L"proc" || pfx == L"procs") {
                effective_scope = ScopeFilter::Procs;
            } else if (pfx == L"port" || pfx == L"ports") {
                effective_scope = ScopeFilter::Ports;
            } else if (pfx == L"svc" || pfx == L"service" || pfx == L"services") {
                effective_scope = ScopeFilter::Services;
            } else if (pfx == L"tf" || pfx == L"transform") {
                kind_filter = SourceKind::Transform;
            } else if (pfx == L"fire") {
                kind_filter = SourceKind::Fire;
            } else if (pfx == L"audio") {
                effective_scope = ScopeFilter::Audio;
                if (audio_items_.empty()) audio_items_ = enumerate_audio_outputs();
            } else if (pfx == L"tile" || pfx == L"tiling") {
                effective_scope = ScopeFilter::Tile;
            } else {
                matched_pfx = false;
            }
            if (matched_pfx) {
                q = q.substr(colon + 1);
                while (!q.empty() && q[0] == L' ') q.erase(q.begin());
                if (kind_filter.has_value()) effective_scope = ScopeFilter::All;
            }
        }
    }

    if (effective_scope == ScopeFilter::Procs && proc_items_.empty() && !procs_loading_) {
        start_async_procs();
    }
    if (effective_scope == ScopeFilter::Ports && port_items_.empty() && !ports_loading_) {
        start_async_ports();
    }
    if (effective_scope == ScopeFilter::Services && service_items_.empty() && !services_loading_) {
        start_async_services();
    }

    // Pre-split query tokens ONCE for all item loops (zero per-item wstringstream allocations)
    auto tokens = split_query_tokens(q);

    if (active_menu_idx_ >= 0 && active_menu_idx_ < static_cast<int>(config_.custom_menus.size())) {
        const auto& menu = config_.custom_menus[active_menu_idx_];
        for (const auto& item : menu.items) {
            if (auto m = match_item_tokens(tokens, item)) matches_.push_back(std::move(*m));
        }
        std::stable_sort(matches_.begin(), matches_.end(), [](const MatchResult& a, const MatchResult& b) {
            return a.score > b.score;
        });
        if (selected_ >= static_cast<int>(matches_.size())) {
            selected_ = std::max(0, static_cast<int>(matches_.size()) - 1);
        }
        scroll_top_ = 0;
        return;
    }

    if (scope_ == ScopeFilter::Recent && effective_scope == ScopeFilter::Recent) {
        std::vector<std::pair<int64_t, MatchResult>> recent_hits;
        for (const auto& item : static_items_) {
            if (item.last_used <= 0) continue;
            if (auto m = match_item_tokens(tokens, item)) {
                m->score += item.rating_bonus;
                recent_hits.push_back({item.last_used, std::move(*m)});
            }
        }
        if (!recent_hits.empty() || !matches_.empty() || q.empty()) {
            std::stable_sort(recent_hits.begin(), recent_hits.end(),
                             [&](const auto& a, const auto& b) {
                                 if (q.empty()) return a.first > b.first;
                                 if (a.second.score != b.second.score) return a.second.score > b.second.score;
                                 return a.first > b.first;
                             });
            for (auto& [ts, mr] : recent_hits) matches_.push_back(std::move(mr));
            if (selected_ >= static_cast<int>(matches_.size())) {
                selected_ = std::max(0, static_cast<int>(matches_.size()) - 1);
            }
            scroll_top_ = 0;
            return;
        }
        // Only auto-jump to 0All when starting from 1Recent with zero matches
        scope_ = ScopeFilter::All;
        effective_scope = ScopeFilter::All;
    }

    auto kind_allowed = [&](SourceKind k) {
        if (kind_filter.has_value()) return k == *kind_filter;
        switch (effective_scope) {
            case ScopeFilter::All:
                return k != SourceKind::File && k != SourceKind::Clip && k != SourceKind::Proc;
            case ScopeFilter::Recent:   return false;
            case ScopeFilter::Custom:   return k == SourceKind::Custom || k == SourceKind::Group ||
                                               k == SourceKind::Snippet || k == SourceKind::Transform ||
                                               k == SourceKind::Fire;
            case ScopeFilter::Tools:    return k == SourceKind::Tool || k == SourceKind::Repo || k == SourceKind::Ssh;
            case ScopeFilter::Apps:     return k == SourceKind::App;
            case ScopeFilter::Windows:  return k == SourceKind::Window;
            case ScopeFilter::Settings: return k == SourceKind::Setting || k == SourceKind::System;
            case ScopeFilter::System:   return k == SourceKind::System;
            case ScopeFilter::Audio:    return k == SourceKind::Audio;
            case ScopeFilter::Tile:     return k == SourceKind::System;
            case ScopeFilter::Clip:     return k == SourceKind::Clip;
            case ScopeFilter::Procs:    return k == SourceKind::Proc;
            case ScopeFilter::Ports:    return k == SourceKind::Port;
            case ScopeFilter::Services: return k == SourceKind::Service;
            case ScopeFilter::Files:    return k == SourceKind::File;
        }
        return true;
    };

    for (const auto& item : static_items_) {
        if (!kind_allowed(item.kind)) continue;
        if (effective_scope == ScopeFilter::Tile && item.target.rfind(L"tile:", 0) != 0) continue;
        // Parameterized commands ({1} in args): match first token of query against title!
        std::span<const std::wstring_view> item_tokens = tokens;
        if (!tokens.empty() && item.args.find(L"{1}") != std::wstring::npos) {
            item_tokens = std::span<const std::wstring_view>(tokens.data(), 1);
        }
        if (auto m = match_item_tokens(item_tokens, item)) {
            m->score += item.rating_bonus;
            matches_.push_back(std::move(*m));
        }
    }

    if (kind_allowed(SourceKind::Audio)) {
        for (const auto& item : audio_items_) {
            if (auto m = match_item_tokens(tokens, item)) matches_.push_back(std::move(*m));
        }
    }

    if (kind_allowed(SourceKind::Window)) {
        for (const auto& item : window_items_) {
            if (auto m = match_item_tokens(tokens, item)) {
                if (effective_scope == ScopeFilter::Windows || !q.empty()) {
                    m->score += 15;
                    matches_.push_back(std::move(*m));
                }
            }
        }
    }

    if (kind_allowed(SourceKind::Clip)) {
        for (size_t ci = 0; ci < clip_items_.size(); ++ci) {
            if (auto m = match_item_tokens(tokens, clip_items_[ci])) {
                if (q.empty()) m->score = 1000 - static_cast<int>(ci);
                matches_.push_back(std::move(*m));
            }
        }
    }

    if (kind_allowed(SourceKind::Proc)) {
        for (size_t pi = 0; pi < proc_items_.size(); ++pi) {
            if (auto m = match_item_tokens(tokens, proc_items_[pi])) {
                if (q.empty()) m->score = 10000 - static_cast<int>(pi);
                matches_.push_back(std::move(*m));
            }
        }
    }

    if (kind_allowed(SourceKind::Port)) {
        for (size_t pi = 0; pi < port_items_.size(); ++pi) {
            if (auto m = match_item_tokens(tokens, port_items_[pi])) {
                if (q.empty()) m->score = 10000 - static_cast<int>(pi);
                matches_.push_back(std::move(*m));
            }
        }
    }

    if (kind_allowed(SourceKind::Service)) {
        for (size_t si = 0; si < service_items_.size(); ++si) {
            if (auto m = match_item_tokens(tokens, service_items_[si])) {
                if (q.empty()) m->score = 10000 - static_cast<int>(si);
                matches_.push_back(std::move(*m));
            }
        }
    }

    if (kind_allowed(SourceKind::File) && !q.empty()) {
        std::wstring expected_ev = build_everything_query(q, scope_ == ScopeFilter::Files ? everything_filter_idx_ : 0);
        bool fresh_reply = (everything_query_ == expected_ev);
        for (size_t ei = 0; ei < everything_items_.size(); ++ei) {
            const auto& item = everything_items_[ei];
            int rbonus = compute_rating_bonus(config_, item);
            int base_score = 1000 - static_cast<int>(ei) + rbonus;
            if (auto m = match_item_tokens(tokens, item)) {
                m->score = fresh_reply ? base_score : (m->score - 15 + rbonus);
                matches_.push_back(std::move(*m));
            } else if (fresh_reply) {
                // Trust Everything's own syntax matches (e.g. ext:pdf, folder:, path:)
                matches_.push_back(MatchResult{&item, base_score, {}});
            }
        }
    }

    std::stable_sort(matches_.begin(), matches_.end(), [](const MatchResult& a, const MatchResult& b) {
        return a.score > b.score;
    });

    if (selected_ >= static_cast<int>(matches_.size())) {
        selected_ = std::max(0, static_cast<int>(matches_.size()) - 1);
    }
    scroll_top_ = 0;
}

void LauncherWindow::trigger_everything_if_needed() {
    KillTimer(hwnd(), kTimerEverything);
    if (!everything_active() || active_mode_ != ActiveMode::None) {
        everything_items_.clear();
        everything_query_.clear();
        pending_everything_query_.clear();
        return;
    }

    std::wstring q = query_;
    bool explicit_files = (scope_ == ScopeFilter::Files);
    ScopeFilter pfx_scope = scope_;
    if (size_t tp_len = config_.enable_tab_prefixes ? match_tab_prefix(q, true, pfx_scope) : 0; tp_len > 0) {
        explicit_files = (pfx_scope == ScopeFilter::Files);
        q = q.substr(tp_len);
    }

    if (!explicit_files || q.empty() || q[0] == L'>' || q[0] == L'$' || q[0] == L'=') {
        everything_items_.clear();
        everything_query_.clear();
        pending_everything_query_.clear();
        everything_total_ = 0;
        return;
    }

    SetTimer(hwnd(), kTimerEverything, 60, nullptr);
}

void LauncherWindow::capture_clipboard_text() {
    if (!config_.enable_clipboard) return;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    if (!OpenClipboard(hwnd())) return;

    std::wstring text;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(h));
        if (ptr) {
            size_t len = wcsnlen(ptr, 65536);
            if (len > 0 && len < 65536) text.assign(ptr, len);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();

    bool any_non_ws = false;
    for (wchar_t c : text) {
        if (!iswspace(c)) { any_non_ws = true; break; }
    }
    if (!any_non_ws) return;

    clip_items_.erase(
        std::remove_if(clip_items_.begin(), clip_items_.end(),
                       [&](const Item& it) { return it.target == text; }),
        clip_items_.end());

    Item item;
    item.title = make_clip_preview(text);
    item.subtitle = item.title;
    item.target = std::move(text);
    item.kind = SourceKind::Clip;
    clip_items_.insert(clip_items_.begin(), std::move(item));

    if (clip_items_.size() > 50) clip_items_.resize(50);
    save_clipboard_history(get_clipboard_history_path(), clip_items_);
}

void LauncherWindow::record_shell_history(const std::wstring& cmd) {
    if (cmd.empty()) return;
    auto& list = mode_history_.shell_items;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Item& it) { return it.target == cmd; }), list.end());
    Item it;
    it.title = cmd;
    it.subtitle = L"cmd.exe /k " + cmd;
    it.target = cmd;
    it.kind = SourceKind::Shell;
    list.insert(list.begin(), std::move(it));
    if (list.size() > 25) list.resize(25);
    save_mode_history(get_modes_history_path(), mode_history_);
}

void LauncherWindow::record_calc_history(const std::wstring& expr, const std::wstring& val) {
    if (expr.empty() || val.empty()) return;
    auto& list = mode_history_.calc_items;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Item& it) { return it.subtitle == expr; }), list.end());
    Item it;
    it.title = L"= " + val + L"   (" + expr + L")";
    it.subtitle = expr;
    it.target = val;
    it.kind = SourceKind::Calc;
    list.insert(list.begin(), std::move(it));
    if (list.size() > 25) list.resize(25);
    save_mode_history(get_modes_history_path(), mode_history_);
}

void LauncherWindow::open_quick_actions() {
    if (action_mode_ || matches_.empty() || selected_ < 0 || selected_ >= static_cast<int>(matches_.size())) {
        return;
    }
    const Item* sel = matches_[selected_].item;
    if (!sel) return;

    action_target_ = *sel;
    action_items_.clear();

    auto add_act = [&](const std::wstring& title, const std::wstring& id, const std::wstring& sub) {
        Item a;
        a.title = title;
        a.target = id;
        a.subtitle = sub;
        a.kind = SourceKind::Custom;
        action_items_.push_back(std::move(a));
    };

    add_act(L"Exclude this item", L"act:exclude", L"Add '" + action_target_.title + L"' to [exclude] in fire.ini");

    std::error_code ec;
    std::filesystem::path p(action_target_.target);
    bool is_fs_path = !action_target_.target.empty() && std::filesystem::exists(p, ec);
    if (is_fs_path && p.has_filename()) {
        std::wstring fname = p.filename().wstring();
        add_act(L"Exclude filename (*\\" + fname + L")", L"act:exclude_file",
                L"Add '*\\" + fname + L"' to [exclude] in fire.ini");
    }

    add_act(L"Demote rating (-50)", L"act:demote", L"Add '" + action_target_.title + L" = -50' to [ratings]");
    add_act(L"Boost rating (+50)",  L"act:boost",  L"Add '" + action_target_.title + L" = +50' to [ratings]");
    add_act(L"Run as Administrator", L"act:admin", action_target_.target);
    add_act(L"Copy Target / Path",   L"act:copy",  action_target_.target);
    if (is_fs_path) {
        bool is_dir = std::filesystem::is_directory(p, ec);
        if (action_target_.kind == SourceKind::Repo && is_dir) {
            add_act(L"Open in Terminal", L"act:repo_terminal", L"wt.exe -d \"" + action_target_.target + L"\"");
            std::wstring origin = read_git_origin_url(p);
            if (!origin.empty()) {
                add_act(L"Open Remote in Browser", L"act:repo_remote", origin);
            }
            if (!action_target_.subtitle.empty() || std::filesystem::exists(p / L".git", ec)) {
                add_act(L"Git Status",         L"act:git_status", L"git status in " + action_target_.target);
                add_act(L"Git Pull",           L"act:git_pull",   L"git pull in " + action_target_.target);
                add_act(L"Git Log (last 20)",  L"act:git_log",    L"git log --oneline -20 in " + action_target_.target);
            }
        }
        add_act(is_dir ? L"Copy Folder to Clipboard" : L"Copy File to Clipboard",
                L"act:copy_file",
                L"Copy to Windows clipboard (paste in Explorer / Far / Fire)");
        if (is_dir) {
            auto cb_files = get_clipboard_hdrop_paths(hwnd());
            if (!cb_files.empty()) {
                std::wstring lbl;
                if (cb_files.size() == 1) {
                    lbl = L"Paste File Here (" + std::filesystem::path(cb_files[0]).filename().wstring() + L")";
                } else {
                    lbl = L"Paste " + std::to_wstring(cb_files.size()) + L" Files Here";
                }
                add_act(lbl, L"act:paste_files", L"Copy from clipboard into " + action_target_.target);
            }
        }
        if (!config_.editor.empty()) {
            add_act(L"Open in Editor (" + config_.editor + L")", L"act:open_editor", action_target_.target);
        }
        if (!config_.file_manager.empty()) {
            add_act(L"Open in File Manager (" + config_.file_manager + L")", L"act:open_fm", action_target_.target);
        }
        add_act(L"Open Containing Folder", L"act:open_folder", p.parent_path().wstring());
    }

    saved_query_ = query_;
    saved_selected_ = selected_;
    saved_scroll_top_ = scroll_top_;
    query_.clear();
    action_mode_ = true;
    selected_ = 0;
    scroll_top_ = 0;
    rebuild_matches();
    sync_view();
}

void LauncherWindow::close_quick_actions() {
    if (!action_mode_) return;
    action_mode_ = false;
    action_items_.clear();
    query_ = saved_query_;
    saved_query_.clear();
    rebuild_matches();
    if (matches_.empty()) {
        selected_ = 0;
        scroll_top_ = 0;
    } else {
        selected_ = std::clamp(saved_selected_, 0, static_cast<int>(matches_.size()) - 1);
        int max_scroll = std::max(0, static_cast<int>(matches_.size()) - config_.max_visible);
        scroll_top_ = std::clamp(saved_scroll_top_, 0, max_scroll);
        if (selected_ < scroll_top_) scroll_top_ = selected_;
        if (selected_ >= scroll_top_ + config_.max_visible) {
            scroll_top_ = selected_ - config_.max_visible + 1;
        }
    }
    sync_view();
}

void LauncherWindow::pop_nav_state() {
    if (nav_stack_.empty()) return;
    NavState prev = std::move(nav_stack_.back());
    nav_stack_.pop_back();
    scope_ = prev.scope;
    active_menu_idx_ = prev.active_menu_idx;
    query_ = std::move(prev.query);
    if (scope_ == ScopeFilter::Audio) audio_items_ = enumerate_audio_outputs();
    rebuild_matches();
    if (matches_.empty()) {
        selected_ = 0;
        scroll_top_ = 0;
    } else {
        selected_ = std::clamp(prev.selected, 0, static_cast<int>(matches_.size()) - 1);
        int max_scroll = std::max(0, static_cast<int>(matches_.size()) - config_.max_visible);
        scroll_top_ = std::clamp(prev.scroll_top, 0, max_scroll);
        if (selected_ < scroll_top_) scroll_top_ = selected_;
        if (selected_ >= scroll_top_ + config_.max_visible) {
            scroll_top_ = selected_ - config_.max_visible + 1;
        }
    }
    trigger_everything_if_needed();
    sync_view();
}

void LauncherWindow::execute_quick_action(const Item& act_item) {
    if (act_item.target == L"act:exclude") {
        append_ini_entry(config_path_, L"exclude", action_target_.title);
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:exclude_file") {
        std::filesystem::path p(action_target_.target);
        if (p.has_filename()) append_ini_entry(config_path_, L"exclude", L"*\\" + p.filename().wstring());
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:demote") {
        append_ini_entry(config_path_, L"ratings", action_target_.title + L" = -50");
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:boost") {
        append_ini_entry(config_path_, L"ratings", action_target_.title + L" = +50");
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:admin") {
        Item target = action_target_;
        close_quick_actions();
        hide_popup();
        int vstep = config_.volume_step;
        std::thread([t = std::move(target), vstep]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            execute_item(t, true, vstep);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:copy") {
        Item copy_it;
        copy_it.kind = SourceKind::Calc;
        copy_it.target = action_target_.target;
        close_quick_actions();
        execute_item(copy_it, false, config_.volume_step);
        hide_popup();
    } else if (act_item.target == L"act:copy_file") {
        std::wstring target = action_target_.target;
        close_quick_actions();
        copy_path_to_clipboard_hdrop(hwnd(), target);
        hide_popup();
    } else if (act_item.target == L"act:paste_files") {
        std::wstring dest_dir = action_target_.target;
        auto sources = get_clipboard_hdrop_paths(hwnd());
        close_quick_actions();
        hide_popup();
        if (!sources.empty() && !dest_dir.empty()) {
            std::thread([srcs = std::move(sources), dst = std::move(dest_dir)]() {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                std::wstring from_buf;
                for (const auto& s : srcs) {
                    from_buf.append(s);
                    from_buf.push_back(L'\0');
                }
                from_buf.push_back(L'\0');

                std::wstring to_buf = dst;
                to_buf.push_back(L'\0');
                to_buf.push_back(L'\0');

                SHFILEOPSTRUCTW op{};
                op.wFunc = FO_COPY;
                op.pFrom = from_buf.c_str();
                op.pTo = to_buf.c_str();
                op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
                SHFileOperationW(&op);
                CoUninitialize();
            }).detach();
        }
    } else if (act_item.target == L"act:open_editor" && !config_.editor.empty()) {
        std::wstring ed = config_.editor;
        std::wstring arg = L"\"" + action_target_.target + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([ed = std::move(ed), arg = std::move(arg)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", ed.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:open_fm" && !config_.file_manager.empty()) {
        std::wstring fm = config_.file_manager;
        std::error_code ec;
        std::filesystem::path tp(action_target_.target);
        std::wstring dir = std::filesystem::is_directory(tp, ec) ? tp.wstring() : tp.parent_path().wstring();
        std::wstring arg = L"\"" + dir + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([fm = std::move(fm), arg = std::move(arg)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", fm.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:repo_terminal") {
        std::wstring dir = action_target_.target;
        close_quick_actions();
        hide_popup();
        std::thread([dir = std::move(dir)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            std::wstring args = L"-d \"" + dir + L"\"";
            ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:repo_remote") {
        std::wstring url = act_item.subtitle;
        close_quick_actions();
        hide_popup();
        std::thread([url = std::move(url)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:git_status" || act_item.target == L"act:git_pull" ||
               act_item.target == L"act:git_log") {
        std::wstring dir = action_target_.target;
        std::wstring git_cmd = (act_item.target == L"act:git_status") ? L"git status" :
                               (act_item.target == L"act:git_pull")   ? L"git pull" :
                                                                        L"git log --oneline -20";
        close_quick_actions();
        hide_popup();
        std::thread([dir = std::move(dir), git_cmd = std::move(git_cmd)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            std::wstring args = L"-d \"" + dir + L"\" cmd.exe /k " + git_cmd;
            ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:open_folder") {
        std::wstring sel_args = L"/select,\"" + action_target_.target + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([args = std::move(sel_args)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    }
}

void LauncherWindow::run_selected(bool ctrl_mod) {
    if (matches_.empty() || selected_ < 0 || selected_ >= static_cast<int>(matches_.size())) return;
    const Item* item = matches_[selected_].item;
    if (!item || item->target.empty()) return;

    if (action_mode_) {
        execute_quick_action(*item);
        return;
    }

    // Live path browser (Alt+\): Enter on a drive or folder drills into it; Ctrl+Enter opens Terminal there
    if (active_mode_ == ActiveMode::Path) {
        if (ctrl_mod) {
            std::wstring dir = item->workdir.empty() ? item->target : item->workdir;
            std::wstring wt_args = L"-d \"" + dir + L"\"";
            ShellExecuteW(nullptr, L"open", L"wt.exe", wt_args.c_str(), dir.c_str(), SW_SHOWNORMAL);
            hide_popup();
            return;
        }
        bool is_dir_entry = item->is_folder ||
                            (!item->title.empty() && item->title.back() == L'\\') ||
                            (item->kind == SourceKind::Tool && item->keywords.find(L"drive") != std::wstring::npos);
        if (is_dir_entry) {
            query_ = item->target;
            if (!query_.empty() && query_.back() != L'\\') query_.push_back(L'\\');
            selected_ = 0;
            scroll_top_ = 0;
            rebuild_matches();
            sync_view();
            return;
        }
    }

    // Quick Note, Timer, Settings Dialog, and Hidden Tetris actions
    if (item->target == L"fire:prompt_timer") {
        query_ = L"fire:timer ";
        rebuild_matches();
        sync_view();
        return;
    }
    if (item->target == L"fire:prompt_note") {
        query_ = L"fire:note ";
        rebuild_matches();
        sync_view();
        return;
    }
    if (item->target == L"fire:settings_ui") {
        open_settings_dialog();
        return;
    }
    if (item->target == L"fire:tetris") {
        open_tetris();
        return;
    }
    if (item->target == L"fire:open_notes") {
        std::wstring np = get_notes_path();
        if (!std::filesystem::exists(np)) append_quick_note(L"Created Fire notes");
        hide_popup();
        ShellExecuteW(nullptr, L"open", np.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (item->target.rfind(L"fire:note:", 0) == 0) {
        append_quick_note(item->target.substr(10));
        hide_popup();
        return;
    }
    if (item->target == L"fire:start_timer" && pending_timer_sec_ > 0) {
        timer_label_ = pending_timer_label_;
        timer_end_sec_ = now_epoch_sec() + pending_timer_sec_;
        SetTimer(hwnd(), kTimerCountdown, static_cast<UINT>(pending_timer_sec_) * 1000u, nullptr);
        hide_popup();
        return;
    }

    if (item->kind == SourceKind::Group) {
        if (item->target.rfind(L"fire:scope:", 0) == 0) {
            nav_stack_.push_back({ scope_, active_menu_idx_, query_, selected_, scroll_top_ });
            std::wstring sname = item->target.substr(11);
            active_menu_idx_ = -1;
            if (sname == L"custom")        scope_ = ScopeFilter::Custom;
            else if (sname == L"tools")    scope_ = ScopeFilter::Tools;
            else if (sname == L"apps")     scope_ = ScopeFilter::Apps;
            else if (sname == L"windows")  scope_ = ScopeFilter::Windows;
            else if (sname == L"settings") scope_ = ScopeFilter::Settings;
            else if (sname == L"system")   scope_ = ScopeFilter::System;
            else if (sname == L"audio") {
                scope_ = ScopeFilter::Audio;
                audio_items_ = enumerate_audio_outputs();
            }
            else if (sname == L"tile")     scope_ = ScopeFilter::Tile;
            else if (sname == L"clip")     scope_ = ScopeFilter::Clip;
            else if (sname == L"procs") {
                scope_ = ScopeFilter::Procs;
                start_async_procs();
            } else if (sname == L"ports") {
                scope_ = ScopeFilter::Ports;
                start_async_ports();
            } else if (sname == L"services") {
                scope_ = ScopeFilter::Services;
                start_async_services();
            } else if (sname == L"files") {
                if (!everything_active()) { nav_stack_.pop_back(); return; }
                scope_ = ScopeFilter::Files;
            }
            query_.clear();
            selected_ = 0;
            scroll_top_ = 0;
            rebuild_matches();
            sync_view();
            return;
        }
        if (item->target.rfind(L"fire:menu:", 0) == 0) {
            try {
                int idx = std::stoi(item->target.substr(10));
                if (idx >= 0 && idx < static_cast<int>(config_.custom_menus.size())) {
                    nav_stack_.push_back({ scope_, active_menu_idx_, query_, selected_, scroll_top_ });
                    active_menu_idx_ = idx;
                    query_.clear();
                    selected_ = 0;
                    scroll_top_ = 0;
                    rebuild_matches();
                    sync_view();
                }
            } catch (...) {}
            return;
        }
    }

    // Window Tiling commands act on the previously focused window
    if (item->target.rfind(L"tile:", 0) == 0) {
        std::wstring mode = item->target;
        hide_popup();
        tile_window(prev_fg_hwnd_, mode);
        return;
    }

    // Confirm destructive actions (Restart, Shut Down, Sign Out, Empty Recycle Bin, Kill Process/Port, Service)
    bool needs_confirm = (item->kind == SourceKind::Proc) ||
                         (item->kind == SourceKind::Port) ||
                         (item->kind == SourceKind::Service) ||
                         (item->target == L"sys:restart") ||
                         (item->target == L"sys:shutdown") ||
                         (item->target == L"sys:signout") ||
                         (item->target == L"sys:emptybin");
    if (needs_confirm) {
        pending_confirm_item_ = *item;
        pending_confirm_ctrl_ = ctrl_mod;
        confirm_dialog_.open = true;
        confirm_dialog_.title = L" CONFIRM ";
        confirm_dialog_.message = (item->kind == SourceKind::Proc)
            ? (L"Terminate " + item->target + L"?")
            : (L"Run \"" + item->title + L"\"?");
        confirm_dialog_.ok_label = L" Yes ";
        confirm_dialog_.cancel_label = L" No ";
        confirm_dialog_.focused_btn = 1; // default safely to No
        sync_view();
        return;
    }

    execute_confirmed_item(*item, ctrl_mod);
}

void LauncherWindow::execute_confirmed_item(const Item& item, bool ctrl_mod) {
    if (item.kind == SourceKind::Shell && !item.target.empty()) {
        record_shell_history(item.target);
    } else if (item.kind == SourceKind::Calc && !item.target.empty()) {
        std::wstring expr = (active_mode_ == ActiveMode::Calc && !query_.empty()) ? query_ : item.subtitle;
        while (!expr.empty() && expr[0] == L' ') expr.erase(expr.begin());
        if (!expr.empty()) record_calc_history(expr, item.target);
    }

    if (item.kind != SourceKind::Calc && item.kind != SourceKind::Window &&
        item.kind != SourceKind::Clip && item.kind != SourceKind::Proc &&
        item.kind != SourceKind::Web && item.kind != SourceKind::Shell &&
        item.target.rfind(L"fire:", 0) != 0) {
        std::wstring hkey = item_history_key(item);
        history_.record_launch(hkey);
        int new_frec = history_.compute_frecency(hkey);
        int64_t new_ts = history_.get_last_used(hkey);
        for (auto& si : static_items_) {
            if (si.target == item.target && si.args == item.args) {
                si.frecency = new_frec;
                si.last_used = new_ts;
                break;
            }
        }
    }

    // Parameterized command substitution ({1} replaced by arguments after first space in query)
    Item exec_copy = item;
    size_t ph1 = exec_copy.args.find(L"{1}");
    if (ph1 != std::wstring::npos) {
        size_t sp_arg = query_.find(L' ');
        std::wstring user_arg = (sp_arg != std::wstring::npos && sp_arg + 1 < query_.size())
            ? query_.substr(sp_arg + 1) : L"";
        exec_copy.args.replace(ph1, 3, user_arg);
    }

    // Hide Fire IMMEDIATELY (0ms) before handing off external OS launches (ShellExecuteW can take 200-500ms)
    bool is_internal = (exec_copy.target.rfind(L"fire:", 0) == 0) ||
                       (exec_copy.target.rfind(L"sys:", 0) == 0) ||
                       (exec_copy.kind == SourceKind::Audio) ||
                       (exec_copy.kind == SourceKind::Proc) ||
                       (exec_copy.kind == SourceKind::Port) ||
                       (exec_copy.kind == SourceKind::Window) ||
                       (exec_copy.kind == SourceKind::Calc) ||
                       (exec_copy.kind == SourceKind::Clip) ||
                       (exec_copy.kind == SourceKind::Snippet) ||
                       (exec_copy.kind == SourceKind::Transform);

    if (!is_internal) {
        hide_popup();
        int vstep = config_.volume_step;
        std::thread([it = std::move(exec_copy), ctrl_mod, vstep]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            execute_item(it, ctrl_mod, vstep);
            CoUninitialize();
        }).detach();
        return;
    }

    bool direct_paste = ctrl_mod && (exec_copy.kind == SourceKind::Clip ||
                                     exec_copy.kind == SourceKind::Snippet ||
                                     exec_copy.kind == SourceKind::Transform);
    SpecialAction act = execute_item(exec_copy, ctrl_mod, config_.volume_step);
    switch (act) {
        case SpecialAction::KeepOpen:
            last_status_item_ = nullptr; // force fresh volume/mic/autostart read
            if (exec_copy.kind == SourceKind::Audio) {
                audio_items_ = enumerate_audio_outputs();
                rebuild_matches();
            }
            sync_view();
            break;
        case SpecialAction::RefreshProcs:
            start_async_procs();
            if (exec_copy.kind == SourceKind::Port) start_async_ports();
            sync_view();
            break;
        case SpecialAction::OpenConfig:   open_config(); break;
        case SpecialAction::Reload:       reload_all(); break;
        case SpecialAction::Exit:         PostQuitMessage(0); break;
        case SpecialAction::None:
            hide_popup();
            if (direct_paste) send_ctrl_v();
            break;
    }
}

void LauncherWindow::on_char(wchar_t ch) {
    if (confirm_dialog_.open) return;
    if (ch < 32 || ch == 127) return;
    query_.push_back(ch);
    trigger_everything_if_needed();
    rebuild_matches();
    sync_view();
}

void LauncherWindow::on_keydown(WPARAM vk, bool is_syskey, bool is_repeat) {
    // Handle active Far-style confirmation dialog first
    if (confirm_dialog_.open) {
        if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_TAB) {
            confirm_dialog_.focused_btn ^= 1;
            sync_view();
        } else if (vk == 'Y') {
            confirm_dialog_.open = false;
            Item it = pending_confirm_item_;
            bool cm = pending_confirm_ctrl_;
            execute_confirmed_item(it, cm);
        } else if (vk == 'N' || vk == VK_ESCAPE) {
            confirm_dialog_.open = false;
            sync_view();
        } else if (vk == VK_RETURN) {
            bool ok = (confirm_dialog_.focused_btn == 0);
            confirm_dialog_.open = false;
            if (ok) {
                Item it = pending_confirm_item_;
                bool cm = pending_confirm_ctrl_;
                execute_confirmed_item(it, cm);
            } else {
                sync_view();
            }
        }
        return;
    }

    bool ralt = (GetAsyncKeyState(VK_RMENU) & 0x8000) != 0;
    bool ctrl = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) && !ralt;
    bool alt  = is_syskey ||
                ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) ||
                ((GetKeyState(VK_MENU) & 0x8000) != 0);

    // Explicit Unique Mode toggles: Alt+? (Shell), Alt+= (Calc), Alt+\ (Path)
    if (alt && (vk == VK_OEM_2 || vk == VK_OEM_PLUS || vk == VK_OEM_5)) {
        ActiveMode target_mode = (vk == VK_OEM_2) ? ActiveMode::Shell
                               : ((vk == VK_OEM_PLUS) ? ActiveMode::Calc : ActiveMode::Path);
        active_mode_ = (active_mode_ == target_mode) ? ActiveMode::None : target_mode;
        action_mode_ = false;
        query_.clear();
        selected_ = 0;
        scroll_top_ = 0;
        trigger_everything_if_needed();
        rebuild_matches();
        sync_view();
        return;
    }

    if (alt && vk >= '1' && vk <= '9') {
        int idx = scroll_top_ + static_cast<int>(vk - '1');
        if (idx >= 0 && idx < static_cast<int>(matches_.size())) {
            selected_ = idx;
            run_selected(ctrl);
        }
        return;
    }

    if (alt && vk >= 'A' && vk <= 'Z') {
        wchar_t target_hk = static_cast<wchar_t>(towlower(static_cast<wchar_t>(vk)));
        for (size_t i = 0; i < matches_.size(); ++i) {
            if (matches_[i].item && matches_[i].item->hotkey == target_hk) {
                selected_ = static_cast<int>(i);
                run_selected(ctrl);
                return;
            }
        }
        auto try_run_list = [&](const std::vector<Item>& list) -> bool {
            for (const auto& item : list) {
                if (item.hotkey == target_hk) {
                    execute_confirmed_item(item, ctrl);
                    return true;
                }
            }
            return false;
        };
        if (active_menu_idx_ >= 0 && active_menu_idx_ < static_cast<int>(config_.custom_menus.size())) {
            if (try_run_list(config_.custom_menus[active_menu_idx_].items)) return;
        }
        if (try_run_list(static_items_)) return;
    }

    switch (vk) {
        case VK_ESCAPE:
            if (!query_.empty()) {
                query_.clear();
                trigger_everything_if_needed();
                rebuild_matches();
                sync_view();
            } else if (action_mode_) {
                close_quick_actions();
            } else if (active_mode_ != ActiveMode::None) {
                active_mode_ = ActiveMode::None;
                selected_ = 0;
                scroll_top_ = 0;
                rebuild_matches();
                sync_view();
            } else if (!nav_stack_.empty()) {
                pop_nav_state();
            } else if (active_menu_idx_ >= 0 || scope_ != ScopeFilter::Recent) {
                active_menu_idx_ = -1;
                scope_ = ScopeFilter::Recent;
                selected_ = 0;
                scroll_top_ = 0;
                rebuild_matches();
                sync_view();
            } else {
                hide_popup();
            }
            return;

        case VK_RETURN:
            run_selected(ctrl);
            return;

        case VK_DOWN:
            if (!matches_.empty()) {
                int last = static_cast<int>(matches_.size()) - 1;
                if (selected_ < last) ++selected_;
                else if (!is_repeat) selected_ = 0;
                if (selected_ < scroll_top_) scroll_top_ = selected_;
                if (selected_ >= scroll_top_ + config_.max_visible) {
                    scroll_top_ = selected_ - config_.max_visible + 1;
                }
                sync_view();
            }
            return;

        case VK_UP:
            if (!matches_.empty()) {
                int last = static_cast<int>(matches_.size()) - 1;
                if (selected_ > 0) --selected_;
                else if (!is_repeat) selected_ = last;
                if (selected_ < scroll_top_) scroll_top_ = selected_;
                if (selected_ >= scroll_top_ + config_.max_visible) {
                    scroll_top_ = selected_ - config_.max_visible + 1;
                }
                sync_view();
            }
            return;

        case VK_NEXT:
            if (!matches_.empty()) {
                selected_ = std::min(static_cast<int>(matches_.size()) - 1, selected_ + config_.max_visible);
                if (selected_ >= scroll_top_ + config_.max_visible) {
                    scroll_top_ = selected_ - config_.max_visible + 1;
                }
                sync_view();
            }
            return;

        case VK_PRIOR:
            if (!matches_.empty()) {
                selected_ = std::max(0, selected_ - config_.max_visible);
                if (selected_ < scroll_top_) scroll_top_ = selected_;
                sync_view();
            }
            return;

        case VK_LEFT:
        case VK_RIGHT: {
            if (active_mode_ != ActiveMode::None) return;
            bool prev = (vk == VK_LEFT);
            nav_stack_.clear();
            active_menu_idx_ = -1;
            action_mode_ = false;
            int count = visible_tab_count();
            int cur = static_cast<int>(scope_);
            if (cur < 0 || cur >= count) cur = 0;
            int next = prev ? ((cur - 1 + count) % count) : ((cur + 1) % count);
            scope_ = static_cast<ScopeFilter>(next);
            if (scope_ == ScopeFilter::Procs) start_async_procs();
            selected_ = 0;
            scroll_top_ = 0;
            trigger_everything_if_needed();
            rebuild_matches();
            sync_view();
            return;
        }

        case VK_TAB: {
            if (!matches_.empty() && selected_ >= 0 && selected_ < static_cast<int>(matches_.size())) {
                const Item* sel = matches_[selected_].item;
                if (sel) {
                    if (sel->target == L"fire:prompt_timer") {
                        query_ = L"fire:timer ";
                    } else if (sel->target == L"fire:prompt_note") {
                        query_ = L"fire:note ";
                    } else if (active_mode_ == ActiveMode::Path) {
                        query_ = sel->target;
                        if ((sel->is_folder || sel->keywords.find(L"drive") != std::wstring::npos) &&
                            !query_.empty() && query_.back() != L'\\') {
                            query_.push_back(L'\\');
                        }
                    } else if (active_mode_ == ActiveMode::Shell && sel->kind == SourceKind::Shell) {
                        query_ = sel->target;
                    } else if (active_mode_ == ActiveMode::Calc && sel->kind == SourceKind::Calc) {
                        query_ = sel->subtitle;
                    } else if (sel->args.find(L"{1}") != std::wstring::npos) {
                        query_ = sel->title + L" ";
                    } else {
                        std::wstring s = sel->title;
                        // Strip trailing Far-style " »" submenu marker if present
                        if (s.size() >= 2 && s.back() == L'\u00BB') {
                            s.pop_back();
                            while (!s.empty() && s.back() == L' ') s.pop_back();
                        }
                        query_ = std::move(s);
                    }
                    trigger_everything_if_needed();
                    rebuild_matches();
                    sync_view();
                }
            }
            return;
        }

        case VK_F1: case VK_F2: case VK_F3: case VK_F4: case VK_F5:
        case VK_F6: case VK_F7: case VK_F8: case VK_F9: case VK_F10: {
            if (active_mode_ != ActiveMode::None) return;
            int idx = (vk == VK_F10) ? 0 : static_cast<int>(vk - VK_F1 + 1);
            if (idx >= 0 && idx < visible_tab_count()) {
                nav_stack_.clear();
                active_menu_idx_ = -1;
                action_mode_ = false;
                scope_ = static_cast<ScopeFilter>(idx);
                if (scope_ == ScopeFilter::Procs) start_async_procs();
                selected_ = 0;
                scroll_top_ = 0;
                rebuild_matches();
                trigger_everything_if_needed();
                sync_view();
            }
            return;
        }

        case VK_F11: reload_all(); return;
        case VK_F12:
            if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) open_config();
            else open_settings_dialog();
            return;

        case VK_BACK:
            if (!query_.empty()) {
                if (ctrl) {
                    while (!query_.empty() && query_.back() == L' ') query_.pop_back();
                    while (!query_.empty() && query_.back() != L' ') query_.pop_back();
                } else {
                    query_.pop_back();
                }
                trigger_everything_if_needed();
                rebuild_matches();
                sync_view();
            } else if (action_mode_) {
                close_quick_actions();
            } else if (active_mode_ != ActiveMode::None) {
                active_mode_ = ActiveMode::None;
                selected_ = 0;
                scroll_top_ = 0;
                rebuild_matches();
                sync_view();
            } else if (!nav_stack_.empty()) {
                pop_nav_state();
            } else if (active_menu_idx_ >= 0 || scope_ != ScopeFilter::Recent) {
                active_menu_idx_ = -1;
                scope_ = ScopeFilter::Recent;
                selected_ = 0;
                scroll_top_ = 0;
                rebuild_matches();
                sync_view();
            }
            return;

        default:
            if (ctrl && vk == 'U') {
                query_.clear();
                trigger_everything_if_needed();
                rebuild_matches();
                sync_view();
            } else if (ctrl && vk == 'F' && scope_ == ScopeFilter::Files && everything_active()) {
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                everything_filter_idx_ = shift
                    ? ((everything_filter_idx_ - 1 + kEverythingFilterCount) % kEverythingFilterCount)
                    : ((everything_filter_idx_ + 1) % kEverythingFilterCount);
                everything_items_.clear();
                everything_query_.clear();
                pending_everything_query_.clear();
                everything_total_ = 0;
                trigger_everything_if_needed();
                rebuild_matches();
                sync_view();
            } else if (ctrl && vk == 'O' && scope_ == ScopeFilter::Files && everything_active()) {
                std::wstring ev_q = query_.empty()
                    ? std::wstring(kEverythingFilters[everything_filter_idx_].prefix)
                    : build_everything_query(query_, everything_filter_idx_);
                hide_popup();
                open_everything_window(ev_q);
            } else if (ctrl && vk == VK_OEM_COMMA) {
                open_settings_dialog();
            } else if (ctrl && vk == 'H') {
                config_.show_hotkeys = !config_.show_hotkeys;
                sync_view();
            } else if (ctrl && vk == 'I') {
                config_.show_sysinfo = !config_.show_sysinfo;
                if (config_.show_sysinfo) {
                    sysinfo_.refresh_disks();
                    refresh_sysinfo();
                    SetTimer(hwnd(), kTimerSysInfo, 1000, nullptr);
                } else {
                    KillTimer(hwnd(), kTimerSysInfo);
                }
                sync_view();
            } else if (ctrl && vk == 'K') {
                if (action_mode_) close_quick_actions();
                else open_quick_actions();
            } else if (ctrl && vk == 'N') {
                on_keydown(VK_DOWN, false, is_repeat);
            } else if (ctrl && vk == 'P') {
                on_keydown(VK_UP, false, is_repeat);
            } else if ((ctrl && vk == 'V') ||
                       (vk == VK_INSERT && ((GetKeyState(VK_SHIFT) & 0x8000) != 0))) {
                bool append = ctrl && vk == 'V' && ((GetKeyState(VK_SHIFT) & 0x8000) != 0);
                if (OpenClipboard(hwnd())) {
                    std::wstring pasted;
                    HANDLE h = GetClipboardData(CF_UNICODETEXT);
                    if (h) {
                        const wchar_t* txt = static_cast<const wchar_t*>(GlobalLock(h));
                        if (txt) {
                            for (const wchar_t* p = txt; *p && pasted.size() < 512; ++p) {
                                if (*p == L'\r' || *p == L'\n' || *p == L'\t') {
                                    if (!pasted.empty() && pasted.back() != L' ') pasted.push_back(L' ');
                                } else {
                                    pasted.push_back(*p);
                                }
                            }
                            GlobalUnlock(h);
                        }
                    }
                    CloseClipboard();
                    while (!pasted.empty() && iswspace(pasted.front())) pasted.erase(pasted.begin());
                    while (!pasted.empty() && iswspace(pasted.back())) pasted.pop_back();
                    if (!pasted.empty()) {
                        if (append) query_ += pasted;
                        else query_ = std::move(pasted);
                        trigger_everything_if_needed();
                        rebuild_matches();
                        sync_view();
                    }
                }
            }
            return;
    }
}

bool LauncherWindow::on_window_message(UINT msg, WPARAM wp, LPARAM lp, LRESULT& out) {
    switch (msg) {
        case WM_HOTKEY:
            if (wp == kHotkeyId) toggle_popup();
            out = 0;
            return true;

        case WM_CLIPBOARDUPDATE:
            capture_clipboard_text();
            out = 0;
            return true;

        case kMsgShowPopup:
            show_popup();
            out = 0;
            return true;

        case kMsgIndexReady: {
            std::vector<Item> fresh;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                if (static_cast<uint64_t>(wp) != index_gen_) { out = 0; return true; }
                fresh = std::move(pending_static_items_);
            }
            indexing_ = false;
            history_.apply_to_items(fresh);
            for (auto& it : fresh) it.rating_bonus = compute_rating_bonus(config_, it);
            static_items_ = std::move(fresh);
            start_prewarm_recent_icons();
            if (is_visible()) {
                rebuild_matches();
                sync_view();
            }
            out = 0;
            return true;
        }

        case kMsgProcsReady: {
            std::vector<Item> fresh;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                if (static_cast<uint64_t>(wp) != proc_gen_) { out = 0; return true; }
                fresh = std::move(pending_proc_items_);
            }
            procs_loading_ = false;
            proc_items_ = std::move(fresh);
            if (is_visible()) {
                rebuild_matches();
                sync_view();
            }
            out = 0;
            return true;
        }

        case kMsgPortsReady: {
            std::vector<Item> fresh;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                if (static_cast<uint64_t>(wp) != port_gen_) { out = 0; return true; }
                fresh = std::move(pending_port_items_);
            }
            ports_loading_ = false;
            port_items_ = std::move(fresh);
            if (is_visible()) {
                rebuild_matches();
                sync_view();
            }
            out = 0;
            return true;
        }

        case kMsgServicesReady: {
            std::vector<Item> fresh;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                if (static_cast<uint64_t>(wp) != service_gen_) { out = 0; return true; }
                fresh = std::move(pending_service_items_);
            }
            services_loading_ = false;
            service_items_ = std::move(fresh);
            if (is_visible()) {
                rebuild_matches();
                sync_view();
            }
            out = 0;
            return true;
        }

        case kMsgPathReady: {
            std::vector<Item> fresh;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                if (static_cast<uint64_t>(wp) != path_gen_) { out = 0; return true; }
                fresh = std::move(pending_path_items_);
            }
            path_items_ = std::move(fresh);
            if (is_visible() && active_mode_ == ActiveMode::Path && is_live_path_query(query_)) {
                rebuild_matches();
                sync_view();
            }
            out = 0;
            return true;
        }

        case kMsgIconReady: {
            std::wstring p;
            farui::IconPixels px;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                if (static_cast<uint64_t>(wp) != icon_gen_) { out = 0; return true; }
                p = std::move(ready_icon_path_);
                px = std::move(ready_icon_pixels_);
            }
            if (icon_cache_.size() >= 256) icon_cache_.clear();
            uint64_t id = ++next_icon_id_;
            auto [it, _] = icon_cache_.insert_or_assign(p, CachedIcon{id, std::move(px)});
            if (is_visible() && !matches_.empty() && selected_ >= 0 &&
                selected_ < static_cast<int>(matches_.size()) && matches_[selected_].item) {
                if (icon_key_for_item(*matches_[selected_].item) == p) {
                    current_icon_ptr_ = &it->second.pixels;
                    current_icon_id_ = it->second.id;
                    sync_view();
                }
            }
            out = 0;
            return true;
        }

        case kMsgIconsPrewarmed: {
            std::vector<std::pair<std::wstring, farui::IconPixels>> loaded;
            {
                std::lock_guard<std::mutex> lock(async_mtx_);
                loaded = std::move(ready_prewarm_icons_);
            }
            for (auto& [k, px] : loaded) {
                if (icon_cache_.size() >= 256) break;
                if (!icon_cache_.contains(k)) {
                    icon_cache_.emplace(std::move(k), CachedIcon{++next_icon_id_, std::move(px)});
                }
            }
            if (is_visible() && !current_icon_ptr_ && !matches_.empty() &&
                selected_ >= 0 && selected_ < static_cast<int>(matches_.size()) &&
                matches_[selected_].item) {
                auto it = icon_cache_.find(icon_key_for_item(*matches_[selected_].item));
                if (it != icon_cache_.end()) {
                    current_icon_ptr_ = &it->second.pixels;
                    current_icon_id_ = it->second.id;
                    sync_view();
                }
            }
            out = 0;
            return true;
        }

        case kMsgTray:
            if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) toggle_popup();
            else if (LOWORD(lp) == WM_RBUTTONUP) show_tray_menu();
            out = 0;
            return true;

        case WM_TIMER:
            if (wp == kTimerEverything) {
                KillTimer(hwnd(), kTimerEverything);
                std::wstring q = query_;
                ScopeFilter pfx_scope = scope_;
                size_t tp_len = config_.enable_tab_prefixes ? match_tab_prefix(q, true, pfx_scope) : 0;
                bool is_ev_prefix = (tp_len > 0 && pfx_scope == ScopeFilter::Files);
                if (is_ev_prefix) q = q.substr(tp_len);
                if (!q.empty()) {
                    std::wstring full_q = build_everything_query(q, is_ev_prefix ? 0 : everything_filter_idx_);
                    pending_everything_query_ = full_q;
                    query_everything_async(hwnd(), full_q, config_.everything_max);
                }
                out = 0;
                return true;
            }
            if (wp == kTimerPathBrowse) {
                KillTimer(hwnd(), kTimerPathBrowse);
                if (active_mode_ == ActiveMode::Path && is_live_path_query(query_)) {
                    start_async_path(query_);
                }
                out = 0;
                return true;
            }
            if (wp == kTimerSysInfo) {
                if (is_visible() && config_.show_sysinfo) {
                    refresh_sysinfo();
                    win_.update_view(build_view_model());
                    win_.invalidate_sysinfo();
                }
                out = 0;
                return true;
            }
            if (wp == kTimerIconDebounce) {
                KillTimer(hwnd(), kTimerIconDebounce);
                if (is_visible() && !pending_icon_path_.empty()) {
                    start_async_icon(pending_icon_path_);
                }
                out = 0;
                return true;
            }
            if (wp == kTimerCountdown) {
                KillTimer(hwnd(), kTimerCountdown);
                timer_end_sec_ = 0;
                std::wstring msg = L"Timer finished: " + timer_label_;
                MessageBeep(MB_ICONINFORMATION);
                MessageBoxW(nullptr, msg.c_str(), L"Fire Timer", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
                out = 0;
                return true;
            }
            return false;

        case WM_COPYDATA: {
            const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (cds && cds->dwData == kEverythingReplyId) {
                ScopeFilter pfx_scope = scope_;
                if (config_.enable_tab_prefixes) match_tab_prefix(query_, true, pfx_scope);
                bool in_ev = everything_active() && (pfx_scope == ScopeFilter::Files);
                if (in_ev && !query_.empty() && !pending_everything_query_.empty()) {
                    everything_items_ = parse_everything_reply(cds, config_, &everything_total_);
                    everything_query_ = pending_everything_query_;
                    rebuild_matches();
                    sync_view();
                }
                out = TRUE;
                return true;
            }
            return false;
        }
    }
    return false;
}

} // namespace fire

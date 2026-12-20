#include "config.h"

#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <fstream>
#include <sstream>

namespace fire {

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), len, nullptr, nullptr);
    return out;
}

static std::wstring trim(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

static std::wstring to_lower(const std::wstring& s) {
    std::wstring r = s;
    for (auto& ch : r) ch = static_cast<wchar_t>(towlower(ch));
    return r;
}

static uint32_t parse_hex_color(const std::wstring& val, uint32_t fallback) {
    std::wstring s = trim(val);
    if (!s.empty() && s[0] == L'#') s.erase(s.begin());
    if (s.size() != 6) return fallback;
    try {
        return static_cast<uint32_t>(std::stoul(s, nullptr, 16));
    } catch (...) {
        return fallback;
    }
}

static bool parse_bool(const std::wstring& val, bool fallback) {
    auto v = to_lower(trim(val));
    if (v == L"true" || v == L"1" || v == L"yes" || v == L"on") return true;
    if (v == L"false" || v == L"0" || v == L"no" || v == L"off") return false;
    return fallback;
}

static void parse_hotkey(const std::wstring& val, uint32_t& mods, uint32_t& vk) {
    uint32_t m = 0;
    uint32_t k = 0;
    std::wstringstream ss(val);
    std::wstring tok;
    while (std::getline(ss, tok, L'+')) {
        auto t = to_lower(trim(tok));
        if (t == L"alt") m |= MOD_ALT;
        else if (t == L"ctrl" || t == L"control") m |= MOD_CONTROL;
        else if (t == L"shift") m |= MOD_SHIFT;
        else if (t == L"win" || t == L"super") m |= MOD_WIN;
        else if (t == L"space") k = VK_SPACE;
        else if (t == L"tab") k = VK_TAB;
        else if (t == L"enter" || t == L"return") k = VK_RETURN;
        else if (t == L"escape" || t == L"esc") k = VK_ESCAPE;
        else if (t == L"`" || t == L"tilde" || t == L"grave") k = VK_OEM_3;
        else if (t == L"insert" || t == L"ins") k = VK_INSERT;
        else if (t == L"delete" || t == L"del") k = VK_DELETE;
        else if (t == L"home") k = VK_HOME;
        else if (t == L"end") k = VK_END;
        else if (t == L"pgup" || t == L"pageup") k = VK_PRIOR;
        else if (t == L"pgdn" || t == L"pagedown") k = VK_NEXT;
        else if (t == L"pause") k = VK_PAUSE;
        else if (t.size() == 1 && iswalnum(t[0])) k = static_cast<uint32_t>(towupper(t[0]));
        else if (t.size() >= 2 && t[0] == L'f') {
            try {
                int fn = std::stoi(t.substr(1));
                if (fn >= 1 && fn <= 24) k = VK_F1 + (fn - 1);
            } catch (...) {}
        }
    }
    if (k != 0) {
        mods = m;
        vk = k;
    }
}

std::wstring format_hotkey(uint32_t mods, uint32_t vk) {
    std::wstring key;
    if (vk == VK_SPACE) key = L"Space";
    else if (vk == VK_TAB) key = L"Tab";
    else if (vk == VK_RETURN) key = L"Enter";
    else if (vk == VK_ESCAPE) key = L"Esc";
    else if (vk == VK_OEM_3) key = L"`";
    else if (vk == VK_INSERT) key = L"Insert";
    else if (vk == VK_DELETE) key = L"Delete";
    else if (vk == VK_HOME) key = L"Home";
    else if (vk == VK_END) key = L"End";
    else if (vk == VK_PRIOR) key = L"PgUp";
    else if (vk == VK_NEXT) key = L"PgDn";
    else if (vk == VK_PAUSE) key = L"Pause";
    else if (vk >= '0' && vk <= '9') key.push_back(static_cast<wchar_t>(vk));
    else if (vk >= 'A' && vk <= 'Z') key.push_back(static_cast<wchar_t>(vk));
    else if (vk >= VK_F1 && vk <= VK_F24) key = L"F" + std::to_wstring(vk - VK_F1 + 1);
    else return L"";

    std::wstring out;
    if (mods & MOD_CONTROL) out += L"Ctrl+";
    if (mods & MOD_ALT)     out += L"Alt+";
    if (mods & MOD_SHIFT)   out += L"Shift+";
    if (mods & MOD_WIN)     out += L"Win+";
    out += key;
    return out;
}

// Splits a command string into executable target + arguments (handles quoted paths).
static void split_command_and_args(const std::wstring& cmdline, std::wstring& target, std::wstring& args) {
    std::wstring s = trim(cmdline);
    if (s.empty()) return;
    if (s[0] == L'"') {
        size_t close = s.find(L'"', 1);
        if (close != std::wstring::npos) {
            target = s.substr(1, close - 1);
            args = trim(s.substr(close + 1));
            return;
        }
    }
    size_t sp = s.find(L' ');
    if (sp == std::wstring::npos) {
        target = s;
        args.clear();
    } else {
        target = s.substr(0, sp);
        args = trim(s.substr(sp + 1));
    }
}

std::wstring get_config_path() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path = path.substr(0, slash + 1);
    }
    return path + L"fire.ini";
}

AppConfig load_config(const std::wstring& path) {
    AppConfig cfg;

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return cfg;
    }

    std::string raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // Strip UTF-8 BOM if present
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF) {
        raw.erase(0, 3);
    }

    std::wstring content = utf8_to_wide(raw);
    std::wstringstream ss(content);
    std::wstring line;
    std::wstring section;
    std::wstring section_raw;
    int          active_menu_idx = -1;

    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::wstring t = trim(line);
        if (t.empty() || t[0] == L'#' || t[0] == L';') continue;

        if (t.front() == L'[' && t.back() == L']') {
            section_raw = trim(t.substr(1, t.size() - 2));
            section = to_lower(section_raw);
            active_menu_idx = -1;
            if (section.rfind(L"menu:", 0) == 0 && section_raw.size() > 5) {
                CustomMenu m;
                m.name = trim(section_raw.substr(5));
                if (!m.name.empty()) {
                    active_menu_idx = static_cast<int>(cfg.custom_menus.size());
                    cfg.custom_menus.push_back(std::move(m));
                }
            }
            continue;
        }

        if (section == L"exclude") {
            cfg.exclude_patterns.push_back(t);
            continue;
        }

        if (section == L"folders") {
            // Supports: C:\tools   OR   C:\tools | *.exe;*.bat;*.ps1 | depth=2
            FolderRule rule;
            std::wstringstream fs_ss(t);
            std::wstring seg;
            int part_idx = 0;
            while (std::getline(fs_ss, seg, L'|')) {
                seg = trim(seg);
                if (part_idx == 0) {
                    rule.path = seg;
                } else if (!seg.empty()) {
                    std::wstring lseg = to_lower(seg);
                    if (lseg.rfind(L"depth=", 0) == 0) {
                        try { rule.max_depth = std::clamp(std::stoi(lseg.substr(6)), 0, 16); } catch (...) {}
                    } else {
                        std::wstringstream es(lseg);
                        std::wstring tok;
                        while (std::getline(es, tok, L';')) {
                            tok = trim(tok);
                            if (tok.empty()) continue;
                            if (tok.size() >= 2 && tok[0] == L'*' && tok[1] == L'.') tok = tok.substr(1);
                            else if (tok[0] != L'.') tok.insert(tok.begin(), L'.');
                            rule.extensions.push_back(std::move(tok));
                        }
                    }
                }
                ++part_idx;
            }
            if (!rule.path.empty()) {
                cfg.tool_folders.push_back(rule.path);
                cfg.folder_rules.push_back(std::move(rule));
            }
            continue;
        }

        if (section == L"repos") {
            // Supports: C:\repos   OR   C:\repos | depth=2
            RepoRule rule;
            std::wstringstream rs(t);
            std::wstring seg;
            int part_idx = 0;
            while (std::getline(rs, seg, L'|')) {
                seg = trim(seg);
                if (part_idx == 0) {
                    rule.path = seg;
                } else if (!seg.empty()) {
                    std::wstring lseg = to_lower(seg);
                    if (lseg.rfind(L"depth=", 0) == 0) {
                        try { rule.max_depth = std::clamp(std::stoi(lseg.substr(6)), 0, 8); } catch (...) {}
                    }
                }
                ++part_idx;
            }
            if (!rule.path.empty()) {
                cfg.repo_rules.push_back(std::move(rule));
            }
            continue;
        }

        if (section == L"paths") {
            // Format: C:\Projects   OR   Label = C:\Projects
            Item it;
            size_t eqp = t.find(L'=');
            if (eqp != std::wstring::npos) {
                it.title = trim(t.substr(0, eqp));
                it.target = trim(t.substr(eqp + 1));
            } else {
                it.target = t;
                size_t sl = t.find_last_of(L"\\/");
                it.title = (sl != std::wstring::npos && sl + 1 < t.size()) ? t.substr(sl + 1) : t;
            }
            if (!it.target.empty()) {
                it.workdir = it.target;
                it.subtitle = it.target;
                it.keywords = L"path fav folder " + it.target;
                it.kind = SourceKind::File;
                it.is_folder = true;
                cfg.favorite_paths.push_back(std::move(it));
            }
            continue;
        }

        size_t eq = t.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = trim(t.substr(0, eq));
        std::wstring val = trim(t.substr(eq + 1));

        if (section == L"general") {
            auto lk = to_lower(key);
            if (lk == L"font") cfg.font_name = val;
            else if (lk == L"font_size") {
                try { cfg.font_size = std::clamp(std::stof(val), static_cast<float>(kMinFontSize), static_cast<float>(kMaxFontSize)); } catch (...) {}
            } else if (lk == L"width") {
                try { cfg.width = std::clamp(std::stoi(val), 420, 1600); } catch (...) {}
            } else if (lk == L"max_visible") {
                try { cfg.max_visible = std::clamp(std::stoi(val), 5, 30); } catch (...) {}
            } else if (lk == L"detail_col") {
                try { cfg.detail_col = std::clamp(std::stoi(val), 100, 600); } catch (...) {}
            } else if (lk == L"hotkey") {
                parse_hotkey(val, cfg.hotkey_mods, cfg.hotkey_vk);
            } else if (lk == L"editor") {
                cfg.editor = val;
            } else if (lk == L"file_manager") {
                cfg.file_manager = val;
            } else if (lk == L"enable_apps") {
                cfg.enable_apps = parse_bool(val, cfg.enable_apps);
            } else if (lk == L"enable_uwp") {
                cfg.enable_uwp = parse_bool(val, cfg.enable_uwp);
            } else if (lk == L"enable_settings") {
                cfg.enable_settings = parse_bool(val, cfg.enable_settings);
            } else if (lk == L"enable_system") {
                cfg.enable_system = parse_bool(val, cfg.enable_system);
            } else if (lk == L"enable_windows") {
                cfg.enable_windows = parse_bool(val, cfg.enable_windows);
            } else if (lk == L"enable_calc") {
                cfg.enable_calc = parse_bool(val, cfg.enable_calc);
            } else if (lk == L"enable_clipboard") {
                cfg.enable_clipboard = parse_bool(val, cfg.enable_clipboard);
            } else if (lk == L"enable_processes") {
                cfg.enable_processes = parse_bool(val, cfg.enable_processes);
            } else if (lk == L"enable_ssh") {
                cfg.enable_ssh = parse_bool(val, cfg.enable_ssh);
            } else if (lk == L"enable_bookmarks") {
                cfg.enable_bookmarks = parse_bool(val, cfg.enable_bookmarks);
            } else if (lk == L"enable_everything") {
                cfg.enable_everything = parse_bool(val, cfg.enable_everything);
            } else if (lk == L"show_hotkeys") {
                cfg.show_hotkeys = parse_bool(val, cfg.show_hotkeys);
            } else if (lk == L"show_sysinfo") {
                cfg.show_sysinfo = parse_bool(val, cfg.show_sysinfo);
            } else if (lk == L"show_selected_icon") {
                cfg.show_selected_icon = parse_bool(val, cfg.show_selected_icon);
            } else if (lk == L"always_on_top") {
                cfg.always_on_top = parse_bool(val, cfg.always_on_top);
            } else if (lk == L"enable_tab_prefixes") {
                cfg.enable_tab_prefixes = parse_bool(val, cfg.enable_tab_prefixes);
            } else if (lk == L"check_updates") {
                cfg.check_updates = parse_bool(val, false);
            } else if (lk == L"everything_max") {
                try { cfg.everything_max = std::clamp(std::stoi(val), 5, 2000); } catch (...) {}
            } else if (lk == L"everything_min_len") {
                try { cfg.everything_min_len = std::clamp(std::stoi(val), 1, 10); } catch (...) {}
            } else if (lk == L"volume_step") {
                try { cfg.volume_step = std::clamp(std::stoi(val), 1, 50); } catch (...) {}
            }
        } else if (section == L"theme") {
            auto lk = to_lower(key);
            if (lk == L"preset") {
                auto p = to_lower(val);
                if (p == L"far-navy" || p == L"navy") {
                    cfg.theme.bg = 0x000048;
                    cfg.theme.input_bg = 0x000060;
                    cfg.theme.border = 0x55FFFF;
                    cfg.theme.title_fg = 0xFFFF55;
                    cfg.theme.sel_bg = 0x008080;
                    cfg.theme.match_fg = 0xFFFF55;
                    cfg.theme.item_dim_fg = 0x80B0C8;
                } else if (p == L"amber" || p == L"crt") {
                    cfg.theme.bg = 0x100800;
                    cfg.theme.input_bg = 0x1A0E00;
                    cfg.theme.border = 0xFFB000;
                    cfg.theme.title_fg = 0xFFD840;
                    cfg.theme.prompt_fg = 0xFFB000;
                    cfg.theme.item_fg = 0xFFC040;
                    cfg.theme.item_dim_fg = 0x996818;
                    cfg.theme.sel_bg = 0x7A4800;
                    cfg.theme.sel_fg = 0xFFF0B0;
                    cfg.theme.match_fg = 0xFFFFFF;
                    cfg.theme.hint_fg = 0xCC8820;
                } else if (p == L"green" || p == L"matrix") {
                    cfg.theme.bg = 0x000B00;
                    cfg.theme.input_bg = 0x001600;
                    cfg.theme.border = 0x33CC33;
                    cfg.theme.title_fg = 0x66FF66;
                    cfg.theme.prompt_fg = 0x66FF66;
                    cfg.theme.item_fg = 0x44DD44;
                    cfg.theme.item_dim_fg = 0x227722;
                    cfg.theme.sel_bg = 0x115511;
                    cfg.theme.sel_fg = 0xCCFFCC;
                    cfg.theme.match_fg = 0xFFFF66;
                    cfg.theme.hint_fg = 0x33AA33;
                }
            }
            else if (lk == L"bg")          cfg.theme.bg          = parse_hex_color(val, cfg.theme.bg);
            else if (lk == L"border") cfg.theme.border      = parse_hex_color(val, cfg.theme.border);
            else if (lk == L"title_fg") cfg.theme.title_fg  = parse_hex_color(val, cfg.theme.title_fg);
            else if (lk == L"input_bg") cfg.theme.input_bg  = parse_hex_color(val, cfg.theme.input_bg);
            else if (lk == L"input_fg") cfg.theme.input_fg  = parse_hex_color(val, cfg.theme.input_fg);
            else if (lk == L"prompt_fg") cfg.theme.prompt_fg = parse_hex_color(val, cfg.theme.prompt_fg);
            else if (lk == L"item_fg")  cfg.theme.item_fg   = parse_hex_color(val, cfg.theme.item_fg);
            else if (lk == L"item_dim_fg") cfg.theme.item_dim_fg = parse_hex_color(val, cfg.theme.item_dim_fg);
            else if (lk == L"sel_bg")   cfg.theme.sel_bg    = parse_hex_color(val, cfg.theme.sel_bg);
            else if (lk == L"sel_fg")   cfg.theme.sel_fg    = parse_hex_color(val, cfg.theme.sel_fg);
            else if (lk == L"match_fg") cfg.theme.match_fg  = parse_hex_color(val, cfg.theme.match_fg);
            else if (lk == L"hint_fg")  cfg.theme.hint_fg   = parse_hex_color(val, cfg.theme.hint_fg);
        } else if (section == L"ratings") {
            // Format: glob_pattern = +/-score
            try {
                int delta = std::stoi(val);
                if (!key.empty() && delta != 0) {
                    cfg.rating_rules.push_back(RatingRule{key, delta});
                }
            } catch (...) {}
        } else if (section == L"colors") {
            // Format: [file:|folder:|any:] mask1;mask2 = RRGGBB   (default scope: file:)
            uint32_t rgb = parse_hex_color(val, 0);
            if (!key.empty() && rgb != 0) {
                ColorRule cr;
                cr.rgb = rgb;
                std::wstring mask_list = key;
                std::wstring lk = to_lower(key);
                if (lk.rfind(L"folder:", 0) == 0) {
                    cr.scope = ColorScope::Folder;
                    mask_list = trim(key.substr(7));
                } else if (lk.rfind(L"dir:", 0) == 0) {
                    cr.scope = ColorScope::Folder;
                    mask_list = trim(key.substr(4));
                } else if (lk.rfind(L"file:", 0) == 0) {
                    cr.scope = ColorScope::File;
                    mask_list = trim(key.substr(5));
                } else if (lk.rfind(L"any:", 0) == 0 || lk.rfind(L"all:", 0) == 0) {
                    cr.scope = ColorScope::Any;
                    mask_list = trim(key.substr(4));
                }
                std::wstringstream ms(mask_list);
                std::wstring tok;
                while (std::getline(ms, tok, L';')) {
                    tok = trim(tok);
                    if (!tok.empty()) cr.masks.push_back(std::move(tok));
                }
                if (!cr.masks.empty()) cfg.color_rules.push_back(std::move(cr));
            }
        } else if (section == L"snippets") {
            // Format: Name = text to copy | optional hotkey
            Item item;
            item.title = key;
            item.kind = SourceKind::Snippet;
            size_t bar = val.find(L'|');
            if (bar != std::wstring::npos) {
                item.target = trim(val.substr(0, bar));
                std::wstring hk = trim(val.substr(bar + 1));
                if (!hk.empty()) item.hotkey = static_cast<wchar_t>(towlower(hk[0]));
            } else {
                item.target = val;
            }
            item.subtitle = item.target;
            if (!item.target.empty()) {
                cfg.snippets.push_back(std::move(item));
            }
        } else if (section == L"web") {
            // Format: prefix = Name | https://...{q}
            size_t bar = val.find(L'|');
            if (bar != std::wstring::npos) {
                WebSearchDef ws;
                ws.prefix = to_lower(key);
                ws.name = trim(val.substr(0, bar));
                ws.url_tmpl = trim(val.substr(bar + 1));
                if (!ws.prefix.empty() && !ws.url_tmpl.empty()) {
                    cfg.web_searches.push_back(std::move(ws));
                }
            }
        } else if (section == L"commands" || active_menu_idx >= 0) {
            // Format: Title = command | optional hotkey | optional keywords
            Item item;
            item.title = key;
            item.kind = SourceKind::Custom;

            std::vector<std::wstring> parts;
            std::wstringstream pss(val);
            std::wstring part;
            while (std::getline(pss, part, L'|')) {
                parts.push_back(trim(part));
            }
            if (!parts.empty() && !parts[0].empty()) {
                split_command_and_args(parts[0], item.target, item.args);
                item.subtitle = parts[0];
                if (item.target.rfind(L"sys:", 0) == 0) {
                    item.kind = SourceKind::System;
                }
            }
            if (parts.size() >= 2 && !parts[1].empty()) {
                item.hotkey = static_cast<wchar_t>(towlower(parts[1][0]));
            }
            if (parts.size() >= 3) {
                item.keywords = parts[2];
            }
            if (!item.target.empty()) {
                if (active_menu_idx >= 0) {
                    cfg.custom_menus[active_menu_idx].items.push_back(std::move(item));
                } else {
                    cfg.custom_items.push_back(std::move(item));
                }
            }
        }
    }

    return cfg;
}

bool glob_match_ci(const std::wstring& pattern, const std::wstring& text) {
    size_t p = 0, t = 0;
    size_t star_idx = std::wstring::npos;
    size_t match_idx = 0;

    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == L'?' || towlower(pattern[p]) == towlower(text[t]))) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == L'*') {
            star_idx = p++;
            match_idx = t;
        } else if (star_idx != std::wstring::npos) {
            p = star_idx + 1;
            t = ++match_idx;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == L'*') ++p;
    return p == pattern.size();
}

bool is_excluded(const AppConfig& config, const Item& item) {
    for (const auto& pat : config.exclude_patterns) {
        if (glob_match_ci(pat, item.title) || glob_match_ci(pat, item.target)) {
            return true;
        }
    }
    return false;
}

int compute_rating_bonus(const AppConfig& config, const Item& item) {
    int total = 0;
    for (const auto& rule : config.rating_rules) {
        if (glob_match_ci(rule.pattern, item.title) || glob_match_ci(rule.pattern, item.target)) {
            total += rule.delta;
        }
    }
    return total;
}

uint32_t match_file_color(const AppConfig& config, const Item& item) {
    // 1. User-configured [colors] masks for real files & folders
    bool is_real_file = (item.kind == SourceKind::File) ||
                        (item.kind == SourceKind::Tool &&
                         !item.workdir.empty() &&
                         item.target.rfind(L"shell:", 0) != 0);
    if (is_real_file && !config.color_rules.empty()) {
        std::wstring name;
        std::wstring t = item.target;
        while (t.size() > 3 && (t.back() == L'\\' || t.back() == L'/')) t.pop_back();
        size_t slash = t.find_last_of(L"\\/");
        name = (slash != std::wstring::npos && slash + 1 < t.size())
                   ? t.substr(slash + 1)
                   : item.title;
        while (!name.empty() && (name.back() == L'\\' || name.back() == L'/')) name.pop_back();
        if (!name.empty()) {
            for (const auto& rule : config.color_rules) {
                if (item.is_folder && rule.scope == ColorScope::File) continue;
                if (!item.is_folder && rule.scope == ColorScope::Folder) continue;
                for (const auto& m : rule.masks) {
                    if (glob_match_ci(m, name)) return rule.rgb;
                }
            }
        }
        return 0;
    }

    // 2. Semantic colors for built-in actions, Quick Actions, and Menus
    const auto& tgt = item.target;
    if (tgt == L"sys:restart" || tgt == L"sys:shutdown" || tgt == L"sys:signout" ||
        tgt == L"sys:emptybin" || tgt == L"fire:exit" ||
        tgt == L"act:exclude" || tgt == L"act:exclude_file" || tgt == L"act:demote" ||
        tgt == L"act:delete_file" || tgt == L"act:win_close" || tgt == L"act:proc_restart" ||
        tgt == L"act:clip_del") {
        return 0xFF6666; // Red: destructive / exit / exclude / close / delete
    }
    if (tgt == L"act:admin" || tgt == L"act:cut_file") {
        return 0xFFAA44; // Amber: elevated admin / cut
    }
    if (tgt == L"act:run_console" || tgt == L"act:repo_terminal" || tgt == L"act:repo_remote" ||
        tgt == L"act:git_status" || tgt == L"act:git_pull" || tgt == L"act:git_fetch" ||
        tgt == L"act:git_diff" || tgt == L"act:git_log" || tgt == L"act:git_branches" ||
        tgt.rfind(L"act:git_checkout:", 0) == 0 ||
        tgt == L"act:open_editor" || tgt == L"act:open_fm" || tgt == L"act:open_folder" ||
        tgt == L"act:proc_folder" || tgt == L"act:boost" || tgt == L"act:paste_files" ||
        tgt == L"act:new_folder" || tgt == L"act:hash_file" || tgt == L"act:clip_pin" ||
        tgt == L"act:view_file" ||
        item.kind == SourceKind::Fire) {
        return 0x55FF55; // Bright green: primary / Fire actions
    }
    if (item.kind == SourceKind::Group || (item.kind == SourceKind::Clip && item.pinned)) {
        return 0xFFFF55; // Yellow: <Menu> submenus & pinned clips
    }
    return 0;
}

bool append_ini_entry(const std::wstring& config_path,
                      const std::wstring& section_name,
                      const std::wstring& entry_line) {
    std::vector<std::wstring> lines;
    {
        std::ifstream f(config_path, std::ios::binary);
        if (f.is_open()) {
            std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (raw.size() >= 3 &&
                static_cast<unsigned char>(raw[0]) == 0xEF &&
                static_cast<unsigned char>(raw[1]) == 0xBB &&
                static_cast<unsigned char>(raw[2]) == 0xBF) {
                raw.erase(0, 3);
            }
            std::wstringstream ss(utf8_to_wide(raw));
            std::wstring ln;
            while (std::getline(ss, ln)) {
                if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
                lines.push_back(std::move(ln));
            }
        }
    }

    std::wstring target_sec = to_lower(section_name);
    int sec_start = -1;
    int sec_end = -1;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::wstring t = trim(lines[i]);
        if (t.size() >= 2 && t.front() == L'[' && t.back() == L']') {
            std::wstring name = to_lower(trim(t.substr(1, t.size() - 2)));
            if (sec_start >= 0) {
                sec_end = static_cast<int>(i);
                break;
            }
            if (name == target_sec) {
                sec_start = static_cast<int>(i);
            }
        }
    }

    if (sec_start >= 0) {
        int insert_pos = (sec_end >= 0) ? sec_end : static_cast<int>(lines.size());
        // Insert before trailing blank lines of the section
        while (insert_pos > sec_start + 1 && trim(lines[insert_pos - 1]).empty()) {
            --insert_pos;
        }
        lines.insert(lines.begin() + insert_pos, entry_line);
    } else {
        if (!lines.empty() && !trim(lines.back()).empty()) {
            lines.push_back(L"");
        }
        lines.push_back(L"[" + section_name + L"]");
        lines.push_back(entry_line);
    }

    std::ofstream out(config_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    for (const auto& ln : lines) {
        std::string utf8 = wide_to_utf8(ln + L"\r\n");
        out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    }
    return true;
}

bool set_ini_keys(const std::wstring& config_path,
                  const std::vector<IniUpdate>& updates) {
    if (updates.empty()) return true;

    std::vector<std::wstring> lines;
    {
        std::ifstream f(config_path, std::ios::binary);
        if (f.is_open()) {
            std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (raw.size() >= 3 &&
                static_cast<unsigned char>(raw[0]) == 0xEF &&
                static_cast<unsigned char>(raw[1]) == 0xBB &&
                static_cast<unsigned char>(raw[2]) == 0xBF) {
                raw.erase(0, 3);
            }
            std::wstringstream ss(utf8_to_wide(raw));
            std::wstring ln;
            while (std::getline(ss, ln)) {
                if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
                lines.push_back(std::move(ln));
            }
        }
    }

    for (const auto& u : updates) {
        std::wstring target_sec = to_lower(u.section);
        std::wstring target_key = to_lower(u.key);
        int sec_start = -1;
        int sec_end = -1;
        int found_line = -1;

        for (size_t i = 0; i < lines.size(); ++i) {
            std::wstring t = trim(lines[i]);
            if (t.size() >= 2 && t.front() == L'[' && t.back() == L']') {
                std::wstring name = to_lower(trim(t.substr(1, t.size() - 2)));
                if (sec_start >= 0) {
                    sec_end = static_cast<int>(i);
                    break;
                }
                if (name == target_sec) {
                    sec_start = static_cast<int>(i);
                }
            } else if (sec_start >= 0 && !t.empty() && t[0] != L'#' && t[0] != L';') {
                size_t eq = t.find(L'=');
                if (eq != std::wstring::npos && to_lower(trim(t.substr(0, eq))) == target_key) {
                    found_line = static_cast<int>(i);
                    break;
                }
            }
        }

        std::wstring kv = u.key + L" = " + u.value;
        if (found_line >= 0) {
            lines[found_line] = kv;
        } else if (sec_start >= 0) {
            int insert_pos = (sec_end >= 0) ? sec_end : static_cast<int>(lines.size());
            while (insert_pos > sec_start + 1 && trim(lines[insert_pos - 1]).empty()) --insert_pos;
            lines.insert(lines.begin() + insert_pos, kv);
        } else {
            if (!lines.empty() && !trim(lines.back()).empty()) lines.push_back(L"");
            lines.push_back(L"[" + u.section + L"]");
            lines.push_back(kv);
        }
    }

    std::ofstream out(config_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    for (const auto& ln : lines) {
        std::string utf8 = wide_to_utf8(ln + L"\r\n");
        out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    }
    return true;
}

bool set_ini_key(const std::wstring& config_path,
                 const std::wstring& section_name,
                 const std::wstring& key,
                 const std::wstring& value) {
    return set_ini_keys(config_path, { IniUpdate{ section_name, key, value } });
}

} // namespace fire

#include "settings_dialog.h"
#include "config.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <tuple>
#include <utility>

namespace fire {

namespace {

constexpr const wchar_t* kPresetKeys[4] = { L"far-black", L"far-navy", L"amber", L"green" };

// Of the controls
enum Id {
    kPreset = 1, // and the next three
    kHotkey = 10, kFont, kFontSize, kWidth, kMaxRows, kDetailCol,
    kSave = 20, kEditIni, kCancel,
    kChecks = 100,
};

int detect_preset(const Theme& t) {
    if (t.bg == 0x000048) return 1;
    if (t.bg == 0x100800) return 2;
    if (t.bg == 0x000B00) return 3;
    return 0;
}

int CALLBACK enum_mono_fonts_cb(const LOGFONTW* lf, const TEXTMETRICW* tm, DWORD font_type, LPARAM lp) {
    if (!lf || !tm || lf->lfFaceName[0] == L'@' || lf->lfFaceName[0] == L'\0') return 1;
    // DirectWrite requires TrueType/OpenType outline fonts (exclude legacy raster .fon fonts),
    // and in GDI TEXTMETRICW, (tmPitchAndFamily & TMPF_FIXED_PITCH) == 0 means fixed-width monospace!
    if ((font_type & TRUETYPE_FONTTYPE) == 0) return 1;
    if ((tm->tmPitchAndFamily & TMPF_FIXED_PITCH) != 0) return 1;
    if (lf->lfCharSet == SYMBOL_CHARSET) return 1;

    auto* list = reinterpret_cast<std::vector<std::wstring>*>(lp);
    std::wstring name(lf->lfFaceName);
    if (std::find(list->begin(), list->end(), name) == list->end()) {
        list->push_back(std::move(name));
    }
    return 1;
}

std::vector<std::wstring> list_monospace_fonts(const std::wstring& current_font) {
    std::vector<std::wstring> out;
    HDC dc = GetDC(nullptr);
    if (dc) {
        LOGFONTW lf{};
        lf.lfCharSet = DEFAULT_CHARSET;
        EnumFontFamiliesExW(dc, &lf, enum_mono_fonts_cb, reinterpret_cast<LPARAM>(&out), 0);
        ReleaseDC(nullptr, dc);
    }
    std::sort(out.begin(), out.end());
    if (!current_font.empty() && std::find(out.begin(), out.end(), current_font) == out.end()) {
        out.insert(out.begin(), current_font);
    }
    if (out.empty()) {
        out = { L"Consolas", L"Cascadia Mono", L"Lucida Console", L"Courier New" };
    }
    return out;
}

} // namespace

void SettingsDialog::open(HINSTANCE hinst,
                          const std::wstring& config_path,
                          const AppConfig& cfg,
                          const farui::Theme& theme,
                          std::function<void()> on_saved,
                          std::function<void()> on_edit_ini,
                          std::function<void()> on_closed,
                          bool topmost) {
    config_path_ = config_path;
    theme_ = theme;
    on_saved_ = std::move(on_saved);
    on_edit_ini_ = std::move(on_edit_ini);
    on_closed_ = std::move(on_closed);

    build_form(cfg);

    if (!created_) {
        win_.on_key = [this](WPARAM vk, bool alt, bool repeat) { return on_key(vk, alt, repeat); };
        win_.on_close = [this] { close(); };
        if (!win_.create(hinst, L"FireSettingsDialogClass", L"Fire Settings", farui::WindowMode::App, 101)) {
            close(); // for on_closed_
            return;
        }
        win_.open(form_);
        created_ = true;
    }
    win_.set_theme(theme_);
    win_.set_topmost(topmost);
    win_.show();
}

// Each shortcut letter (after the &) is used once.
void SettingsDialog::build_form(const AppConfig& cfg) {
    form_ = {};
    farui::Form& f = form_;
    f.title = L"FIRE SETTINGS";
    f.hints = L"Arrows/Tab:Move  Space:Toggle  Enter:Save  Esc:Cancel";
    f.list_hints = L"Type to find  Arrows:Move  Enter:Choose  Esc:Back";

    constexpr int kField = 9;                    // where the fields start
    constexpr int kRight = 38, kColumn = 35;     // the right column, and how wide both are
    constexpr int kWhole = kRight + kColumn;

    initial_preset_ = detect_preset(cfg.theme);
    f.label(0, 0, L"Theme:");
    f.radio(kPreset + 0, 1, kField, 0, L"Far &Black", initial_preset_ == 0);
    f.radio(kPreset + 1, 1, 25, 0, L"Far &Navy", initial_preset_ == 1);
    f.radio(kPreset + 2, 1, 40, 0, L"A&mber CRT", initial_preset_ == 2);
    f.radio(kPreset + 3, 1, 56, 0, L"Matri&x Green", initial_preset_ == 3);

    hotkey_mods_ = initial_hotkey_mods_ = cfg.hotkey_mods;
    hotkey_vk_ = initial_hotkey_vk_ = cfg.hotkey_vk;
    f.label(0, 1, L"Hot&key:");
    f.field(kHotkey, kField, 1, kWhole - kField, {});
    show_hotkey();

    auto fonts = list_monospace_fonts(cfg.font_name);
    auto same = [&](const std::wstring& name) { return _wcsicmp(name.c_str(), cfg.font_name.c_str()) == 0; };
    auto current = std::find_if(fonts.begin(), fonts.end(), same);
    initial_font_ = current == fonts.end() ? 0 : static_cast<int>(current - fonts.begin());
    f.label(0, 2, L"&Font:");
    f.combo(kFont, kField, 2, 46, std::move(fonts), initial_font_);

    numbers_.clear();
    auto number = [&](int id, const wchar_t* key, int x, int y, int w, int value, int min_v, int max_v, int step) {
        value = std::clamp(value, min_v, max_v);
        f.number(id, x, y, w, value, min_v, max_v, step);
        numbers_.push_back({ id, key, value });
    };
    f.label(58, 2, L"Si&ze:");
    number(kFontSize, L"font_size", 64, 2, 9, static_cast<int>(std::round(cfg.font_size)), kMinFontSize, kMaxFontSize, 1);

    checks_.clear();
    auto checks = [&](int x, int y, std::initializer_list<std::tuple<const wchar_t*, const wchar_t*, bool>> list) {
        for (const auto& [label, key, on] : list) {
            int id = kChecks + static_cast<int>(checks_.size());
            f.check(id, x, y++, label, on);
            checks_.push_back({ id, key, on });
        }
    };
    f.line(0, 3, kColumn, L"Sources");
    checks(0, 4, {
        { L"&Start Menu Apps",        L"enable_apps",       cfg.enable_apps },
        { L"&UWP / Store Apps",       L"enable_uwp",        cfg.enable_uwp },
        { L"&Windows Settings",       L"enable_settings",   cfg.enable_settings },
        { L"S&ystem, Audio & Tiling", L"enable_system",     cfg.enable_system },
        { L"&Open Window Switcher",   L"enable_windows",    cfg.enable_windows },
        { L"Quick &Calculator",       L"enable_calc",       cfg.enable_calc },
        { L"C&lipboard History",      L"enable_clipboard",  cfg.enable_clipboard },
        { L"&Process List / Killer",  L"enable_processes",  cfg.enable_processes },
        { L"SS&H Config Hosts",       L"enable_ssh",        cfg.enable_ssh },
        { L"B&rowser Bookmarks",      L"enable_bookmarks",  cfg.enable_bookmarks },
        { L"&Everything File Search", L"enable_everything", cfg.enable_everything },
    });
    f.line(kRight, 3, kColumn, L"UI & Behavior");
    checks(kRight, 4, {
        { L"Lef&t Hotkeys Panel",     L"show_hotkeys",        cfg.show_hotkeys },
        { L"Ri&ght SysInfo Panel",    L"show_sysinfo",        cfg.show_sysinfo },
        { L"Selected &Item Icon",     L"show_selected_icon",  cfg.show_selected_icon },
        { L"&Always On Top",          L"always_on_top",       cfg.always_on_top },
        { L"&Quick Tab Prefixes",     L"enable_tab_prefixes", cfg.enable_tab_prefixes },
        { L"&Daily Update Check",     L"check_updates",       cfg.check_updates.value_or(false) },
    });
    f.line(kRight, 10, kColumn, L"Layout");
    f.label(kRight, 11, L"Width (px):");
    number(kWidth, L"width", 60, 11, 13, cfg.width, 420, 1600, 40);
    f.label(kRight, 12, L"Max Rows:");
    number(kMaxRows, L"max_visible", 60, 12, 13, cfg.max_visible, 5, 30, 1);
    f.label(kRight, 13, L"Detail Col:");
    number(kDetailCol, L"detail_col", 60, 13, 13, cfg.detail_col, 100, 600, 20);

    f.line(15);
    f.button(kSave, 16, L"Sa&ve", true);
    f.button(kEditIni, 16, L"Edit INI");
    f.button(kCancel, 16, L"Cancel");

    f.on_change = [this](farui::Control& c) { on_change(c); };
    f.on_button = [this](farui::Control& c) { on_button(c.id); };
    f.on_cancel = [this] { close(); };
}

void SettingsDialog::close() {
    win_.hide();
    if (auto cb = std::exchange(on_closed_, nullptr)) cb();
}

int SettingsDialog::chosen_preset() {
    int preset = 0;
    while (preset < 3 && !form_.get(kPreset + preset).checked) ++preset;
    return preset;
}

void SettingsDialog::save_and_close() {
    std::vector<IniUpdate> updates;
    updates.reserve(checks_.size() + 12);

    int preset = chosen_preset();

    // Only overwrite [theme] colors if the user actually changed the theme preset
    // (preserves custom hex overrides in fire.ini when toggling checkboxes).
    if (preset != initial_preset_) {
        updates.push_back({ L"theme", L"preset", kPresetKeys[preset] });
        auto pt = farui::Theme::from_preset(kPresetKeys[preset]);
        auto hex = [](uint32_t c) {
            wchar_t buf[16]{};
            swprintf_s(buf, L"%06X", c & 0xFFFFFFu);
            return std::wstring(buf);
        };
        updates.push_back({ L"theme", L"bg",          hex(pt.bg) });
        updates.push_back({ L"theme", L"border",      hex(pt.border) });
        updates.push_back({ L"theme", L"title_fg",    hex(pt.title_fg) });
        updates.push_back({ L"theme", L"input_bg",    hex(pt.input_bg) });
        updates.push_back({ L"theme", L"prompt_fg",   hex(pt.prompt_fg) });
        updates.push_back({ L"theme", L"item_fg",     hex(pt.item_fg) });
        updates.push_back({ L"theme", L"item_dim_fg", hex(pt.item_dim_fg) });
        updates.push_back({ L"theme", L"sel_bg",      hex(pt.sel_bg) });
        updates.push_back({ L"theme", L"sel_fg",      hex(pt.sel_fg) });
        updates.push_back({ L"theme", L"match_fg",    hex(pt.match_fg) });
        updates.push_back({ L"theme", L"hint_fg",     hex(pt.hint_fg) });
    }

    if (hotkey_mods_ != initial_hotkey_mods_ || hotkey_vk_ != initial_hotkey_vk_) {
        std::wstring hk = format_hotkey(hotkey_mods_, hotkey_vk_);
        if (!hk.empty()) {
            updates.push_back({ L"general", L"hotkey", hk });
        }
    }
    const auto& fonts = form_.get(kFont).list;
    if (fonts.selected != initial_font_) {
        updates.push_back({ L"general", L"font", fonts.items[fonts.selected] });
    }
    for (const auto& n : numbers_) {
        int value = form_.get(n.id).value;
        if (value != n.initial) updates.push_back({ L"general", n.key, std::to_wstring(value) });
    }
    for (const auto& c : checks_) {
        bool on = form_.get(c.id).checked;
        // Left as it was, it is no answer to the question Fire asks about it.
        if (c.key == L"check_updates" && on == (c.initial != 0)) continue;
        updates.push_back({ L"general", c.key, on ? L"true" : L"false" });
    }

    set_ini_keys(config_path_, updates);

    close();
    if (on_saved_) on_saved_();
}

void SettingsDialog::on_button(int id) {
    if (id == kSave) {
        save_and_close();
        return;
    }
    close();
    if (id == kEditIni && on_edit_ini_) on_edit_ini_();
}

// The window itself shows the theme and the font. While the font list is open, it is the font the
// keys are on; leaving the list without a choice brings the old one back.
void SettingsDialog::on_change(farui::Control& c) {
    if (c.kind == farui::Control::Kind::Radio) {
        auto preset = farui::Theme::from_preset(kPresetKeys[c.id - kPreset]);
        preset.font_name = theme_.font_name;
        preset.font_size = theme_.font_size;
        theme_ = preset;
    } else if (c.id == kFont) {
        theme_.font_name = c.list.items[c.list.current_item()];
    } else if (c.id == kFontSize) {
        theme_.font_size = static_cast<float>(c.value);
    } else {
        if (c.id == kHotkey) show_hotkey();
        return;
    }
    win_.set_theme(theme_);
}

void SettingsDialog::show_hotkey() {
    farui::Control& c = form_.get(kHotkey);
    c.label = c.checked ? L"Press new hotkey combo... (Esc to cancel)"
                        : format_hotkey(hotkey_mods_, hotkey_vk_) + L"   (Enter / Click to change)";
}

// Takes the keys while a new hotkey is pressed.
bool SettingsDialog::on_key(WPARAM vk, bool alt, bool repeat) {
    farui::Control& field = form_.get(kHotkey);
    if (!field.checked) return false;
    if (repeat) return true;
    auto is_down = [](int key) { return (GetKeyState(key) & 0x8000) != 0; };
    if (vk != VK_ESCAPE) {
        switch (vk) {
            case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
            case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
            case VK_MENU: case VK_LMENU: case VK_RMENU:
            case VK_LWIN: case VK_RWIN:
                return true;
        }
        uint32_t mods = 0;
        if (is_down(VK_CONTROL)) mods |= MOD_CONTROL;
        if (alt || is_down(VK_MENU)) mods |= MOD_ALT;
        if (is_down(VK_SHIFT)) mods |= MOD_SHIFT;
        if (is_down(VK_LWIN) || is_down(VK_RWIN)) mods |= MOD_WIN;
        uint32_t key = static_cast<uint32_t>(vk);
        if ((mods == 0 && (key < VK_F1 || key > VK_F24)) || format_hotkey(mods, key).empty()) return true;
        hotkey_mods_ = mods;
        hotkey_vk_ = key;
    }
    field.checked = false;
    show_hotkey();
    win_.refresh();
    return true;
}

} // namespace fire

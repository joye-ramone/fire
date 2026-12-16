#include "settings_dialog.h"
#include "config.h"

#include <algorithm>
#include <cmath>

namespace fire {

namespace {

static constexpr const wchar_t* kPresetLabels[4] = { L"Far Black", L"Far Navy", L"Amber CRT", L"Matrix Green" };
static constexpr const wchar_t* kPresetKeys[4]   = { L"far-black", L"far-navy", L"amber",     L"green" };

int detect_preset(const Theme& t) {
    if (t.bg == 0x000048) return 1;
    if (t.bg == 0x100800) return 2;
    if (t.bg == 0x000B00) return 3;
    return 0;
}

} // namespace

void SettingsDialog::open(HINSTANCE hinst,
                          const std::wstring& config_path,
                          const AppConfig& cfg,
                          const farui::Theme& theme,
                          std::function<void()> on_saved,
                          std::function<void()> on_edit_ini) {
    config_path_ = config_path;
    theme_ = theme;
    on_saved_ = std::move(on_saved);
    on_edit_ini_ = std::move(on_edit_ini);

    theme_preset_ = detect_preset(cfg.theme);
    initial_theme_preset_ = theme_preset_;
    hotkey_mods_ = cfg.hotkey_mods;
    hotkey_vk_ = cfg.hotkey_vk;
    initial_hotkey_mods_ = cfg.hotkey_mods;
    initial_hotkey_vk_ = cfg.hotkey_vk;
    recording_hotkey_ = false;
    checks_ = {
        { L"Start Menu Apps",        L"enable_apps",        0, cfg.enable_apps,       {} },
        { L"UWP / Store Apps",       L"enable_uwp",         0, cfg.enable_uwp,        {} },
        { L"Windows Settings",       L"enable_settings",    8, cfg.enable_settings,   {} },
        { L"System, Audio & Tiling", L"enable_system",      0, cfg.enable_system,     {} },
        { L"Open Window Switcher",   L"enable_windows",     5, cfg.enable_windows,    {} },
        { L"Quick Calculator",       L"enable_calc",        6, cfg.enable_calc,       {} },
        { L"Clipboard History",      L"enable_clipboard",   0, cfg.enable_clipboard,  {} },
        { L"Process List / Killer",  L"enable_processes",   0, cfg.enable_processes,  {} },
        { L"SSH Config Hosts",       L"enable_ssh",         0, cfg.enable_ssh,        {} },
        { L"Browser Bookmarks",      L"enable_bookmarks",   0, cfg.enable_bookmarks,  {} },
        { L"Everything File Search", L"enable_everything",  0, cfg.enable_everything, {} },
        { L"Left Hotkeys Panel",     L"show_hotkeys",       5, cfg.show_hotkeys,      {} },
        { L"Right SysInfo Panel",    L"show_sysinfo",       6, cfg.show_sysinfo,      {} },
        { L"Selected Item Icon",     L"show_selected_icon", 14, cfg.show_selected_icon, {} },
    };
    focus_idx_ = 0;

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_paint = [this](farui::Canvas& cv, const farui::Rect& r) { paint(cv, r); };
        ev.on_keydown = [this](WPARAM vk, bool is_sys, bool) { on_keydown(vk, is_sys); };
        ev.on_mouse_leave = [this]() {
            if (close_hovered_) { close_hovered_ = false; win_.invalidate(); }
        };
        ev.on_message = [this](UINT msg, WPARAM, LPARAM, LRESULT& out) {
            if (msg == WM_CLOSE) { close(); out = 0; return true; }
            return false;
        };
        ev.on_mouse_move = [this](int x, int y) {
            float fx = static_cast<float>(x), fy = static_cast<float>(y);
            bool ch = close_rc_.contains(fx, fy);
            if (ch != close_hovered_) { close_hovered_ = ch; win_.invalidate(); }
            bool over = ch || hotkey_rect_.contains(fx, fy) || btn_save_.contains(fx, fy) ||
                        btn_ini_.contains(fx, fy) || btn_cancel_.contains(fx, fy);
            for (int i = 0; i < 4; ++i) if (radio_rects_[i].contains(fx, fy)) over = true;
            for (const auto& c : checks_) if (c.hitbox.contains(fx, fy)) over = true;
            SetCursor(LoadCursorW(nullptr, over ? IDC_HAND : IDC_ARROW));
        };
        ev.on_mouse_down = [this](int x, int y, bool right, bool) {
            if (right) return;
            float fx = static_cast<float>(x), fy = static_cast<float>(y);
            if (close_rc_.contains(fx, fy) || btn_cancel_.contains(fx, fy)) { close(); return; }
            if (btn_save_.contains(fx, fy)) { save_and_close(); return; }
            if (btn_ini_.contains(fx, fy)) { close(); if (on_edit_ini_) on_edit_ini_(); return; }
            if (hotkey_rect_.contains(fx, fy)) {
                focus_idx_ = 4;
                recording_hotkey_ = !recording_hotkey_;
                win_.invalidate();
                return;
            }
            recording_hotkey_ = false;
            for (int i = 0; i < 4; ++i) {
                if (radio_rects_[i].contains(fx, fy)) {
                    theme_preset_ = i;
                    focus_idx_ = i;
                    theme_ = farui::Theme::from_preset(kPresetKeys[i]);
                    theme_.font_name = win_.canvas().theme().font_name;
                    theme_.font_size = win_.canvas().theme().font_size;
                    win_.set_theme(theme_);
                    win_.invalidate();
                    return;
                }
            }
            for (size_t i = 0; i < checks_.size(); ++i) {
                if (checks_[i].hitbox.contains(fx, fy)) {
                    checks_[i].value = !checks_[i].value;
                    focus_idx_ = 5 + static_cast<int>(i);
                    win_.invalidate();
                    return;
                }
            }
        };

        if (!win_.create(hinst, L"FireSettingsDialogClass", L"Fire Settings",
                         farui::WindowMode::App, 720, 535, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    float s = win_.dpi_scale();
    win_.show_centered(static_cast<int>(std::round(720.0f * s)),
                       static_cast<int>(std::round(535.0f * s)), 0.14f);
}

void SettingsDialog::close() {
    win_.hide();
}

void SettingsDialog::save_and_close() {
    std::vector<IniUpdate> updates;
    updates.reserve(checks_.size() + 12);

    // Only overwrite [theme] colors if the user actually changed the theme preset
    // (preserves custom hex overrides in fire.ini when toggling checkboxes).
    if (theme_preset_ != initial_theme_preset_) {
        updates.push_back({ L"theme", L"preset", kPresetKeys[theme_preset_] });
        auto pt = farui::Theme::from_preset(kPresetKeys[theme_preset_]);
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

    for (const auto& c : checks_) {
        updates.push_back({ L"general", c.ini_key, c.value ? L"true" : L"false" });
    }

    set_ini_keys(config_path_, updates);

    close();
    if (on_saved_) on_saved_();
}

void SettingsDialog::toggle_focused() {
    int n_checks = static_cast<int>(checks_.size());
    if (focus_idx_ < 4) {
        theme_preset_ = focus_idx_;
        auto nt = farui::Theme::from_preset(kPresetKeys[theme_preset_]);
        nt.font_name = theme_.font_name;
        nt.font_size = theme_.font_size;
        theme_ = nt;
        win_.set_theme(theme_);
    } else if (focus_idx_ == 4) {
        recording_hotkey_ = !recording_hotkey_;
    } else if (focus_idx_ < 5 + n_checks) {
        checks_[focus_idx_ - 5].value = !checks_[focus_idx_ - 5].value;
    } else if (focus_idx_ == 5 + n_checks) {
        save_and_close();
        return;
    } else if (focus_idx_ == 6 + n_checks) {
        close();
        if (on_edit_ini_) on_edit_ini_();
        return;
    } else {
        close();
        return;
    }
    win_.invalidate();
}

void SettingsDialog::on_keydown(WPARAM vk, bool is_syskey) {
    if (recording_hotkey_) {
        if (vk == VK_ESCAPE) {
            recording_hotkey_ = false;
            win_.invalidate();
            return;
        }
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU ||
            vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LCONTROL ||
            vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU ||
            vk == VK_LWIN || vk == VK_RWIN) {
            return;
        }
        uint32_t mods = 0;
        if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) mods |= MOD_CONTROL;
        if (is_syskey || (GetKeyState(VK_MENU) & 0x8000) != 0) mods |= MOD_ALT;
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) mods |= MOD_SHIFT;
        if (((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) != 0) mods |= MOD_WIN;
        uint32_t key = static_cast<uint32_t>(vk);
        if ((mods != 0 || (key >= VK_F1 && key <= VK_F24)) && !format_hotkey(mods, key).empty()) {
            hotkey_mods_ = mods;
            hotkey_vk_ = key;
            recording_hotkey_ = false;
            win_.invalidate();
        }
        return;
    }

    int n_checks = static_cast<int>(checks_.size());
    int total = 5 + n_checks + 3;
    if (vk == VK_ESCAPE || (is_syskey && vk == VK_F4)) { close(); return; }
    if (vk == VK_DOWN || vk == VK_TAB) {
        bool shift = (vk == VK_TAB) && ((GetKeyState(VK_SHIFT) & 0x8000) != 0);
        focus_idx_ = shift ? ((focus_idx_ - 1 + total) % total) : ((focus_idx_ + 1) % total);
        win_.invalidate();
    } else if (vk == VK_UP) {
        focus_idx_ = (focus_idx_ - 1 + total) % total;
        win_.invalidate();
    } else if (vk == VK_LEFT || vk == VK_RIGHT) {
        int dir = (vk == VK_RIGHT) ? 1 : -1;
        if (focus_idx_ >= 5 && focus_idx_ < 5 + n_checks) {
            int half = (n_checks + 1) / 2;
            int idx = focus_idx_ - 5;
            int next_idx = idx + dir * half;
            if (next_idx >= 0 && next_idx < n_checks) {
                focus_idx_ = 5 + next_idx;
            }
        } else {
            focus_idx_ = (focus_idx_ + dir + total) % total;
        }
        win_.invalidate();
    } else if (vk == VK_SPACE || vk == VK_RETURN) {
        toggle_focused();
    }
}

void SettingsDialog::paint(farui::Canvas& cv, const farui::Rect& bounds) {
    float s = cv.dpi_scale();
    auto box = cv.double_box(bounds, L" FIRE SETTINGS ",
                             L" Arrows/Tab:Move  Space:Toggle  Enter:Select  Esc:Cancel ",
                             true, close_hovered_);
    close_rc_ = box.close_rect;

    farui::Rect inner = box.inner.inset(12.0f * s, 10.0f * s);
    float row_h = std::round((theme_.font_size + 7.0f) * s);

    // 1. Theme Preset section (Radio Group)
    cv.section_divider(inner.left(), inner.right(), inner.top() + 6.0f * s, L" Theme Preset ", L"[-]");
    inner.split_top(16.0f * s);
    farui::Rect radio_row = inner.split_top(row_h, 12.0f * s);
    float rw = std::floor(radio_row.w / 4.0f);
    for (int i = 0; i < 4; ++i) {
        radio_rects_[i] = { radio_row.x + i * rw, radio_row.y, rw - 4.0f * s, row_h };
        farui::draw_radio(cv, radio_rects_[i], theme_preset_ == i, kPresetLabels[i], 0, focus_idx_ == i);
    }

    // 2. Activation Hotkey section
    cv.section_divider(inner.left(), inner.right(), inner.top() + 4.0f * s, L" Activation Hotkey ", L"[-]");
    inner.split_top(16.0f * s);
    farui::Rect hk_row = inner.split_top(row_h + 4.0f * s, 10.0f * s);
    farui::Rect hk_lbl = hk_row.split_left(170.0f * s, 8.0f * s);
    cv.text(hk_lbl, L"Toggle Fire hotkey:", theme_.item_fg, farui::FontRole::Main);
    hotkey_rect_ = hk_row;
    bool hk_foc = (focus_idx_ == 4);
    cv.fill_rect(hotkey_rect_, hk_foc ? theme_.sel_bg : theme_.input_bg);
    cv.stroke_rect(hotkey_rect_, recording_hotkey_ ? theme_.match_fg : (hk_foc ? theme_.prompt_fg : theme_.border), 1.0f);
    std::wstring hk_text = recording_hotkey_
        ? L"  Press new hotkey combo... (Esc to cancel)"
        : (L"  " + format_hotkey(hotkey_mods_, hotkey_vk_) + L"   (Enter / Click to change)");
    cv.text(hotkey_rect_, hk_text,
            recording_hotkey_ ? theme_.match_fg : (hk_foc ? theme_.sel_fg : theme_.item_fg),
            farui::FontRole::Main);

    // 3. Sources & Panels Checkboxes (2-column Far layout)
    cv.section_divider(inner.left(), inner.right(), inner.top() + 4.0f * s, L" Sources & Panels ", L"[-]");
    inner.split_top(16.0f * s);

    // Reserve bottom button bar
    farui::Rect btn_row = inner.split_bottom(std::round(30.0f * s), 10.0f * s);
    cv.hline(box.inner.left(), box.inner.right(), btn_row.top() - 5.0f * s, theme_.border);

    auto cols = farui::SplitPane::horizontal(inner, 0.50f, 12.0f * s);
    cv.vline(cols.divider_pos, inner.top(), inner.bottom(), theme_.item_dim_fg);

    size_t half = (checks_.size() + 1) / 2;
    for (size_t i = 0; i < checks_.size(); ++i) {
        bool left_col = (i < half);
        size_t r = left_col ? i : (i - half);
        const farui::Rect& col = left_col ? cols.first : cols.second;
        checks_[i].hitbox = { col.x, col.y + r * row_h, col.w, row_h };
        farui::draw_checkbox(cv, checks_[i].hitbox, checks_[i].value, checks_[i].label,
                             checks_[i].accel_idx, focus_idx_ == static_cast<int>(5 + i));
    }

    // 4. Far-style bracket buttons: { Save }  [ Edit INI ]  [ Cancel ]
    int base_btn = 5 + static_cast<int>(checks_.size());
    auto fmt_btn = [&](int idx, std::wstring_view lbl) {
        bool foc = (focus_idx_ == idx);
        return (foc ? L"{ " : L"[ ") + std::wstring(lbl) + (foc ? L" }" : L" ]");
    };
    std::wstring s_save = fmt_btn(base_btn + 0, L"Save");
    std::wstring s_ini  = fmt_btn(base_btn + 1, L"Edit INI");
    std::wstring s_can  = fmt_btn(base_btn + 2, L"Cancel");

    float w1 = cv.measure_text_width(s_save, farui::FontRole::Main) + 14.0f * s;
    float w2 = cv.measure_text_width(s_ini,  farui::FontRole::Main) + 14.0f * s;
    float w3 = cv.measure_text_width(s_can,  farui::FontRole::Main) + 14.0f * s;
    float gap = 14.0f * s;
    float tot = w1 + w2 + w3 + gap * 2.0f;
    float bx = std::round(btn_row.x + (btn_row.w - tot) * 0.5f);

    btn_save_   = { bx, btn_row.y, w1, btn_row.h };
    btn_ini_    = { bx + w1 + gap, btn_row.y, w2, btn_row.h };
    btn_cancel_ = { bx + w1 + w2 + gap * 2.0f, btn_row.y, w3, btn_row.h };

    cv.text(btn_save_,   s_save, focus_idx_ == base_btn + 0 ? theme_.match_fg : theme_.item_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(btn_ini_,    s_ini,  focus_idx_ == base_btn + 1 ? theme_.match_fg : theme_.item_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(btn_cancel_, s_can,  focus_idx_ == base_btn + 2 ? theme_.match_fg : theme_.item_fg, farui::FontRole::Main, farui::Align::Center);
}

} // namespace fire

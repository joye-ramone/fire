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

    fonts_ = list_monospace_fonts(cfg.font_name);
    font_idx_ = 0;
    for (size_t i = 0; i < fonts_.size(); ++i) {
        if (_wcsicmp(fonts_[i].c_str(), cfg.font_name.c_str()) == 0) {
            font_idx_ = static_cast<int>(i);
            break;
        }
    }
    initial_font_idx_ = font_idx_;
    font_size_ = std::clamp(static_cast<int>(std::round(cfg.font_size)), 10, 32);
    initial_font_size_ = font_size_;
    steppers_ = {
        { L"Width (px):",  L"width",       cfg.width,       cfg.width,       420, 1600, 40, {}, {}, {} },
        { L"Max Rows:",    L"max_visible", cfg.max_visible, cfg.max_visible,   5,   30,  1, {}, {}, {} },
        { L"Detail Col:",  L"detail_col",  cfg.detail_col,  cfg.detail_col,  100,  600, 20, {}, {}, {} },
    };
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
        { L"Always On Top",          L"always_on_top",      0, cfg.always_on_top,     {} },
        { L"Quick Tab Prefixes",     L"enable_tab_prefixes", 0, cfg.enable_tab_prefixes, {} },
        { L"Daily Update Check",     L"check_updates",      6, cfg.check_updates.value_or(false), {} },
    };
    initial_check_updates_ = cfg.check_updates.value_or(false);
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
            bool over = ch || hotkey_rect_.contains(fx, fy) ||
                        font_box_rc_.contains(fx, fy) || size_box_rc_.contains(fx, fy) ||
                        btn_save_.contains(fx, fy) || btn_ini_.contains(fx, fy) || btn_cancel_.contains(fx, fy);
            for (int i = 0; i < 4; ++i) if (radio_rects_[i].contains(fx, fy)) over = true;
            for (const auto& c : checks_) if (c.hitbox.contains(fx, fy)) over = true;
            for (const auto& st : steppers_) if (st.box_rc.contains(fx, fy)) over = true;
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
            if (font_prev_rc_.contains(fx, fy) || font_next_rc_.contains(fx, fy) || font_box_rc_.contains(fx, fy)) {
                focus_idx_ = 5;
                int dir = font_prev_rc_.contains(fx, fy) ? -1 : 1;
                if (!fonts_.empty()) {
                    font_idx_ = (font_idx_ + dir + static_cast<int>(fonts_.size())) % static_cast<int>(fonts_.size());
                    theme_.font_name = fonts_[font_idx_];
                    win_.set_theme(theme_);
                    win_.invalidate();
                }
                return;
            }
            if (size_dec_rc_.contains(fx, fy) || size_inc_rc_.contains(fx, fy) || size_box_rc_.contains(fx, fy)) {
                focus_idx_ = 6;
                int dir = size_dec_rc_.contains(fx, fy) ? -1 : 1;
                int ns = std::clamp(font_size_ + dir, 10, 28);
                if (ns != font_size_) {
                    font_size_ = ns;
                    theme_.font_size = static_cast<float>(font_size_);
                    win_.set_theme(theme_);
                    win_.invalidate();
                }
                return;
            }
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
                    focus_idx_ = 7 + static_cast<int>(i);
                    win_.invalidate();
                    return;
                }
            }
            for (auto& st : steppers_) {
                if (st.dec_rc.contains(fx, fy)) {
                    st.value = std::clamp(st.value - st.step, st.min_v, st.max_v);
                    win_.invalidate();
                    return;
                }
                if (st.inc_rc.contains(fx, fy)) {
                    st.value = std::clamp(st.value + st.step, st.min_v, st.max_v);
                    win_.invalidate();
                    return;
                }
            }
        };

        if (!win_.create(hinst, L"FireSettingsDialogClass", L"Fire Settings",
                         farui::WindowMode::App, 760, 650, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    float s = win_.dpi_scale();
    win_.show_centered(static_cast<int>(std::round(760.0f * s)),
                       static_cast<int>(std::round(650.0f * s)), 0.09f);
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
    if (font_idx_ != initial_font_idx_ && font_idx_ >= 0 && font_idx_ < static_cast<int>(fonts_.size())) {
        updates.push_back({ L"general", L"font", fonts_[font_idx_] });
    }
    if (font_size_ != initial_font_size_) {
        updates.push_back({ L"general", L"font_size", std::to_wstring(font_size_) });
    }
    for (const auto& st : steppers_) {
        if (st.value != st.initial) {
            updates.push_back({ L"general", st.ini_key, std::to_wstring(st.value) });
        }
    }

    for (const auto& c : checks_) {
        // Left as it was, it is no answer to the question Fire asks about it.
        if (c.ini_key == L"check_updates" && c.value == initial_check_updates_) continue;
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
    } else if (focus_idx_ == 5) {
        if (!fonts_.empty()) {
            font_idx_ = (font_idx_ + 1) % static_cast<int>(fonts_.size());
            theme_.font_name = fonts_[font_idx_];
            win_.set_theme(theme_);
        }
    } else if (focus_idx_ == 6) {
        font_size_ = (font_size_ >= 28) ? 11 : (font_size_ + 1);
        theme_.font_size = static_cast<float>(font_size_);
        win_.set_theme(theme_);
    } else if (focus_idx_ < 7 + n_checks) {
        checks_[focus_idx_ - 7].value = !checks_[focus_idx_ - 7].value;
    } else if (focus_idx_ == 7 + n_checks) {
        save_and_close();
        return;
    } else if (focus_idx_ == 8 + n_checks) {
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
    int total = 7 + n_checks + 3;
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
        if (focus_idx_ == 5 && !fonts_.empty()) {
            font_idx_ = (font_idx_ + dir + static_cast<int>(fonts_.size())) % static_cast<int>(fonts_.size());
            theme_.font_name = fonts_[font_idx_];
            win_.set_theme(theme_);
        } else if (focus_idx_ == 6) {
            font_size_ = std::clamp(font_size_ + dir, 10, 28);
            theme_.font_size = static_cast<float>(font_size_);
            win_.set_theme(theme_);
        } else if (focus_idx_ >= 7 && focus_idx_ < 7 + n_checks) {
            constexpr int kLeftCount = 11; // 11 Sources on left, remaining UI & Behavior on right
            int idx = focus_idx_ - 7;
            if (dir > 0 && idx < kLeftCount && n_checks > kLeftCount) {
                int right_count = n_checks - kLeftCount;
                focus_idx_ = 7 + kLeftCount + std::min(idx, right_count - 1);
            } else if (dir < 0 && idx >= kLeftCount) {
                focus_idx_ = 7 + std::min(idx - kLeftCount, kLeftCount - 1);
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
    const auto& t = cv.theme();
    float s = cv.dpi_scale();
    auto box = cv.double_box(bounds, L" FIRE SETTINGS ",
                             L" Arrows/Tab:Move  Space:Toggle  Enter:Select  Esc:Cancel ",
                             true, close_hovered_);
    close_rc_ = box.close_rect;

    farui::Rect inner = box.inner.inset(12.0f * s, 10.0f * s);
    float row_h = std::round((t.font_size + 7.0f) * s);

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
    farui::Rect hk_lbl = hk_row.split_left(96.0f * s, 8.0f * s);
    cv.text(hk_lbl, L"Hotkey:", t.item_fg, farui::FontRole::Main);
    hotkey_rect_ = hk_row;
    bool hk_foc = (focus_idx_ == 4);
    cv.fill_rect(hotkey_rect_, hk_foc ? t.sel_bg : t.input_bg);
    cv.stroke_rect(hotkey_rect_, recording_hotkey_ ? t.match_fg : (hk_foc ? t.prompt_fg : t.border), 1.0f);
    std::wstring hk_text = recording_hotkey_
        ? L"  Press new hotkey combo... (Esc to cancel)"
        : (L"  " + format_hotkey(hotkey_mods_, hotkey_vk_) + L"   (Enter / Click to change)");
    cv.text(hotkey_rect_, hk_text,
            recording_hotkey_ ? t.match_fg : (hk_foc ? t.sel_fg : t.item_fg),
            farui::FontRole::Main);

    // 3. Main Font & Size section
    cv.section_divider(inner.left(), inner.right(), inner.top() + 4.0f * s, L" Main Font ", L"[-]");
    inner.split_top(16.0f * s);
    farui::Rect font_row = inner.split_top(row_h + 4.0f * s, 10.0f * s);
    farui::Rect f_lbl = font_row.split_left(96.0f * s, 8.0f * s);
    cv.text(f_lbl, L"Font:", t.item_fg, farui::FontRole::Main);

    farui::Rect size_part = font_row.split_right(168.0f * s, 14.0f * s);
    font_box_rc_ = font_row;
    bool f_foc = (focus_idx_ == 5);
    cv.fill_rect(font_box_rc_, f_foc ? t.sel_bg : t.input_bg);
    cv.stroke_rect(font_box_rc_, f_foc ? t.prompt_fg : t.border, 1.0f);
    font_prev_rc_ = { font_box_rc_.x, font_box_rc_.y, 28.0f * s, font_box_rc_.h };
    font_next_rc_ = { font_box_rc_.right() - 28.0f * s, font_box_rc_.y, 28.0f * s, font_box_rc_.h };
    farui::Rect font_mid{ font_prev_rc_.right(), font_box_rc_.y,
                          std::max(10.0f, font_next_rc_.x - font_prev_rc_.right()), font_box_rc_.h };
    cv.text(font_prev_rc_, L"<", f_foc ? t.match_fg : t.prompt_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(font_next_rc_, L">", f_foc ? t.match_fg : t.prompt_fg, farui::FontRole::Main, farui::Align::Center);
    std::wstring cur_font = (font_idx_ >= 0 && font_idx_ < static_cast<int>(fonts_.size()))
                                ? fonts_[font_idx_] : t.font_name;
    cv.text(font_mid, cur_font, f_foc ? t.sel_fg : t.item_fg, farui::FontRole::Main, farui::Align::Center, true);

    farui::Rect sz_lbl = size_part.split_left(52.0f * s, 4.0f * s);
    cv.text(sz_lbl, L"Size:", t.item_fg, farui::FontRole::Main);
    size_box_rc_ = size_part;
    bool s_foc = (focus_idx_ == 6);
    cv.fill_rect(size_box_rc_, s_foc ? t.sel_bg : t.input_bg);
    cv.stroke_rect(size_box_rc_, s_foc ? t.prompt_fg : t.border, 1.0f);
    size_dec_rc_ = { size_box_rc_.x, size_box_rc_.y, 26.0f * s, size_box_rc_.h };
    size_inc_rc_ = { size_box_rc_.right() - 26.0f * s, size_box_rc_.y, 26.0f * s, size_box_rc_.h };
    farui::Rect size_mid{ size_dec_rc_.right(), size_box_rc_.y,
                          std::max(10.0f, size_inc_rc_.x - size_dec_rc_.right()), size_box_rc_.h };
    cv.text(size_dec_rc_, L"-", s_foc ? t.match_fg : t.prompt_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(size_inc_rc_, L"+", s_foc ? t.match_fg : t.prompt_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(size_mid, std::to_wstring(font_size_), s_foc ? t.sel_fg : t.item_fg,
            farui::FontRole::Main, farui::Align::Center);

    // 4. Sources (left) vs UI & Behavior (right) Checkboxes
    farui::Rect btn_row = inner.split_bottom(std::round(30.0f * s), 10.0f * s);
    cv.hline(box.inner.left(), box.inner.right(), btn_row.top() - 5.0f * s, t.border);

    auto cols = farui::SplitPane::horizontal(inner, 0.52f, 14.0f * s);
    cv.section_divider(cols.first.left(), cols.first.right(), inner.top() + 4.0f * s, L" Sources ", L"[-]");
    cv.section_divider(cols.second.left(), cols.second.right(), inner.top() + 4.0f * s, L" UI & Behavior ", L"[-]");
    cols.first.split_top(18.0f * s);
    cols.second.split_top(18.0f * s);
    cv.vline(cols.divider_pos, inner.top() + 14.0f * s, inner.bottom(), t.item_dim_fg);

    constexpr size_t kSourceCount = 11;
    for (size_t i = 0; i < checks_.size(); ++i) {
        bool left_col = (i < kSourceCount);
        size_t r = left_col ? i : (i - kSourceCount);
        const farui::Rect& col = left_col ? cols.first : cols.second;
        checks_[i].hitbox = { col.x, col.y + r * row_h, col.w, row_h };
        farui::draw_checkbox(cv, checks_[i].hitbox, checks_[i].value, checks_[i].label,
                             checks_[i].accel_idx, focus_idx_ == static_cast<int>(7 + i));
    }

    // Layout steppers in lower-right column under UI & Behavior checkboxes
    float st_y = cols.second.y + (checks_.size() - kSourceCount) * row_h + 12.0f * s;
    cv.section_divider(cols.second.left(), cols.second.right(), st_y, L" Layout ", L"[-]");
    st_y += 16.0f * s;
    for (auto& st : steppers_) {
        farui::Rect srow{ cols.second.x, st_y, cols.second.w, row_h + 2.0f * s };
        farui::Rect slbl = srow.split_left(128.0f * s, 6.0f * s);
        cv.text(slbl, st.label, t.item_fg, farui::FontRole::Small);
        st.box_rc = srow;
        cv.fill_rect(st.box_rc, t.input_bg);
        cv.stroke_rect(st.box_rc, t.border, 1.0f);
        st.dec_rc = { st.box_rc.x, st.box_rc.y, 26.0f * s, st.box_rc.h };
        st.inc_rc = { st.box_rc.right() - 26.0f * s, st.box_rc.y, 26.0f * s, st.box_rc.h };
        farui::Rect smid{ st.dec_rc.right(), st.box_rc.y,
                          std::max(10.0f, st.inc_rc.x - st.dec_rc.right()), st.box_rc.h };
        cv.text(st.dec_rc, L"-", t.prompt_fg, farui::FontRole::Main, farui::Align::Center);
        cv.text(st.inc_rc, L"+", t.prompt_fg, farui::FontRole::Main, farui::Align::Center);
        cv.text(smid, std::to_wstring(st.value), t.item_fg, farui::FontRole::Small, farui::Align::Center);
        st_y += row_h + 8.0f * s;
    }

    // 5. Far-style bracket buttons: { Save }  [ Edit INI ]  [ Cancel ]
    int base_btn = 7 + static_cast<int>(checks_.size());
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

    cv.text(btn_save_,   s_save, focus_idx_ == base_btn + 0 ? t.match_fg : t.item_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(btn_ini_,    s_ini,  focus_idx_ == base_btn + 1 ? t.match_fg : t.item_fg, farui::FontRole::Main, farui::Align::Center);
    cv.text(btn_cancel_, s_can,  focus_idx_ == base_btn + 2 ? t.match_fg : t.item_fg, farui::FontRole::Main, farui::Align::Center);
}

} // namespace fire

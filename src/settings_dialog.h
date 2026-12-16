#pragma once

#include "farui/farui.h"
#include "types.h"
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace fire {

// Far Manager–style interactive Settings Dialog built with farui::Window,
// section_divider, draw_radio, draw_checkbox, and { Save } [ Edit INI ] [ Cancel ] buttons.
class SettingsDialog {
public:
    SettingsDialog() = default;
    ~SettingsDialog() { close(); }

    void open(HINSTANCE hinst,
              const std::wstring& config_path,
              const AppConfig& current_cfg,
              const farui::Theme& theme,
              std::function<void()> on_saved,
              std::function<void()> on_edit_ini);
    void close();
    bool is_open() const { return win_.is_visible(); }

private:
    struct CheckItem {
        std::wstring label;
        std::wstring ini_key;
        int          accel_idx = 0;
        bool         value = true;
        farui::Rect  hitbox{};
    };

    void save_and_close();
    void paint(farui::Canvas& cv, const farui::Rect& bounds);
    void on_keydown(WPARAM vk, bool is_syskey);
    void toggle_focused();

    farui::Window         win_;
    farui::Theme          theme_;
    std::wstring          config_path_;
    std::function<void()> on_saved_;
    std::function<void()> on_edit_ini_;
    bool                  created_ = false;

    int                    theme_preset_ = 0; // 0=far-black, 1=far-navy, 2=amber, 3=green
    int                    initial_theme_preset_ = 0;
    farui::Rect            radio_rects_[4]{};
    uint32_t               hotkey_mods_ = MOD_ALT;
    uint32_t               hotkey_vk_ = VK_SPACE;
    uint32_t               initial_hotkey_mods_ = MOD_ALT;
    uint32_t               initial_hotkey_vk_ = VK_SPACE;
    bool                   recording_hotkey_ = false;
    farui::Rect            hotkey_rect_{};
    std::vector<CheckItem> checks_;

    // Focus index: 0..3 = theme radios, 4 = activation hotkey, 5..5+N-1 = checkboxes, 5+N..7+N = Save/Edit/Cancel buttons
    int         focus_idx_ = 0;
    farui::Rect close_rc_{};
    bool        close_hovered_ = false;
    farui::Rect btn_save_{};
    farui::Rect btn_ini_{};
    farui::Rect btn_cancel_{};
};

} // namespace fire

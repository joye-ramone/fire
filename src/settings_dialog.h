#pragma once

#include "farui/farui.h"
#include "types.h"
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace fire {

// The Settings window: a farui::Form, so it is laid out in characters and as big as its font makes it.
class SettingsDialog {
public:
    SettingsDialog() = default;
    ~SettingsDialog() { on_closed_ = nullptr; close(); }

    void open(HINSTANCE hinst,
              const std::wstring& config_path,
              const AppConfig& current_cfg,
              const farui::Theme& theme,
              std::function<void()> on_saved,
              std::function<void()> on_edit_ini,
              std::function<void()> on_closed = nullptr, // however it was closed, before the other two
              bool topmost = false);
    void bring_to_front() { win_.bring_to_front(); }
    void close();
    bool is_open() const { return win_.is_visible(); }

private:
    struct IniValue { // a checkbox or a number
        int          id = 0;
        std::wstring key;
        int          initial = 0;
    };

    void build_form(const AppConfig& cfg);
    bool on_key(WPARAM vk, bool alt, bool repeat);
    void on_change(farui::Control& c);
    void on_button(int id);
    void show_hotkey();
    void save_and_close();
    int  chosen_preset();

    farui::Form           form_;
    farui::CharWindow     win_;
    farui::Theme          theme_;
    std::wstring          config_path_;
    std::function<void()> on_saved_;
    std::function<void()> on_edit_ini_;
    std::function<void()> on_closed_;
    bool                  created_ = false;

    // What was there when it was opened: only what is changed is saved.
    int                   initial_preset_ = 0;
    int                   initial_font_ = 0;
    std::vector<IniValue> checks_;
    std::vector<IniValue> numbers_;
    uint32_t              initial_hotkey_mods_ = MOD_ALT;
    uint32_t              initial_hotkey_vk_ = VK_SPACE;

    uint32_t              hotkey_mods_ = MOD_ALT;
    uint32_t              hotkey_vk_ = VK_SPACE;
};

} // namespace fire

#pragma once

#include "types.h"
#include <windows.h>
#include <string>

namespace fire {

enum class SpecialAction {
    None,
    KeepOpen,
    RefreshProcs,
    OpenConfig,
    Reload,
    Exit,
};

struct VolumeState {
    int  percent = -1; // -1 if unavailable
    bool muted = false;
};

// Reads or adjusts master audio endpoint volume.
VolumeState get_system_volume();
VolumeState adjust_system_volume(int delta_percent, bool toggle_mute);

// Reads or toggles default microphone mute state (-1 unavailable, 0 live, 1 muted).
int get_mic_mute();
int toggle_mic_mute();

// Auto-start with Windows (HKCU\...\Run).
bool is_autostart_enabled();
bool toggle_autostart();

// Sends Ctrl+V to the newly focused window (for direct paste from Clip/Snippet).
void send_ctrl_v();

// Switches default Windows audio playback device by endpoint ID.
bool set_default_audio_output(const std::wstring& device_id);

// Appends a timestamped quick note to fire_notes.md next to fire.exe.
std::wstring get_notes_path();
void append_quick_note(const std::wstring& note_text);

// Tiles/snaps a target window ("tile:left", "tile:right", "tile:top", "tile:bottom",
// "tile:center", "tile:max", "tile:nextmon", "tile:topmost").
bool tile_window(HWND target, const std::wstring& mode);

// Executes an Item (or returns a SpecialAction if it's a built-in fire:* command).
SpecialAction execute_item(const Item& item, bool run_as_admin = false, int volume_step = 5);

// Executes a raw shell command (triggered via '> command').
void execute_shell_command(const std::wstring& cmd, bool run_as_admin = false);

} // namespace fire

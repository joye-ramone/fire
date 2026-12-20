#pragma once

#include <windows.h>
#include <string>
#include <string_view>

namespace farui {

// A key with MOD_CONTROL, MOD_ALT, MOD_SHIFT and MOD_WIN, as RegisterHotKey takes them.
struct Hotkey {
    UINT mods = 0;
    UINT vk = 0;
    bool operator==(const Hotkey&) const = default;
};

std::wstring hotkey_text(const Hotkey& hotkey);                   // "Ctrl+Alt+Space"; empty: a key without a name
bool         parse_hotkey(std::wstring_view text, Hotkey& hotkey); // false: no key in it, hotkey is as it was

// The hotkey that a key pressed now makes with the Ctrl, Alt, Shift and Win held with it. False:
// it makes none, as a modifier alone, or a letter or another key without one; F1..F24 need none.
bool hotkey_from_key(WPARAM vk, bool alt, Hotkey& hotkey);

} // namespace farui

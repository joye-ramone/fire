#include "farui/hotkey.h"

#include <algorithm>
#include <cwctype>

namespace farui {

namespace {

struct Name {
    const wchar_t* text;
    UINT           value;
};

// The first name of a value is the one it is shown with.
constexpr Name kMods[] = {
    { L"Ctrl", MOD_CONTROL }, { L"Control", MOD_CONTROL }, { L"Alt", MOD_ALT }, { L"Shift", MOD_SHIFT },
    { L"Win", MOD_WIN }, { L"Super", MOD_WIN },
};
constexpr Name kKeys[] = {
    { L"Space", VK_SPACE }, { L"Tab", VK_TAB }, { L"Enter", VK_RETURN }, { L"Return", VK_RETURN },
    { L"Esc", VK_ESCAPE }, { L"Escape", VK_ESCAPE }, { L"`", VK_OEM_3 }, { L"Tilde", VK_OEM_3 }, { L"Grave", VK_OEM_3 },
    { L"Insert", VK_INSERT }, { L"Ins", VK_INSERT }, { L"Delete", VK_DELETE }, { L"Del", VK_DELETE },
    { L"Home", VK_HOME }, { L"End", VK_END }, { L"PgUp", VK_PRIOR }, { L"PageUp", VK_PRIOR },
    { L"PgDn", VK_NEXT }, { L"PageDown", VK_NEXT }, { L"Pause", VK_PAUSE },
};

template <size_t N>
UINT find_name(const Name (&names)[N], std::wstring_view text) {
    for (const Name& name : names) {
        std::wstring_view n = name.text;
        if (n.size() == text.size() && _wcsnicmp(n.data(), text.data(), n.size()) == 0) return name.value;
    }
    return 0;
}

bool is_letter_or_digit(wchar_t ch) {
    return (ch >= L'0' && ch <= L'9') || (ch >= L'A' && ch <= L'Z');
}

UINT parse_key(std::wstring_view text) {
    if (UINT vk = find_name(kKeys, text)) return vk;
    wchar_t first = static_cast<wchar_t>(towupper(text.front()));
    if (text.size() == 1) return is_letter_or_digit(first) ? first : 0;
    if (first != L'F' || text.size() > 3) return 0;
    UINT n = 0;
    for (wchar_t ch : text.substr(1)) {
        if (ch < L'0' || ch > L'9') return 0;
        n = n * 10 + (ch - L'0');
    }
    return n >= 1 && n <= 24 ? VK_F1 + n - 1 : 0;
}

} // namespace

std::wstring hotkey_text(const Hotkey& hotkey) {
    std::wstring key;
    for (const Name& name : kKeys) {
        if (name.value == hotkey.vk) {
            key = name.text;
            break;
        }
    }
    if (key.empty() && hotkey.vk >= VK_F1 && hotkey.vk <= VK_F24) key = L"F" + std::to_wstring(hotkey.vk - VK_F1 + 1);
    if (key.empty() && is_letter_or_digit(static_cast<wchar_t>(hotkey.vk))) key = static_cast<wchar_t>(hotkey.vk);
    if (key.empty()) return {};

    std::wstring text;
    UINT left = hotkey.mods;
    for (const Name& name : kMods) {
        if (!(left & name.value)) continue;
        text.append(name.text).append(L"+");
        left &= ~name.value;
    }
    return text + key;
}

bool parse_hotkey(std::wstring_view text, Hotkey& hotkey) {
    Hotkey found;
    while (!text.empty()) {
        size_t end = std::min(text.find(L'+'), text.size());
        std::wstring_view part = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        while (!part.empty() && iswspace(part.front())) part.remove_prefix(1);
        while (!part.empty() && iswspace(part.back())) part.remove_suffix(1);
        if (part.empty()) continue;
        if (UINT mod = find_name(kMods, part)) found.mods |= mod;
        else if (UINT vk = parse_key(part)) found.vk = vk;
    }
    if (found.vk == 0) return false;
    hotkey = found;
    return true;
}

bool hotkey_from_key(WPARAM vk, bool alt, Hotkey& hotkey) {
    auto is_down = [](int key) { return (GetKeyState(key) & 0x8000) != 0; };
    Hotkey pressed{ 0, static_cast<UINT>(vk) };
    if (is_down(VK_CONTROL)) pressed.mods |= MOD_CONTROL;
    if (alt || is_down(VK_MENU)) pressed.mods |= MOD_ALT;
    if (is_down(VK_SHIFT)) pressed.mods |= MOD_SHIFT;
    if (is_down(VK_LWIN) || is_down(VK_RWIN)) pressed.mods |= MOD_WIN;
    bool needs_none = vk >= VK_F1 && vk <= VK_F24;
    if ((pressed.mods == 0 && !needs_none) || hotkey_text(pressed).empty()) return false;
    hotkey = pressed;
    return true;
}

} // namespace farui

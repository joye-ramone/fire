#pragma once

#include <windows.h>
#include <string>
#include <string_view>

namespace farui {

// owner is the window that uses the clipboard. False: another program has it open.
bool         set_clipboard_text(HWND owner, std::wstring_view text);
std::wstring get_clipboard_text(HWND owner); // empty when there is no text

} // namespace farui

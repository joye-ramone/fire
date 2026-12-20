#pragma once

#include <windows.h>
#include <string>
#include <string_view>

namespace farui {

// owner is the window that uses the clipboard. False: another program has it open.
bool         set_clipboard_text(HWND owner, std::wstring_view text);
// Empty when there is no text, or more than max_size characters.
std::wstring get_clipboard_text(HWND owner, size_t max_size = std::wstring::npos);

} // namespace farui

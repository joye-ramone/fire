#include "farui/clipboard.h"

#include <algorithm>

namespace farui {

bool set_clipboard_text(HWND owner, std::wstring_view text) {
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (!mem) return false;
    if (auto* to = static_cast<wchar_t*>(GlobalLock(mem))) {
        std::copy(text.begin(), text.end(), to);
        to[text.size()] = L'\0';
        GlobalUnlock(mem);
        if (OpenClipboard(owner)) {
            bool ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem);
            CloseClipboard();
            if (ok) return true; // the clipboard owns mem now
        }
    }
    GlobalFree(mem);
    return false;
}

std::wstring get_clipboard_text(HWND owner, size_t max_size) {
    std::wstring text;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(owner)) return text;
    if (HANDLE mem = GetClipboardData(CF_UNICODETEXT)) {
        if (auto* from = static_cast<const wchar_t*>(GlobalLock(mem))) {
            size_t size = wcsnlen(from, GlobalSize(mem) / sizeof(wchar_t));
            if (size <= max_size) text.assign(from, size);
            GlobalUnlock(mem);
        }
    }
    CloseClipboard();
    return text;
}

} // namespace farui

#include "farui/text_edit.h"

#include <algorithm>
#include <cwctype>

namespace farui {

namespace {

enum class CharKind { Space, Word, Other };

CharKind kind_of(wchar_t ch) {
    if (iswspace(ch)) return CharKind::Space;
    // Surrogates count as letters, so a word move does not stop inside a pair.
    bool word = iswalnum(ch) || ch == L'_' || IS_HIGH_SURROGATE(ch) || IS_LOW_SURROGATE(ch);
    return word ? CharKind::Word : CharKind::Other;
}

bool put_clipboard_text(HWND owner, std::wstring_view text) {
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

std::wstring get_clipboard_text(HWND owner) {
    std::wstring text;
    if (!OpenClipboard(owner)) return text;
    if (HANDLE mem = GetClipboardData(CF_UNICODETEXT)) {
        if (auto* from = static_cast<const wchar_t*>(GlobalLock(mem))) {
            text.assign(from, wcsnlen(from, GlobalSize(mem) / sizeof(wchar_t)));
            GlobalUnlock(mem);
        }
    }
    CloseClipboard();
    return text;
}

} // namespace

void TextEdit::set(std::wstring new_text, size_t select) {
    text = std::move(new_text);
    caret = select ? std::min(select, text.size()) : text.size();
    anchor = select ? 0 : caret;
}

void TextEdit::move_to(size_t pos, bool extend) {
    caret = std::min(pos, text.size());
    if (!extend) anchor = caret;
}

void TextEdit::select_word(size_t pos) {
    if (text.empty()) return;
    size_t from = std::min(pos, text.size() - 1), to = from;
    CharKind kind = kind_of(text[from]);
    while (from > 0 && kind_of(text[from - 1]) == kind) --from;
    while (to < text.size() && kind_of(text[to]) == kind) ++to;
    anchor = from;
    caret = to;
}

void TextEdit::insert(std::wstring_view added) {
    while (!added.empty() && (added.back() == L'\n' || added.back() == L'\r')) added.remove_suffix(1);
    std::wstring clean(added);
    std::replace_if(clean.begin(), clean.end(), [](wchar_t ch) { return ch < 32 || ch == 127; }, L' ');
    size_t at = sel_begin();
    text.replace(at, sel_end() - at, clean);
    move_to(at + clean.size());
}

void TextEdit::erase(size_t from, size_t to) {
    text.erase(from, to - from);
    move_to(from);
}

size_t TextEdit::prev(size_t pos, bool word) const {
    if (pos == 0) return 0;
    if (!word) {
        bool pair = pos >= 2 && IS_SURROGATE_PAIR(text[pos - 2], text[pos - 1]);
        return pos - (pair ? 2 : 1);
    }
    while (pos > 0 && kind_of(text[pos - 1]) == CharKind::Space) --pos;
    if (pos == 0) return 0;
    CharKind kind = kind_of(text[pos - 1]);
    while (pos > 0 && kind_of(text[pos - 1]) == kind) --pos;
    return pos;
}

size_t TextEdit::next(size_t pos, bool word) const {
    size_t n = text.size();
    if (pos >= n) return n;
    if (!word) {
        bool pair = pos + 1 < n && IS_SURROGATE_PAIR(text[pos], text[pos + 1]);
        return pos + (pair ? 2 : 1);
    }
    CharKind kind = kind_of(text[pos]);
    while (pos < n && kind_of(text[pos]) == kind) ++pos;
    while (pos < n && kind_of(text[pos]) == CharKind::Space) ++pos;
    return pos;
}

bool TextEdit::key(WPARAM vk, bool ctrl, bool shift, HWND owner) {
    auto copy = [&] { return has_selection() && put_clipboard_text(owner, selected()); };
    auto cut = [&] { if (copy()) erase(sel_begin(), sel_end()); };
    auto paste = [&] {
        std::wstring added = get_clipboard_text(owner);
        if (!added.empty()) insert(added);
    };

    switch (vk) {
        case VK_LEFT:
            move_to(has_selection() && !shift && !ctrl ? sel_begin() : prev(caret, ctrl), shift);
            return true;
        case VK_RIGHT:
            move_to(has_selection() && !shift && !ctrl ? sel_end() : next(caret, ctrl), shift);
            return true;
        case VK_HOME: move_to(0, shift); return true;
        case VK_END:  move_to(text.size(), shift); return true;
        case VK_BACK:
            if (has_selection()) erase(sel_begin(), sel_end());
            else erase(prev(caret, ctrl), caret);
            return true;
        case VK_DELETE:
            if (shift) cut();
            else if (has_selection()) erase(sel_begin(), sel_end());
            else erase(caret, next(caret, ctrl));
            return true;
        case VK_INSERT:
            if (ctrl) copy();
            else if (shift) paste();
            return true;
    }
    if (!ctrl) return false;
    switch (vk) {
        case 'A': anchor = 0; caret = text.size(); return true;
        case 'C': copy(); return true;
        case 'X': cut(); return true;
        case 'V': paste(); return true;
    }
    return false;
}

} // namespace farui

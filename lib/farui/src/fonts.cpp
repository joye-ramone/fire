#include "farui/fonts.h"

#include <windows.h>
#include <algorithm>

namespace farui {

namespace {

int CALLBACK add_font(const LOGFONTW* lf, const TEXTMETRICW* tm, DWORD type, LPARAM lp) {
    bool fixed = (tm->tmPitchAndFamily & TMPF_FIXED_PITCH) == 0; // the flag says the opposite of its name
    bool outline = (type & TRUETYPE_FONTTYPE) != 0;              // DirectWrite has no others
    // '@': for vertical text
    if (fixed && outline && lf->lfFaceName[0] != L'@' && lf->lfFaceName[0] != 0 && lf->lfCharSet != SYMBOL_CHARSET) {
        reinterpret_cast<std::vector<std::wstring>*>(lp)->push_back(lf->lfFaceName);
    }
    return 1;
}

} // namespace

std::vector<std::wstring> fixed_fonts(const std::wstring& current) {
    std::vector<std::wstring> fonts;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    if (HDC dc = GetDC(nullptr)) {
        EnumFontFamiliesExW(dc, &lf, add_font, reinterpret_cast<LPARAM>(&fonts), 0);
        ReleaseDC(nullptr, dc);
    }
    std::sort(fonts.begin(), fonts.end());
    fonts.erase(std::unique(fonts.begin(), fonts.end()), fonts.end());
    auto same = [&](const std::wstring& name) { return _wcsicmp(name.c_str(), current.c_str()) == 0; };
    if (!current.empty() && std::none_of(fonts.begin(), fonts.end(), same)) fonts.insert(fonts.begin(), current);
    if (fonts.empty()) fonts.push_back(L"Consolas");
    return fonts;
}

} // namespace farui

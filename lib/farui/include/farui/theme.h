#pragma once

#include <cstdint>
#include <cwctype>
#include <string>

namespace farui {

struct Theme {
    std::wstring font_name   = L"Consolas";
    float        font_size   = 18.0f;
    uint32_t     bg          = 0x000000;
    uint32_t     border      = 0xD8D8D8;
    uint32_t     title_fg    = 0xFFFF55;
    uint32_t     input_bg    = 0x0A0A14;
    uint32_t     input_fg    = 0xFFFFFF;
    uint32_t     prompt_fg   = 0x55FFFF;
    uint32_t     item_fg     = 0xE8E8E8;
    uint32_t     item_dim_fg = 0x788898;
    uint32_t     sel_bg      = 0x1E64E8;
    uint32_t     sel_fg      = 0xFFFFFF;
    uint32_t     match_fg    = 0xFFFF55;
    uint32_t     hint_fg     = 0xA8B8C8;

    static Theme far_black() { return Theme{}; }

    static Theme far_navy() {
        Theme t;
        t.bg          = 0x000048;
        t.input_bg    = 0x000060;
        t.border      = 0x55FFFF;
        t.title_fg    = 0xFFFF55;
        t.sel_bg      = 0x008080;
        t.match_fg    = 0xFFFF55;
        t.item_dim_fg = 0x80B0C8;
        return t;
    }

    static Theme amber_crt() {
        Theme t;
        t.bg          = 0x100800;
        t.input_bg    = 0x1A0E00;
        t.border      = 0xFFB000;
        t.title_fg    = 0xFFD840;
        t.prompt_fg   = 0xFFB000;
        t.item_fg     = 0xFFC040;
        t.item_dim_fg = 0x996818;
        t.sel_bg      = 0x7A4800;
        t.sel_fg      = 0xFFF0B0;
        t.match_fg    = 0xFFFFFF;
        t.hint_fg     = 0xCC8820;
        return t;
    }

    static Theme matrix_green() {
        Theme t;
        t.bg          = 0x000B00;
        t.input_bg    = 0x001600;
        t.border      = 0x33CC33;
        t.title_fg    = 0x66FF66;
        t.prompt_fg   = 0x66FF66;
        t.item_fg     = 0x44DD44;
        t.item_dim_fg = 0x227722;
        t.sel_bg      = 0x115511;
        t.sel_fg      = 0xCCFFCC;
        t.match_fg    = 0xFFFF66;
        t.hint_fg     = 0x33AA33;
        return t;
    }

    static Theme from_preset(const std::wstring& name) {
        std::wstring lo = name;
        for (auto& c : lo) c = static_cast<wchar_t>(towlower(c));
        if (lo == L"far-navy" || lo == L"navy") return far_navy();
        if (lo == L"amber" || lo == L"crt")     return amber_crt();
        if (lo == L"green" || lo == L"matrix")  return matrix_green();
        return far_black();
    }
};

} // namespace farui

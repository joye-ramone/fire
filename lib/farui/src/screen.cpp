#include "farui/screen.h"
#include "farui/canvas.h"

#include <dwrite_1.h>
#include <algorithm>
#include <utility>
#include <cmath>

namespace farui {

namespace {

// The character at pos, which is moved past it.
char32_t next_char(std::wstring_view text, size_t& pos) {
    wchar_t ch = text[pos++];
    if (IS_HIGH_SURROGATE(ch) && pos < text.size() && IS_LOW_SURROGATE(text[pos])) {
        return 0x10000 + ((static_cast<char32_t>(ch) - 0xD800) << 10) + (text[pos++] - 0xDC00);
    }
    return ch;
}

void append_char(std::wstring& out, char32_t ch) {
    if (ch >= 0x10000) {
        out += static_cast<wchar_t>(0xD800 + ((ch - 0x10000) >> 10));
        out += static_cast<wchar_t>(0xDC00 + ((ch - 0x10000) & 0x3FF));
    } else {
        out += static_cast<wchar_t>(ch);
    }
}

} // namespace

int char_cells(char32_t ch) {
    if ((ch >= 0x0300 && ch <= 0x036F) || (ch >= 0x200B && ch <= 0x200F) || (ch >= 0xFE00 && ch <= 0xFE0F)) return 0;
    bool wide = (ch >= 0x1100 && ch <= 0x115F) || (ch >= 0x2E80 && ch <= 0xA4CF && ch != 0x303F) ||
                (ch >= 0xAC00 && ch <= 0xD7A3) || (ch >= 0xF900 && ch <= 0xFAFF) ||
                (ch >= 0xFE30 && ch <= 0xFE6F) || (ch >= 0xFF00 && ch <= 0xFF60) ||
                (ch >= 0xFFE0 && ch <= 0xFFE6) || (ch >= 0x1F300 && ch <= 0x1FAFF) ||
                (ch >= 0x20000 && ch <= 0x3FFFD);
    return wide ? 2 : 1;
}

int text_cells(std::wstring_view text) {
    int cells = 0;
    for (size_t pos = 0; pos < text.size();) cells += char_cells(next_char(text, pos));
    return cells;
}

size_t text_index_at_cell(std::wstring_view text, int column) {
    int at = 0;
    for (size_t pos = 0; pos < text.size();) {
        size_t start = pos;
        at += char_cells(next_char(text, pos));
        if (column < at) return start;
    }
    return text.size();
}

void Screen::resize(int cols, int rows) {
    cols_ = std::max(0, cols);
    rows_ = std::max(0, rows);
    cells_.assign(static_cast<size_t>(cols_) * rows_, Cell{});
}

void Screen::clear(uint32_t fg, uint32_t bg) {
    std::fill(cells_.begin(), cells_.end(), Cell{ .fg = fg, .bg = bg });
    raised_.clear();
    focus_ = {};
}

Cell* Screen::cell(int x, int y) {
    bool inside = x >= 0 && y >= 0 && x < cols_ && y < rows_;
    return inside ? &cells_[static_cast<size_t>(y) * cols_ + x] : nullptr;
}

void Screen::put_char(int x, int y, char32_t ch, uint32_t fg, uint32_t bg) {
    // Half of a wide character cannot stay when the other half is written over.
    if (Cell* at = cell(x, y); at && at->tail) {
        if (Cell* head = cell(x - 1, y)) head->ch = U' ';
    }
    int wide = char_cells(ch);
    if (wide == 2 && !cell(x + 1, y)) ch = U' '; // no room for both halves
    if (Cell* after = cell(x + std::max(1, wide), y); after && after->tail) *after = { .fg = after->fg, .bg = after->bg };
    if (Cell* at = cell(x, y)) *at = { .ch = ch, .fg = fg, .bg = bg };
    if (wide == 2) {
        if (Cell* at = cell(x + 1, y)) *at = { .ch = U' ', .fg = fg, .bg = bg, .tail = true };
    }
}

int Screen::put_marked(int x, int y, std::wstring_view text, std::span<const int> marks,
                       uint32_t fg, uint32_t mark_fg, uint32_t bg, int max_cells) {
    if (max_cells <= 0) return x;
    bool cut = false;
    int total = 0;
    for (size_t pos = 0; pos < text.size() && !cut;) { // a line of a file can be very long
        total += char_cells(next_char(text, pos));
        cut = total > max_cells;
    }
    int end = x + max_cells - (cut ? 1 : 0);
    auto mark = marks.begin();
    for (size_t pos = 0; pos < text.size();) {
        int index = static_cast<int>(pos);
        char32_t ch = next_char(text, pos);
        int cells = char_cells(ch);
        if (cells == 0) continue;
        if (x + cells > end) break;
        while (mark != marks.end() && *mark < index) ++mark;
        bool marked = mark != marks.end() && *mark == index;
        put_char(x, y, ch < 32 ? U' ' : ch, marked ? mark_fg : fg, bg);
        x += cells;
    }
    if (cut) put_char(x++, y, U'\u2026', fg, bg);
    return x;
}

void Screen::fill(const Cells& area, char32_t ch, uint32_t fg, uint32_t bg) {
    for (int y = area.y; y < area.bottom(); ++y) {
        for (int x = area.x; x < area.right(); ++x) put_char(x, y, ch, fg, bg);
    }
}

void Screen::frame(const Cells& area, Frame kind, uint32_t fg, uint32_t bg) {
    if (area.w < 2 || area.h < 2) return;
    // Corners from the upper left one clockwise, then the two lines.
    const char32_t* set = kind == Frame::Double ? U"\u2554\u2557\u255D\u255A\u2550\u2551"
                                                : U"\u250C\u2510\u2518\u2514\u2500\u2502";
    int r = area.right() - 1, b = area.bottom() - 1;
    fill({ area.x + 1, area.y, area.w - 2, 1 }, set[4], fg, bg);
    fill({ area.x + 1, b, area.w - 2, 1 }, set[4], fg, bg);
    fill({ area.x, area.y + 1, 1, area.h - 2 }, set[5], fg, bg);
    fill({ r, area.y + 1, 1, area.h - 2 }, set[5], fg, bg);
    put_char(area.x, area.y, set[0], fg, bg);
    put_char(r, area.y, set[1], fg, bg);
    put_char(r, b, set[2], fg, bg);
    put_char(area.x, b, set[3], fg, bg);
}

void Screen::shadow(const Cells& area) {
    for (int y = area.y; y < area.bottom(); ++y) {
        for (int x = area.x; x < area.right(); ++x) {
            if (Cell* at = cell(x, y)) {
                at->fg = Theme::mix(at->fg, 0x000000, 0.65f);
                at->bg = Theme::mix(at->bg, 0x000000, 0.65f);
            }
        }
    }
}

void Screen::cursor(int x, int y) {
    if (Cell* at = cell(x, y)) at->cursor = true;
}

std::wstring Screen::row_text(int y) const {
    std::wstring out;
    for (int x = 0; x < cols_; ++x) {
        if (!at(x, y).tail) append_char(out, at(x, y).ch);
    }
    return out;
}

// ---- Showing it

CellSize Canvas::cell_size() {
    if (font_cells_) return cell_;
    if (!dwrite_factory_) return {};
    auto make = [&](float px) {
        Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
        dwrite_factory_->CreateTextFormat(theme_.font_name.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"en-us",
                                          fmt.GetAddressOf());
        if (fmt) fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return fmt;
    };
    auto layout = [&](IDWriteTextFormat* fmt, std::wstring_view text) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
        dwrite_factory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), fmt, 4096.0f, 512.0f,
                                          tl.GetAddressOf());
        return tl;
    };
    auto advance = [&](IDWriteTextFormat* fmt, std::wstring_view text) {
        auto tl = layout(fmt, text);
        DWRITE_TEXT_METRICS tm{};
        if (tl) tl->GetMetrics(&tm);
        return tm.widthIncludingTrailingWhitespace / static_cast<float>(text.size());
    };

    float px = theme_.font_size * dpi_scale_;
    auto fmt = make(px);
    if (!fmt) return {};
    float adv = advance(fmt.Get(), L"0000000000");
    if (adv <= 0.0f) return {};
    // A cell is a whole number of pixels wide. The font keeps the size that was asked for, and the
    // space between its letters makes up the difference: text of any length stays on the grid.
    int w = std::max(1, static_cast<int>(std::round(adv)));
    cell_spacing_ = static_cast<float>(w) - adv;
    cells_mono_ = std::fabs(advance(fmt.Get(), L"iiiiiiiiii") - adv) < 0.05f;

    DWRITE_LINE_METRICS line{};
    UINT32 lines = 0;
    auto tl = layout(fmt.Get(), L"Xg");
    if (!tl || FAILED(tl->GetLineMetrics(&line, 1, &lines))) return {};
    int h = std::max(1, static_cast<int>(std::ceil(line.height - 0.05f)));
    float baseline = std::round(line.baseline + (static_cast<float>(h) - line.height) * 0.5f);
    fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, static_cast<float>(h), baseline);
    font_cells_ = fmt;
    cell_ = { w, h };
    return cell_;
}

// Lines and blocks are drawn, not taken from the font, so that they join from cell to cell.
bool Canvas::draw_cell_shape(char32_t ch, int x, int y, uint32_t rgb) {
    const int w = cell_.w, h = cell_.h;
    const int th = std::max(1, static_cast<int>(std::round(w * 0.1f)));   // how thick a line is
    const int d = std::max(th + 1, static_cast<int>(std::round(w * 0.2f))); // double lines from the middle
    const int cx = (w - th) / 2, cy = (h - th) / 2;
    auto* br = brush(rgb);
    auto rect = [&](int x0, int y0, int x1, int y1) {
        rt_->FillRectangle(D2D1::RectF(static_cast<float>(x + x0), static_cast<float>(y + y0),
                                       static_cast<float>(x + x1), static_cast<float>(y + y1)), br);
    };
    auto hor = [&](int at, int from, int to) { rect(from, at, to, at + th); };
    auto ver = [&](int at, int from, int to) { rect(at, from, at + th, to); };
    const int l = cx - d, r = cx + d, t = cy - d, b = cy + d;

    switch (ch) {
        case U'\u2500': hor(cy, 0, w); return true;                               // ─
        case U'\u2502': ver(cx, 0, h); return true;                               // │
        case U'\u250C': hor(cy, cx, w); ver(cx, cy, h); return true;              // ┌
        case U'\u2510': hor(cy, 0, cx + th); ver(cx, cy, h); return true;         // ┐
        case U'\u2514': hor(cy, cx, w); ver(cx, 0, cy + th); return true;         // └
        case U'\u2518': hor(cy, 0, cx + th); ver(cx, 0, cy + th); return true;    // ┘
        case U'\u252C': hor(cy, 0, w); ver(cx, cy, h); return true;               // ┬
        case U'\u2534': hor(cy, 0, w); ver(cx, 0, cy + th); return true;          // ┴
        case U'\u253C': hor(cy, 0, w); ver(cx, 0, h); return true;               // ┼
        case U'\u2550': hor(t, 0, w); hor(b, 0, w); return true;                  // ═
        case U'\u2551': ver(l, 0, h); ver(r, 0, h); return true;                  // ║
        case U'\u2554': hor(t, l, w); hor(b, r, w); ver(l, t, h); ver(r, b, h); return true;                     // ╔
        case U'\u2557': hor(t, 0, r + th); hor(b, 0, l + th); ver(r, t, h); ver(l, b, h); return true;           // ╗
        case U'\u255A': hor(b, l, w); hor(t, r, w); ver(l, 0, b + th); ver(r, 0, t + th); return true;           // ╚
        case U'\u255D': hor(b, 0, r + th); hor(t, 0, l + th); ver(r, 0, b + th); ver(l, 0, t + th); return true; // ╝
        case U'\u255F': ver(l, 0, h); ver(r, 0, h); hor(cy, r, w); return true;   // ╟
        case U'\u2562': ver(l, 0, h); ver(r, 0, h); hor(cy, 0, l + th); return true; // ╢
        case U'\u2588': rect(0, 0, w, h); return true;                            // █
        case U'\u2591': {                                                         // ░
            // By the place in the window, so that the dots go on in the next cell.
            for (int py = 0; py < h; py += th) {
                for (int px = 0; px < w; px += th) {
                    if (((x + px) / th + (y + py) / th) % 2 == 0 && ((y + py) / th) % 2 == 0) {
                        rect(px, py, std::min(w, px + th), std::min(h, py + th));
                    }
                }
            }
            return true;
        }
    }
    return false;
}

void Canvas::draw_screen(const Screen& screen) {
    if (!rt_ || cell_size().w <= 0) return;
    const int w = cell_.w, h = cell_.h;
    if (crt_) {
        D2D1_MATRIX_3X2_F at;
        rt_->GetTransform(&at);
        origin_ = { std::lround(at._31), std::lround(at._32) };
        raised_ = screen.raised();
        if (Cells was = std::exchange(focus_, screen.focus()); was != focus_) {
            came_from_ = was;
            glinting_ = true;
        }
    }
    if (crt_ && needs_lines()) {
        burning_.clear();
        for (int y = 0; y < screen.rows(); ++y) {
            for (int x = 0; x < screen.cols(); ++x) {
                char32_t ch = screen.at(x, y).ch;
                if (ch >= 0x2500 && ch <= 0x257F) burning_.push_back({ ch, x, y });
            }
        }
    }
    auto area = [&](int x, int y, int cells) {
        return D2D1::RectF(static_cast<float>(x * w), static_cast<float>(y * h),
                           static_cast<float>((x + cells) * w), static_cast<float>((y + 1) * h));
    };

    for (int y = 0; y < screen.rows(); ++y) {
        for (int x = 0; x < screen.cols();) {
            int from = x;
            uint32_t bg = screen.at(x, y).bg;
            while (x < screen.cols() && screen.at(x, y).bg == bg) ++x;
            rt_->FillRectangle(area(from, y, x - from), brush(bg));
        }

        std::wstring run;
        int run_x = 0;
        uint32_t run_fg = 0;
        auto flush = [&] {
            size_t last = run.find_last_not_of(L' ');
            UINT32 n = static_cast<UINT32>(last + 1); // 0 for npos
            Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
            Microsoft::WRL::ComPtr<IDWriteTextLayout1> spaced;
            if (n > 0) {
                dwrite_factory_->CreateTextLayout(run.data(), n, font_cells_.Get(), static_cast<float>((n + 1) * w),
                                                  static_cast<float>(h), tl.GetAddressOf());
            }
            if (tl && SUCCEEDED(tl.As(&spaced))) {
                spaced->SetCharacterSpacing(0.0f, cell_spacing_, 0.0f, { 0, n });
                rt_->DrawTextLayout(D2D1::Point2F(static_cast<float>(run_x * w), static_cast<float>(y * h)),
                                    tl.Get(), brush(run_fg));
            }
            run.clear();
        };
        for (int x = 0; x < screen.cols(); ++x) {
            const Cell& c = screen.at(x, y);
            if (c.tail) continue;
            bool latin = cells_mono_ && c.ch >= 0x20 && c.ch <= 0x17F && c.ch != 0xAD;
            if (latin && (run.empty() ? c.ch != U' ' : c.fg == run_fg || c.ch == U' ')) {
                if (run.empty()) {
                    run_x = x;
                    run_fg = c.fg;
                }
                run += static_cast<wchar_t>(c.ch);
                continue;
            }
            flush();
            if (latin) {
                if (c.ch != U' ') { run_x = x; run_fg = c.fg; run += static_cast<wchar_t>(c.ch); }
                continue;
            }
            if (c.ch == U' ' || draw_cell_shape(c.ch, x * w, y * h, c.fg)) continue;

            // From whatever font has it: in the middle of its cell, and not outside.
            std::wstring one;
            append_char(one, c.ch);
            int cells = char_cells(c.ch);
            Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
            dwrite_factory_->CreateTextLayout(one.data(), static_cast<UINT32>(one.size()), font_cells_.Get(),
                                              4096.0f, static_cast<float>(h), tl.GetAddressOf());
            if (!tl) continue;
            DWRITE_TEXT_METRICS tm{};
            tl->GetMetrics(&tm);
            D2D1_RECT_F at = area(x, y, cells);
            rt_->PushAxisAlignedClip(at, D2D1_ANTIALIAS_MODE_ALIASED);
            rt_->DrawTextLayout(D2D1::Point2F(at.left + std::round((at.right - at.left - tm.width) * 0.5f), at.top),
                                tl.Get(), brush(c.fg));
            rt_->PopAxisAlignedClip();
        }
        flush();

        for (int x = 0; x < screen.cols(); ++x) {
            const Cell& c = screen.at(x, y);
            if (!c.cursor) continue;
            D2D1_RECT_F at = area(x, y, char_cells(c.ch) == 2 ? 2 : 1);
            at.top = at.bottom - static_cast<float>(std::max(2, h / 9));
            rt_->FillRectangle(at, brush(c.fg));
        }
    }
}

void Canvas::draw_cell_grid(int cols, int rows, uint32_t rgb) {
    if (!rt_ || cell_size().w <= 0) return;
    float right = static_cast<float>(cols * cell_.w), bottom = static_cast<float>(rows * cell_.h);
    auto alpha = [](int i) { return i % 10 == 0 ? 0.6f : 0.22f; };
    for (int x = 0; x <= cols; ++x) {
        float px = static_cast<float>(x * cell_.w);
        rt_->FillRectangle(D2D1::RectF(px, 0.0f, px + 1.0f, bottom), brush(rgb, alpha(x)));
    }
    for (int y = 0; y <= rows; ++y) {
        float py = static_cast<float>(y * cell_.h);
        rt_->FillRectangle(D2D1::RectF(0.0f, py, right, py + 1.0f), brush(rgb, alpha(y)));
    }
}

} // namespace farui

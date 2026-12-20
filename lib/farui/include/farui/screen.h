#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace farui {

// A rectangle of whole character cells.
struct Cells {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    int  right() const { return x + w; }
    int  bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(int cx, int cy) const { return cx >= x && cx < right() && cy >= y && cy < bottom(); }
    Cells inset(int dx, int dy) const { return { x + dx, y + dy, w - dx * 2, h - dy * 2 }; }
    bool operator==(const Cells&) const = default;
};

// How many cells a character takes: 2 for East Asian wide ones, 0 for combining marks.
int    char_cells(char32_t ch);
int    text_cells(std::wstring_view text);
// The character that covers a column of the text, as an index; its length when the text ends before.
size_t text_index_at_cell(std::wstring_view text, int column);

struct Cell {
    char32_t ch = U' ';
    uint32_t fg = 0xFFFFFF;
    uint32_t bg = 0x000000;
    bool     tail = false;   // the second half of a wide character
    bool     cursor = false; // has the text cursor, an underline
};

enum class Frame { Single, Double };

// A text screen, like a console's: every cell has one character and two colors. Whatever is drawn
// here is on the grid. Canvas::draw_screen shows it.
class Screen {
public:
    void resize(int cols, int rows);
    void clear(uint32_t fg, uint32_t bg);
    int  cols() const { return cols_; }
    int  rows() const { return rows_; }
    const Cell& at(int x, int y) const { return cells_[static_cast<size_t>(y) * cols_ + x]; }

    // Returns the column after the text. What is wider than max_cells ends in an ellipsis.
    int  put(int x, int y, std::wstring_view text, uint32_t fg, uint32_t bg, int max_cells = 1 << 20) {
        return put_marked(x, y, text, {}, fg, fg, bg, max_cells);
    }
    // The characters at these indices, in rising order, have mark_fg.
    int  put_marked(int x, int y, std::wstring_view text, std::span<const int> marks,
                    uint32_t fg, uint32_t mark_fg, uint32_t bg, int max_cells = 1 << 20);
    void put_char(int x, int y, char32_t ch, uint32_t fg, uint32_t bg);
    void fill(const Cells& area, char32_t ch, uint32_t fg, uint32_t bg);
    void frame(const Cells& area, Frame kind, uint32_t fg, uint32_t bg);
    void shadow(const Cells& area); // keeps the characters and makes them dark
    void cursor(int x, int y);

    // For the effects: what lies over the rest, the highest last, and what has the focus.
    void raise(const Cells& area) { raised_.push_back(area); }
    void set_focus(const Cells& area) { focus_ = area; }
    const std::vector<Cells>& raised() const { return raised_; }
    const Cells& focus() const { return focus_; }

    std::wstring row_text(int y) const; // for tests

private:
    Cell* cell(int x, int y);

    int               cols_ = 0;
    int               rows_ = 0;
    std::vector<Cell> cells_;
    std::vector<Cells> raised_;
    Cells             focus_{};
};

} // namespace farui

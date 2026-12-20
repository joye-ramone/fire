#include "farui/drop_list.h"
#include "farui/widgets.h"

#include <algorithm>
#include <cwctype>
#include <numeric>
#include <string_view>

namespace farui {

namespace {

constexpr int kMaxRows = 10;

size_t find_no_case(std::wstring_view text, std::wstring_view part) {
    if (part.empty()) return 0;
    auto it = std::search(text.begin(), text.end(), part.begin(), part.end(),
                          [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it == text.end() ? std::wstring_view::npos : static_cast<size_t>(it - text.begin());
}

} // namespace

void DropList::show() {
    if (items.empty()) return;
    selected = std::clamp(selected, 0, static_cast<int>(items.size()) - 1);
    open_ = true;
    find_.clear();
    shown_.resize(items.size());
    std::iota(shown_.begin(), shown_.end(), 0);
    scroll_top_ = selected - rows_ / 2;
    move_to(selected);
}

DropList::Result DropList::close(Result result) {
    open_ = false;
    list_rect = {};
    bar = {};
    return result;
}

DropList::Result DropList::choose() {
    selected = current_item();
    return close(Result::Chosen);
}

DropList::Result DropList::cancel() {
    return close(Result::Cancelled);
}

int DropList::current_item() const {
    return open_ ? shown_[current_] : selected;
}

void DropList::step(int dir) {
    int n = static_cast<int>(items.size());
    if (n > 0) selected = (selected + dir + n) % n;
}

void DropList::move_to(int row) {
    int count = shown_count();
    current_ = std::clamp(row, 0, count - 1);
    scroll_top_ = std::clamp(scroll_top_, current_ - rows_ + 1, current_);
    scroll_top_ = std::clamp(scroll_top_, 0, std::max(0, count - rows_));
}

void DropList::scroll_to(int top) {
    int count = shown_count();
    scroll_top_ = std::clamp(top, 0, std::max(0, count - rows_));
    current_ = std::clamp(current_, scroll_top_, std::min(scroll_top_ + rows_, count) - 1);
}

// The current item stays if it matches, unless only others start with the text.
void DropList::filter() {
    int item = current_item();
    shown_.clear();
    int same = -1, starts = -1;
    bool same_starts = false;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        size_t at = find_no_case(items[i], find_);
        if (at == std::wstring_view::npos) continue;
        int row = shown_count();
        if (i == item) {
            same = row;
            same_starts = at == 0;
        }
        if (at == 0 && starts < 0) starts = row;
        shown_.push_back(i);
    }
    move_to(same >= 0 && (same_starts || starts < 0) ? same : std::max(0, starts));
}

DropList::Result DropList::type(wchar_t ch) {
    // No item starts with a space: the one that opened the list comes here too.
    if (!open_ || ch < 32 || ch == 127 || (ch == L' ' && find_.empty())) return Result::None;
    std::wstring longer = find_ + ch;
    bool any = std::any_of(items.begin(), items.end(), [&](const std::wstring& item) {
        return find_no_case(item, longer) != std::wstring_view::npos;
    });
    if (!any) return Result::None; // a letter that would leave nothing is not taken
    find_ = std::move(longer);
    filter();
    return Result::Moved;
}

DropList::Result DropList::key(WPARAM vk, bool alt) {
    if (!open_) return Result::None;
    int page = std::max(1, rows_ - 1);
    switch (vk) {
        case VK_ESCAPE:
            return cancel();
        case VK_RETURN:
        case VK_TAB:
        case VK_F4:
            return choose();
        case VK_UP:
        case VK_DOWN: {
            if (alt) return choose();
            int count = shown_count();
            move_to((current_ + (vk == VK_DOWN ? 1 : -1) + count) % count);
            return Result::Moved;
        }
        case VK_PRIOR: move_to(current_ - page); return Result::Moved;
        case VK_NEXT:  move_to(current_ + page); return Result::Moved;
        case VK_HOME:  move_to(0); return Result::Moved;
        case VK_END:   move_to(shown_count() - 1); return Result::Moved;
        case VK_BACK:
            if (find_.empty()) return Result::None;
            find_.pop_back();
            filter();
            return Result::Moved;
    }
    return Result::None;
}

int DropList::row_at(float x, float y) const {
    if (!open_ || list_rect.empty() || row_h_ <= 0.0f || !rows_rect_.contains(x, y)) return -1;
    int row = scroll_top_ + static_cast<int>((y - rows_rect_.y) / row_h_);
    return row < std::min(scroll_top_ + rows_, shown_count()) ? row : -1;
}

bool DropList::hover(float x, float y) {
    int row = row_at(x, y);
    if (row < 0 || row == current_) return false;
    current_ = row;
    return true;
}

void DropList::draw_list(Screen& screen, const Theme& t, const Cells& field) {
    if (!open_) return;
    int below = screen.rows() - field.bottom() - 3; // without the two borders and the window's own
    int above = field.y - 3;
    int wanted = std::min(kMaxRows, static_cast<int>(items.size()));
    bool down = below >= wanted || below >= above;
    rows_ = std::clamp(down ? below : above, 1, wanted);
    move_to(current_);

    Cells box{ field.x, down ? field.bottom() : field.y - rows_ - 2, field.w - 1, rows_ + 2 };
    auto rect = [](const Cells& c) {
        return Rect{ static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.w), static_cast<float>(c.h) };
    };
    screen.fill(box, U' ', t.item_fg, t.bg);
    screen.frame(box, Frame::Single, t.border, t.bg);
    Cells rows = box.inset(1, 1);
    list_rect = rect(box);
    rows_rect_ = rect(rows);
    row_h_ = 1.0f;

    int count = shown_count();
    bar = draw_scroll_bar(screen, t, { box.right() - 1, rows.y, 1, rows_ }, count, rows_, scroll_top_); // on the border, as in Far

    for (int i = 0; i < rows_ && scroll_top_ + i < count; ++i) {
        int row = scroll_top_ + i, y = rows.y + i;
        const std::wstring& item = items[shown_[row]];
        uint32_t fg = row == current_ ? t.sel_fg : t.item_fg, bg = row == current_ ? t.sel_bg : t.bg;
        screen.fill({ rows.x, y, rows.w, 1 }, U' ', fg, bg);
        if (shown_[row] == selected) screen.put_char(rows.x, y, U'\u221A', fg, bg); // Far's mark
        int x = rows.x + 2, room = rows.w - 2;
        screen.put(x, y, item, fg, bg, room);
        if (find_.empty()) continue;
        size_t at = find_no_case(item, find_);
        int from = text_cells(std::wstring_view(item).substr(0, at));
        bool whole = text_cells(item) <= room;
        if (from + text_cells(find_) <= room - (whole ? 0 : 1)) {
            screen.put(x + from, y, std::wstring_view(item).substr(at, find_.size()), t.match_fg, bg);
        }
    }
}

} // namespace farui

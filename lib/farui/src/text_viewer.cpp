#include "farui/text_viewer.h"
#include "farui/clipboard.h"
#include "farui/widgets.h"
#include "farui/window.h"

#include <algorithm>
#include <cwctype>
#include <utility>

namespace farui {

namespace {

constexpr UINT_PTR kTimerNews = 0xFA04;
constexpr UINT     kNewsMs = 1500;
constexpr int      kWheelRows = 3;

// Where the next row of a wrapped line starts.
size_t row_end(std::wstring_view rest, int room) {
    if (rest.size() * 2 <= static_cast<size_t>(room)) return rest.size(); // it fits whatever is in it
    return text_index_at_cell(rest, room);
}

int rows_before(std::wstring_view line, size_t end, int room) {
    int rows = 0;
    for (size_t at = row_end(line, room); at <= end && at < line.size(); ++rows) {
        at += row_end(line.substr(at), room);
    }
    return rows;
}

std::wstring lower(std::wstring_view text) {
    std::wstring out(text);
    for (wchar_t& c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}

bool is_down(int vk) { return (GetKeyState(vk) & 0x8000) != 0; }

} // namespace

void TextViewer::attach(Window& win, WindowEvents& ev, Lines lines) {
    win_ = &win;
    lines_ = std::move(lines);
    ev.on_char = [this](wchar_t ch) { type(ch); };
    if (!ev.on_wheel) ev.on_wheel = [this](int delta) { wheel(delta); };
    ev.on_message = [this, next = std::move(ev.on_message)](UINT msg, WPARAM wp, LPARAM lp, LRESULT& out) {
        if (msg == WM_TIMER && wp == kTimerNews) {
            KillTimer(win_->hwnd(), kTimerNews);
            news_.clear();
            win_->invalidate();
            out = 0;
            return true;
        }
        return next && next(msg, wp, lp, out);
    };
    add_scrollbar_mouse(win, ev, bar_, [this](int top) { scroll_to(top); });
}

void TextViewer::reset() {
    finding_ = false;
    query_.clear();
    news_.clear();
    to_start();
}

void TextViewer::to_start() {
    top_ = {};
    at_end_ = true;
    found_ = -1;
    win_->invalidate();
}

void TextViewer::say(std::wstring news) {
    news_ = std::move(news);
    SetTimer(win_->hwnd(), kTimerNews, kNewsMs, nullptr);
    win_->invalidate();
}

// ---- Rows

void TextViewer::measure(std::span<const std::wstring> lines) {
    int n = static_cast<int>(lines.size());
    number_w_ = line_numbers && n > 0 ? std::max(4, text_cells(std::to_wstring(n))) : 0;
    room_ = std::max(2, area_.w - (number_w_ > 0 ? number_w_ + 1 : 0));
    total_ = n;
    starts_.clear();
    if (!wrap_) return;
    starts_.reserve(lines.size());
    total_ = 0;
    for (const std::wstring& line : lines) {
        starts_.push_back(total_);
        total_ += 1 + rows_before(line, line.size(), room_);
    }
}

int TextViewer::last_top() const {
    return std::max(0, total_ - area_.h);
}

int TextViewer::top_row() const {
    if (!wrap_) return top_.line;
    if (starts_.empty()) return 0;
    if (top_.line >= static_cast<int>(starts_.size())) return total_;
    int next = top_.line + 1 < static_cast<int>(starts_.size()) ? starts_[top_.line + 1] : total_;
    return std::min(starts_[top_.line] + top_.row, next - 1);
}

void TextViewer::go_to(int row) {
    row = std::clamp(row, 0, last_top());
    top_ = { row, 0 };
    if (!wrap_ || starts_.empty()) return;
    int line = static_cast<int>(std::upper_bound(starts_.begin(), starts_.end(), row) - starts_.begin()) - 1;
    top_ = { line, row - starts_[line] };
}

void TextViewer::scroll(int rows) {
    lines_([&](std::span<const std::wstring> lines) {
        measure(lines);
        int row = std::min(top_row(), last_top()) + rows;
        at_end_ = rows > 0 && row >= last_top();
        go_to(row);
    });
    win_->invalidate();
}

void TextViewer::scroll_to(int row) {
    lines_([&](std::span<const std::wstring> lines) {
        measure(lines);
        at_end_ = row >= last_top();
        go_to(row);
    });
    win_->invalidate();
}

void TextViewer::wheel(int delta) {
    if (delta != 0) scroll(delta < 0 ? kWheelRows : -kWheelRows);
}

// ---- Keys

void TextViewer::type(wchar_t ch) {
    if (!finding_ || ch < 32 || ch == 127) return;
    query_.push_back(ch);
    find(0);
}

bool TextViewer::key(WPARAM vk) {
    const bool shift = is_down(VK_SHIFT);
    const bool ctrl = is_down(VK_CONTROL) && !is_down(VK_MENU); // both are AltGr, which types characters

    if (ctrl && vk == 'F') {
        finding_ = !finding_;
        if (!finding_) found_ = -1;
        win_->invalidate();
        return true;
    }
    if (finding_) {
        if (vk == VK_ESCAPE) {
            finding_ = false;
            found_ = -1;
            win_->invalidate();
        } else if (vk == VK_BACK && !query_.empty()) {
            size_t n = query_.size();
            query_.resize(n - (n > 1 && IS_SURROGATE_PAIR(query_[n - 2], query_[n - 1]) ? 2 : 1));
            find(0);
        } else if (vk == VK_RETURN || vk == VK_F3) {
            find(shift ? -1 : 1);
        }
        return true;
    }
    if (ctrl) {
        if (vk != 'C') return false;
        copy_all();
        return true;
    }
    switch (vk) {
        case VK_F3:
            if (query_.empty()) return false;
            find(shift ? -1 : 1);
            return true;
        case 'W':
            wrap_ = !wrap_;
            top_.row = 0;
            say(wrap_ ? L"Wrap: ON" : L"Wrap: OFF");
            return true;
        case VK_UP:    scroll(-1); return true;
        case VK_DOWN:  scroll(1); return true;
        case VK_PRIOR: scroll(-area_.h); return true;
        case VK_NEXT:  scroll(area_.h); return true;
        case VK_HOME:  scroll(-total_); return true;
        case VK_END:
            lines_([&](std::span<const std::wstring> lines) {
                measure(lines);
                at_end_ = true;
                go_to(total_);
            });
            win_->invalidate();
            return true;
    }
    return false;
}

void TextViewer::find(int dir) {
    lines_([&](std::span<const std::wstring> lines) { find_in(lines, dir); });
    win_->invalidate();
}

void TextViewer::find_in(std::span<const std::wstring> lines, int dir) {
    int n = static_cast<int>(lines.size());
    int start = found_ < 0 || found_ >= n ? 0 : found_;
    if (found_ >= 0 || dir < 0) start += dir;
    found_ = -1;
    if (query_.empty() || n == 0) return;
    const std::wstring query = lower(query_);
    const int step = dir < 0 ? -1 : 1;
    for (int i = 0; i < n; ++i) {
        int index = ((start + i * step) % n + n) % n;
        size_t at = lower(lines[index]).find(query);
        if (at == std::wstring::npos) continue;
        found_ = index;
        at_end_ = false;
        measure(lines);
        int row = wrap_ ? starts_[index] + rows_before(lines[index], at, room_) : index;
        go_to(row - area_.h / 3);
        return;
    }
}

void TextViewer::copy_all() {
    std::wstring all;
    lines_([&](std::span<const std::wstring> lines) {
        for (const std::wstring& line : lines) {
            all += line;
            all += L"\r\n";
        }
    });
    if (!all.empty() && set_clipboard_text(win_->hwnd(), all)) say(L"Copied to clipboard");
}

// ---- Drawing

// The rows: the window's frame, the header, a line, the text, what is searched for, the frame.
void TextViewer::draw(Screen& screen, const Theme& t, std::wstring_view header) {
    const Cells all{ 0, 0, screen.cols(), screen.rows() };
    area_ = { 2, 3, all.w - 4, std::max(1, all.h - 4 - (finding_ ? 1 : 0)) };
    draw_header_line(screen, t, { 1, 1, all.w - 2, 1 }, header, news_);
    draw_separator(screen, t, all, 2);

    lines_([&](std::span<const std::wstring> lines) {
        measure(lines);
        go_to(follows && at_end_ ? total_ : top_row());
        size_t first = std::min(static_cast<size_t>(top_.line), lines.size());
        draw_text_view(screen, t, area_, {
            .lines = lines.subspan(first), .first = top_.line, .skip_rows = top_.row, .found = found_,
            .number_w = number_w_, .wrap = wrap_,
            .color = [&](const std::wstring& line) { return line_color ? line_color(line, t) : t.item_fg; } });
    });
    if (finding_) draw_find_line(screen, t, { 1, area_.bottom(), all.w - 2, 1 }, query_, found_);
    bar_ = draw_scroll_bar(screen, t, { all.w - 1, area_.y, 1, area_.h }, total_, area_.h, top_row());
}

} // namespace farui

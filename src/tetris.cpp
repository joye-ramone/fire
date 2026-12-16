#include "tetris.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fire {

namespace {

constexpr UINT kTimerTetrisTick = 901;

// Standard 7 tetrominoes (I, O, T, S, Z, J, L), 4 rotations each, 4 (x,y) offsets.
constexpr int kShapes[7][4][4][2] = {
    // I
    { {{0,1},{1,1},{2,1},{3,1}}, {{2,0},{2,1},{2,2},{2,3}}, {{0,2},{1,2},{2,2},{3,2}}, {{1,0},{1,1},{1,2},{1,3}} },
    // O
    { {{1,0},{2,0},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{2,1}} },
    // T
    { {{1,0},{0,1},{1,1},{2,1}}, {{1,0},{1,1},{2,1},{1,2}}, {{0,1},{1,1},{2,1},{1,2}}, {{1,0},{0,1},{1,1},{1,2}} },
    // S
    { {{1,0},{2,0},{0,1},{1,1}}, {{1,0},{1,1},{2,1},{2,2}}, {{1,1},{2,1},{0,2},{1,2}}, {{0,0},{0,1},{1,1},{1,2}} },
    // Z
    { {{0,0},{1,0},{1,1},{2,1}}, {{2,0},{1,1},{2,1},{1,2}}, {{0,1},{1,1},{1,2},{2,2}}, {{1,0},{0,1},{1,1},{0,2}} },
    // J
    { {{0,0},{0,1},{1,1},{2,1}}, {{1,0},{2,0},{1,1},{1,2}}, {{0,1},{1,1},{2,1},{2,2}}, {{1,0},{1,1},{0,2},{1,2}} },
    // L
    { {{2,0},{0,1},{1,1},{2,1}}, {{1,0},{1,1},{1,2},{2,2}}, {{0,1},{1,1},{2,1},{0,2}}, {{0,0},{1,0},{1,1},{1,2}} },
};

} // namespace

TetrisWindow::~TetrisWindow() {
    close();
}

uint32_t TetrisWindow::piece_color(int type) {
    static constexpr uint32_t kColors[7] = {
        0x55FFFF, // I - Far Cyan
        0xFFFF55, // O - Far Yellow
        0xD060FF, // T - Magenta
        0x55FF55, // S - Green
        0xFF5555, // Z - Red
        0x3B82F6, // J - Blue
        0xFF9933, // L - Orange
    };
    return kColors[type % 7];
}

void TetrisWindow::piece_cells(int type, int rot, int out_xy[4][2]) {
    int t = type % 7;
    int r = ((rot % 4) + 4) % 4;
    for (int i = 0; i < 4; ++i) {
        out_xy[i][0] = kShapes[t][r][i][0];
        out_xy[i][1] = kShapes[t][r][i][1];
    }
}

int TetrisWindow::next_random_type() {
    // Simple xorshift32
    uint32_t x = rng_state_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state_ = x;
    return static_cast<int>(x % 7u);
}

void TetrisWindow::open(HINSTANCE hinst, const farui::Theme& theme) {
    theme_ = theme;
    rng_state_ = static_cast<uint32_t>(GetTickCount64() ^ 0x9E3779B9u);
    if (rng_state_ == 0) rng_state_ = 0xCAFEBABEu;

    if (!created_) {
        farui::WindowEvents ev;
        ev.on_paint = [this](farui::Canvas& cv, const farui::Rect& r) { paint(cv, r); };
        ev.on_keydown = [this](WPARAM vk, bool is_sys, bool) { on_keydown(vk, is_sys); };
        ev.on_mouse_move = [this](int x, int y) {
            bool ch = close_rc_.contains(static_cast<float>(x), static_cast<float>(y));
            if (ch != close_hovered_) { close_hovered_ = ch; win_.invalidate(); }
            SetCursor(LoadCursorW(nullptr, ch ? IDC_HAND : IDC_ARROW));
        };
        ev.on_mouse_leave = [this]() {
            if (close_hovered_) { close_hovered_ = false; win_.invalidate(); }
        };
        ev.on_mouse_down = [this](int x, int y, bool right, bool) {
            if (!right && close_rc_.contains(static_cast<float>(x), static_cast<float>(y))) {
                close();
            }
        };
        ev.on_message = [this](UINT msg, WPARAM wp, LPARAM, LRESULT& out) {
            if (msg == WM_CLOSE) {
                close();
                out = 0;
                return true;
            }
            if (msg == WM_TIMER && wp == kTimerTetrisTick) {
                if (!paused_ && !game_over_) {
                    step_down();
                    win_.invalidate();
                }
                out = 0;
                return true;
            }
            return false;
        };

        if (!win_.create(hinst, L"FireTetrisWindowClass", L"Fire Tetris",
                         farui::WindowMode::App, 640, 640, std::move(ev), nullptr, 101)) {
            return;
        }
        created_ = true;
    }

    win_.set_theme(theme_);
    reset_game();
    float s = win_.dpi_scale();
    win_.show_centered(static_cast<int>(std::round(640.0f * s)),
                       static_cast<int>(std::round(640.0f * s)), 0.14f);
    update_timer();
}

void TetrisWindow::close() {
    if (win_.hwnd()) KillTimer(win_.hwnd(), kTimerTetrisTick);
    win_.hide();
}

void TetrisWindow::reset_game() {
    memset(board_, 0, sizeof(board_));
    score_ = 0;
    lines_ = 0;
    level_ = 1;
    paused_ = false;
    game_over_ = false;
    next_type_ = next_random_type();
    spawn_piece();
}

void TetrisWindow::spawn_piece() {
    cur_.type = next_type_;
    cur_.rot = 0;
    cur_.x = 3;
    cur_.y = 0;
    next_type_ = next_random_type();
    if (collides(cur_)) {
        game_over_ = true;
        update_timer();
    }
}

bool TetrisWindow::collides(const Piece& p) const {
    int cells[4][2];
    piece_cells(p.type, p.rot, cells);
    for (int i = 0; i < 4; ++i) {
        int gx = p.x + cells[i][0];
        int gy = p.y + cells[i][1];
        if (gx < 0 || gx >= kCols || gy >= kRows) return true;
        if (gy >= 0 && board_[gy][gx] != 0) return true;
    }
    return false;
}

void TetrisWindow::lock_piece() {
    int cells[4][2];
    piece_cells(cur_.type, cur_.rot, cells);
    uint32_t col = piece_color(cur_.type);
    for (int i = 0; i < 4; ++i) {
        int gx = cur_.x + cells[i][0];
        int gy = cur_.y + cells[i][1];
        if (gy >= 0 && gy < kRows && gx >= 0 && gx < kCols) {
            board_[gy][gx] = col;
        }
    }
    clear_lines();
    spawn_piece();
}

void TetrisWindow::clear_lines() {
    int cleared = 0;
    for (int r = kRows - 1; r >= 0; --r) {
        bool full = true;
        for (int c = 0; c < kCols; ++c) {
            if (board_[r][c] == 0) { full = false; break; }
        }
        if (full) {
            ++cleared;
            for (int rr = r; rr > 0; --rr) {
                memcpy(board_[rr], board_[rr - 1], sizeof(board_[rr]));
            }
            memset(board_[0], 0, sizeof(board_[0]));
            ++r; // re-check shifted row
        }
    }
    if (cleared > 0) {
        static constexpr int kPts[5] = { 0, 100, 300, 500, 800 };
        score_ += kPts[std::min(cleared, 4)] * level_;
        lines_ += cleared;
        int new_lvl = 1 + lines_ / 10;
        if (new_lvl != level_) {
            level_ = new_lvl;
            update_timer();
        }
    }
}

bool TetrisWindow::step_down() {
    Piece next = cur_;
    ++next.y;
    if (!collides(next)) {
        cur_ = next;
        return true;
    }
    lock_piece();
    return false;
}

void TetrisWindow::hard_drop() {
    int dropped = 0;
    while (true) {
        Piece next = cur_;
        ++next.y;
        if (collides(next)) break;
        cur_ = next;
        ++dropped;
    }
    score_ += dropped * 2;
    lock_piece();
}

void TetrisWindow::update_timer() {
    if (!win_.hwnd()) return;
    if (paused_ || game_over_) {
        KillTimer(win_.hwnd(), kTimerTetrisTick);
        return;
    }
    UINT ms = static_cast<UINT>(std::max(80, 520 - (level_ - 1) * 45));
    SetTimer(win_.hwnd(), kTimerTetrisTick, ms, nullptr);
}

void TetrisWindow::on_keydown(WPARAM vk, bool is_syskey) {
    if (vk == VK_ESCAPE || (is_syskey && vk == VK_F4)) { close(); return; }
    if (vk == 'R') { reset_game(); update_timer(); win_.invalidate(); return; }
    if (vk == 'P' && !game_over_) { paused_ = !paused_; update_timer(); win_.invalidate(); return; }
    if (paused_ || game_over_) return;

    bool changed = false;
    if (vk == VK_LEFT || vk == 'A') {
        Piece p = cur_; --p.x;
        if (!collides(p)) { cur_ = p; changed = true; }
    } else if (vk == VK_RIGHT || vk == 'D') {
        Piece p = cur_; ++p.x;
        if (!collides(p)) { cur_ = p; changed = true; }
    } else if (vk == VK_DOWN || vk == 'S') {
        if (step_down()) score_ += 1;
        changed = true;
    } else if (vk == VK_UP || vk == 'W') {
        Piece p = cur_; p.rot = (p.rot + 1) % 4;
        static constexpr int kKicks[5] = { 0, -1, 1, -2, 2 };
        for (int dx : kKicks) {
            Piece pk = p;
            pk.x += dx;
            if (!collides(pk)) { cur_ = pk; changed = true; break; }
        }
    } else if (vk == VK_SPACE) {
        hard_drop();
        changed = true;
    }
    if (changed) win_.invalidate();
}

void TetrisWindow::paint(farui::Canvas& cv, const farui::Rect& bounds) {
    float s = cv.dpi_scale();
    auto box = cv.double_box(bounds, L" FIRE TETRIS ",
                             L" Arrows:Move/Rot  Space:Drop  P:Pause  R:Restart  Esc:Quit ",
                             true, close_hovered_);
    close_rc_ = box.close_rect;

    farui::Rect inner = box.inner.inset(10.0f * s, 10.0f * s);
    auto split = farui::SplitPane::horizontal(inner, 0.58f, 12.0f * s);

    // --- Left: 10x20 Playfield ---
    float cell = std::floor(std::min(split.first.w / kCols, split.first.h / kRows));
    float bw = cell * kCols;
    float bh = cell * kRows;
    float bx = std::round(split.first.x + (split.first.w - bw) * 0.5f);
    float by = std::round(split.first.y + (split.first.h - bh) * 0.5f);

    farui::Rect field{ bx, by, bw, bh };
    cv.fill_rect(field, theme_.input_bg);
    cv.stroke_rect({ bx - 1.0f, by - 1.0f, bw + 2.0f, bh + 2.0f }, theme_.border, 1.0f);

    // Subtle console grid dots
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            float cx = bx + c * cell;
            float cy = by + r * cell;
            if (board_[r][c] != 0) {
                cv.fill_rect({ cx + 1.0f, cy + 1.0f, cell - 2.0f, cell - 2.0f }, board_[r][c]);
            } else {
                cv.fill_rect({ cx + cell * 0.5f, cy + cell * 0.5f, 1.0f, 1.0f }, theme_.item_dim_fg, 0.35f);
            }
        }
    }

    // Ghost landing piece + active piece
    if (!game_over_) {
        Piece ghost = cur_;
        while (true) {
            Piece g2 = ghost; ++g2.y;
            if (collides(g2)) break;
            ghost = g2;
        }
        int gcells[4][2];
        piece_cells(ghost.type, ghost.rot, gcells);
        for (int i = 0; i < 4; ++i) {
            int gx = ghost.x + gcells[i][0];
            int gy = ghost.y + gcells[i][1];
            if (gy >= 0 && gy < kRows && gx >= 0 && gx < kCols) {
                cv.stroke_rect({ bx + gx * cell + 2.0f, by + gy * cell + 2.0f, cell - 4.0f, cell - 4.0f },
                               theme_.item_dim_fg, 1.0f);
            }
        }

        int cells[4][2];
        piece_cells(cur_.type, cur_.rot, cells);
        uint32_t col = piece_color(cur_.type);
        for (int i = 0; i < 4; ++i) {
            int gx = cur_.x + cells[i][0];
            int gy = cur_.y + cells[i][1];
            if (gy >= 0 && gy < kRows && gx >= 0 && gx < kCols) {
                cv.fill_rect({ bx + gx * cell + 1.0f, by + gy * cell + 1.0f, cell - 2.0f, cell - 2.0f }, col);
            }
        }
    }

    // --- Right: Next Piece + Score + Controls ---
    farui::Rect side = split.second;
    farui::Rect next_box = side.split_top(std::round(110.0f * s), 12.0f * s);
    cv.single_box(next_box, L" Next ");
    {
        int ncells[4][2];
        piece_cells(next_type_, 0, ncells);
        float nc = std::round(18.0f * s);
        float ox = std::round(next_box.x + (next_box.w - nc * 4.0f) * 0.5f);
        float oy = std::round(next_box.y + (next_box.h - nc * 3.0f) * 0.5f + 6.0f * s);
        uint32_t ncol = piece_color(next_type_);
        for (int i = 0; i < 4; ++i) {
            cv.fill_rect({ ox + ncells[i][0] * nc + 1.0f, oy + ncells[i][1] * nc + 1.0f, nc - 2.0f, nc - 2.0f }, ncol);
        }
    }

    std::vector<farui::InfoRow> stats = {
        { L"Score", std::to_wstring(score_), -1.0f },
        { L"Lines", std::to_wstring(lines_), -1.0f },
        { L"Level", std::to_wstring(level_), -1.0f },
    };
    farui::Rect stats_rc = side.split_top(std::round(90.0f * s), 12.0f * s);
    farui::draw_key_value_list(cv, stats_rc, stats, 64.0f);

    cv.section_divider(side.left(), side.right(), side.top(), L" Keys ");
    side.split_top(12.0f * s);
    static const std::vector<farui::HotkeyEntry> kKeys = {
        { L"Left/Right", L"Move" },
        { L"Up",         L"Rotate" },
        { L"Down",       L"Soft drop" },
        { L"Space",      L"Hard drop" },
        { L"P / R",      L"Pause/Reset" },
    };
    farui::draw_hotkeys_list(cv, side, kKeys, 86.0f);

    if (paused_ || game_over_) {
        farui::ModalDialog overlay;
        overlay.open = true;
        overlay.title = game_over_ ? L" GAME OVER " : L" PAUSED ";
        overlay.message = game_over_
            ? (L"Score: " + std::to_wstring(score_) + L"  — Press R to restart")
            : L"Press P to resume";
        overlay.ok_label = game_over_ ? L" R:Restart " : L" P:Resume ";
        overlay.draw(cv, bounds);
    }
}

} // namespace fire

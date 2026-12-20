#include "tetris.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fire {

namespace {

constexpr UINT kTimerTetrisTick = 901;

// The window: the field with its border, a space, and the column beside it.
constexpr int kFieldX = 2, kFieldY = 1;
constexpr int kSideX = kFieldX + 10 * 2 + 2 + 2, kSideW = 24;
constexpr int kWindowCols = kSideX + kSideW + 2, kWindowRows = 20 + 2 + 2;

void put_square(farui::Screen& screen, int x, int y, uint32_t rgb) {
    screen.put(x, y, L"[]", farui::Theme::mix(rgb, 0x000000, 0.35f), rgb);
}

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
        ev.on_draw = [this](farui::Screen& screen, const farui::Theme& t) { draw(screen, t); };
        ev.on_keydown = [this](WPARAM vk, bool is_sys, bool) { on_keydown(vk, is_sys); };
        ev.on_mouse_leave = [this]() { mouse_ = farui::kNoMouse; win_.invalidate(); };
        ev.on_mouse_move = [this](int x, int y) { mouse_ = { x, y }; win_.invalidate(); };
        ev.on_mouse_down = [this](int x, int y, bool right, bool) {
            if (!right && close_area_.contains(x, y)) close();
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
        win_.set_fixed_size();
        created_ = true;
    }

    reset_game();
    win_.move_to_cursor_monitor();
    RECT work = win_.work_area();
    SIZE size = win_.fit_font(theme_, [](farui::CellSize) { return SIZE{ kWindowCols, kWindowRows }; },
                              { work.right - work.left, work.bottom - work.top });
    float room = static_cast<float>(work.bottom - work.top);
    win_.show_centered(size.cx, size.cy, std::clamp((room - static_cast<float>(size.cy)) * 0.5f / room, 0.0f, 0.14f));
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

void TetrisWindow::draw(farui::Screen& screen, const farui::Theme& t) {
    const farui::Cells all{ 0, 0, screen.cols(), screen.rows() };
    close_area_ = draw_frame(screen, t, all, { .title = L"FIRE TETRIS", .hints = L"Space:Drop  P:Pause  R:Restart  Esc:Quit",
                                               .close = true, .mouse = mouse_ });

    // --- Left: 10x20 Playfield ---
    const farui::Cells field{ kFieldX, kFieldY, kCols * 2 + 2, kRows + 2 };
    screen.fill(field, U' ', t.item_dim_fg, t.input_bg);
    screen.frame(field, farui::Frame::Single, t.border, t.bg);
    const int fx = field.x + 1, fy = field.y + 1;
    const uint32_t dots = farui::Theme::mix(t.input_bg, t.item_dim_fg, 0.5f);
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            if (board_[r][c] != 0) put_square(screen, fx + c * 2, fy + r, board_[r][c]);
            else screen.put(fx + c * 2, fy + r, L" \u00B7", dots, t.input_bg);
        }
    }

    // Where the piece will land, and the piece
    if (!game_over_) {
        Piece ghost = cur_;
        for (Piece lower = ghost; !collides(lower); ++lower.y) ghost = lower;
        auto each_square = [&](const Piece& p, auto&& put) {
            int cells[4][2];
            piece_cells(p.type, p.rot, cells);
            for (const auto& cell : cells) {
                int gx = p.x + cell[0], gy = p.y + cell[1];
                if (gy >= 0 && gy < kRows && gx >= 0 && gx < kCols) put(fx + gx * 2, fy + gy);
            }
        };
        each_square(ghost, [&](int x, int y) { screen.put(x, y, L"[]", t.item_dim_fg, t.input_bg); });
        each_square(cur_, [&](int x, int y) { put_square(screen, x, y, piece_color(cur_.type)); });
    }

    // --- Right: Next Piece + Score + Controls ---
    farui::Cells side{ kSideX, kFieldY, kSideW, 1 };
    draw_line(screen, t, side, L"Next");
    int next[4][2];
    piece_cells(next_type_, 0, next);
    for (const auto& cell : next) {
        put_square(screen, side.x + (side.w - 8) / 2 + cell[0] * 2, side.y + 2 + cell[1], piece_color(next_type_));
    }
    side.y += 5;
    draw_line(screen, t, side, L"Score");
    const std::vector<farui::InfoRow> stats = {
        { L"Score", std::to_wstring(score_) },
        { L"Lines", std::to_wstring(lines_) },
        { L"Level", std::to_wstring(level_) },
    };
    draw_key_value_list(screen, t, { side.x, side.y + 1, side.w, 3 }, stats);
    side.y += 5;
    draw_line(screen, t, side, L"Keys");
    static const std::vector<farui::HotkeyEntry> kKeys = {
        { L"Left/Right", L"Move" },
        { L"Up",         L"Rotate" },
        { L"Down",       L"Soft drop" },
        { L"Space",      L"Hard drop" },
        { L"P / R",      L"Pause/Reset" },
    };
    draw_hotkeys_list(screen, t, { side.x, side.y + 1, side.w, 5 }, kKeys);

    if (paused_ || game_over_) {
        farui::ModalDialog overlay;
        overlay.open = true;
        overlay.title = game_over_ ? L"GAME OVER" : L"PAUSED";
        overlay.message = game_over_ ? L"Score: " + std::to_wstring(score_) + L". Press R to restart." : L"Press P to resume.";
        overlay.ok_label = game_over_ ? L"R:Restart" : L"P:Resume";
        overlay.draw(screen, t);
    }
}

} // namespace fire

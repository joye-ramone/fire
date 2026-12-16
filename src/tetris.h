#pragma once

#include "farui/farui.h"
#include <windows.h>

namespace fire {

// Hidden Easter egg: Far Manager–style Tetris built on farui::Window + farui::Canvas.
// Runs on a native Win32 timer only while open (0% CPU when closed).
class TetrisWindow {
public:
    TetrisWindow() = default;
    ~TetrisWindow();

    void open(HINSTANCE hinst, const farui::Theme& theme);
    void close();
    bool is_open() const { return win_.is_visible(); }

private:
    static constexpr int kCols = 10;
    static constexpr int kRows = 20;

    struct Piece {
        int type = 0; // 0..6
        int rot  = 0; // 0..3
        int x    = 3;
        int y    = 0;
    };

    void reset_game();
    void spawn_piece();
    bool collides(const Piece& p) const;
    void lock_piece();
    void clear_lines();
    bool step_down();
    void hard_drop();
    void update_timer();
    void paint(farui::Canvas& cv, const farui::Rect& bounds);
    void on_keydown(WPARAM vk, bool is_syskey);

    farui::Window win_;
    farui::Theme  theme_;
    farui::Rect   close_rc_{};
    bool          close_hovered_ = false;
    bool          created_ = false;

    uint32_t board_[kRows][kCols]{};
    Piece    cur_{};
    int      next_type_ = 0;
    int      score_ = 0;
    int      lines_ = 0;
    int      level_ = 1;
    bool     paused_ = false;
    bool     game_over_ = false;
    uint32_t rng_state_ = 0x12345678u;

    int next_random_type();
    static uint32_t piece_color(int type);
    static void piece_cells(int type, int rot, int out_xy[4][2]);
};

} // namespace fire

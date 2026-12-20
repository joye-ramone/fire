#pragma once

#include "farui/screen.h"
#include "farui/scroll_bar.h"
#include "farui/theme.h"
#include <windows.h>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace farui {

class Window;
struct WindowEvents;

// Text to read, in a window that has nothing else: a line that says what it is, the text with a
// scrollbar, and a line to find something. With wrapping it scrolls by the rows on the screen, so
// the end of the text can always be reached. The text belongs to the window.
class TextViewer {
public:
    // Calls back with the text, and holds its lock meanwhile if it needs one.
    using Read = std::function<void(std::span<const std::wstring>)>;
    using Lines = std::function<void(const Read&)>;

    bool line_numbers = false;
    bool follows = false; // what is at the end of the text stays at the end when the text grows
    std::function<uint32_t(const std::wstring&, const Theme&)> line_color; // without it all have the theme's

    // Takes characters, the scrollbar and a timer from the window, and the wheel if ev does not have it
    // yet. Call it when the other handlers are set. The window itself passes the keys on to key().
    void attach(Window& win, WindowEvents& ev, Lines lines);

    void draw(Screen& screen, const Theme& t, std::wstring_view header); // inside the window's frame
    const Cells& text_area() const { return area_; } // for what is shown instead of a text

    // Arrows, PgUp, PgDn, Home, End, Ctrl+F, F3, Ctrl+C for all of the text, and W for wrapping.
    // False: the key is for something else. While finding() all keys are for this.
    bool key(WPARAM vk);
    void wheel(int delta);
    bool finding() const { return finding_; }

    void reset();   // for another text: also ends finding
    void to_start(); // the same for a new version of the text: a text that follows does it again
    void say(std::wstring news); // for a moment, beside the header

private:
    struct Place { // of the first row in view; it stays right when the window gets wider
        int line = 0;
        int row = 0; // of a wrapped line
    };

    void type(wchar_t ch);
    void measure(std::span<const std::wstring> lines);
    int  top_row() const;
    int  last_top() const; // the first row when the end is in view
    void go_to(int row);
    void scroll(int rows); // by the user
    void scroll_to(int row);
    void find(int dir); // -1, 1: the one before or after; 0: here or after
    void find_in(std::span<const std::wstring> lines, int dir);
    void copy_all();

    Window*          win_ = nullptr;
    Lines            lines_;
    ScrollBar        bar_{};
    Cells            area_{ 0, 0, 80, 20 };
    Place            top_{};
    bool             at_end_ = true;
    bool             wrap_ = false;
    bool             finding_ = false;
    std::wstring     query_;
    int              found_ = -1; // the line
    std::wstring     news_;

    // From the last measure():
    int              number_w_ = 0;
    int              room_ = 80;
    int              total_ = 0;
    std::vector<int> starts_; // with wrapping, the first row of each line
};

} // namespace farui

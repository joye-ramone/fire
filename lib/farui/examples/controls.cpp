// farui's controls on a character grid, as in Far: a settings window that takes its size from its
// font, Far's copy dialog, a warning, every control in every state, and a window with a text.
#include "farui/app.h"
#include "farui/char_window.h"
#include "farui/fonts.h"
#include "farui/text_viewer.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>

using namespace farui;

namespace {

constexpr const wchar_t* kThemes[4] = { L"far-black", L"far-navy", L"amber", L"green" };

enum Id {
    kTheme = 1, // and the next three
    kHotkey = 10, kFont, kSize, kWidth, kRows, kDetail, kSave, kCopyOpen, kStates, kClose,
    kTo = 30, kRights, kRights2, kRights3, kExisting, kStamps, kLinks, kMany, kFilter, kCopy, kFilterBtn, kCopyCancel,
    kDelete = 50, kDeleteCancel,
    kBar = 60, kMore, kStatesClose,
    kCheck = 100,
    kEffects = 130, kReplay, kBreak, kEffectsClose, kLook = 140, kPart = 200, // and the next ones
};

struct Part {
    const wchar_t* label;
    float Effects::* value;
};
constexpr Part kParts[] = { // in three groups: they stand still, they move, they react
    { L"&Scanlines:",      &Effects::scanlines }, { L"&Glow:",          &Effects::glow },
    { L"&Dark corners:",   &Effects::corners },   { L"C&urved glass:",  &Effects::curve },
    { L"Color s&tripes:",  &Effects::stripes },   { L"Color fr&inges:", &Effects::fringes },
    { L"&Polished glass:", &Effects::shine },     { L"Ic&y edges:",     &Effects::frost },
    { L"Crac&ks:",         &Effects::cracks },    { L"Soft shade:",      &Effects::shade },
    { L"Line bloom:",      &Effects::bloom },
    { L"&Flicker:",        &Effects::flicker },   { L"&Rolling band:",  &Effects::band },
    { L"&Noise:",          &Effects::noise },     { L"&Wobble:",        &Effects::wobble },
    { L"Afterg&low:",      &Effects::afterglow }, { L"Switc&h-on:",     &Effects::switch_on },
    { L"Fla&mes:",         &Effects::flames },
    { L"Focus glint:",     &Effects::glint },     { L"Mouse light:",     &Effects::mouse_light },
    { L"Click ripple:",    &Effects::ripple },    { L"Light trail:",     &Effects::trail },
    { L"Tilt:",            &Effects::tilt },      { L"Lens:",            &Effects::lens },
    { L"Gliding focus:",   &Effects::glide },
};

constexpr int kStillParts = 11, kMovingParts = 7, kReactingRows = 4;

struct Look {
    const wchar_t* name;
    Effects        effects;
};
const Look kLooks[] = {
    { L"&Quiet", Effects::crt() },
    { L"&Arcade", { .scanlines = 0.5f, .glow = 0.6f, .corners = 0.4f, .curve = 0.45f, .stripes = 0.5f, .fringes = 0.25f,
                    .afterglow = 0.2f, .switch_on = 0.6f } },
    { L"&Old terminal", { .scanlines = 0.45f, .glow = 0.8f, .corners = 0.5f, .curve = 0.6f, .flicker = 0.3f, .band = 0.35f,
                          .noise = 0.2f, .afterglow = 0.8f, .switch_on = 0.8f } },
    { L"&Broken", { .scanlines = 0.5f, .glow = 0.7f, .corners = 0.6f, .curve = 0.8f, .stripes = 0.2f, .fringes = 0.9f,
                    .flicker = 0.8f, .band = 0.9f, .noise = 0.8f, .wobble = 0.8f, .afterglow = 0.5f, .switch_on = 1.0f } },
    { L"On fire", { .scanlines = 0.2f, .glow = 0.6f, .corners = 0.3f, .flames = 0.7f, .switch_on = 0.5f } },
    { L"Polished", { .glow = 0.4f, .shine = 0.8f } },
    { L"Frozen", { .glow = 0.4f, .shine = 0.4f, .frost = 0.6f } },
    { L"Smashed", { .scanlines = 0.2f, .glow = 0.5f, .corners = 0.3f, .shine = 0.7f, .cracks = 0.8f } },
    { L"All at once", { .scanlines = 0.4f, .glow = 0.6f, .corners = 0.5f, .curve = 0.4f, .shine = 0.5f, .cracks = 0.8f,
                        .noise = 0.3f, .flames = 0.6f, .switch_on = 0.6f } },
    { L"Lamp", { .glow = 0.3f, .shine = 0.2f, .shade = 0.8f, .glint = 0.7f, .mouse_light = 0.7f } },
    { L"Playful", { .glow = 0.3f, .shade = 0.8f, .mouse_light = 0.5f, .ripple = 0.8f, .trail = 0.7f, .glide = 0.9f } },
    { L"Card", { .glow = 0.3f, .shine = 0.5f, .shade = 0.8f, .mouse_light = 0.6f, .tilt = 0.9f, .glide = 0.7f } },
    { L"Reader", { .shade = 0.6f, .lens = 0.8f, .glide = 0.6f } },
    { L"Neon", { .glow = 0.3f, .corners = 0.3f, .shade = 0.8f, .bloom = 0.8f, .glint = 0.6f, .glide = 0.7f } },
};

// A text that can be scrolled, wrapped and searched, and that grows.
struct TextDemo {
    Window                    win;
    TextViewer                view;
    std::vector<std::wstring> lines;

    void add_line() {
        std::wstring line = L"Line " + std::to_wstring(lines.size() + 1);
        if (lines.size() % 5 == 2) for (int i = 0; i < 40; ++i) line += L" and more";
        lines.push_back(std::move(line));
        win.invalidate();
    }

    void open(HINSTANCE hinst, const Theme& theme, Window* parent) {
        if (!win.hwnd()) {
            WindowEvents ev;
            ev.on_draw = [this](Screen& screen, const Theme& t) {
                win.draw_frame(screen, t, { .title = L"TEXT", .hints = L"Ctrl+F Find  W Wrap  L Numbers  Ins Add  Esc Close",
                                            .close = true });
                view.draw(screen, t, L"It follows the end of the text");
            };
            ev.on_keydown = [this](WPARAM vk, bool, bool) {
                if (view.key(vk)) return;
                if (vk == VK_ESCAPE) win.hide();
                else if (vk == VK_INSERT) add_line();
                else if (vk == 'L') {
                    view.line_numbers = !view.line_numbers;
                    win.invalidate();
                }
            };
            ev.on_close = [this] { win.hide(); };
            view.follows = true;
            view.line_numbers = true;
            view.attach(win, ev, [this](const TextViewer::Read& read) { read(lines); });
            if (!win.create(hinst, L"FarUiTextClass", L"FarUI Text", WindowMode::App, 900, 500, std::move(ev))) return;
            while (lines.size() < 60) add_line();
        }
        win.set_theme(theme);
        win.set_parent(parent);
        win.move_to_cursor_monitor();
        CellSize cell = win.cell();
        win.show_centered(cell.w * 80, cell.h * 24, 0.2f);
        view.reset();
    }
};

struct Demo {
    CharWindow win;
    Theme      theme = Theme::from_preset(kThemes[0]);
    Effects    looks = Effects::crt(); // what the theme gets while they are on
    int        hits = 0;
    Form       settings, copy, warning, states, effects;
    TextDemo   text;

    void set_colors(int preset) {
        Theme t = Theme::from_preset(kThemes[preset]);
        t.font_name = theme.font_name;
        t.font_size = theme.font_size;
        t.effects = theme.effects;
        theme = t;
        apply_theme();
    }

    void apply_theme() {
        win.set_theme(theme);
        if (text.win.hwnd()) text.win.set_theme(theme);
    }

    void apply_effects() {
        theme.effects = effects.get(kEffects).checked ? looks : Effects{};
        apply_theme();
    }

    void build_settings() {
        Form& f = settings;
        f.title = L"SETTINGS";
        f.hints = L"F2 Theme  F3 Text  F4 Effects  F5 Copy  F7 States  F8 Delete  F9 Grid";

        f.label(0, 0, L"Theme:");
        f.radio(kTheme + 0, 1, 9, 0, L"Far &Black", true);
        f.radio(kTheme + 1, 1, 25, 0, L"Far &Navy", false);
        f.radio(kTheme + 2, 1, 40, 0, L"A&mber CRT", false);
        f.radio(kTheme + 3, 1, 56, 0, L"Matri&x Green", false);
        f.label(0, 1, L"Hot&key:");
        f.hotkey(kHotkey, 9, 1, 64, { MOD_ALT, VK_SPACE });
        f.label(0, 2, L"&Font:");
        auto fonts = fixed_fonts(theme.font_name);
        int current = static_cast<int>(std::find(fonts.begin(), fonts.end(), theme.font_name) - fonts.begin());
        f.combo(kFont, 9, 2, 46, fonts, current);
        f.label(58, 2, L"Si&ze:");
        f.number(kSize, 64, 2, 9, static_cast<int>(theme.font_size), 10, 36);

        f.line(0, 3, 35, L"Sources");
        f.line(38, 3, 35, L"UI & Behavior");
        const wchar_t* left[] = { L"&Start Menu Apps", L"&UWP / Store Apps", L"&Windows Settings", L"S&ystem, Audio & Tiling",
                                  L"&Open Window Switcher", L"Quick &Calculator", L"C&lipboard History", L"&Process List / Killer",
                                  L"SS&H Config Hosts", L"B&rowser Bookmarks", L"&Everything File Search" };
        const wchar_t* right[] = { L"Lef&t Hotkeys Panel", L"Ri&ght SysInfo Panel", L"Selected &Item Icon", L"&Always On Top",
                                   L"&Quick Tab Prefixes", L"&Daily Update Check" };
        for (int i = 0; i < 11; ++i) f.check(kCheck + i, 0, 4 + i, left[i], true);
        for (int i = 0; i < 6; ++i) f.check(kCheck + 11 + i, 38, 4 + i, right[i], i != 5);
        f.line(38, 10, 35, L"Layout");
        f.label(38, 11, L"Width (px):");
        f.number(kWidth, 60, 11, 13, 1040, 420, 1600, 40);
        f.label(38, 12, L"Max Rows:");
        f.number(kRows, 60, 12, 13, 14, 5, 30);
        f.label(38, 13, L"Detail Col:");
        f.number(kDetail, 60, 13, 13, 260, 100, 600, 20);

        f.line(15);
        f.button(kSave, 16, L"Sa&ve", true);
        f.button(kCopyOpen, 16, L"Copy...");
        f.button(kStates, 16, L"States...");
        f.button(kClose, 16, L"Cancel");

        f.on_change = [this](Control& c) {
            if (c.id >= kTheme && c.id < kTheme + 4) set_colors(c.id - kTheme);
            if (c.id == kFont) theme.font_name = c.list.items[c.list.current_item()];
            if (c.id == kSize) theme.font_size = static_cast<float>(c.value);
            if (c.id == kFont || c.id == kSize) apply_theme();
        };
        f.on_button = [this](Control& c) {
            if (c.id == kCopyOpen) win.open(copy);
            else if (c.id == kStates) win.open(states);
            else win.close();
        };
        f.on_cancel = [this] { win.close(); };
    }

    // The same rows and words as in Far.
    void build_copy() {
        Form& f = copy;
        f.title = L"Copy";
        f.label(0, 0, L"C&opy build.bat to:");
        f.edit(kTo, 0, 1, 70, L"F:\\games\\");
        f.line(2);
        f.label(0, 3, L"&Access rights:");
        f.radio(kRights, 1, 15, 3, L"Defau&lt", true);
        f.radio(kRights2, 1, 27, 3, L"Co&py", false);
        f.radio(kRights3, 1, 36, 3, L"&Inherit", false);
        f.line(4);
        f.label(0, 5, L"Already e&xisting files:");
        f.combo(kExisting, 24, 5, 46, { L"Ask", L"Overwrite", L"Skip", L"Rename", L"Append", L"Only newer file(s)" }, 0);
        f.check(kStamps, 0, 6, L"Preserve all &timestamps", false);
        f.check(kLinks, 0, 7, L"Cop&y contents of symbolic links", false);
        f.check(kMany, 0, 8, L"Process &multiple destinations", false);
        f.line(9);
        f.check(kFilter, 0, 10, L"&Use filter", false);
        f.line(11);
        f.button(kCopy, 12, L"Copy", true);
        f.button(kFilterBtn, 12, L"Filter").disabled = true;
        f.button(kCopyCancel, 12, L"Ca&ncel");
        f.on_change = [this](Control& c) { if (c.id == kFilter) copy.get(kFilterBtn).disabled = !c.checked; };
        f.on_button = [this](Control& c) { if (c.id != kFilterBtn) win.close(copy); };
        f.on_cancel = [this] { win.close(copy); };
    }

    void build_warning() {
        Form& f = warning;
        f.title = L"Delete";
        f.warning = true;
        f.label(0, 0, L"Do you wish to move to the Recycle Bin the file");
        f.label(0, 1, L"                holiday photo.txt");
        f.line(2);
        f.button(kDelete, 3, L"&Delete");
        f.button(kDeleteCancel, 3, L"&Cancel", true);
        f.set_focus(kDeleteCancel);
        f.on_button = [this](Control&) { win.close(warning); };
        f.on_cancel = [this] { win.close(warning); };
    }

    void build_states() {
        Form& f = states;
        f.title = L"Every state";
        int id = 70;
        f.check(id++, 0, 0, L"Checked", true);
        f.check(id++, 24, 0, L"Not checked", false);
        f.check(id++, 48, 0, L"Disabled", true).disabled = true;
        f.radio(id++, 1, 0, 1, L"Chosen", true);
        f.radio(id++, 1, 24, 1, L"Not chosen", false);
        f.radio(id++, 1, 48, 1, L"Disabled", false).disabled = true;
        f.label(0, 2, L"Long text:");
        f.edit(id++, 12, 2, 48, L"A name much longer than its field, so it scrolls with the cursor.txt");
        f.label(0, 3, L"Wide text:");
        f.edit(id++, 12, 3, 48, L"\u65E5\u672C\u8A9E and \u041A\u0438\u0440\u0438\u043B\u043B\u0438\u0446\u0430.txt");
        f.label(0, 4, L"At its end:");
        f.number(id++, 12, 4, 11, 100, 0, 100);
        f.label(0, 5, L"Progress:");
        f.progress(kBar, 12, 5, 48, 42.0f);
        f.line(6);
        f.button(kMore, 7, L"&More", true);
        f.button(id++, 7, L"Disabled").disabled = true;
        f.button(kStatesClose, 7, L"&Close");
        f.on_button = [this](Control& c) {
            float& pct = states.get(kBar).percent;
            if (c.id == kMore) pct = pct >= 100.0f ? 0.0f : std::min(100.0f, pct + 7.0f);
            else win.close(states);
        };
        f.on_cancel = [this] { win.close(states); };
    }

    // Everything behind it changes at once.
    void build_effects() {
        Form& f = effects;
        f.title = L"Old monitor";
        f.hints = L"F6 On and off  Shift+F6 Next look";
        f.check(kEffects, 0, 0, L"&Effects", theme.effects.any());
        int x = 0;
        for (int i = 0; i < static_cast<int>(std::size(kLooks)); ++i) {
            if (i % 5 == 0) x = 0; // five in a row
            f.radio(kLook + i, 1, x, 1 + i / 5, kLooks[i].name, i == 0);
            x += static_cast<int>(std::wstring_view(kLooks[i].name).size()) + 5;
        }
        constexpr int kRight = 33, kTop = 5, kReacting = kTop + kStillParts; // where the groups are
        f.line(0, kTop - 1, 29, L"Still");
        f.line(kRight, kTop - 1, 29, L"Moving");
        f.line(0, kReacting, 62, L"With the mouse and the focus");
        for (int i = 0; i < static_cast<int>(std::size(kParts)); ++i) {
            int column = 0, row = kTop + i;
            if (i >= kStillParts + kMovingParts) {
                int n = i - kStillParts - kMovingParts;
                column = n < kReactingRows ? 0 : kRight;
                row = kReacting + 1 + n % kReactingRows;
            } else if (i >= kStillParts) {
                column = kRight;
                row = kTop + i - kStillParts;
            }
            f.label(column, row, kParts[i].label);
            f.number(kPart + i, column + 16, row, 13, 0, 0, 100, 5);
        }
        show_parts();
        f.line(kReacting + 1 + kReactingRows);
        f.button(kReplay, kReacting + 2 + kReactingRows, L"Switch on again");
        f.button(kBreak, kReacting + 2 + kReactingRows, L"Break again");
        f.button(kEffectsClose, kReacting + 2 + kReactingRows, L"&Close", true);
        f.on_change = [this](Control& c) {
            if (c.id >= kPart) looks.*kParts[c.id - kPart].value = static_cast<float>(c.value) / 100.0f;
            else if (c.id >= kLook) looks = kLooks[c.id - kLook].effects;
            if (c.id != kEffects) effects.get(kEffects).checked = true;
            show_parts();
            apply_effects();
            if (c.id < kPart) switch_on();
        };
        f.on_button = [this](Control& c) {
            if (c.id == kEffectsClose) win.close(effects);
            else if (c.id == kReplay) switch_on();
            else break_glass();
        };
        f.on_cancel = [this] { win.close(effects); };
    }

    void show_parts() {
        for (int i = 0; i < static_cast<int>(std::size(kParts)); ++i) {
            effects.get(kPart + i).value = static_cast<int>(looks.*kParts[i].value * 100.0f + 0.5f);
        }
    }

    void switch_on() {
        win.window()->switch_on();
        if (text.win.is_visible()) text.win.switch_on();
        if (looks.cracks > 0.0f) break_glass();
    }

    // Somewhere else every time.
    void break_glass() {
        hits = (hits + 1) % 100;
        float x = 0.15f + 0.7f * std::fmod(static_cast<float>(hits) * 0.618f, 1.0f);
        float y = 0.15f + 0.7f * std::fmod(static_cast<float>(hits) * 0.382f + 0.3f, 1.0f);
        win.window()->break_glass(x, y);
        if (text.win.is_visible()) text.win.break_glass(x, y);
    }

    void next_look() {
        int next = 0;
        for (int i = 0; i < static_cast<int>(std::size(kLooks)); ++i) {
            if (effects.get(kLook + i).checked) next = (i + 1) % static_cast<int>(std::size(kLooks));
        }
        effects.choose_radio(effects.get(kLook + next));
        looks = kLooks[next].effects;
        effects.get(kEffects).checked = true;
        show_parts();
        apply_effects();
        switch_on();
    }

    bool create(HINSTANCE hinst, WindowMode mode = WindowMode::App) {
        build_settings();
        build_copy();
        build_warning();
        build_states();
        build_effects();
        win.on_destroy = [] { PostQuitMessage(0); };
        win.on_key = [this, hinst](WPARAM vk, bool, bool) {
            if (vk == VK_F9) { // the cells, also over the dialogs
                win.show_grid(!win.grid_shown());
                return true;
            }
            if (vk == VK_F6) {
                if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
                    next_look();
                } else {
                    Control& on = effects.get(kEffects);
                    on.checked = !on.checked;
                    apply_effects();
                    switch_on();
                }
                return true;
            }
            if (win.top() != &settings || settings.list_open()) return false;
            if (vk == VK_F2) {
                int next = 0;
                for (int i = 0; i < 4; ++i) if (settings.get(kTheme + i).checked) next = (i + 1) % 4;
                settings.choose_radio(settings.get(kTheme + next));
                set_colors(next);
            } else if (vk == VK_F3) text.open(hinst, theme, win.window());
            else if (vk == VK_F4) win.open(effects);
            else if (vk == VK_F5) win.open(copy);
            else if (vk == VK_F7) win.open(states);
            else if (vk == VK_F8) win.open(warning);
            else return false;
            return true;
        };
        if (!win.create(hinst, L"FarUiControlsClass", L"FarUI Controls", mode)) return false;
        win.set_theme(theme);
        win.open(settings);
        win.show();
        return true;
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    start_app();
    Demo demo;
    return demo.create(hinst) ? run_app() : 1;
}

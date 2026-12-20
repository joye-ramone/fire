// The smallest window with effects: they are a part of the theme. The guide is docs/effects.md, and
// examples/controls.cpp has every effect with its strength.
#include "farui/app.h"
#include "farui/char_window.h"

#include <iterator>

using namespace farui;

namespace {

struct Look {
    const wchar_t* name;
    Effects        effects; // from 0 to 1; what is not named is 0, which is off
};
const Look kLooks[] = {
    { L"&None", {} },
    { L"&Old monitor", Effects::crt() },
    { L"N&eon", { .glow = 0.3f, .shade = 0.8f, .bloom = 0.8f, .glint = 0.6f, .glide = 0.7f } },
    { L"On &fire", { .glow = 0.6f, .flames = 0.7f } },
    { L"&Smashed", { .glow = 0.4f, .shine = 0.7f, .cracks = 0.8f } },
    { L"&Lamp", { .shade = 0.8f, .mouse_light = 0.7f, .ripple = 0.7f } },
};

enum Id { kDialog = 1, kBreak, kClose, kDialogClose, kLook = 10 };

struct App {
    CharWindow win;
    Form       main, dialog;
    Theme      theme = Theme::far_navy();

    bool create(HINSTANCE hinst) {
        main.title = L"EFFECTS";
        for (int i = 0; i < static_cast<int>(std::size(kLooks)); ++i) {
            main.radio(kLook + i, 1, 0, i, kLooks[i].name, i == 0);
        }
        main.text(20, 0, L"Arrows and Tab move the focus.");
        main.text(20, 1, L"The lines burn or shine, not the text.");
        main.line(6);
        main.button(kDialog, 7, L"&Dialog...", true);
        main.button(kBreak, 7, L"&Break the glass");
        main.button(kClose, 7, L"&Close");
        main.on_change = [this](Control& c) {
            theme.effects = kLooks[c.id - kLook].effects; // all that it takes
            win.set_theme(theme);
        };
        main.on_button = [this](Control& c) {
            if (c.id == kDialog) win.open(dialog);
            else if (c.id == kBreak) win.window()->break_glass(0.3f, 0.4f); // is seen when the theme has cracks
            else win.close();
        };
        main.on_cancel = [this] { win.close(); };

        dialog.title = L"Dialog";
        dialog.text(0, 0, L"It has a soft shadow with shade.");
        dialog.line(1);
        dialog.button(kDialogClose, 2, L"&Close", true);
        dialog.on_button = [this](Control&) { win.close(dialog); };
        dialog.on_cancel = [this] { win.close(dialog); };

        win.on_destroy = [] { PostQuitMessage(0); };
        if (!win.create(hinst, L"FarUiEffectsClass", L"FarUI Effects")) return false;
        win.set_theme(theme);
        win.open(main);
        win.show();
        return true;
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    start_app();
    App app;
    return app.create(hinst) ? run_app() : 1;
}

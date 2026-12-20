// Standalone demo of lib/farui: a window that the user sizes (WindowMode::App), a table, a list of values and a dialog.
#include "farui/app.h"
#include "farui/farui.h"

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    farui::start_app();

    farui::Window app;
    farui::Theme theme = farui::Theme::far_navy();

    // More rows than there is room for
    std::vector<farui::TableRow> rows = {
        { { L"fire.exe",      L"Binary",  L"482 KB" } },
        { { L"farui.lib",     L"Library", L"196 KB" } },
        { { L"fire.ini",      L"Config",  L"2.4 KB" } },
        { { L"README.md",     L"Doc",     L"3.1 KB" } },
    };
    for (int i = 1; i <= 60; ++i) rows.push_back({ { L"log-" + std::to_wstring(i) + L".txt", L"Text", std::to_wstring(i * 7) + L" KB" } });

    std::vector<farui::InfoRow> stats = {
        { L"Theme",  L"Far Navy", -1.0f },
        { L"CPU",    L"",         24.0f },
        { L"Memory", L"",         48.0f },
    };

    farui::Form dialog;
    bool asking = false;
    auto ask = [&](farui::Question question) {
        build_question(dialog, question, app.screen().cols());
        asking = true;
        app.invalidate();
    };

    farui::ListBox table;
    table.columns = {
        { L"Name", 0.50f, farui::Align::Left },
        { L"Type", 0.25f, farui::Align::Center },
        { L"Size", 0.25f, farui::Align::Right },
    };
    table.count = [&]() { return static_cast<int>(rows.size()); };
    table.table_row = [&](int i) { return rows[i]; };
    table.on_run = [&](int i, bool) { ask({ .title = L"FILE", .text = rows[i].cells[0] + L", " + rows[i].cells[2] }); };

    farui::WindowEvents ev;
    ev.on_draw = [&](farui::Screen& screen, const farui::Theme& t) {
        farui::Cells all{ 0, 0, screen.cols(), screen.rows() };
        app.draw_frame(screen, t, { .title = L"FARUI COMPONENT DEMO",
                                    .hints = L"Enter:Open  F2:Theme  F8:Confirm  Esc:Exit",
                                    .close = true }, !asking);
        farui::Cells inner = all.inset(2, 1);
        farui::Cells values{ inner.right() - 24, inner.y, 24, inner.h };
        screen.fill({ values.x - 2, inner.y, 1, inner.h }, U'\u2502', t.border, t.bg);
        table.draw(screen, t, { inner.x, inner.y, inner.w - 26, inner.h }, values.x - 2, !asking);
        draw_key_value_list(screen, t, values, stats);
        if (asking) dialog.draw(screen, t, true, true, true);
    };
    ev.on_keydown = [&](WPARAM vk, bool, bool repeat) {
        if (table.key(vk, repeat)) return;
        if (vk == VK_F2) {
            theme = (theme.bg == 0x000048) ? farui::Theme::amber_crt() : farui::Theme::far_navy();
            app.set_theme(theme);
        } else if (vk == VK_F8) {
            ask({ .title = L"EXIT DEMO", .text = L"Close the farui component demo?", .ok = L"&Yes", .cancel = L"&No" });
        } else if (vk == VK_ESCAPE) {
            app.close();
        }
    };
    dialog.on_button = [&](farui::Control& c) {
        bool exit = dialog.title == L"EXIT DEMO" && c.id == farui::Question::kOk;
        asking = false;
        if (exit) app.close();
    };
    dialog.on_cancel = [&]() { asking = false; };
    table.attach(app, ev);
    add_form_input(app, ev, [&]() { return asking ? &dialog : nullptr; });
    ev.on_destroy = []() { PostQuitMessage(0); };

    if (!app.create(hinst, L"FarUiDemoClass", L"FarUI Demo", farui::WindowMode::App, 920, 480, std::move(ev))) {
        return 1;
    }
    app.set_theme(theme);
    SIZE size = app.whole_cells(920, 480);
    app.show_centered(size.cx, size.cy, 0.22f);
    return farui::run_app();
}

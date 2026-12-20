// Standalone demo of lib/farui: a window that the user sizes (WindowMode::App), a table, a list of values and a dialog.
#include "farui/farui.h"

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    farui::Window app;
    farui::Theme theme = farui::Theme::far_navy();
    int selected = 0;
    POINT mouse = farui::kNoMouse;
    farui::Cells close_area{};
    farui::ModalDialog confirm;

    std::vector<farui::TableColumn> cols = {
        { L"Name", 0.50f, farui::Align::Left },
        { L"Type", 0.25f, farui::Align::Center },
        { L"Size", 0.25f, farui::Align::Right },
    };
    std::vector<farui::TableRow> rows = {
        { { L"fire.exe",      L"Binary",  L"482 KB" } },
        { { L"farui.lib",     L"Library", L"196 KB" } },
        { { L"fire.ini",      L"Config",  L"2.4 KB" } },
        { { L"README.md",     L"Doc",     L"3.1 KB" } },
    };
    std::vector<farui::InfoRow> stats = {
        { L"Theme",  L"Far Navy", -1.0f },
        { L"CPU",    L"",         24.0f },
        { L"Memory", L"",         48.0f },
    };

    farui::WindowEvents ev;
    ev.on_draw = [&](farui::Screen& screen, const farui::Theme& t) {
        farui::Cells all{ 0, 0, screen.cols(), screen.rows() };
        close_area = draw_frame(screen, t, all, { .title = L"FARUI COMPONENT DEMO",
                                                  .hints = L"Up/Down:Select  F2:Theme  F8:Confirm  Esc:Exit",
                                                  .close = true, .mouse = mouse });
        farui::Cells inner = all.inset(2, 1);
        farui::Cells values{ inner.right() - 24, inner.y, 24, inner.h };
        draw_table_view(screen, t, { inner.x, inner.y, inner.w - 27, inner.h }, cols, rows, selected);
        screen.fill({ values.x - 2, inner.y, 1, inner.h }, U'\u2502', t.border, t.bg);
        draw_key_value_list(screen, t, values, stats);
        confirm.draw(screen, t, true, mouse);
    };
    ev.on_keydown = [&](WPARAM vk, bool, bool) {
        if (confirm.open) {
            if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_TAB) confirm.focused_btn ^= 1;
            else if (vk == VK_RETURN && confirm.focused_btn == 0) app.close();
            else if (vk == VK_RETURN || vk == VK_ESCAPE) confirm.open = false;
            app.invalidate();
            return;
        }
        if (vk == VK_DOWN) selected = (selected + 1) % static_cast<int>(rows.size());
        else if (vk == VK_UP) selected = (selected - 1 + static_cast<int>(rows.size())) % static_cast<int>(rows.size());
        else if (vk == VK_F2) {
            theme = (theme.bg == 0x000048) ? farui::Theme::amber_crt() : farui::Theme::far_navy();
            app.set_theme(theme);
        } else if (vk == VK_F8) {
            confirm.open = true;
            confirm.title = L" EXIT DEMO ";
            confirm.message = L"Close the farui component demo?";
            confirm.ok_label = L" Yes ";
            confirm.cancel_label = L" No ";
            confirm.focused_btn = 0;
        } else if (vk == VK_ESCAPE) {
            app.close();
        }
        app.invalidate();
    };
    ev.on_mouse_move = [&](int x, int y) { mouse = { x, y }; app.invalidate(); };
    ev.on_mouse_leave = [&]() { mouse = farui::kNoMouse; app.invalidate(); };
    ev.on_mouse_down = [&](int x, int y, bool right, bool) {
        if (!right && !confirm.open && close_area.contains(x, y)) app.close();
    };
    ev.on_destroy = []() { PostQuitMessage(0); };

    if (!app.create(hinst, L"FarUiDemoClass", L"FarUI Demo", farui::WindowMode::App, 920, 480, std::move(ev))) {
        return 1;
    }
    app.set_theme(theme);
    SIZE size = app.whole_cells(920, 480);
    app.show_centered(size.cx, size.cy, 0.22f);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

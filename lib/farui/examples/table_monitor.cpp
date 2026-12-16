// Standalone demo of lib/farui: WindowMode::App (resizable/draggable) + SplitPane + TableView + KeyValueList + ModalDialog.
#include "farui/farui.h"

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    farui::Window app;
    farui::Theme theme = farui::Theme::far_navy();
    int selected = 0;
    bool close_hovered = false;
    farui::Rect close_rc{};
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
        { L"CPU",    L"24%",      24.0f },
        { L"Memory", L"48%",      48.0f },
    };

    farui::WindowEvents ev;
    ev.on_paint = [&](farui::Canvas& cv, const farui::Rect& bounds) {
        float s = cv.dpi_scale();
        auto box = cv.double_box(bounds, L" FARUI COMPONENT DEMO ",
                                 L" Up/Down:Select  F2:Theme  F8:Confirm  Esc:Exit ",
                                 true, close_hovered);
        close_rc = box.close_rect;

        auto split = farui::SplitPane::horizontal(box.inner.inset(6.0f * s), 0.68f, 10.0f * s);
        cv.vline(split.divider_pos, box.inner.top(), box.inner.bottom(), theme.border);

        farui::draw_table_view(cv, split.first, cols, rows, selected, -1, std::round(26.0f * s));
        farui::draw_key_value_list(cv, split.second, stats);
        confirm.draw(cv, bounds);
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
    ev.on_mouse_move = [&](int x, int y) {
        bool ch = close_rc.contains(static_cast<float>(x), static_cast<float>(y));
        if (ch != close_hovered) { close_hovered = ch; app.invalidate(); }
    };
    ev.on_mouse_down = [&](int x, int y, bool right, bool) {
        if (!right && close_rc.contains(static_cast<float>(x), static_cast<float>(y))) app.close();
    };
    ev.on_destroy = []() { PostQuitMessage(0); };

    if (!app.create(hinst, L"FarUiDemoClass", L"FarUI Demo", farui::WindowMode::App, 920, 480, std::move(ev))) {
        return 1;
    }
    app.set_theme(theme);
    app.show_centered(920, 480, 0.22f);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

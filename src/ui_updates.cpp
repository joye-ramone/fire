// Newer versions of Fire: looked for on GitHub once a day if the user said so, or with
// "Check for Updates"; installed only when the user picks it. third_party/ghupdate does
// the asking, the download and the exchange of fire.exe. Here is what is shown: a line
// above the window for what comes by itself, dialogs for what the user asked for.

#include "ui.h"
#include "config.h"
#include "version.h"

#include <shellapi.h>

namespace fire {

namespace {

constexpr wchar_t kVersion[] = L"" FIRE_VERSION_TEXT;
constexpr UINT    kLookMs = 60 * 60 * 1000; // how often it is looked whether the daily check is due

// Without a file that can take the answer the question would come back at every start.
bool can_write(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f);
    return true;
}

} // namespace

// Once at start, with the window open: the question needs it.
void LauncherWindow::start_updates() {
    ghupdate::Config cfg;
    cfg.owner = L"joye-ramone";
    cfg.repo = L"fire";
    cfg.version = kVersion;
    wchar_t exe[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n > 0 && n < MAX_PATH) cfg.files = { { L"fire.exe", exe } };
    updater_ = std::make_unique<ghupdate::Updater>(std::move(cfg));
    updater_->clean_up(); // what the last update has left
    SetTimer(hwnd(), kTimerUpdates, kLookMs, nullptr);

    if (config_.check_updates) {
        check_updates_if_due();
        return;
    }
    if (wcscmp(kVersion, L"0.0.0") == 0 || !can_write(config_path_)) return;

    open_modal(L" UPDATES ",
               L"Look for a new version of Fire once a day?\n"
               L"Fire then asks github.com, which sees the address of this computer. "
               L"A new version is installed only when you say so.\n"
               L"The answer is kept in fire.ini: check_updates, in [general].",
               L" Yes ", L" No ");
    // It may come up while something is typed: letters do not answer it, and Enter alone does not say yes.
    modal_takes_letters_ = false;
    confirm_dialog_.focused_btn = 1;
    modal_on_ok_ = [this](const std::wstring&) {
        config_.check_updates = true;
        set_ini_key(config_path_, L"general", L"check_updates", L"true");
        sync_view();
        check_updates_if_due();
    };
    modal_on_no_ = [this]() {
        config_.check_updates = false;
        set_ini_key(config_path_, L"general", L"check_updates", L"false");
    };
    sync_view();
}

// Not while a notice is there: its button is about the last answer.
void LauncherWindow::check_updates_if_due() {
    if (updater_ && config_.check_updates.value_or(false) && notice_.text.empty()) {
        updater_->check_if_due(hwnd(), kMsgUpdate);
    }
}

// "Check for Updates". What runs already, runs on: its answer is as good.
void LauncherWindow::check_for_updates() {
    if (!updater_) return;
    set_notice({}, {}); // the dialog says it all
    updater_->check(hwnd(), kMsgUpdate);
    show_update_waiting();
}

void LauncherWindow::show_update_waiting() {
    open_modal(L" UPDATES ",
               updating_ ? L"Getting Fire " + updater_->state().release.version + L" from github.com..."
                         : std::wstring(L"Asking github.com for a newer version..."),
               L" Hide ", L"");
    update_waited_for_ = true;
    modal_on_ok_ = [this](const std::wstring&) { sync_view(); };
    sync_view();
}

// What the last check or installation came to.
void LauncherWindow::show_update_result() {
    const ghupdate::State state = updater_->state();
    const std::wstring name = L"Fire " + state.release.version;
    const std::wstring status = ghupdate::text(state.status);
    switch (state.status) {
        case ghupdate::Status::Available:
            open_modal(L" UPDATES ",
                       name + L" is available. This is Fire " + kVersion + L".\n" +
                           (state.writable ? L"" : L"Fire's folder cannot be written to, so the new version has to be put there by hand.\n") +
                           L"What is new: " + state.release.page,
                       state.writable ? L" Update " : L" Open the page ", L" Later ");
            modal_on_ok_ = [this](const std::wstring&) { accept_update(false); };
            break;
        case ghupdate::Status::Installed:
        case ghupdate::Status::RestartNeeded:
            open_modal(L" UPDATES ",
                       name + L" is installed.\nIt runs when Fire is started again. Until then this is Fire " + kVersion + L".",
                       L" Restart Fire ", L" Later ");
            modal_on_ok_ = [this](const std::wstring&) { restart(); };
            break;
        case ghupdate::Status::UpToDate:
            open_modal(L" UPDATES ", L"This is Fire " + std::wstring(kVersion) + L".\n" + status, L" OK ", L"");
            modal_on_ok_ = [this](const std::wstring&) { sync_view(); };
            break;
        default:
            open_modal(L" UPDATES ",
                       std::wstring(update_tried_ ? L"Fire could not be updated." : L"Could not check for updates.") + L"\n" +
                           status + (state.error ? L" (" + std::to_wstring(state.error) + L")" : std::wstring()),
                       L" OK ", L"");
            modal_on_ok_ = [this](const std::wstring&) { sync_view(); };
            break;
    }
    sync_view();
}

// kMsgUpdate: a check or an installation is done.
void LauncherWindow::on_update() {
    update_tried_ = updating_;
    updating_ = false;
    if (is_visible() && update_waited_for_) {
        show_update_result();
        return;
    }
    const ghupdate::State state = updater_->state();
    const std::wstring name = L"Fire " + state.release.version;
    if (state.status == ghupdate::Status::Available) {
        set_notice(name + L" is available", state.writable ? L"Update" : L"Open the page");
    } else if (state.status == ghupdate::Status::Installed) {
        set_notice(name + L" is installed", L"Restart Fire");
    } else if (update_tried_) {
        set_notice(L"Fire could not be updated", L"Details", true);
    } // a check that found nothing is not worth a word
}

// It is seen while the window is open, and comes back with it.
void LauncherWindow::set_notice(std::wstring text, std::wstring button, bool is_error) {
    notice_ = { std::move(text), std::move(button), is_error };
    if (is_visible()) sync_view();
}

void LauncherWindow::on_notice_click(bool button) {
    const ghupdate::Status status = updater_->state().status;
    set_notice({}, {});
    if (!button) return;
    if (status == ghupdate::Status::Available) accept_update(true);
    else if (status == ghupdate::Status::Installed) restart();
    else show_update_result();
}

void LauncherWindow::accept_update(bool from_notice) {
    const ghupdate::State state = updater_->state();
    if (!state.writable) {
        hide_popup();
        ShellExecuteW(nullptr, L"open", state.release.page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    updating_ = updater_->install(hwnd(), kMsgUpdate);
    if (!updating_) sync_view();
    else if (from_notice) set_notice(L"Getting Fire " + state.release.version + L"...", {});
    else show_update_waiting();
}

// wWinMain starts fire.exe again when this one is gone.
void LauncherWindow::restart() {
    restart_ = true;
    hide_popup();
    PostQuitMessage(0);
}

} // namespace fire

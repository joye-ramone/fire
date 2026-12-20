#include "ui.h"
#include "config.h"
#include "history.h"
#include "launcher.h"
#include "sources.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fire {

namespace {

int64_t now_epoch_sec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::wstring read_git_origin_url(const std::filesystem::path& repo_dir) {
    std::error_code ec;
    std::filesystem::path cfg_path = repo_dir / L".git" / L"config";
    if (!std::filesystem::is_regular_file(cfg_path, ec)) return {};

    std::ifstream f(cfg_path, std::ios::binary);
    if (!f.is_open()) return {};

    std::string line;
    bool in_origin = false;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t s = 0;
        while (s < line.size() && (line[s] == ' ' || line[s] == '\t')) ++s;
        if (s >= line.size() || line[s] == '#' || line[s] == ';') continue;
        std::string t = line.substr(s);

        if (t.front() == '[') {
            in_origin = (t.find("remote \"origin\"") != std::string::npos);
            continue;
        }
        if (in_origin) {
            size_t eq = t.find('=');
            if (eq != std::string::npos) {
                std::string k = t.substr(0, eq);
                while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                if (k == "url") {
                    std::string u = t.substr(eq + 1);
                    size_t us = 0;
                    while (us < u.size() && (u[us] == ' ' || u[us] == '\t')) ++us;
                    u = u.substr(us);
                    // Convert SSH URLs to browser HTTPS URLs
                    if (u.rfind("git@", 0) == 0) {
                        size_t colon = u.find(':');
                        if (colon != std::string::npos) {
                            u = "https://" + u.substr(4, colon - 4) + "/" + u.substr(colon + 1);
                        }
                    } else if (u.rfind("ssh://git@", 0) == 0) {
                        u = "https://" + u.substr(10);
                    }
                    if (u.size() > 4 && u.compare(u.size() - 4, 4, ".git") == 0) {
                        u.erase(u.size() - 4);
                    }
                    if (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0) {
                        return utf8_to_wide(u);
                    }
                }
            }
        }
    }
    return {};
}

bool copy_path_to_clipboard_hdrop(HWND owner, const std::wstring& path, bool is_cut = false) {
    if (path.empty()) return false;
    size_t bytes = sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!hmem) return false;
    auto* df = static_cast<DROPFILES*>(GlobalLock(hmem));
    if (!df) { GlobalFree(hmem); return false; }
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    auto* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(df) + sizeof(DROPFILES));
    memcpy(dst, path.c_str(), path.size() * sizeof(wchar_t));
    dst[path.size()] = L'\0';
    dst[path.size() + 1] = L'\0';
    GlobalUnlock(hmem);

    if (!OpenClipboard(owner)) { GlobalFree(hmem); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, hmem)) {
        CloseClipboard();
        GlobalFree(hmem);
        return false;
    }
    if (is_cut) {
        UINT fmt = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
        if (fmt) {
            HGLOBAL heff = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
            if (heff) {
                auto* eff = static_cast<DWORD*>(GlobalLock(heff));
                if (eff) {
                    *eff = DROPEFFECT_MOVE;
                    GlobalUnlock(heff);
                    if (!SetClipboardData(fmt, heff)) GlobalFree(heff);
                } else {
                    GlobalFree(heff);
                }
            }
        }
    }
    CloseClipboard();
    return true;
}

bool is_clipboard_hdrop_cut(HWND owner) {
    UINT fmt = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    if (!fmt || !IsClipboardFormatAvailable(fmt)) return false;
    bool is_cut = false;
    if (OpenClipboard(owner)) {
        HANDLE h = GetClipboardData(fmt);
        if (h) {
            auto* eff = static_cast<const DWORD*>(GlobalLock(h));
            if (eff) {
                is_cut = ((*eff & DROPEFFECT_MOVE) != 0);
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
    }
    return is_cut;
}

std::vector<std::wstring> read_git_local_branches(const std::filesystem::path& repo_dir) {
    std::vector<std::wstring> branches;
    std::error_code ec;
    std::filesystem::path heads = repo_dir / L".git" / L"refs" / L"heads";
    if (!std::filesystem::is_directory(heads, ec)) return branches;
    for (auto it = std::filesystem::recursive_directory_iterator(heads, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::filesystem::path rel = std::filesystem::relative(it->path(), heads, ec);
        if (!ec) {
            std::wstring b = rel.generic_wstring();
            if (!b.empty()) branches.push_back(std::move(b));
        }
    }
    std::sort(branches.begin(), branches.end());
    return branches;
}

std::vector<std::wstring> get_clipboard_hdrop_paths(HWND owner) {
    std::vector<std::wstring> out;
    if (!IsClipboardFormatAvailable(CF_HDROP)) return out;
    if (!OpenClipboard(owner)) return out;
    HDROP hdrop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (hdrop) {
        UINT count = DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
        out.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            UINT len = DragQueryFileW(hdrop, i, nullptr, 0);
            if (len > 0) {
                std::wstring p(len, L'\0');
                DragQueryFileW(hdrop, i, p.data(), len + 1);
                out.push_back(std::move(p));
            }
        }
    }
    CloseClipboard();
    return out;
}

} // namespace

void LauncherWindow::open_quick_actions() {
    if (action_mode_ || matches_.empty() || selected_ < 0 || selected_ >= static_cast<int>(matches_.size())) {
        return;
    }
    const Item* sel = matches_[selected_].item;
    if (!sel) return;

    action_target_ = *sel;
    action_items_.clear();

    auto add_act = [&](const std::wstring& title, const std::wstring& id, const std::wstring& sub) {
        Item a;
        a.title = title;
        a.target = id;
        a.subtitle = sub;
        a.kind = SourceKind::Custom;
        action_items_.push_back(std::move(a));
    };

    // Offer built-in Fire Console for Shell commands, Custom commands, and CLI/script Tools
    bool can_run_console = false;
    if (action_target_.kind == SourceKind::Shell && !action_target_.target.empty()) {
        can_run_console = true;
    } else if ((action_target_.kind == SourceKind::Custom || action_target_.kind == SourceKind::Tool) &&
               !action_target_.target.empty()) {
        const auto& t = action_target_.target;
        bool is_internal = (t.rfind(L"fire:", 0) == 0 || t.rfind(L"sys:", 0) == 0 ||
                            t.rfind(L"tile:", 0) == 0 || t.rfind(L"shell:", 0) == 0 ||
                            t.rfind(L"http://", 0) == 0 || t.rfind(L"https://", 0) == 0 ||
                            t.rfind(L"ms-settings:", 0) == 0 ||
                            action_target_.keywords.find(L"drive") != std::wstring::npos);
        if (!is_internal) can_run_console = true;
    }
    if (can_run_console) {
        add_act(L"Run in Fire Console", L"act:run_console",
                L"Stream output in built-in Far console viewer (non-interactive)");
    }

    if (action_target_.kind == SourceKind::Env) {
        add_act(L"Copy NAME=value", L"act:copy_env_pair", action_target_.subtitle);
        add_act(L"Open Environment Variables", L"act:open_env_editor", L"System Environment Variables dialog");
    }

    if (action_target_.kind == SourceKind::Clip) {
        add_act(action_target_.pinned ? L"Unpin Clipboard Entry" : L"Pin Clipboard Entry",
                L"act:clip_pin",
                action_target_.pinned ? L"Allow normal history ordering" : L"Keep pinned at top of 7Clip");
        add_act(L"Delete Clipboard Entry", L"act:clip_del", L"Remove this entry from fire_clipboard.tsv");
    }

    if (action_target_.kind == SourceKind::Proc || action_target_.kind == SourceKind::Port) {
        if (action_target_.pid > 0) {
            add_act(L"Copy PID (" + std::to_wstring(action_target_.pid) + L")",
                    L"act:proc_copy_pid", std::to_wstring(action_target_.pid));
        }
        if (!action_target_.workdir.empty()) {
            add_act(L"Copy Exe Path", L"act:proc_copy_path", action_target_.workdir);
            add_act(L"Open Containing Folder", L"act:proc_folder", action_target_.workdir);
            if (action_target_.pid > 0) {
                add_act(L"Restart Process", L"act:proc_restart",
                        L"Terminate PID " + std::to_wstring(action_target_.pid) + L" and relaunch " + action_target_.workdir);
            }
        }
    }

    if (action_target_.kind == SourceKind::Window && action_target_.hwnd_val != 0) {
        add_act(L"Maximize / Restore",    L"act:win_max",     action_target_.title);
        add_act(L"Minimize Window",       L"act:win_min",     action_target_.title);
        add_act(L"Tile Left Half",        L"act:win_left",    action_target_.title);
        add_act(L"Tile Right Half",       L"act:win_right",   action_target_.title);
        add_act(L"Move to Next Monitor",  L"act:win_nextmon", action_target_.title);
        add_act(L"Toggle Always On Top",  L"act:win_topmost", action_target_.title);
        add_act(L"Close Window",          L"act:win_close",   L"Send WM_CLOSE to " + action_target_.title);
    }

    add_act(L"Exclude this item", L"act:exclude", L"Add '" + action_target_.title + L"' to [exclude] in fire.ini");

    const auto& tgt = action_target_.target;
    bool is_virtual = tgt.empty() ||
                      tgt.rfind(L"fire:", 0) == 0 || tgt.rfind(L"sys:", 0) == 0 ||
                      tgt.rfind(L"tile:", 0) == 0 || tgt.rfind(L"shell:", 0) == 0 ||
                      tgt.rfind(L"http://", 0) == 0 || tgt.rfind(L"https://", 0) == 0 ||
                      tgt.rfind(L"ms-settings:", 0) == 0 || tgt.rfind(L"hwnd:", 0) == 0 ||
                      tgt.rfind(L"proc:", 0) == 0 || tgt.rfind(L"port:", 0) == 0 ||
                      tgt.rfind(L"svc:", 0) == 0 || tgt.rfind(L"gen:", 0) == 0 ||
                      tgt.rfind(L"tf:", 0) == 0;
    std::error_code ec;
    std::filesystem::path p(tgt);
    bool is_fs_path = !is_virtual && std::filesystem::exists(p, ec);
    if (is_fs_path && p.has_filename()) {
        std::wstring fname = p.filename().wstring();
        add_act(L"Exclude filename (*\\" + fname + L")", L"act:exclude_file",
                L"Add '*\\" + fname + L"' to [exclude] in fire.ini");
    }

    add_act(L"Demote rating (-50)", L"act:demote", L"Add '" + action_target_.title + L" = -50' to [ratings]");
    add_act(L"Boost rating (+50)",  L"act:boost",  L"Add '" + action_target_.title + L" = +50' to [ratings]");
    add_act(L"Run as Administrator", L"act:admin", action_target_.target);
    add_act(L"Copy Target / Path",   L"act:copy",  action_target_.target);
    if (is_fs_path) {
        bool is_dir = std::filesystem::is_directory(p, ec);
        if (action_target_.kind == SourceKind::Repo && is_dir) {
            add_act(L"Open in Terminal", L"act:repo_terminal", L"wt.exe -d \"" + action_target_.target + L"\"");
            std::wstring origin = read_git_origin_url(p);
            if (!origin.empty()) {
                add_act(L"Open Remote in Browser", L"act:repo_remote", origin);
            }
            if (!action_target_.subtitle.empty() || std::filesystem::exists(p / L".git", ec)) {
                add_act(L"Git Status",         L"act:git_status",   L"git status in " + action_target_.target);
                add_act(L"Git Pull",           L"act:git_pull",     L"git pull in " + action_target_.target);
                add_act(L"Git Fetch",          L"act:git_fetch",    L"git fetch --all --prune in " + action_target_.target);
                add_act(L"Git Diff (--stat)",  L"act:git_diff",     L"git diff --stat in " + action_target_.target);
                add_act(L"Git Log (last 20)",  L"act:git_log",      L"git log --oneline -20 in " + action_target_.target);
                add_act(L"Switch Branch...",   L"act:git_branches", L"List local branches from .git/refs/heads");
            }
        }
        add_act(is_dir ? L"Copy Folder to Clipboard" : L"Copy File to Clipboard",
                L"act:copy_file",
                L"Copy to Windows clipboard (paste in Explorer / Far / Fire)");
        add_act(is_dir ? L"Cut Folder to Clipboard" : L"Cut File to Clipboard",
                L"act:cut_file",
                L"Cut to Windows clipboard (Move on Paste in Explorer / Far / Fire)");
        if (is_dir) {
            auto cb_files = get_clipboard_hdrop_paths(hwnd());
            if (!cb_files.empty()) {
                bool is_move = is_clipboard_hdrop_cut(hwnd());
                std::wstring verb = is_move ? L"Move" : L"Paste";
                std::wstring lbl;
                if (cb_files.size() == 1) {
                    lbl = verb + L" File Here (" + std::filesystem::path(cb_files[0]).filename().wstring() + L")";
                } else {
                    lbl = verb + L" " + std::to_wstring(cb_files.size()) + L" Files Here";
                }
                add_act(lbl, L"act:paste_files",
                        (is_move ? L"Move from clipboard into " : L"Copy from clipboard into ") + action_target_.target);
            }
            add_act(L"New Folder...", L"act:new_folder", L"Create subfolder inside " + action_target_.target);
        } else {
            add_act(L"View File (Quick Preview)", L"act:view_file",
                    L"Preview text, image, or hex in built-in Far viewer");
            add_act(L"Calculate Hash (SHA-256 / MD5)", L"act:hash_file",
                    L"Compute SHA-256 & MD5 checksums in Fire Console");
        }
        if (p.has_filename()) {
            add_act(L"Rename...", L"act:rename_file", L"Rename " + p.filename().wstring());
            add_act(L"Delete to Recycle Bin", L"act:delete_file", L"Move " + action_target_.target + L" to Recycle Bin");
        }
        if (!config_.editor.empty()) {
            add_act(L"Open in Editor (" + config_.editor + L")", L"act:open_editor", action_target_.target);
        }
        if (!config_.file_manager.empty()) {
            add_act(L"Open in File Manager (" + config_.file_manager + L")", L"act:open_fm", action_target_.target);
        }
        add_act(L"Open Containing Folder", L"act:open_folder", p.parent_path().wstring());
    }

    saved_query_ = query_;
    saved_selected_ = selected_;
    saved_scroll_top_ = scroll_top_;
    query_.clear();
    action_mode_ = true;
    selected_ = 0;
    scroll_top_ = 0;
    rebuild_matches();
    sync_view();
}

void LauncherWindow::close_quick_actions() {
    if (!action_mode_) return;
    action_mode_ = false;
    action_items_.clear();
    query_ = saved_query_;
    saved_query_.clear();
    rebuild_matches();
    if (matches_.empty()) {
        selected_ = 0;
        scroll_top_ = 0;
    } else {
        selected_ = std::clamp(saved_selected_, 0, static_cast<int>(matches_.size()) - 1);
        int max_scroll = std::max(0, static_cast<int>(matches_.size()) - config_.max_visible);
        scroll_top_ = std::clamp(saved_scroll_top_, 0, max_scroll);
        if (selected_ < scroll_top_) scroll_top_ = selected_;
        if (selected_ >= scroll_top_ + config_.max_visible) {
            scroll_top_ = selected_ - config_.max_visible + 1;
        }
    }
    sync_view();
}

void LauncherWindow::pop_nav_state() {
    if (nav_stack_.empty()) return;
    NavState prev = std::move(nav_stack_.back());
    nav_stack_.pop_back();
    scope_ = prev.scope;
    active_menu_idx_ = prev.active_menu_idx;
    query_ = std::move(prev.query);
    if (scope_ == ScopeFilter::Audio) audio_items_ = enumerate_audio_outputs();
    rebuild_matches();
    if (matches_.empty()) {
        selected_ = 0;
        scroll_top_ = 0;
    } else {
        selected_ = std::clamp(prev.selected, 0, static_cast<int>(matches_.size()) - 1);
        int max_scroll = std::max(0, static_cast<int>(matches_.size()) - config_.max_visible);
        scroll_top_ = std::clamp(prev.scroll_top, 0, max_scroll);
        if (selected_ < scroll_top_) scroll_top_ = selected_;
        if (selected_ >= scroll_top_ + config_.max_visible) {
            scroll_top_ = selected_ - config_.max_visible + 1;
        }
    }
    trigger_everything_if_needed();
    sync_view();
}

void LauncherWindow::execute_quick_action(const Item& act_item) {
    if (act_item.target == L"act:exclude") {
        append_ini_entry(config_path_, L"exclude", action_target_.title);
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:exclude_file") {
        std::filesystem::path p(action_target_.target);
        if (p.has_filename()) append_ini_entry(config_path_, L"exclude", L"*\\" + p.filename().wstring());
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:demote") {
        append_ini_entry(config_path_, L"ratings", action_target_.title + L" = -50");
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:boost") {
        append_ini_entry(config_path_, L"ratings", action_target_.title + L" = +50");
        close_quick_actions();
        reload_all();
    } else if (act_item.target == L"act:admin") {
        Item target = action_target_;
        close_quick_actions();
        hide_popup();
        int vstep = config_.volume_step;
        std::thread([t = std::move(target), vstep]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            execute_item(t, true, vstep);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:copy") {
        Item copy_it;
        copy_it.kind = SourceKind::Calc;
        copy_it.target = action_target_.target;
        close_quick_actions();
        execute_item(copy_it, false, config_.volume_step);
        hide_popup();
    } else if (act_item.target == L"act:copy_env_pair") {
        Item copy_it;
        copy_it.kind = SourceKind::Calc;
        copy_it.target = action_target_.subtitle;
        close_quick_actions();
        execute_item(copy_it, false, config_.volume_step);
        hide_popup();
    } else if (act_item.target == L"act:open_env_editor") {
        close_quick_actions();
        hide_popup();
        ShellExecuteW(nullptr, L"open", L"rundll32.exe", L"sysdm.cpl,EditEnvironmentVariables", nullptr, SW_SHOWNORMAL);
    } else if (act_item.target == L"act:clip_pin") {
        std::wstring target = action_target_.target;
        for (auto& c : clip_items_) {
            if (c.target == target) {
                c.pinned = !c.pinned;
                break;
            }
        }
        std::stable_partition(clip_items_.begin(), clip_items_.end(),
                              [](const Item& c) { return c.pinned; });
        save_clipboard_history(get_clipboard_history_path(), clip_items_);
        close_quick_actions();
    } else if (act_item.target == L"act:clip_del") {
        std::wstring target = action_target_.target;
        clip_items_.erase(std::remove_if(clip_items_.begin(), clip_items_.end(),
                                         [&](const Item& c) { return c.target == target; }),
                          clip_items_.end());
        save_clipboard_history(get_clipboard_history_path(), clip_items_);
        close_quick_actions();
    } else if (act_item.target == L"act:copy_file" || act_item.target == L"act:cut_file") {
        std::wstring target = action_target_.target;
        bool is_cut = (act_item.target == L"act:cut_file");
        close_quick_actions();
        copy_path_to_clipboard_hdrop(hwnd(), target, is_cut);
        hide_popup();
    } else if (act_item.target == L"act:paste_files") {
        std::wstring dest_dir = action_target_.target;
        auto sources = get_clipboard_hdrop_paths(hwnd());
        bool is_move = is_clipboard_hdrop_cut(hwnd());
        close_quick_actions();
        hide_popup();
        if (!sources.empty() && !dest_dir.empty()) {
            std::thread([srcs = std::move(sources), dst = std::move(dest_dir), is_move]() {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                std::wstring from_buf;
                for (const auto& s : srcs) {
                    from_buf.append(s);
                    from_buf.push_back(L'\0');
                }
                from_buf.push_back(L'\0');

                std::wstring to_buf = dst;
                to_buf.push_back(L'\0');
                to_buf.push_back(L'\0');

                SHFILEOPSTRUCTW op{};
                op.wFunc = is_move ? FO_MOVE : FO_COPY;
                op.pFrom = from_buf.c_str();
                op.pTo = to_buf.c_str();
                op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
                SHFileOperationW(&op);
                CoUninitialize();
            }).detach();
        }
    } else if (act_item.target == L"act:view_file") {
        std::wstring path = action_target_.target;
        console_keep_fire_open_ = true;
        viewer_win_.open(hinst_, to_farui_theme(config_), path,
                         [this]() {
                             console_keep_fire_open_ = false;
                             if (is_visible() && hwnd()) {
                                 SetForegroundWindow(hwnd());
                                 SetFocus(hwnd());
                                 sync_view();
                             }
                         },
                         config_.always_on_top);
    } else if (act_item.target == L"act:hash_file") {
        std::wstring path = action_target_.target;
        std::wstring fname = std::filesystem::path(path).filename().wstring();
        console_keep_fire_open_ = true;
        console_win_.open(hinst_, to_farui_theme(config_),
                          L"Hash \u00B7 " + fname,
                          L"cmd.exe /c certutil -hashfile \"" + path + L"\" SHA256 & certutil -hashfile \"" + path + L"\" MD5",
                          std::filesystem::path(path).parent_path().wstring(),
                          [this]() {
                              console_keep_fire_open_ = false;
                              if (is_visible() && hwnd()) {
                                  SetForegroundWindow(hwnd());
                                  SetFocus(hwnd());
                                  sync_view();
                              }
                          },
                          config_.always_on_top);
    } else if (act_item.target == L"act:rename_file") {
        std::filesystem::path old_p(action_target_.target);
        confirm_dialog_.open = true;
        confirm_dialog_.is_input = true;
        confirm_dialog_.title = L" RENAME ";
        confirm_dialog_.message = L"New name for \"" + old_p.filename().wstring() + L"\":";
        // The name without the extension is selected: typing replaces that and keeps the extension.
        std::error_code dir_ec;
        bool is_dir = std::filesystem::is_directory(old_p, dir_ec);
        std::wstring name = old_p.filename().wstring();
        confirm_dialog_.input.set(name, is_dir ? name.size() : old_p.stem().wstring().size());
        confirm_dialog_.ok_label = L" Rename ";
        confirm_dialog_.cancel_label = L" Cancel ";
        confirm_dialog_.set_default(0);
        modal_on_ok_ = [this, old_p](const std::wstring& new_name) {
            if (!new_name.empty() && new_name != old_p.filename().wstring()) {
                std::error_code ec;
                std::filesystem::rename(old_p, old_p.parent_path() / new_name, ec);
            }
            close_quick_actions();
            if (active_mode_ == ActiveMode::Path && !query_.empty()) start_async_path(query_);
            sync_view();
        };
        sync_view();
    } else if (act_item.target == L"act:new_folder") {
        std::filesystem::path parent_p(action_target_.target);
        confirm_dialog_.open = true;
        confirm_dialog_.is_input = true;
        confirm_dialog_.title = L" NEW FOLDER ";
        confirm_dialog_.message = L"Create folder inside " + parent_p.wstring() + L":";
        confirm_dialog_.input.set(L"");
        confirm_dialog_.ok_label = L" Create ";
        confirm_dialog_.cancel_label = L" Cancel ";
        confirm_dialog_.set_default(0);
        modal_on_ok_ = [this, parent_p](const std::wstring& folder_name) {
            if (!folder_name.empty()) {
                std::error_code ec;
                std::filesystem::create_directories(parent_p / folder_name, ec);
            }
            close_quick_actions();
            if (active_mode_ == ActiveMode::Path && !query_.empty()) start_async_path(query_);
            sync_view();
        };
        sync_view();
    } else if (act_item.target == L"act:delete_file") {
        std::wstring del_path = action_target_.target;
        std::wstring fname = std::filesystem::path(del_path).filename().wstring();
        confirm_dialog_.open = true;
        confirm_dialog_.is_input = false;
        confirm_dialog_.warning = true;
        confirm_dialog_.title = L" DELETE ";
        confirm_dialog_.message = L"Move \"" + fname + L"\" to Recycle Bin?";
        confirm_dialog_.ok_label = L" Delete ";
        confirm_dialog_.cancel_label = L" Cancel ";
        confirm_dialog_.set_default(1);
        modal_on_ok_ = [this, del_path](const std::wstring&) {
            close_quick_actions();
            std::thread([p = del_path]() {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                std::wstring from_buf = p;
                from_buf.push_back(L'\0');
                from_buf.push_back(L'\0');
                SHFILEOPSTRUCTW op{};
                op.wFunc = FO_DELETE;
                op.pFrom = from_buf.c_str();
                op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
                SHFileOperationW(&op);
                CoUninitialize();
            }).detach();
            if (active_mode_ == ActiveMode::Path && !query_.empty()) start_async_path(query_);
            sync_view();
        };
        sync_view();
    } else if (act_item.target == L"act:proc_copy_pid") {
        Item copy_it;
        copy_it.kind = SourceKind::Calc;
        copy_it.target = std::to_wstring(action_target_.pid);
        close_quick_actions();
        execute_item(copy_it, false, config_.volume_step);
        hide_popup();
    } else if (act_item.target == L"act:proc_copy_path") {
        Item copy_it;
        copy_it.kind = SourceKind::Calc;
        copy_it.target = action_target_.workdir;
        close_quick_actions();
        execute_item(copy_it, false, config_.volume_step);
        hide_popup();
    } else if (act_item.target == L"act:proc_folder") {
        std::wstring sel_args = L"/select,\"" + action_target_.workdir + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([args = std::move(sel_args)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:proc_restart") {
        DWORD pid = action_target_.pid;
        std::wstring exe = action_target_.workdir;
        std::wstring title = action_target_.title;
        confirm_dialog_.open = true;
        confirm_dialog_.is_input = false;
        confirm_dialog_.warning = true;
        confirm_dialog_.title = L" RESTART PROCESS ";
        confirm_dialog_.message = L"Terminate & relaunch \"" + std::filesystem::path(exe).filename().wstring() + L"\"?";
        confirm_dialog_.ok_label = L" Restart ";
        confirm_dialog_.cancel_label = L" Cancel ";
        confirm_dialog_.set_default(1);
        modal_on_ok_ = [this, pid, exe](const std::wstring&) {
            close_quick_actions();
            hide_popup();
            std::thread([pid, exe]() {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                if (HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
                    TerminateProcess(hp, 1);
                    WaitForSingleObject(hp, 1500);
                    CloseHandle(hp);
                }
                std::wstring wd = std::filesystem::path(exe).parent_path().wstring();
                ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, wd.empty() ? nullptr : wd.c_str(), SW_SHOWNORMAL);
                CoUninitialize();
            }).detach();
        };
        sync_view();
    } else if (act_item.target.rfind(L"act:win_", 0) == 0 && action_target_.hwnd_val != 0) {
        HWND target_hwnd = reinterpret_cast<HWND>(action_target_.hwnd_val);
        std::wstring act_id = act_item.target;
        close_quick_actions();
        hide_popup();
        if (act_id == L"act:win_close") {
            PostMessageW(target_hwnd, WM_CLOSE, 0, 0);
        } else if (act_id == L"act:win_min") {
            ShowWindow(target_hwnd, SW_MINIMIZE);
        } else if (act_id == L"act:win_max") {
            tile_window(target_hwnd, L"tile:max");
        } else if (act_id == L"act:win_left") {
            tile_window(target_hwnd, L"tile:left");
        } else if (act_id == L"act:win_right") {
            tile_window(target_hwnd, L"tile:right");
        } else if (act_id == L"act:win_nextmon") {
            tile_window(target_hwnd, L"tile:nextmon");
        } else if (act_id == L"act:win_topmost") {
            tile_window(target_hwnd, L"tile:topmost");
        }
    } else if (act_item.target == L"act:open_editor" && !config_.editor.empty()) {
        std::wstring ed = config_.editor;
        std::wstring arg = L"\"" + action_target_.target + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([ed = std::move(ed), arg = std::move(arg)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", ed.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:open_fm" && !config_.file_manager.empty()) {
        std::wstring fm = config_.file_manager;
        std::error_code ec;
        std::filesystem::path tp(action_target_.target);
        std::wstring dir = std::filesystem::is_directory(tp, ec) ? tp.wstring() : tp.parent_path().wstring();
        std::wstring arg = L"\"" + dir + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([fm = std::move(fm), arg = std::move(arg)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", fm.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:repo_terminal") {
        std::wstring dir = action_target_.target;
        close_quick_actions();
        hide_popup();
        std::thread([dir = std::move(dir)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            std::wstring args = L"-d \"" + dir + L"\"";
            ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:repo_remote") {
        std::wstring url = act_item.subtitle;
        close_quick_actions();
        hide_popup();
        std::thread([url = std::move(url)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    } else if (act_item.target == L"act:run_console") {
        Item target = action_target_;
        std::wstring saved_q = saved_query_;
        bool is_shell_cmd = (target.kind == SourceKind::Shell);
        if (is_shell_cmd) {
            close_quick_actions();
            hide_popup();
        }

        std::wstring cmdline;
        if (is_shell_cmd) {
            record_shell_history(target.target);
            cmdline = L"cmd.exe /c " + target.target;
        } else {
            std::wstring args = target.args;
            // Substitute {1} placeholder if user typed an argument after command name
            if (size_t ph = args.find(L"{1}"); ph != std::wstring::npos) {
                std::wstring arg_val;
                size_t sp = saved_q.find(L' ');
                if (sp != std::wstring::npos) {
                    arg_val = saved_q.substr(sp + 1);
                    while (!arg_val.empty() && arg_val.front() == L' ') arg_val.erase(arg_val.begin());
                }
                args.replace(ph, 3, arg_val);
            }
            // Convert interactive "cmd.exe /k ..." to non-interactive "cmd.exe /c ..."
            std::wstring tgt_lo = target.target;
            for (auto& c : tgt_lo) c = static_cast<wchar_t>(towlower(c));
            if (tgt_lo == L"cmd.exe" || tgt_lo == L"cmd") {
                if (args.size() >= 2 && (args[0] == L'/' || args[0] == L'-') && towlower(args[1]) == L'k') {
                    args[1] = L'c';
                }
                cmdline = L"cmd.exe " + args;
            } else {
                std::wstring quoted = (target.target.find(L' ') != std::wstring::npos)
                    ? (L"\"" + target.target + L"\"") : target.target;
                cmdline = L"cmd.exe /c " + quoted;
                if (!args.empty()) cmdline += L" " + args;
            }
        }
        std::function<void()> on_done;
        if (!is_shell_cmd) {
            console_keep_fire_open_ = true;
            on_done = [this]() {
                console_keep_fire_open_ = false;
                if (is_visible() && hwnd()) {
                    SetForegroundWindow(hwnd());
                    SetFocus(hwnd());
                    sync_view();
                }
            };
        }
        console_win_.open(hinst_, to_farui_theme(config_), target.title, cmdline, target.workdir,
                          std::move(on_done), !is_shell_cmd && config_.always_on_top);
    } else if (act_item.target == L"act:git_status" || act_item.target == L"act:git_pull" ||
               act_item.target == L"act:git_fetch"  || act_item.target == L"act:git_diff" ||
               act_item.target == L"act:git_log") {
        std::wstring dir = action_target_.target;
        std::wstring repo_name = action_target_.title;
        std::wstring git_cmd = (act_item.target == L"act:git_status") ? L"git status" :
                               (act_item.target == L"act:git_pull")   ? L"git pull" :
                               (act_item.target == L"act:git_fetch")  ? L"git fetch --all --prune" :
                               (act_item.target == L"act:git_diff")   ? L"git diff --stat" :
                                                                        L"git log --oneline -20";
        console_keep_fire_open_ = true;
        console_win_.open(hinst_, to_farui_theme(config_),
                          repo_name + L" \u00B7 " + git_cmd,
                          L"cmd.exe /c " + git_cmd, dir,
                          [this]() {
                              console_keep_fire_open_ = false;
                              if (is_visible() && hwnd()) {
                                  SetForegroundWindow(hwnd());
                                  SetFocus(hwnd());
                                  sync_view();
                              }
                          },
                          config_.always_on_top);
    } else if (act_item.target == L"act:git_branches") {
        auto branches = read_git_local_branches(std::filesystem::path(action_target_.target));
        action_items_.clear();
        for (const auto& br : branches) {
            Item b;
            bool cur = (br == action_target_.subtitle);
            b.title = (cur ? L"* " : L"  ") + br;
            b.target = L"act:git_checkout:" + br;
            b.subtitle = cur ? L"Current branch" : (L"git checkout " + br);
            b.kind = SourceKind::Custom;
            action_items_.push_back(std::move(b));
        }
        query_.clear();
        selected_ = 0;
        scroll_top_ = 0;
        rebuild_matches();
        sync_view();
    } else if (act_item.target.rfind(L"act:git_checkout:", 0) == 0) {
        std::wstring branch = act_item.target.substr(17);
        std::wstring dir = action_target_.target;
        std::wstring repo_name = action_target_.title;
        console_keep_fire_open_ = true;
        console_win_.open(hinst_, to_farui_theme(config_),
                          repo_name + L" \u00B7 checkout " + branch,
                          L"cmd.exe /c git checkout \"" + branch + L"\"", dir,
                          [this]() {
                              console_keep_fire_open_ = false;
                              start_async_index(); // refresh [branch] badge
                              if (is_visible() && hwnd()) {
                                  SetForegroundWindow(hwnd());
                                  SetFocus(hwnd());
                                  sync_view();
                              }
                          },
                          config_.always_on_top);
    } else if (act_item.target == L"act:open_folder") {
        std::wstring sel_args = L"/select,\"" + action_target_.target + L"\"";
        close_quick_actions();
        hide_popup();
        std::thread([args = std::move(sel_args)]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            CoUninitialize();
        }).detach();
    }
}

void LauncherWindow::run_selected(bool ctrl_mod) {
    if (matches_.empty() || selected_ < 0 || selected_ >= static_cast<int>(matches_.size())) return;
    const Item* item = matches_[selected_].item;
    if (!item || item->target.empty()) return;

    if (action_mode_) {
        execute_quick_action(*item);
        return;
    }

    // Live path browser (Alt+\): Enter on a drive or folder drills into it; Ctrl+Enter opens Terminal there
    if (active_mode_ == ActiveMode::Path) {
        if (ctrl_mod) {
            std::wstring dir = item->workdir.empty() ? item->target : item->workdir;
            std::wstring wt_args = L"-d \"" + dir + L"\"";
            ShellExecuteW(nullptr, L"open", L"wt.exe", wt_args.c_str(), dir.c_str(), SW_SHOWNORMAL);
            hide_popup();
            return;
        }
        bool is_dir_entry = item->is_folder ||
                            (!item->title.empty() && item->title.back() == L'\\') ||
                            (item->kind == SourceKind::Tool && item->keywords.find(L"drive") != std::wstring::npos);
        if (is_dir_entry) {
            query_ = item->target;
            if (!query_.empty() && query_.back() != L'\\') query_.push_back(L'\\');
            selected_ = 0;
            scroll_top_ = 0;
            rebuild_matches();
            sync_view();
            return;
        }
    }

    // Quick Note, Timer, Settings Dialog, and Hidden Tetris actions
    if (item->target == L"fire:prompt_timer") {
        query_ = L"fire:timer ";
        rebuild_matches();
        sync_view();
        return;
    }
    if (item->target == L"fire:prompt_note") {
        query_ = L"fire:note ";
        rebuild_matches();
        sync_view();
        return;
    }
    if (item->target == L"fire:settings_ui") {
        open_settings_dialog();
        return;
    }
    if (item->target == L"fire:check_updates") {
        check_for_updates();
        return;
    }
    if (item->target == L"fire:tetris") {
        open_tetris();
        return;
    }
    if (item->target == L"fire:open_notes") {
        std::wstring np = get_notes_path();
        if (!std::filesystem::exists(np)) append_quick_note(L"Created Fire notes");
        hide_popup();
        ShellExecuteW(nullptr, L"open", np.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (item->target.rfind(L"fire:note:", 0) == 0) {
        append_quick_note(item->target.substr(10));
        hide_popup();
        return;
    }
    if (item->target == L"fire:start_timer" && pending_timer_sec_ > 0) {
        timer_label_ = pending_timer_label_;
        timer_end_sec_ = now_epoch_sec() + pending_timer_sec_;
        SetTimer(hwnd(), kTimerCountdownId, static_cast<UINT>(pending_timer_sec_) * 1000u, nullptr);
        hide_popup();
        return;
    }

    if (item->kind == SourceKind::Group) {
        if (item->target.rfind(L"fire:scope:", 0) == 0) {
            nav_stack_.push_back({ scope_, active_menu_idx_, query_, selected_, scroll_top_ });
            std::wstring sname = item->target.substr(11);
            active_menu_idx_ = -1;
            if (sname == L"custom")        scope_ = ScopeFilter::Custom;
            else if (sname == L"tools")    scope_ = ScopeFilter::Tools;
            else if (sname == L"apps")     scope_ = ScopeFilter::Apps;
            else if (sname == L"windows")  scope_ = ScopeFilter::Windows;
            else if (sname == L"settings") scope_ = ScopeFilter::Settings;
            else if (sname == L"system")   scope_ = ScopeFilter::System;
            else if (sname == L"audio") {
                scope_ = ScopeFilter::Audio;
                audio_items_ = enumerate_audio_outputs();
            }
            else if (sname == L"tile")     scope_ = ScopeFilter::Tile;
            else if (sname == L"clip")     scope_ = ScopeFilter::Clip;
            else if (sname == L"procs") {
                scope_ = ScopeFilter::Procs;
                start_async_procs();
            } else if (sname == L"ports") {
                scope_ = ScopeFilter::Ports;
                start_async_ports();
            } else if (sname == L"services") {
                scope_ = ScopeFilter::Services;
                start_async_services();
            } else if (sname == L"files") {
                if (!everything_active()) { nav_stack_.pop_back(); return; }
                scope_ = ScopeFilter::Files;
            }
            query_.clear();
            selected_ = 0;
            scroll_top_ = 0;
            rebuild_matches();
            sync_view();
            return;
        }
        if (item->target.rfind(L"fire:menu:", 0) == 0) {
            try {
                int idx = std::stoi(item->target.substr(10));
                if (idx >= 0 && idx < static_cast<int>(config_.custom_menus.size())) {
                    nav_stack_.push_back({ scope_, active_menu_idx_, query_, selected_, scroll_top_ });
                    active_menu_idx_ = idx;
                    query_.clear();
                    selected_ = 0;
                    scroll_top_ = 0;
                    rebuild_matches();
                    sync_view();
                }
            } catch (...) {}
            return;
        }
    }

    // Window Tiling commands act on the previously focused window
    if (item->target.rfind(L"tile:", 0) == 0) {
        std::wstring mode = item->target;
        hide_popup();
        tile_window(prev_fg_hwnd_, mode);
        return;
    }

    // Confirm destructive actions (Restart, Shut Down, Sign Out, Empty Recycle Bin, Kill Process/Port, Service)
    bool needs_confirm = (item->kind == SourceKind::Proc) ||
                         (item->kind == SourceKind::Port) ||
                         (item->kind == SourceKind::Service) ||
                         (item->target == L"sys:restart") ||
                         (item->target == L"sys:shutdown") ||
                         (item->target == L"sys:signout") ||
                         (item->target == L"sys:emptybin");
    if (needs_confirm) {
        pending_confirm_item_ = *item;
        pending_confirm_ctrl_ = ctrl_mod;
        confirm_dialog_.open = true;
        confirm_dialog_.warning = true;
        confirm_dialog_.title = L" CONFIRM ";
        confirm_dialog_.message = (item->kind == SourceKind::Proc)
            ? (L"Terminate " + item->target + L"?")
            : (L"Run \"" + item->title + L"\"?");
        confirm_dialog_.ok_label = L" Yes ";
        confirm_dialog_.cancel_label = L" No ";
        confirm_dialog_.set_default(1); // default safely to No
        sync_view();
        return;
    }

    execute_confirmed_item(*item, ctrl_mod);
}

void LauncherWindow::execute_confirmed_item(const Item& item, bool ctrl_mod) {
    if (item.kind == SourceKind::Shell && !item.target.empty()) {
        record_shell_history(item.target);
    } else if (item.kind == SourceKind::Calc && !item.target.empty()) {
        std::wstring expr = (active_mode_ == ActiveMode::Calc && !query_.empty()) ? query_ : item.subtitle;
        while (!expr.empty() && expr[0] == L' ') expr.erase(expr.begin());
        if (!expr.empty()) record_calc_history(expr, item.target);
    }

    if (item.kind != SourceKind::Calc && item.kind != SourceKind::Window &&
        item.kind != SourceKind::Clip && item.kind != SourceKind::Proc &&
        item.kind != SourceKind::Web && item.kind != SourceKind::Shell &&
        item.target.rfind(L"fire:", 0) != 0) {
        std::wstring hkey = item_history_key(item);
        history_.record_launch(hkey);
        int new_frec = history_.compute_frecency(hkey);
        int64_t new_ts = history_.get_last_used(hkey);
        for (auto& si : static_items_) {
            if (si.target == item.target && si.args == item.args) {
                si.frecency = new_frec;
                si.last_used = new_ts;
                break;
            }
        }
    }

    // Parameterized command substitution ({1} replaced by arguments after first space in query)
    Item exec_copy = item;
    size_t ph1 = exec_copy.args.find(L"{1}");
    if (ph1 != std::wstring::npos) {
        size_t sp_arg = query_.find(L' ');
        std::wstring user_arg = (sp_arg != std::wstring::npos && sp_arg + 1 < query_.size())
            ? query_.substr(sp_arg + 1) : L"";
        exec_copy.args.replace(ph1, 3, user_arg);
    }

    // Hide Fire IMMEDIATELY (0ms) before handing off external OS launches (ShellExecuteW can take 200-500ms)
    bool is_internal = (exec_copy.target.rfind(L"fire:", 0) == 0) ||
                       (exec_copy.target.rfind(L"sys:", 0) == 0) ||
                       (exec_copy.kind == SourceKind::Audio) ||
                       (exec_copy.kind == SourceKind::Proc) ||
                       (exec_copy.kind == SourceKind::Port) ||
                       (exec_copy.kind == SourceKind::Window) ||
                       (exec_copy.kind == SourceKind::Calc) ||
                       (exec_copy.kind == SourceKind::Clip) ||
                       (exec_copy.kind == SourceKind::Snippet) ||
                       (exec_copy.kind == SourceKind::Transform) ||
                       (exec_copy.kind == SourceKind::Env) ||
                       (exec_copy.kind == SourceKind::Net) ||
                       (exec_copy.kind == SourceKind::Symbol);

    if (!is_internal) {
        hide_popup();
        int vstep = config_.volume_step;
        std::thread([it = std::move(exec_copy), ctrl_mod, vstep]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            execute_item(it, ctrl_mod, vstep);
            CoUninitialize();
        }).detach();
        return;
    }

    bool direct_paste = ctrl_mod && (exec_copy.kind == SourceKind::Clip ||
                                     exec_copy.kind == SourceKind::Snippet ||
                                     exec_copy.kind == SourceKind::Transform ||
                                     exec_copy.kind == SourceKind::Env ||
                                     exec_copy.kind == SourceKind::Net ||
                                     exec_copy.kind == SourceKind::Symbol);
    SpecialAction act = execute_item(exec_copy, ctrl_mod, config_.volume_step);
    switch (act) {
        case SpecialAction::KeepOpen:
            last_status_item_ = nullptr; // force fresh volume/mic/autostart read
            if (exec_copy.kind == SourceKind::Audio) {
                audio_items_ = enumerate_audio_outputs();
                rebuild_matches();
            }
            sync_view();
            break;
        case SpecialAction::RefreshProcs:
            start_async_procs();
            if (exec_copy.kind == SourceKind::Port) start_async_ports();
            sync_view();
            break;
        case SpecialAction::OpenConfig:   open_config(); break;
        case SpecialAction::Reload:       reload_all(); break;
        case SpecialAction::Exit:         PostQuitMessage(0); break;
        case SpecialAction::None:
            hide_popup();
            if (direct_paste) send_ctrl_v();
            break;
    }
}

} // namespace fire

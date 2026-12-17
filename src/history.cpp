#include "history.h"
#include "config.h"

#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <thread>

namespace fire {

namespace {

int64_t now_unix_sec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::wstring normalize_key(const std::wstring& s) {
    std::wstring r = s;
    for (auto& ch : r) ch = static_cast<wchar_t>(towlower(ch));
    return r;
}

} // namespace

std::wstring get_history_path() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path = path.substr(0, slash + 1);
    }
    return path + L"fire_history.tsv";
}

void HistoryStore::load(const std::wstring& path) {
    path_ = path;
    entries_.clear();

    std::ifstream f(path_, std::ios::binary);
    if (!f.is_open()) return;

    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring content = utf8_to_wide(raw);
    std::wstringstream ss(content);
    std::wstring line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (line.empty()) continue;

        size_t t1 = line.find(L'\t');
        if (t1 == std::wstring::npos) continue;
        size_t t2 = line.find(L'\t', t1 + 1);
        if (t2 == std::wstring::npos) continue;

        try {
            int count = std::stoi(line.substr(0, t1));
            int64_t ts = std::stoll(line.substr(t1 + 1, t2 - t1 - 1));
            std::wstring key = normalize_key(line.substr(t2 + 1));
            if (!key.empty() && count > 0) {
                entries_[key] = HistoryEntry{count, ts};
            }
        } catch (...) {}
    }
}

static void write_file_async(std::wstring path, std::string data) {
    if (path.empty()) return;
    std::thread([p = std::move(path), d = std::move(data)]() {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (f.is_open()) {
            f.write(d.data(), static_cast<std::streamsize>(d.size()));
        }
    }).detach();
}

void HistoryStore::save() const {
    if (path_.empty()) return;
    std::string buf;
    buf.reserve(entries_.size() * 64);
    for (const auto& [key, e] : entries_) {
        std::wstring line = std::to_wstring(e.count) + L"\t" +
                            std::to_wstring(e.last_used) + L"\t" + key + L"\n";
        buf += wide_to_utf8(line);
    }
    write_file_async(path_, std::move(buf));
}

void HistoryStore::record_launch(const std::wstring& key) {
    std::wstring nk = normalize_key(key);
    if (nk.empty()) return;
    auto& e = entries_[nk];
    e.count += 1;
    e.last_used = now_unix_sec();
    save();
}

int HistoryStore::compute_frecency(const std::wstring& key) const {
    auto it = entries_.find(normalize_key(key));
    if (it == entries_.end()) return 0;

    int64_t age_sec = std::max<int64_t>(0, now_unix_sec() - it->second.last_used);
    int recency_bonus = 0;
    if (age_sec < 3600)           recency_bonus = 25; // last hour
    else if (age_sec < 86400)     recency_bonus = 18; // last day
    else if (age_sec < 7 * 86400) recency_bonus = 10; // last week
    else if (age_sec < 30 * 86400) recency_bonus = 4; // last month

    return std::min(100, it->second.count * 6) + recency_bonus;
}

int64_t HistoryStore::get_last_used(const std::wstring& key) const {
    auto it = entries_.find(normalize_key(key));
    return (it != entries_.end()) ? it->second.last_used : 0;
}

void HistoryStore::apply_to_items(std::vector<Item>& items) const {
    for (auto& item : items) {
        if (!item.target.empty()) {
            std::wstring key = item_history_key(item);
            item.frecency = compute_frecency(key);
            item.last_used = get_last_used(key);
        }
    }
}

std::wstring get_clipboard_history_path() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path = path.substr(0, slash + 1);
    }
    return path + L"fire_clipboard.tsv";
}

std::wstring make_clip_preview(const std::wstring& text) {
    std::wstring preview;
    preview.reserve(std::min<size_t>(text.size(), 120));
    bool prev_ws = true;
    for (wchar_t c : text) {
        if (c == L'\r' || c == L'\n' || c == L'\t' || c == L' ') {
            if (!prev_ws) { preview.push_back(L' '); prev_ws = true; }
        } else {
            preview.push_back(c);
            prev_ws = false;
        }
        if (preview.size() >= 120) break;
    }
    return preview;
}

static std::wstring escape_clip(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        switch (c) {
            case L'\\': out += L"\\\\"; break;
            case L'\n': out += L"\\n";  break;
            case L'\r': out += L"\\r";  break;
            case L'\t': out += L"\\t";  break;
            default:    out.push_back(c); break;
        }
    }
    return out;
}

static std::wstring unescape_clip(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            ++i;
            switch (s[i]) {
                case L'n':  out.push_back(L'\n'); break;
                case L'r':  out.push_back(L'\r'); break;
                case L't':  out.push_back(L'\t'); break;
                case L'\\': out.push_back(L'\\'); break;
                default:    out.push_back(s[i]);  break;
            }
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::vector<Item> load_clipboard_history(const std::wstring& path) {
    std::vector<Item> clips;
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return clips;

    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring content = utf8_to_wide(raw);
    std::wstringstream ss(content);
    std::wstring line;
    while (std::getline(ss, line) && clips.size() < 50) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (line.empty()) continue;
        bool pinned = false;
        if (line.rfind(L"PIN\t", 0) == 0) {
            pinned = true;
            line = line.substr(4);
        }
        std::wstring text = unescape_clip(line);
        if (text.empty()) continue;

        Item item;
        item.title = make_clip_preview(text);
        item.subtitle = item.title;
        item.target = std::move(text);
        item.kind = SourceKind::Clip;
        item.pinned = pinned;
        clips.push_back(std::move(item));
    }
    return clips;
}

void save_clipboard_history(const std::wstring& path, const std::vector<Item>& clips) {
    if (path.empty()) return;
    std::string buf;
    buf.reserve(clips.size() * 128);
    for (const auto& c : clips) {
        if (c.target.empty()) continue;
        std::wstring pfx = c.pinned ? L"PIN\t" : L"";
        buf += wide_to_utf8(pfx + escape_clip(c.target) + L"\n");
    }
    write_file_async(path, std::move(buf));
}

std::wstring get_modes_history_path() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) path = path.substr(0, slash + 1);
    return path + L"fire_modes.tsv";
}

ModeHistory load_mode_history(const std::wstring& path) {
    ModeHistory mh;
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return mh;

    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring content = utf8_to_wide(raw);
    std::wstringstream ss(content);
    std::wstring line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        size_t t1 = line.find(L'\t');
        if (t1 == std::wstring::npos) continue;
        std::wstring mode = line.substr(0, t1);
        std::wstring rest = line.substr(t1 + 1);
        if (mode == L"shell" && mh.shell_items.size() < 25) {
            std::wstring cmd = unescape_clip(rest);
            if (cmd.empty()) continue;
            Item it;
            it.title = cmd;
            it.subtitle = L"cmd.exe /k " + cmd;
            it.target = cmd;
            it.kind = SourceKind::Shell;
            mh.shell_items.push_back(std::move(it));
        } else if (mode == L"calc" && mh.calc_items.size() < 25) {
            size_t t2 = rest.find(L'\t');
            if (t2 == std::wstring::npos) continue;
            std::wstring expr = unescape_clip(rest.substr(0, t2));
            std::wstring val  = unescape_clip(rest.substr(t2 + 1));
            if (expr.empty() || val.empty()) continue;
            Item it;
            it.title = L"= " + val + L"   (" + expr + L")";
            it.subtitle = expr;
            it.target = val;
            it.kind = SourceKind::Calc;
            mh.calc_items.push_back(std::move(it));
        }
    }
    return mh;
}

void save_mode_history(const std::wstring& path, const ModeHistory& mh) {
    if (path.empty()) return;
    std::string buf;
    buf.reserve((mh.shell_items.size() + mh.calc_items.size()) * 96);
    for (const auto& s : mh.shell_items) {
        if (s.target.empty()) continue;
        buf += wide_to_utf8(L"shell\t" + escape_clip(s.target) + L"\n");
    }
    for (const auto& c : mh.calc_items) {
        if (c.subtitle.empty() || c.target.empty()) continue;
        buf += wide_to_utf8(L"calc\t" + escape_clip(c.subtitle) + L"\t" + escape_clip(c.target) + L"\n");
    }
    write_file_async(path, std::move(buf));
}

} // namespace fire

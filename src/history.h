#pragma once

#include "types.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fire {

struct HistoryEntry {
    int     count = 0;
    int64_t last_used = 0; // Unix epoch seconds
};

class HistoryStore {
public:
    void load(const std::wstring& path);
    void save() const;

    void record_launch(const std::wstring& key);
    int  compute_frecency(const std::wstring& key) const;
    int64_t get_last_used(const std::wstring& key) const;
    void apply_to_items(std::vector<Item>& items) const;

private:
    std::wstring path_;
    std::unordered_map<std::wstring, HistoryEntry> entries_;
};

// Unique history key for an Item (includes args so e.g. "wt.exe" and "wt.exe ssh host" don't collide).
inline std::wstring item_history_key(const Item& item) {
    return item.args.empty() ? item.target : (item.target + L" " + item.args);
}

std::wstring get_history_path();
std::wstring get_clipboard_history_path();

// Load/save clipboard history separately in fire_clipboard.tsv (newest first).
std::vector<Item> load_clipboard_history(const std::wstring& path);
void save_clipboard_history(const std::wstring& path, const std::vector<Item>& clips);

// Helper to build a single-line preview from clipboard text.
std::wstring make_clip_preview(const std::wstring& text);

} // namespace fire

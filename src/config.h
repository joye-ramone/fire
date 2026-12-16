#pragma once

#include "types.h"
#include <string>

namespace fire {

// Returns path to fire.ini next to the executable.
std::wstring get_config_path();

// Loads fire.ini (creates default if missing).
AppConfig load_config(const std::wstring& path);

// Case-insensitive glob matcher supporting '*' and '?'.
bool glob_match_ci(const std::wstring& pattern, const std::wstring& text);

// Returns true if item matches any exclude pattern in config.
bool is_excluded(const AppConfig& config, const Item& item);

// Sums all matching [ratings] pattern score deltas for an item.
int compute_rating_bonus(const AppConfig& config, const Item& item);

// Appends `entry_line` under `[section_name]` in fire.ini (creates section if missing).
bool append_ini_entry(const std::wstring& config_path,
                      const std::wstring& section_name,
                      const std::wstring& entry_line);

// Utility UTF-8 <-> UTF-16 conversions.
std::wstring utf8_to_wide(const std::string& s);
std::string  wide_to_utf8(const std::wstring& ws);

} // namespace fire

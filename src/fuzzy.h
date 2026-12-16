#pragma once

#include "types.h"
#include <optional>
#include <string>
#include <vector>

namespace fire {

// Performs case-insensitive fuzzy matching of `query` against `text`.
// Returns score and matched character indices if matched.
struct FuzzyScore {
    int              score = 0;
    std::vector<int> indices;
};

std::optional<FuzzyScore> fuzzy_match(const std::wstring& query, const std::wstring& text);

// Scores an Item against `query` (checking title first, then keywords/subtitle).
std::optional<MatchResult> match_item(const std::wstring& query, const Item& item);

} // namespace fire

#pragma once

#include "types.h"
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fire {

struct FuzzyScore {
    int              score = 0;
    std::vector<int> indices;
};

// Splits a query string into whitespace-delimited non-empty views (zero allocations per token).
std::vector<std::wstring_view> split_query_tokens(std::wstring_view query);

// Performs case-insensitive fuzzy matching of `query` against `text`.
std::optional<FuzzyScore> fuzzy_match(std::wstring_view query, std::wstring_view text);

// Scores an Item against pre-split query tokens (fast hot-path version).
std::optional<MatchResult> match_item_tokens(std::span<const std::wstring_view> tokens, const Item& item);

// Convenience wrapper that splits `query` and calls match_item_tokens.
std::optional<MatchResult> match_item(std::wstring_view query, const Item& item);

} // namespace fire

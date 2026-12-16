#include "fuzzy.h"

#include <algorithm>
#include <cwctype>

namespace fire {

static bool is_word_boundary(std::wstring_view s, size_t idx) {
    if (idx == 0) return true;
    wchar_t prev = s[idx - 1];
    wchar_t curr = s[idx];
    if (prev == L' ' || prev == L'-' || prev == L'_' || prev == L'.' || prev == L'\\' || prev == L'/' || prev == L':') {
        return true;
    }
    if (iswlower(prev) && iswupper(curr)) return true;
    return false;
}

static std::optional<FuzzyScore> fuzzy_match_single(std::wstring_view token, std::wstring_view text) {
    if (token.empty()) return FuzzyScore{0, {}};
    if (token.size() > text.size()) return std::nullopt;

    std::vector<int> indices;
    indices.reserve(token.size());

    size_t qi = 0;
    int score = 0;
    int prev_match = -2;
    int consecutive = 0;

    for (size_t ti = 0; ti < text.size() && qi < token.size(); ++ti) {
        if (towlower(text[ti]) == towlower(token[qi])) {
            int pos = static_cast<int>(ti);
            indices.push_back(pos);

            score += 10;
            if (pos == 0) score += 25;
            if (is_word_boundary(text, ti)) score += 15;
            if (pos == prev_match + 1) {
                ++consecutive;
                score += 12 + consecutive * 4;
            } else {
                consecutive = 0;
                if (prev_match >= 0) {
                    score -= std::min(10, pos - prev_match - 1);
                }
            }
            prev_match = pos;
            ++qi;
        }
    }

    if (qi != token.size()) return std::nullopt;
    score -= static_cast<int>(text.size()) / 4;
    return FuzzyScore{score, std::move(indices)};
}

// Fast stack-allocated Damerau-Levenshtein distance (returns > max_dist early).
static int damerau_dist_le1(std::wstring_view a, std::wstring_view b) {
    const size_t n = a.size();
    const size_t m = b.size();
    if (n == 0 || m == 0 || n > 32 || m > 32) return 2;
    if ((n > m ? n - m : m - n) > 1) return 2;

    int d[33][33];
    for (size_t i = 0; i <= n; ++i) d[i][0] = static_cast<int>(i);
    for (size_t j = 0; j <= m; ++j) d[0][j] = static_cast<int>(j);

    for (size_t i = 1; i <= n; ++i) {
        wchar_t ca = static_cast<wchar_t>(towlower(a[i - 1]));
        int row_min = 99;
        for (size_t j = 1; j <= m; ++j) {
            wchar_t cb = static_cast<wchar_t>(towlower(b[j - 1]));
            int cost = (ca == cb) ? 0 : 1;
            int v = std::min({ d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + cost });
            if (i > 1 && j > 1 &&
                ca == static_cast<wchar_t>(towlower(b[j - 2])) &&
                static_cast<wchar_t>(towlower(a[i - 2])) == cb) {
                v = std::min(v, d[i - 2][j - 2] + 1); // adjacent transposition
            }
            d[i][j] = v;
            if (v < row_min) row_min = v;
        }
        if (row_min > 1) return 2; // early exit
    }
    return d[n][m];
}

// 1-typo fallback against words (or word prefixes) in `text` for tokens >= 4 chars.
static std::optional<FuzzyScore> typo_match_single(std::wstring_view token, std::wstring_view text) {
    if (token.size() < 4 || token.size() > 32) return std::nullopt;

    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && !iswalnum(text[i])) ++i;
        size_t start = i;
        while (i < text.size() && iswalnum(text[i])) ++i;
        size_t wlen = i - start;
        if (wlen < 3) continue;

        std::wstring_view word = text.substr(start, wlen);
        // Check full word OR prefix of same length (e.g. "terim" -> "terminal")
        bool hit = (damerau_dist_le1(token, word) <= 1);
        if (!hit && wlen > token.size()) {
            hit = (damerau_dist_le1(token, word.substr(0, token.size())) <= 1);
        }
        if (hit) {
            std::vector<int> idx;
            size_t hl = std::min(wlen, token.size());
            idx.reserve(hl);
            for (size_t k = 0; k < hl; ++k) idx.push_back(static_cast<int>(start + k));
            int sc = 10 - static_cast<int>(text.size()) / 4;
            return FuzzyScore{sc, std::move(idx)};
        }
    }
    return std::nullopt;
}

std::vector<std::wstring_view> split_query_tokens(std::wstring_view query) {
    std::vector<std::wstring_view> tokens;
    size_t i = 0;
    while (i < query.size()) {
        while (i < query.size() && iswspace(query[i])) ++i;
        size_t start = i;
        while (i < query.size() && !iswspace(query[i])) ++i;
        if (i > start) {
            tokens.push_back(query.substr(start, i - start));
        }
    }
    return tokens;
}

std::optional<FuzzyScore> fuzzy_match(std::wstring_view query, std::wstring_view text) {
    auto tokens = split_query_tokens(query);
    if (tokens.empty()) return FuzzyScore{0, {}};

    int total_score = 0;
    std::vector<int> all_indices;
    for (auto tok : tokens) {
        auto m = fuzzy_match_single(tok, text);
        if (!m) return std::nullopt;
        total_score += m->score;
        all_indices.insert(all_indices.end(), m->indices.begin(), m->indices.end());
    }

    if (tokens.size() > 1) {
        std::sort(all_indices.begin(), all_indices.end());
        all_indices.erase(std::unique(all_indices.begin(), all_indices.end()), all_indices.end());
    }
    return FuzzyScore{total_score, std::move(all_indices)};
}

// Returns true if `tok` matches a whole space/punctuation-delimited word (or word prefix >= 3 chars) in `text`.
static bool is_keyword_word_hit(std::wstring_view tok, std::wstring_view text) {
    if (tok.empty() || text.empty()) return false;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && !iswalnum(text[i])) ++i;
        size_t start = i;
        while (i < text.size() && iswalnum(text[i])) ++i;
        size_t len = i - start;
        if (len >= tok.size()) {
            bool match = true;
            for (size_t k = 0; k < tok.size(); ++k) {
                if (towlower(text[start + k]) != towlower(tok[k])) { match = false; break; }
            }
            if (match && (len == tok.size() || tok.size() >= 3)) return true;
        }
    }
    return false;
}

std::optional<MatchResult> match_item_tokens(std::span<const std::wstring_view> tokens, const Item& item) {
    if (tokens.empty()) {
        int base = item.frecency * 5;
        if (item.kind == SourceKind::Custom) base += 60;
        if (item.kind == SourceKind::Group)  base += 45;
        return MatchResult{&item, base, {}};
    }

    int total_score = 0;
    std::vector<int> title_indices;
    bool any_title = false;

    for (auto tok : tokens) {
        if (auto fm = fuzzy_match_single(tok, item.title)) {
            any_title = true;
            total_score += fm->score + 100;
            title_indices.insert(title_indices.end(), fm->indices.begin(), fm->indices.end());
        } else if (auto km = !item.keywords.empty() ? fuzzy_match_single(tok, item.keywords) : std::nullopt) {
            total_score += km->score + (is_keyword_word_hit(tok, item.keywords) ? 75 : 0);
        } else if (auto sm = !item.subtitle.empty() ? fuzzy_match_single(tok, item.subtitle) : std::nullopt) {
            total_score += sm->score - 20;
        } else if (auto tm = typo_match_single(tok, item.title)) {
            any_title = true;
            total_score += tm->score + 35; // ranks cleanly below exact/subsequence hits
            title_indices.insert(title_indices.end(), tm->indices.begin(), tm->indices.end());
        } else if (auto tkm = !item.keywords.empty() ? typo_match_single(tok, item.keywords) : std::nullopt) {
            total_score += tkm->score - 35;
        } else {
            return std::nullopt;
        }
    }

    if (tokens.size() > 1) {
        std::sort(title_indices.begin(), title_indices.end());
        title_indices.erase(std::unique(title_indices.begin(), title_indices.end()), title_indices.end());
    }

    int bonus = item.frecency * (any_title ? 4 : 2);
    if (any_title) {
        if (item.kind == SourceKind::Group)  bonus += 25;
        if (item.kind == SourceKind::Custom) bonus += 20;
        if (item.kind == SourceKind::Tool)   bonus += 15;
        if (item.kind == SourceKind::App)    bonus += 10;
    }

    return MatchResult{&item, total_score + bonus, std::move(title_indices)};
}

std::optional<MatchResult> match_item(std::wstring_view query, const Item& item) {
    auto tokens = split_query_tokens(query);
    return match_item_tokens(tokens, item);
}

} // namespace fire

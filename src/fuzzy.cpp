#include "fuzzy.h"

#include <algorithm>
#include <cwctype>
#include <sstream>

namespace fire {

static bool is_word_boundary(const std::wstring& s, size_t idx) {
    if (idx == 0) return true;
    wchar_t prev = s[idx - 1];
    wchar_t curr = s[idx];
    if (prev == L' ' || prev == L'-' || prev == L'_' || prev == L'.' || prev == L'\\' || prev == L'/' || prev == L':') {
        return true;
    }
    if (iswlower(prev) && iswupper(curr)) return true;
    return false;
}

static std::optional<FuzzyScore> fuzzy_match_single(const std::wstring& token, const std::wstring& text) {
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

std::optional<FuzzyScore> fuzzy_match(const std::wstring& query, const std::wstring& text) {
    if (query.empty()) return FuzzyScore{0, {}};

    // Multi-word space-separated matching: every whitespace-delimited token must match.
    std::wstringstream ss(query);
    std::wstring tok;
    int total_score = 0;
    std::vector<int> all_indices;
    bool any = false;

    while (ss >> tok) {
        any = true;
        auto m = fuzzy_match_single(tok, text);
        if (!m) return std::nullopt;
        total_score += m->score;
        all_indices.insert(all_indices.end(), m->indices.begin(), m->indices.end());
    }
    if (!any) return FuzzyScore{0, {}};

    std::sort(all_indices.begin(), all_indices.end());
    all_indices.erase(std::unique(all_indices.begin(), all_indices.end()), all_indices.end());
    return FuzzyScore{total_score, std::move(all_indices)};
}

std::optional<MatchResult> match_item(const std::wstring& query, const Item& item) {
    if (query.empty()) {
        int base = item.frecency * 5;
        if (item.kind == SourceKind::Custom) base += 60;
        if (item.kind == SourceKind::Group)  base += 45;
        return MatchResult{&item, base, {}};
    }

    // Split into tokens; each token must match title, keywords, or subtitle.
    std::wstringstream ss(query);
    std::wstring tok;
    int total_score = 0;
    std::vector<int> title_indices;
    bool any_title = false;
    bool any_tok = false;

    while (ss >> tok) {
        any_tok = true;
        if (auto fm = fuzzy_match_single(tok, item.title)) {
            any_title = true;
            total_score += fm->score + 100;
            title_indices.insert(title_indices.end(), fm->indices.begin(), fm->indices.end());
        } else if (!item.keywords.empty() && fuzzy_match_single(tok, item.keywords).has_value()) {
            total_score += fuzzy_match_single(tok, item.keywords)->score;
        } else if (!item.subtitle.empty() && fuzzy_match_single(tok, item.subtitle).has_value()) {
            total_score += fuzzy_match_single(tok, item.subtitle)->score - 20;
        } else {
            return std::nullopt;
        }
    }

    if (!any_tok) return MatchResult{&item, 0, {}};

    std::sort(title_indices.begin(), title_indices.end());
    title_indices.erase(std::unique(title_indices.begin(), title_indices.end()), title_indices.end());

    int bonus = item.frecency * (any_title ? 4 : 2);
    if (any_title) {
        if (item.kind == SourceKind::Group)  bonus += 25;
        if (item.kind == SourceKind::Custom) bonus += 20;
        if (item.kind == SourceKind::Tool)   bonus += 15;
        if (item.kind == SourceKind::App)    bonus += 10;
    }

    return MatchResult{&item, total_score + bonus, std::move(title_indices)};
}

} // namespace fire

#pragma once

#include <optional>
#include <string>

namespace fire {

struct CalcResult {
    std::wstring value;   // primary value to copy (e.g. "255" or "2026-12-16 05:30:00")
    std::wstring details; // extra bases / info (e.g. "0xFF | 0b11111111")
};

// Evaluates a math expression or 10-digit Unix timestamp.
std::optional<CalcResult> eval_math_ex(const std::wstring& expr, bool explicit_prefix);

// Evaluates a math expression (e.g. "23*47", "(1920-820)/2", "0xff + 16", "2^10", "sqrt(256)").
std::optional<std::wstring> eval_math(const std::wstring& expr, bool explicit_prefix);

// Percent-encodes a query string for web search URLs.
std::wstring url_encode_utf8(const std::wstring& text);

// Applies a clipboard text transform ("tf:upper", "tf:lower", "tf:strip", "tf:json_pretty",
// "tf:json_min", "tf:b64_enc", "tf:b64_dec", "tf:url_enc", "tf:url_dec", "tf:sha256").
std::optional<std::wstring> apply_text_transform(const std::wstring& op, const std::wstring& input);

} // namespace fire

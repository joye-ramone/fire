#include "calc.h"
#include "config.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cwctype>

namespace fire {

namespace {

class Parser {
public:
    explicit Parser(const std::wstring& s) : s_(s) {}

    bool parse(double& out, bool& used_op) {
        skip_ws();
        if (pos_ >= s_.size()) return false;
        double v = parse_expr();
        skip_ws();
        if (err_ || pos_ != s_.size() || !std::isfinite(v)) return false;
        out = v;
        used_op = used_op_;
        return true;
    }

private:
    void skip_ws() {
        while (pos_ < s_.size() && iswspace(s_[pos_])) ++pos_;
    }

    bool match(wchar_t c) {
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    double parse_expr() {
        double v = parse_term();
        while (!err_) {
            if (match(L'+')) { used_op_ = true; v += parse_term(); }
            else if (match(L'-')) { used_op_ = true; v -= parse_term(); }
            else break;
        }
        return v;
    }

    double parse_term() {
        double v = parse_power();
        while (!err_) {
            if (match(L'*')) { used_op_ = true; v *= parse_power(); }
            else if (match(L'/')) {
                used_op_ = true;
                double d = parse_power();
                if (d == 0.0) { err_ = true; return 0.0; }
                v /= d;
            } else if (match(L'%')) {
                used_op_ = true;
                double d = parse_power();
                if (d == 0.0) { err_ = true; return 0.0; }
                v = std::fmod(v, d);
            } else break;
        }
        return v;
    }

    double parse_power() {
        double base = parse_unary();
        if (!err_ && match(L'^')) {
            used_op_ = true;
            double exp = parse_power();
            return std::pow(base, exp);
        }
        return base;
    }

    double parse_unary() {
        if (match(L'+')) return parse_unary();
        if (match(L'-')) { used_op_ = true; return -parse_unary(); }
        return parse_primary();
    }

    double parse_primary() {
        skip_ws();
        if (pos_ >= s_.size()) { err_ = true; return 0.0; }

        if (match(L'(')) {
            double v = parse_expr();
            if (!match(L')')) { err_ = true; return 0.0; }
            return v;
        }

        // Hex literal: 0x...
        if (pos_ + 2 <= s_.size() && s_[pos_] == L'0' && (s_[pos_ + 1] == L'x' || s_[pos_ + 1] == L'X')) {
            pos_ += 2;
            size_t start = pos_;
            uint64_t acc = 0;
            while (pos_ < s_.size() && iswxdigit(s_[pos_])) {
                wchar_t c = static_cast<wchar_t>(towlower(s_[pos_]));
                acc = (acc << 4) + (c >= L'a' ? (c - L'a' + 10) : (c - L'0'));
                ++pos_;
            }
            if (pos_ == start) { err_ = true; return 0.0; }
            used_op_ = true;
            return static_cast<double>(acc);
        }

        // Number
        if (iswdigit(s_[pos_]) || s_[pos_] == L'.') {
            size_t start = pos_;
            bool dot = false;
            while (pos_ < s_.size() && (iswdigit(s_[pos_]) || (!dot && s_[pos_] == L'.'))) {
                if (s_[pos_] == L'.') dot = true;
                ++pos_;
            }
            try {
                return std::stod(s_.substr(start, pos_ - start));
            } catch (...) {
                err_ = true;
                return 0.0;
            }
        }

        // Identifiers: pi, e, sqrt(), abs(), sin(), cos(), log(), floor(), ceil()
        if (iswalpha(s_[pos_])) {
            size_t start = pos_;
            while (pos_ < s_.size() && iswalpha(s_[pos_])) ++pos_;
            std::wstring fn = s_.substr(start, pos_ - start);
            for (auto& c : fn) c = static_cast<wchar_t>(towlower(c));

            if (fn == L"pi") { used_op_ = true; return 3.14159265358979323846; }
            if (fn == L"e")  { used_op_ = true; return 2.71828182845904523536; }

            if (!match(L'(')) { err_ = true; return 0.0; }
            double arg = parse_expr();
            if (!match(L')')) { err_ = true; return 0.0; }
            used_op_ = true;

            if (fn == L"sqrt")  return arg >= 0.0 ? std::sqrt(arg) : (err_ = true, 0.0);
            if (fn == L"abs")   return std::fabs(arg);
            if (fn == L"sin")   return std::sin(arg);
            if (fn == L"cos")   return std::cos(arg);
            if (fn == L"tan")   return std::tan(arg);
            if (fn == L"log")   return arg > 0.0 ? std::log10(arg) : (err_ = true, 0.0);
            if (fn == L"ln")    return arg > 0.0 ? std::log(arg) : (err_ = true, 0.0);
            if (fn == L"floor") return std::floor(arg);
            if (fn == L"ceil")  return std::ceil(arg);
            if (fn == L"round") return std::round(arg);
            err_ = true;
            return 0.0;
        }

        err_ = true;
        return 0.0;
    }

    const std::wstring& s_;
    size_t pos_ = 0;
    bool   err_ = false;
    bool   used_op_ = false;
};

std::wstring format_number(double v) {
    if (std::fabs(v - std::round(v)) < 1e-10 && std::fabs(v) < 1e15) {
        return std::to_wstring(static_cast<long long>(std::llround(v)));
    }
    wchar_t buf[64]{};
    swprintf_s(buf, L"%.10g", v);
    return buf;
}

} // namespace

std::optional<CalcResult> eval_math_ex(const std::wstring& expr, bool explicit_prefix) {
    // Check for 10-digit Unix timestamp (e.g. 1700000000 .. 2500000000)
    {
        std::wstring trimmed;
        for (wchar_t c : expr) {
            if (!iswspace(c)) trimmed.push_back(c);
        }
        if (trimmed.size() == 10 && std::all_of(trimmed.begin(), trimmed.end(), iswdigit)) {
            try {
                time_t ts = static_cast<time_t>(std::stoll(trimmed));
                if (ts >= 1000000000 && ts <= 2500000000) {
                    std::tm local_tm{};
                    localtime_s(&local_tm, &ts);
                    wchar_t buf[64]{};
                    wcsftime(buf, 64, L"%Y-%m-%d %H:%M:%S", &local_tm);
                    return CalcResult{buf, L"Unix timestamp -> Local time"};
                }
            } catch (...) {}
        }
    }

    Parser p(expr);
    double val = 0.0;
    bool used_op = false;
    if (!p.parse(val, used_op)) return std::nullopt;
    if (!explicit_prefix && !used_op) return std::nullopt;

    CalcResult res;
    res.value = format_number(val);

    // For non-negative integers up to 2^32, also show hex & binary in details!
    if (val >= 0.0 && val <= 4294967295.0 && std::fabs(val - std::round(val)) < 1e-10) {
        uint64_t u = static_cast<uint64_t>(std::llround(val));
        wchar_t hexbuf[32]{};
        swprintf_s(hexbuf, L"0x%llX", static_cast<unsigned long long>(u));
        std::wstring bin;
        if (u == 0) {
            bin = L"0b0";
        } else if (u <= 0xFFFF) {
            std::wstring bits;
            uint64_t t = u;
            while (t > 0) { bits.push_back((t & 1) ? L'1' : L'0'); t >>= 1; }
            std::reverse(bits.begin(), bits.end());
            bin = L"0b" + bits;
        }
        res.details = hexbuf;
        if (!bin.empty()) res.details += L" | " + bin;
    } else {
        res.details = expr;
    }
    return res;
}

std::optional<std::wstring> eval_math(const std::wstring& expr, bool explicit_prefix) {
    if (auto r = eval_math_ex(expr, explicit_prefix)) return r->value;
    return std::nullopt;
}

std::wstring url_encode_utf8(const std::wstring& text) {
    std::string utf8 = wide_to_utf8(text);
    std::wstring out;
    out.reserve(utf8.size() * 2);
    static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    for (unsigned char c : utf8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<wchar_t>(c));
        } else if (c == ' ') {
            out.push_back(L'+');
        } else {
            out.push_back(L'%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

} // namespace fire

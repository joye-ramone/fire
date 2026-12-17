#include "calc.h"
#include "config.h"

#include <windows.h>
#include <bcrypt.h>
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

        // Binary literal: 0b...
        if (pos_ + 2 <= s_.size() && s_[pos_] == L'0' && (s_[pos_ + 1] == L'b' || s_[pos_ + 1] == L'B')) {
            pos_ += 2;
            size_t start = pos_;
            uint64_t acc = 0;
            while (pos_ < s_.size() && (s_[pos_] == L'0' || s_[pos_] == L'1')) {
                acc = (acc << 1) + static_cast<uint64_t>(s_[pos_] - L'0');
                ++pos_;
            }
            if (pos_ == start) { err_ = true; return 0.0; }
            used_op_ = true;
            return static_cast<double>(acc);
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

std::optional<CalcResult> eval_unit_conversion(const std::wstring& raw) {
    // Parse: "<number>[ ]<from> (to|in|->) <to>"
    size_t i = 0;
    while (i < raw.size() && iswspace(raw[i])) ++i;
    size_t num_start = i;
    if (i < raw.size() && (raw[i] == L'+' || raw[i] == L'-')) ++i;
    bool has_digit = false;
    bool has_dot = false;
    while (i < raw.size() && (iswdigit(raw[i]) || (!has_dot && raw[i] == L'.'))) {
        if (raw[i] == L'.') has_dot = true;
        else has_digit = true;
        ++i;
    }
    if (!has_digit) return std::nullopt;

    double val = 0.0;
    try { val = std::stod(raw.substr(num_start, i - num_start)); } catch (...) { return std::nullopt; }

    auto read_tok = [&](std::wstring& out) {
        out.clear();
        while (i < raw.size() && iswspace(raw[i])) ++i;
        while (i < raw.size() && !iswspace(raw[i])) {
            out.push_back(static_cast<wchar_t>(towlower(raw[i++])));
        }
        return !out.empty();
    };

    std::wstring u_from, sep, u_to, extra;
    if (!read_tok(u_from) || !read_tok(sep) || !read_tok(u_to)) return std::nullopt;
    if (read_tok(extra)) return std::nullopt;
    if (sep != L"to" && sep != L"in" && sep != L"->") return std::nullopt;

    // Temperature special-case (non-linear)
    auto norm_temp = [](const std::wstring& u) -> wchar_t {
        if (u == L"c" || u == L"celsius") return L'c';
        if (u == L"f" || u == L"fahrenheit") return L'f';
        if (u == L"k" || u == L"kelvin") return L'k';
        return 0;
    };
    wchar_t tf = norm_temp(u_from), tt = norm_temp(u_to);
    if (tf && tt) {
        double c = (tf == L'c') ? val : (tf == L'f' ? (val - 32.0) * 5.0 / 9.0 : (val - 273.15));
        double out = (tt == L'c') ? c : (tt == L'f' ? (c * 9.0 / 5.0 + 32.0) : (c + 273.15));
        std::wstring s = format_number(out);
        std::wstring unit_lbl = (tt == L'c') ? L"°C" : (tt == L'f' ? L"°F" : L"K");
        return CalcResult{ s + L" " + unit_lbl, format_number(val) + L" " + u_from + L" -> " + u_to };
    }

    enum class Cat { None, Data, Length, Mass, Time, Speed };
    struct UnitDef { const wchar_t* name; Cat cat; double factor; const wchar_t* disp; };
    static constexpr UnitDef kUnits[] = {
        // Data (base = byte, binary IEC for KB/MB/GB/TB)
        { L"bit",  Cat::Data, 0.125,                       L"bit" },
        { L"kbit", Cat::Data, 125.0,                       L"kbit" },
        { L"mbit", Cat::Data, 125000.0,                    L"Mbit" },
        { L"gbit", Cat::Data, 125000000.0,                 L"Gbit" },
        { L"b",    Cat::Data, 1.0,                         L"B" },
        { L"byte", Cat::Data, 1.0,                         L"B" },
        { L"kb",   Cat::Data, 1024.0,                      L"KB" },
        { L"kib",  Cat::Data, 1024.0,                      L"KiB" },
        { L"mb",   Cat::Data, 1024.0 * 1024.0,             L"MB" },
        { L"mib",  Cat::Data, 1024.0 * 1024.0,             L"MiB" },
        { L"gb",   Cat::Data, 1024.0 * 1024.0 * 1024.0,    L"GB" },
        { L"gib",  Cat::Data, 1024.0 * 1024.0 * 1024.0,    L"GiB" },
        { L"tb",   Cat::Data, 1099511627776.0,             L"TB" },
        { L"tib",  Cat::Data, 1099511627776.0,             L"TiB" },
        { L"pb",   Cat::Data, 1125899906842624.0,          L"PB" },
        // Length (base = meter)
        { L"mm",   Cat::Length, 0.001,                     L"mm" },
        { L"cm",   Cat::Length, 0.01,                      L"cm" },
        { L"m",    Cat::Length, 1.0,                       L"m" },
        { L"km",   Cat::Length, 1000.0,                    L"km" },
        { L"in",   Cat::Length, 0.0254,                    L"in" },
        { L"ft",   Cat::Length, 0.3048,                    L"ft" },
        { L"yd",   Cat::Length, 0.9144,                    L"yd" },
        { L"mi",   Cat::Length, 1609.344,                  L"mi" },
        // Mass (base = gram)
        { L"mg",   Cat::Mass, 0.001,                       L"mg" },
        { L"g",    Cat::Mass, 1.0,                         L"g" },
        { L"kg",   Cat::Mass, 1000.0,                      L"kg" },
        { L"t",    Cat::Mass, 1000000.0,                   L"t" },
        { L"oz",   Cat::Mass, 28.349523125,                L"oz" },
        { L"lb",   Cat::Mass, 453.59237,                   L"lb" },
        { L"lbs",  Cat::Mass, 453.59237,                   L"lb" },
        // Time (base = second)
        { L"ms",   Cat::Time, 0.001,                       L"ms" },
        { L"s",    Cat::Time, 1.0,                         L"s" },
        { L"sec",  Cat::Time, 1.0,                         L"s" },
        { L"min",  Cat::Time, 60.0,                        L"min" },
        { L"h",    Cat::Time, 3600.0,                      L"h" },
        { L"hr",   Cat::Time, 3600.0,                      L"h" },
        { L"d",    Cat::Time, 86400.0,                     L"d" },
        { L"day",  Cat::Time, 86400.0,                     L"d" },
        { L"wk",   Cat::Time, 604800.0,                    L"wk" },
        { L"week", Cat::Time, 604800.0,                    L"wk" },
        // Speed (base = m/s)
        { L"m/s",  Cat::Speed, 1.0,                        L"m/s" },
        { L"km/h", Cat::Speed, 1.0 / 3.6,                  L"km/h" },
        { L"kmh",  Cat::Speed, 1.0 / 3.6,                  L"km/h" },
        { L"kph",  Cat::Speed, 1.0 / 3.6,                  L"km/h" },
        { L"mph",  Cat::Speed, 0.44704,                    L"mph" },
        { L"kn",   Cat::Speed, 0.5144444444,               L"kn" },
        { L"kt",   Cat::Speed, 0.5144444444,               L"kn" },
    };

    const UnitDef* uf = nullptr;
    const UnitDef* ut = nullptr;
    for (const auto& u : kUnits) {
        if (!uf && u_from == u.name) uf = &u;
        if (!ut && u_to == u.name)   ut = &u;
    }
    if (!uf || !ut || uf->cat != ut->cat) return std::nullopt;

    double converted = (val * uf->factor) / ut->factor;
    if (!std::isfinite(converted)) return std::nullopt;
    std::wstring val_str = format_number(converted);
    return CalcResult{ val_str + L" " + ut->disp, format_number(val) + L" " + uf->disp + L" -> " + ut->disp };
}

std::optional<CalcResult> eval_date_time(const std::wstring& expr, bool explicit_prefix) {
    std::wstring s;
    size_t a = 0; while (a < expr.size() && iswspace(expr[a])) ++a;
    size_t b = expr.size(); while (b > a && iswspace(expr[b - 1])) --b;
    s = expr.substr(a, b - a);
    if (s.empty()) return std::nullopt;

    std::wstring lo = s;
    for (auto& c : lo) c = static_cast<wchar_t>(towlower(c));

    auto format_local = [](time_t ts, bool with_time) -> std::wstring {
        std::tm lt{};
        localtime_s(&lt, &ts);
        wchar_t buf[64]{};
        wcsftime(buf, 64, with_time ? L"%Y-%m-%d %H:%M (%a)" : L"%Y-%m-%d (%a)", &lt);
        return buf;
    };

    auto parse_iso_date = [](const std::wstring& tok, time_t& out_ts) -> bool {
        int y = 0, m = 0, d = 0;
        if (swscanf_s(tok.c_str(), L"%d-%d-%d", &y, &m, &d) != 3) return false;
        if (y < 1970 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) return false;
        std::tm tm_v{};
        tm_v.tm_year = y - 1900;
        tm_v.tm_mon = m - 1;
        tm_v.tm_mday = d;
        tm_v.tm_hour = 12;
        tm_v.tm_isdst = -1;
        time_t t = mktime(&tm_v);
        if (t == -1) return false;
        out_ts = t;
        return true;
    };

    time_t now_ts = std::time(nullptr);

    // 1. "now" / "today" (explicit Calc Mode only so normal search isn't noisy)
    if (explicit_prefix && (lo == L"now" || lo == L"today")) {
        std::tm ut{};
        gmtime_s(&ut, &now_ts);
        wchar_t ubuf[32]{};
        wcsftime(ubuf, 32, L"%H:%M UTC", &ut);
        return CalcResult{
            format_local(now_ts, lo == L"now"),
            std::wstring(ubuf) + L" | Unix " + std::to_wstring(static_cast<long long>(now_ts))
        };
    }

    // 2. "now + 14d" / "today - 3w" / "now + 90m" / "now + 5h"
    if (lo.rfind(L"now", 0) == 0 || lo.rfind(L"today", 0) == 0) {
        size_t pos = (lo[0] == L'n') ? 3 : 5;
        while (pos < lo.size() && iswspace(lo[pos])) ++pos;
        if (pos < lo.size() && (lo[pos] == L'+' || lo[pos] == L'-')) {
            int sign = (lo[pos] == L'+') ? 1 : -1;
            ++pos;
            while (pos < lo.size() && iswspace(lo[pos])) ++pos;
            std::wstring rest = lo.substr(pos);
            if (rest.size() >= 2) {
                wchar_t unit = rest.back();
                long long mult = 0;
                if (unit == L's') mult = 1;
                else if (unit == L'm') mult = 60;
                else if (unit == L'h') mult = 3600;
                else if (unit == L'd') mult = 86400;
                else if (unit == L'w') mult = 86400 * 7;
                if (mult > 0) {
                    try {
                        long long n = std::stoll(rest.substr(0, rest.size() - 1));
                        time_t target = now_ts + sign * n * mult;
                        bool show_time = (unit == L's' || unit == L'm' || unit == L'h');
                        return CalcResult{ format_local(target, show_time), s };
                    } catch (...) {}
                }
            }
        }
    }

    // 3. Date difference: "2026-12-31 - now" or "2026-12-31 - 2026-01-01"
    if (size_t minus = lo.find(L" - "); minus != std::wstring::npos) {
        std::wstring lhs = lo.substr(0, minus);
        std::wstring rhs = lo.substr(minus + 3);
        time_t t1 = 0, t2 = 0;
        bool ok1 = (lhs == L"now" || lhs == L"today") ? (t1 = now_ts, true) : parse_iso_date(lhs, t1);
        bool ok2 = (rhs == L"now" || rhs == L"today") ? (t2 = now_ts, true) : parse_iso_date(rhs, t2);
        if (ok1 && ok2) {
            long long days = static_cast<long long>(std::llround(std::difftime(t1, t2) / 86400.0));
            return CalcResult{ std::to_wstring(days) + L" days", s };
        }
    }

    // 4. Timezone conversion: "15:00 utc to local" / "18:30 local to utc"
    if (lo.find(L"utc") != std::wstring::npos && lo.find(L"local") != std::wstring::npos) {
        int hh = -1, mm = -1;
        if (swscanf_s(lo.c_str(), L"%d:%d", &hh, &mm) == 2 && hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59) {
            TIME_ZONE_INFORMATION tzi{};
            DWORD tz_state = GetTimeZoneInformation(&tzi);
            LONG bias_min = tzi.Bias;
            if (tz_state == TIME_ZONE_ID_DAYLIGHT) bias_min += tzi.DaylightBias;
            else if (tz_state == TIME_ZONE_ID_STANDARD) bias_min += tzi.StandardBias;
            // Windows Bias: UTC = Local + Bias  =>  Local = UTC - Bias
            bool utc_to_local = (lo.find(L"utc") < lo.find(L"local"));
            int total_min = hh * 60 + mm + (utc_to_local ? -bias_min : bias_min);
            int day_shift = 0;
            while (total_min < 0) { total_min += 1440; --day_shift; }
            while (total_min >= 1440) { total_min -= 1440; ++day_shift; }
            wchar_t outbuf[48]{};
            swprintf_s(outbuf, L"%02d:%02d %s%s",
                       total_min / 60, total_min % 60,
                       utc_to_local ? L"Local" : L"UTC",
                       day_shift > 0 ? L" (+1d)" : (day_shift < 0 ? L" (-1d)" : L""));
            return CalcResult{ outbuf, s };
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<CalcResult> eval_math_ex(const std::wstring& expr, bool explicit_prefix) {
    // Check for offline date / timezone math ("now + 14d", "2026-12-31 - now", "15:00 utc to local")
    if (auto dt = eval_date_time(expr, explicit_prefix)) {
        return dt;
    }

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

    // Check for unit / data-size conversion (e.g. "100 km to mi", "4096 mb to gb", "72 f to c")
    if (auto ures = eval_unit_conversion(expr)) {
        return ures;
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

std::optional<std::wstring> apply_text_transform(const std::wstring& op, const std::wstring& input) {
    if (input.empty()) return std::nullopt;

    if (op == L"tf:upper") {
        std::wstring r = input;
        for (auto& c : r) c = static_cast<wchar_t>(towupper(c));
        return r;
    }
    if (op == L"tf:lower") {
        std::wstring r = input;
        for (auto& c : r) c = static_cast<wchar_t>(towlower(c));
        return r;
    }
    if (op == L"tf:strip") {
        std::wstring r;
        r.reserve(input.size());
        bool prev_ws = true;
        for (wchar_t c : input) {
            if (iswspace(c)) {
                if (!prev_ws) { r.push_back(L' '); prev_ws = true; }
            } else {
                r.push_back(c);
                prev_ws = false;
            }
        }
        if (!r.empty() && r.back() == L' ') r.pop_back();
        return r;
    }
    if (op == L"tf:url_enc") {
        return url_encode_utf8(input);
    }
    if (op == L"tf:url_dec") {
        std::string s = wide_to_utf8(input);
        std::string out;
        out.reserve(s.size());
        auto hexv = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                int h1 = hexv(s[i + 1]), h2 = hexv(s[i + 2]);
                if (h1 >= 0 && h2 >= 0) {
                    out.push_back(static_cast<char>((h1 << 4) | h2));
                    i += 2;
                    continue;
                }
            } else if (s[i] == '+') {
                out.push_back(' ');
                continue;
            }
            out.push_back(s[i]);
        }
        return utf8_to_wide(out);
    }
    if (op == L"tf:b64_enc") {
        static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string s = wide_to_utf8(input);
        std::string out;
        out.reserve(((s.size() + 2) / 3) * 4);
        for (size_t i = 0; i < s.size(); i += 3) {
            uint32_t v = static_cast<unsigned char>(s[i]) << 16;
            if (i + 1 < s.size()) v |= static_cast<unsigned char>(s[i + 1]) << 8;
            if (i + 2 < s.size()) v |= static_cast<unsigned char>(s[i + 2]);
            out.push_back(kB64[(v >> 18) & 0x3F]);
            out.push_back(kB64[(v >> 12) & 0x3F]);
            out.push_back((i + 1 < s.size()) ? kB64[(v >> 6) & 0x3F] : '=');
            out.push_back((i + 2 < s.size()) ? kB64[v & 0x3F] : '=');
        }
        return utf8_to_wide(out);
    }
    if (op == L"tf:b64_dec") {
        std::string s = wide_to_utf8(input);
        std::string out;
        out.reserve((s.size() * 3) / 4);
        int val = 0, valb = -8;
        for (unsigned char c : s) {
            if (c == '=' || std::isspace(c)) continue;
            int d = -1;
            if (c >= 'A' && c <= 'Z') d = c - 'A';
            else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
            else if (c >= '0' && c <= '9') d = c - '0' + 52;
            else if (c == '+' || c == '-') d = 62;
            else if (c == '/' || c == '_') d = 63;
            else return std::nullopt;
            val = (val << 6) + d;
            valb += 6;
            if (valb >= 0) {
                out.push_back(static_cast<char>((val >> valb) & 0xFF));
                valb -= 8;
            }
        }
        return utf8_to_wide(out);
    }
    if (op == L"tf:json_pretty" || op == L"tf:json_min") {
        bool pretty = (op == L"tf:json_pretty");
        std::wstring out;
        out.reserve(input.size() * (pretty ? 2 : 1));
        bool in_str = false, esc = false;
        int indent = 0;
        auto push_nl = [&]() {
            out += L"\r\n";
            for (int k = 0; k < indent; ++k) out += L"  ";
        };
        for (wchar_t c : input) {
            if (in_str) {
                out.push_back(c);
                if (esc) esc = false;
                else if (c == L'\\') esc = true;
                else if (c == L'"') in_str = false;
            } else {
                if (iswspace(c)) continue;
                if (c == L'"') { in_str = true; out.push_back(c); }
                else if (c == L'{' || c == L'[') {
                    out.push_back(c);
                    if (pretty) { ++indent; push_nl(); }
                } else if (c == L'}' || c == L']') {
                    if (pretty) { indent = std::max(0, indent - 1); push_nl(); }
                    out.push_back(c);
                } else if (c == L',') {
                    out.push_back(c);
                    if (pretty) push_nl();
                } else if (c == L':') {
                    out.push_back(c);
                    if (pretty) out.push_back(L' ');
                } else {
                    out.push_back(c);
                }
            }
        }
        return out;
    }
    if (op == L"tf:sha256") {
        std::string utf8 = wide_to_utf8(input);
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        std::optional<std::wstring> res;
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
            if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
                if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(utf8.data()),
                                   static_cast<ULONG>(utf8.size()), 0) == 0) {
                    uint8_t digest[32]{};
                    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0) {
                        static constexpr wchar_t kHex[] = L"0123456789abcdef";
                        std::wstring hex;
                        hex.reserve(64);
                        for (uint8_t b : digest) {
                            hex.push_back(kHex[(b >> 4) & 0xF]);
                            hex.push_back(kHex[b & 0xF]);
                        }
                        res = std::move(hex);
                    }
                }
                BCryptDestroyHash(hash);
            }
            BCryptCloseAlgorithmProvider(alg, 0);
        }
        return res;
    }
    return std::nullopt;
}

} // namespace fire

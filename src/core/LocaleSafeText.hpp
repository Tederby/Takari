#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace aegicut::core {

[[nodiscard]] inline std::string_view trimAsciiWs(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

[[nodiscard]] inline bool hasUtf8Bom(std::string_view s) noexcept {
    return s.size() >= 3 &&
           static_cast<unsigned char>(s[0]) == 0xEF &&
           static_cast<unsigned char>(s[1]) == 0xBB &&
           static_cast<unsigned char>(s[2]) == 0xBF;
}

[[nodiscard]] inline std::string_view stripUtf8Bom(std::string_view s) noexcept {
    if (hasUtf8Bom(s)) {
        s.remove_prefix(3);
    }
    return s;
}

[[nodiscard]] inline char toLowerAsciiChar(unsigned char c) noexcept {
    if (c >= static_cast<unsigned char>('A') && c <= static_cast<unsigned char>('Z')) {
        return static_cast<char>(c - static_cast<unsigned char>('A') + static_cast<unsigned char>('a'));
    }
    return static_cast<char>(c);
}

[[nodiscard]] inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(toLowerAsciiChar(static_cast<unsigned char>(c)));
    }
    return out;
}

[[nodiscard]] inline bool startsWithAsciiInsensitive(std::string_view str, std::string_view prefix) noexcept {
    if (str.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (toLowerAsciiChar(static_cast<unsigned char>(str[i])) !=
            toLowerAsciiChar(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline std::optional<int64_t> parseInt64Invariant(std::string_view s, int base = 10) noexcept {
    s = trimAsciiWs(s);
    if (s.empty()) {
        return std::nullopt;
    }
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-' || s.front() == '+') {
            return std::nullopt;
        }
    }
    int64_t val = 0;
    const char* begin = s.data();
    const char* end = s.data() + s.size();
    const auto res = std::from_chars(begin, end, val, base);
    if (res.ec != std::errc{} || res.ptr != end) {
        return std::nullopt;
    }
    return val;
}

[[nodiscard]] inline std::optional<int> parseIntInvariant(std::string_view s, int base = 10) noexcept {
    const auto parsed = parseInt64Invariant(s, base);
    if (!parsed) {
        return std::nullopt;
    }
    if (*parsed < static_cast<int64_t>(std::numeric_limits<int>::min()) ||
        *parsed > static_cast<int64_t>(std::numeric_limits<int>::max())) {
        return std::nullopt;
    }
    return static_cast<int>(*parsed);
}

[[nodiscard]] inline std::optional<uint64_t> parseUInt64Invariant(std::string_view s, int base = 10) noexcept {
    s = trimAsciiWs(s);
    if (s.empty()) {
        return std::nullopt;
    }
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-' || s.front() == '+') {
            return std::nullopt;
        }
    }
    uint64_t val = 0;
    const char* begin = s.data();
    const char* end = s.data() + s.size();
    const auto res = std::from_chars(begin, end, val, base);
    if (res.ec != std::errc{} || res.ptr != end) {
        return std::nullopt;
    }
    return val;
}

[[nodiscard]] inline std::optional<double> parseDoubleInvariant(std::string_view s) noexcept {
    s = trimAsciiWs(s);
    if (s.empty()) {
        return std::nullopt;
    }
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-' || s.front() == '+') {
            return std::nullopt;
        }
    }
    double val = 0.0;
    const char* begin = s.data();
    const char* end = s.data() + s.size();
    const auto res = std::from_chars(begin, end, val);
    if (res.ec != std::errc{} || res.ptr != end || !std::isfinite(val)) {
        return std::nullopt;
    }
    return val;
}

[[nodiscard]] inline std::string formatInt64Invariant(int64_t v) {
    char buf[32];
    const auto res = std::to_chars(buf, buf + sizeof(buf), v);
    if (res.ec != std::errc{}) {
        return "0";
    }
    return std::string(buf, static_cast<size_t>(res.ptr - buf));
}

[[nodiscard]] inline std::string formatDoubleInvariant(
    double v,
    int maxDecimals = 2,
    bool trimTrailingZeros = true
) {
    if (!std::isfinite(v)) {
        return "0";
    }
    const int dec = std::clamp(maxDecimals, 0, 12);
    if (v == 0.0) {
        v = 0.0; // Eliminate negative zero before formatting
    }

    char buf[128];
    auto res = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::fixed, dec);
    if (res.ec != std::errc{}) {
        res = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::general, std::max(1, dec));
        if (res.ec != std::errc{}) {
            return "0";
        }
    }

    std::string out(buf, static_cast<size_t>(res.ptr - buf));
    if (trimTrailingZeros && out.find('.') != std::string::npos &&
        out.find('e') == std::string::npos && out.find('E') == std::string::npos) {
        while (!out.empty() && out.back() == '0') {
            out.pop_back();
        }
        if (!out.empty() && out.back() == '.') {
            out.pop_back();
        }
    }

    // Normalize "-0" / "-0.00" to "0" / "0.00"
    if (out.size() >= 2 && out.front() == '-') {
        bool allZero = true;
        for (size_t i = 1; i < out.size(); ++i) {
            if (out[i] != '0' && out[i] != '.') {
                allZero = false;
                break;
            }
        }
        if (allZero) {
            out.erase(out.begin());
        }
    }
    return out;
}

[[nodiscard]] inline std::string formatDoubleGeneralInvariant(double v, int significantDigits = 6) {
    if (!std::isfinite(v)) {
        return "0";
    }
    if (v == 0.0) {
        v = 0.0;
    }
    const int sig = std::clamp(significantDigits, 1, 15);
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::general, sig);
    if (res.ec != std::errc{}) {
        return "0";
    }
    return std::string(buf, static_cast<size_t>(res.ptr - buf));
}

[[nodiscard]] inline std::filesystem::path pathFromUtf8(std::string_view utf8) {
    std::u8string u8;
    u8.reserve(utf8.size());
    for (const char c : utf8) {
        u8.push_back(static_cast<char8_t>(static_cast<unsigned char>(c)));
    }
    return std::filesystem::path(std::move(u8));
}

} // namespace aegicut::core

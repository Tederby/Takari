#include "core/AssColor.hpp"

#include <charconv>
#include <cstdio>

namespace aegicut::core {

namespace {

std::string_view trimColor(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
    return s;
}

} // namespace

std::optional<AssColor> AssColor::parse(std::string_view text) noexcept {
    text = trimColor(text);
    if (text.empty()) {
        return std::nullopt;
    }

    uint32_t value = 0;
    bool isHex = false;

    if (text.size() >= 2 && text[0] == '&' && (text[1] == 'H' || text[1] == 'h')) {
        text.remove_prefix(2);
        isHex = true;
    } else if (text.size() >= 1 && (text[0] == 'H' || text[0] == 'h')) {
        text.remove_prefix(1);
        isHex = true;
    }

    if (isHex) {
        if (!text.empty() && text.back() == '&') {
            text.remove_suffix(1);
        }
        if (text.empty() || text.size() > 8) {
            return std::nullopt;
        }
        const auto* begin = text.data();
        const auto* end = text.data() + text.size();
        auto res = std::from_chars(begin, end, value, 16);
        if (res.ec != std::errc{} || res.ptr != end) {
            return std::nullopt;
        }
    } else {
        int64_t signedVal = 0;
        const auto* begin = text.data();
        const auto* end = text.data() + text.size();
        auto res = std::from_chars(begin, end, signedVal, 10);
        if (res.ec != std::errc{} || res.ptr != end) {
            return std::nullopt;
        }
        value = static_cast<uint32_t>(signedVal);
    }

    AssColor color;
    color.r = static_cast<uint8_t>(value & 0xFFu);
    color.g = static_cast<uint8_t>((value >> 8u) & 0xFFu);
    color.b = static_cast<uint8_t>((value >> 16u) & 0xFFu);
    color.a = static_cast<uint8_t>((value >> 24u) & 0xFFu);
    return color;
}

std::string AssColor::toAssStyleString() const {
    char buf[16];
    const int len = std::snprintf(buf, sizeof(buf), "&H%02X%02X%02X%02X", a, b, g, r);
    return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
}

std::string AssColor::toAssOverrideColor() const {
    char buf[16];
    const int len = std::snprintf(buf, sizeof(buf), "&H%02X%02X%02X&", b, g, r);
    return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
}

std::string AssColor::toAssOverrideAlpha() const {
    char buf[12];
    const int len = std::snprintf(buf, sizeof(buf), "&H%02X&", a);
    return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
}

std::string AssColor::toCssHexRgb() const {
    char buf[12];
    const int len = std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
}

} // namespace aegicut::core

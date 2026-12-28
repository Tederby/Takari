#include "core/AssTime.hpp"

#include <charconv>
#include <cstdio>

namespace aegicut::core {

namespace {

std::string_view trimView(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
    return s;
}

bool parseUInt(std::string_view sv, int64_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    int64_t val = 0;
    const auto* begin = sv.data();
    const auto* end = sv.data() + sv.size();
    auto res = std::from_chars(begin, end, val);
    if (res.ec != std::errc{} || res.ptr != end || val < 0) {
        return false;
    }
    out = val;
    return true;
}

} // namespace

std::optional<AssTime> AssTime::parse(std::string_view text) noexcept {
    text = trimView(text);
    const auto c1 = text.find(':');
    if (c1 == std::string_view::npos) {
        return std::nullopt;
    }
    const auto c2 = text.find(':', c1 + 1);
    if (c2 == std::string_view::npos) {
        return std::nullopt;
    }
    const auto dot = text.find('.', c2 + 1);
    if (dot == std::string_view::npos) {
        return std::nullopt;
    }

    int64_t hours = 0;
    int64_t minutes = 0;
    int64_t seconds = 0;
    int64_t frac = 0;

    if (!parseUInt(text.substr(0, c1), hours) ||
        !parseUInt(text.substr(c1 + 1, c2 - c1 - 1), minutes) ||
        !parseUInt(text.substr(c2 + 1, dot - c2 - 1), seconds)) {
        return std::nullopt;
    }

    const auto fracStr = text.substr(dot + 1);
    if (!parseUInt(fracStr, frac)) {
        return std::nullopt;
    }

    int64_t msFrac = 0;
    if (fracStr.size() == 1) {
        msFrac = frac * 100;
    } else if (fracStr.size() == 2) {
        msFrac = frac * 10;
    } else if (fracStr.size() == 3) {
        msFrac = frac;
    } else {
        // Truncate beyond milliseconds
        int64_t div = 1;
        for (size_t i = 3; i < fracStr.size(); ++i) {
            div *= 10;
        }
        msFrac = frac / div;
    }

    const int64_t totalMs = ((hours * 60 + minutes) * 60 + seconds) * 1000 + msFrac;
    return AssTime(totalMs);
}

std::string AssTime::toString() const {
    const int64_t csTotal = (m_ms + 5) / 10;
    const int64_t cs = csTotal % 100;
    const int64_t secTotal = csTotal / 100;
    const int64_t sec = secTotal % 60;
    const int64_t minTotal = secTotal / 60;
    const int64_t min = minTotal % 60;
    const int64_t hrs = minTotal / 60;

    char buf[32];
    const int len = std::snprintf(
        buf,
        sizeof(buf),
        "%lld:%02lld:%02lld.%02lld",
        static_cast<long long>(hrs),
        static_cast<long long>(min),
        static_cast<long long>(sec),
        static_cast<long long>(cs)
    );
    return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
}

} // namespace aegicut::core

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace aegicut::core {

class AssTime {
public:
    constexpr AssTime() noexcept = default;
    constexpr explicit AssTime(int64_t ms) noexcept : m_ms(ms < 0 ? 0 : ms) {}

    [[nodiscard]] constexpr int64_t milliseconds() const noexcept { return m_ms; }
    [[nodiscard]] constexpr double seconds() const noexcept { return static_cast<double>(m_ms) / 1000.0; }

    [[nodiscard]] static std::optional<AssTime> parse(std::string_view text) noexcept;
    // Flexible user-input parser accepting H:MM:SS.cc, H:MM:SS, MM:SS.cc, MM:SS, SS.cc, or SS.
    [[nodiscard]] static std::optional<AssTime> parseFlexible(std::string_view text) noexcept;
    [[nodiscard]] std::string toString() const;

    [[nodiscard]] constexpr int64_t durationTo(AssTime end) const noexcept {
        return end.m_ms > m_ms ? (end.m_ms - m_ms) : 0;
    }

    constexpr bool operator==(const AssTime& o) const noexcept { return m_ms == o.m_ms; }
    constexpr bool operator!=(const AssTime& o) const noexcept { return m_ms != o.m_ms; }
    constexpr bool operator<(const AssTime& o) const noexcept { return m_ms < o.m_ms; }
    constexpr bool operator<=(const AssTime& o) const noexcept { return m_ms <= o.m_ms; }
    constexpr bool operator>(const AssTime& o) const noexcept { return m_ms > o.m_ms; }
    constexpr bool operator>=(const AssTime& o) const noexcept { return m_ms >= o.m_ms; }

    constexpr AssTime operator+(int64_t deltaMs) const noexcept {
        return AssTime(m_ms + deltaMs);
    }

    constexpr AssTime operator-(int64_t deltaMs) const noexcept {
        return AssTime(m_ms > deltaMs ? (m_ms - deltaMs) : 0);
    }

private:
    int64_t m_ms{0};
};

} // namespace aegicut::core

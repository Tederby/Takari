#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace aegicut::core {

// ASS color convention: alpha 0x00 = opaque, 0xFF = fully transparent.
struct AssColor {
    uint8_t r{255};
    uint8_t g{255};
    uint8_t b{255};
    uint8_t a{0};

    constexpr bool operator==(const AssColor&) const noexcept = default;

    [[nodiscard]] static std::optional<AssColor> parse(std::string_view text) noexcept;
    [[nodiscard]] std::string toAssStyleString() const;      // &HAABBGGRR
    [[nodiscard]] std::string toAssOverrideColor() const;    // &HBBGGRR&
    [[nodiscard]] std::string toAssOverrideAlpha() const;    // &HAA&
    [[nodiscard]] std::string toCssHexRgb() const;           // #RRGGBB
};

} // namespace aegicut::core

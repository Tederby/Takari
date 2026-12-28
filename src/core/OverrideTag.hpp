#pragma once

#include "core/AssColor.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aegicut::core {

struct OverrideTag {
    bool isComment{false};   // Free comment text inside {...} before any backslash
    std::string name;        // Tag name without leading '\' (e.g. "pos", "fn", "1c", "fscx")
    std::string value;       // Parameter portion (e.g. "(960,540)", "Arial", "&H00FF00&")
    std::string raw;         // Exact original token (e.g. "\pos(960,540)") for lossless round-trip

    [[nodiscard]] std::string serialize() const;
};

struct TextSegment {
    bool isOverrideBlock{false};
    std::string text;                  // Used when isOverrideBlock == false
    std::vector<OverrideTag> tags;     // Used when isOverrideBlock == true
    std::string rawBlock;              // Original {...} block when unmodified
    bool dirty{false};

    [[nodiscard]] std::string serialize() const;
};

class AssRichText {
public:
    [[nodiscard]] static AssRichText parse(std::string_view rawText);
    [[nodiscard]] std::string serialize() const;
    [[nodiscard]] std::string plainText() const;
    [[nodiscard]] bool hasUnclosedBraces() const noexcept { return m_hasUnclosedBraces; }

    [[nodiscard]] const std::vector<TextSegment>& segments() const noexcept { return m_segments; }

    // Generic override tag operations (operates on first override block, creating one if needed)
    [[nodiscard]] std::optional<std::string> findTagValue(std::string_view tagName) const;
    void setTag(std::string_view tagName, std::string_view value);
    bool removeTag(std::string_view tagName);

    // Typed helpers for Effect Controls / Inspector synchronization
    [[nodiscard]] std::optional<std::pair<double, double>> pos() const;
    void setPos(double x, double y);
    void clearPos();

    [[nodiscard]] std::optional<double> scaleX() const;
    [[nodiscard]] std::optional<double> scaleY() const;
    void setScaleX(double sx);
    void setScaleY(double sy);

    [[nodiscard]] std::optional<double> rotationZ() const;
    void setRotationZ(double degrees);
    [[nodiscard]] std::optional<double> rotationX() const;
    [[nodiscard]] std::optional<double> rotationY() const;
    void setRotationX(double degrees);
    void setRotationY(double degrees);

    [[nodiscard]] std::optional<int> alignment() const;
    void setAlignment(int an);

    [[nodiscard]] std::optional<std::string> fontName() const;
    void setFontName(std::string_view name);
    void clearFontName();

    [[nodiscard]] std::optional<double> fontSize() const;
    void setFontSize(double fs);

    [[nodiscard]] std::optional<bool> bold() const;
    void setBold(bool enabled);
    [[nodiscard]] std::optional<bool> italic() const;
    void setItalic(bool enabled);
    [[nodiscard]] std::optional<bool> underline() const;
    void setUnderline(bool enabled);
    [[nodiscard]] std::optional<bool> strikeout() const;
    void setStrikeout(bool enabled);

    [[nodiscard]] std::optional<double> spacing() const;
    void setSpacing(double px);

    [[nodiscard]] std::optional<double> border() const;
    void setBorder(double bord);

    [[nodiscard]] std::optional<double> shadow() const;
    void setShadow(double shad);

    [[nodiscard]] std::optional<double> blur() const;
    void setBlur(double amount);

    [[nodiscard]] std::optional<std::pair<int, int>> fade() const;
    void setFade(int fadeInMs, int fadeOutMs);
    void clearFade();

    [[nodiscard]] std::optional<AssColor> primaryColor() const;
    void setPrimaryColor(const AssColor& color);
    [[nodiscard]] std::optional<AssColor> secondaryColor() const;
    void setSecondaryColor(const AssColor& color);
    [[nodiscard]] std::optional<AssColor> outlineColor() const;
    void setOutlineColor(const AssColor& color);
    [[nodiscard]] std::optional<AssColor> shadowColor() const;
    void setShadowColor(const AssColor& color);

    // Overall opacity alpha (0 = fully opaque / 100% opacity, 255 = fully transparent / 0% opacity)
    [[nodiscard]] std::optional<uint8_t> overallAlpha() const;
    void setOverallAlpha(uint8_t alpha);

    // Clears leading non-karaoke override tags while preserving karaoke tags (\k/\kf/\ko/\kt) and comments.
    bool clearLeadingStyleOverrides();

private:
    TextSegment& ensureLeadingOverrideBlock();
    std::vector<TextSegment> m_segments;
    bool m_hasUnclosedBraces{false};
};

} // namespace aegicut::core

#pragma once

#include "core/AssColor.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aegicut::core {

struct AssMove {
    double x1{0.0};
    double y1{0.0};
    double x2{0.0};
    double y2{0.0};
    std::optional<int> t1;
    std::optional<int> t2;
};

struct AssRectClip {
    double x1{0.0};
    double y1{0.0};
    double x2{0.0};
    double y2{0.0};
    bool inverse{false};
};

// Computes exact ASS default text anchor point in PlayRes coordinates when neither \pos nor \move is set.
[[nodiscard]] std::pair<double, double> defaultAnchorPosition(
    int alignment,
    int playResX,
    int playResY,
    int marginL = 10,
    int marginR = 10,
    int marginV = 10
) noexcept;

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

    // Generic override tag operations (operates across all contiguous leading {...} blocks)
    [[nodiscard]] size_t leadingOverrideBlockCount() const noexcept;
    [[nodiscard]] std::optional<std::string> findTagValue(std::string_view tagName) const;
    [[nodiscard]] std::vector<std::string> findAllTagValues(std::string_view tagName) const;
    void setTag(std::string_view tagName, std::string_view value);
    void appendTag(std::string_view tagName, std::string_view value);
    bool removeTag(std::string_view tagName);

    // Selectively transforms or removes matching tags across all contiguous leading {...} blocks.
    // Callback receives `std::string_view currentValue`:
    //  - return std::nullopt to erase the tag
    //  - return a string equal to currentValue to leave the tag untouched (lossless)
    //  - return a different string to update the tag's value in place
    template <typename Fn>
    bool transformLeadingTags(std::string_view tagName, Fn&& fn) {
        const size_t leadCount = leadingOverrideBlockCount();
        bool changed = false;
        for (size_t s = 0; s < leadCount; ++s) {
            auto& block = m_segments[s];
            bool blockChanged = false;
            for (auto it = block.tags.begin(); it != block.tags.end();) {
                if (!it->isComment && it->name == tagName) {
                    const std::optional<std::string> nextVal = fn(std::string_view(it->value));
                    if (!nextVal.has_value()) {
                        it = block.tags.erase(it);
                        blockChanged = true;
                        continue;
                    }
                    if (*nextVal != it->value) {
                        it->value = *nextVal;
                        it->raw.clear();
                        blockChanged = true;
                    }
                }
                ++it;
            }
            if (blockChanged) {
                block.dirty = true;
                changed = true;
            }
        }
        if (changed) {
            eraseEmptyLeadingBlocks(leadCount);
        }
        return changed;
    }

    // Inline ASS comment metadata inside leading {...} block (ignored by libass, preserved losslessly)
    [[nodiscard]] std::optional<std::string> findCommentMetadata(std::string_view prefix) const;
    void setCommentMetadata(std::string_view prefix, std::string_view payload);
    bool removeCommentMetadata(std::string_view prefix);

    // Typed helpers for Effect Controls / Inspector synchronization
    [[nodiscard]] std::optional<std::pair<double, double>> pos() const;
    void setPos(double x, double y);
    void clearPos();

    [[nodiscard]] std::optional<AssMove> move() const;
    void setMove(const AssMove& m);
    void clearMove();

    [[nodiscard]] std::optional<std::pair<double, double>> origin() const;
    void setOrigin(double x, double y);
    void clearOrigin();

    [[nodiscard]] std::optional<AssRectClip> rectClip() const;
    void setRectClip(double x1, double y1, double x2, double y2, bool inverse = false);
    void clearRectClip();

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
    TextSegment& ensureLastLeadingOverrideBlock();
    void eraseEmptyLeadingBlocks(size_t maxCheckCount);
    std::vector<TextSegment> m_segments;
    bool m_hasUnclosedBraces{false};
};

} // namespace aegicut::core

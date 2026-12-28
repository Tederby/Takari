#pragma once

#include "core/AssColor.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

struct AssStyle {
    std::string name{"Default"};
    std::string fontName{"Arial"};
    double fontSize{48.0};
    AssColor primaryColor{255, 255, 255, 0};
    AssColor secondaryColor{255, 0, 0, 0};
    AssColor outlineColor{0, 0, 0, 0};
    AssColor backColor{0, 0, 0, 0};
    bool bold{false};
    bool italic{false};
    bool underline{false};
    bool strikeOut{false};
    double scaleX{100.0};
    double scaleY{100.0};
    double spacing{0.0};
    double angle{0.0};
    int borderStyle{1};
    double outline{2.0};
    double shadow{2.0};
    int alignment{2};
    int marginL{10};
    int marginR{10};
    int marginV{10};
    int alphaLevel{0}; // SSA v4 only
    int encoding{1};

    // Lossless preservation
    std::string rawLine;
    bool dirty{true};

    [[nodiscard]] static std::vector<std::string> defaultV4PlusFormat();
    [[nodiscard]] static AssStyle parseLine(
        std::string_view fullLine,
        const std::vector<std::string>& formatFields,
        bool isV4Plus
    );
    [[nodiscard]] std::string serialize(
        const std::vector<std::string>& formatFields,
        bool isV4Plus
    ) const;
};

} // namespace aegicut::core

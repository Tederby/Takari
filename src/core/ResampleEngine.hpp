#pragma once

#include "core/AssColor.hpp"
#include "core/AssDocument.hpp"

#include <cstddef>

namespace aegicut::core {

enum class BorderHandlingMode {
    Stretch = 0,
    AddBorders,
    RemoveBorders
};

enum class YCbCrMatrix {
    None = 0,
    Tv601,
    Tv709,
    Pc601,
    Pc709
};

struct ResampleOptions {
    int targetWidth{1920};
    int targetHeight{1080};
    bool resampleStyles{true};
    bool resampleEvents{true};
    bool setScaledBorderAndShadow{true};
    BorderHandlingMode borderMode{BorderHandlingMode::Stretch};
    YCbCrMatrix sourceMatrix{YCbCrMatrix::None};
    YCbCrMatrix targetMatrix{YCbCrMatrix::None};
};

struct ResampleResult {
    bool changed{false};
    int sourceWidth{0};
    int sourceHeight{0};
    size_t stylesResampled{0};
    size_t eventsResampled{0};
};

// Converts an ASS color between YCbCr matrices (e.g. TV.601 <-> TV.709, PC.601 <-> PC.709).
[[nodiscard]] AssColor convertColorMatrix(
    const AssColor& color,
    YCbCrMatrix sourceMatrix,
    YCbCrMatrix targetMatrix
) noexcept;

// Resamples PlayResX/PlayResY, YCbCr Matrix, style font sizes/margins/borders/shadows/colors,
// event \pos/\move/\org/rect & vector \clip coordinates, recursive \t(...) transforms,
// and \p1/\pN vector drawing path coordinates.
[[nodiscard]] ResampleResult resampleDocumentResolution(
    AssDocument& doc,
    const ResampleOptions& options
);

} // namespace aegicut::core

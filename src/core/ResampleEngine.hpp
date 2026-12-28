#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>

namespace aegicut::core {

struct ResampleOptions {
    int targetWidth{1920};
    int targetHeight{1080};
    bool resampleStyles{true};
    bool resampleEvents{true};
    bool setScaledBorderAndShadow{true};
};

struct ResampleResult {
    bool changed{false};
    int sourceWidth{0};
    int sourceHeight{0};
    size_t stylesResampled{0};
    size_t eventsResampled{0};
};

// Resamples PlayResX/PlayResY, style font sizes/margins/borders/shadows, and event
// \pos/\move/\org/rect \clip coordinates proportionally (matching Aegisub's Resample Resolution).
[[nodiscard]] ResampleResult resampleDocumentResolution(
    AssDocument& doc,
    const ResampleOptions& options
);

} // namespace aegicut::core

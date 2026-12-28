#pragma once

#include "core/AssDocument.hpp"
#include "core/FrameTimeIndex.hpp"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace aegicut::core {

enum class ShiftTarget {
    Both,
    StartOnly,
    EndOnly
};

enum class ShiftScope {
    AllRows,
    SelectedRows,
    SelectionOnward
};

struct ShiftTimesOptions {
    int64_t deltaMs{0};
    int frameDelta{0};
    bool byFrames{false};
    ShiftTarget target{ShiftTarget::Both};
    ShiftScope scope{ShiftScope::AllRows};
    std::vector<size_t> selectedRows;
};

struct TimingPostProcessOptions {
    // Stage 1: Lead-In / Lead-Out (extended without overlapping previous/next dialogue on same layer)
    bool enableLeadIn{true};
    int64_t leadInMs{80};
    bool enableLeadOut{true};
    int64_t leadOutMs{120};

    // Stage 2: Close short gaps between adjacent lines on the same layer
    bool enableAdjacentBias{true};
    int64_t adjacentThresholdMs{300};
    double adjacentBias{0.8}; // 0.0 = extend next start back, 1.0 = extend prev end forward (0.8 Aegisub default)

    // Stage 3: Keyframe snapping (4 independent Aegisub thresholds)
    bool enableKeyframeSnap{true};
    int64_t kfStartsBeforeMs{150};
    int64_t kfStartsAfterMs{150};
    int64_t kfEndsBeforeMs{250};
    int64_t kfEndsAfterMs{200};

    // Scope & filters
    bool selectedOnly{false};
    std::vector<size_t> selectedRows;
    std::set<std::string> styleFilter; // Empty = all styles
    bool skipComments{true};
};

struct TimingProcessResult {
    size_t modifiedLines{0};
    size_t leadInApplied{0};
    size_t leadOutApplied{0};
    size_t gapsClosed{0};
    size_t keyframesSnapped{0};
};

[[nodiscard]] TimingProcessResult applyShiftTimes(
    AssDocument& doc,
    const ShiftTimesOptions& options,
    const FrameTimeIndex* frameIndex = nullptr
);

// Aegisub-compatible 3-stage Timing Post-Processor:
//   1) Lead-in / Lead-out (overlap-safe on same layer)
//   2) Make adjacent lines continuous (with bias)
//   3) Snap start/end boundaries to video keyframes (4 thresholds)
[[nodiscard]] TimingProcessResult applyTimingPostProcess(
    AssDocument& doc,
    const TimingPostProcessOptions& options,
    const std::vector<int64_t>& keyframeTimesMs
);

} // namespace aegicut::core

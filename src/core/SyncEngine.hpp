#pragma once

#include "core/AssDocument.hpp"
#include "core/FrameTimeIndex.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace aegicut::core {

struct SyncAnchor {
    int64_t origMs{0};
    int64_t targetMs{0};
};

struct BridgeGapsOptions {
    int64_t maxGapMs{500};
    int64_t minGapMs{0};
    double percentSplit{50.0}; // 0 = pull next start back, 100 = extend prev end forward
    std::vector<size_t> selectedRows; // empty = all events
};

struct DurationEnforceOptions {
    int64_t minDurationMs{700};
    int64_t maxDurationMs{7000};
    int64_t minGapMs{0};
    std::vector<size_t> selectedRows; // empty = all events
};

struct SyncResult {
    bool changed{false};
    size_t modifiedLines{0};
};

// 2-Point Visual Sync: linearly remaps timestamps so origStartMs -> targetStartMs
// and origEndMs -> targetEndMs (t' = a*t + b).
[[nodiscard]] SyncResult applyTwoPointSync(
    AssDocument& doc,
    const SyncAnchor& startAnchor,
    const SyncAnchor& endAnchor,
    const std::vector<size_t>& selectedRows = {}
);

// Multi-Point Piecewise Point Sync: piecewise-linearly interpolates timestamps
// between N >= 2 sorted anchor pairs and extrapolates outside bounds.
[[nodiscard]] SyncResult applyMultiPointSync(
    AssDocument& doc,
    std::vector<SyncAnchor> anchors,
    const std::vector<size_t>& selectedRows = {}
);

// Bridges gaps <= maxGapMs between consecutive same-layer Dialogue events
// according to percentSplit (0..100) while preserving at least minGapMs.
[[nodiscard]] SyncResult bridgeGaps(
    AssDocument& doc,
    const BridgeGapsOptions& options
);

// Enforces minDurationMs, maxDurationMs, and minGapMs between consecutive
// same-layer Dialogue events without introducing overlaps.
[[nodiscard]] SyncResult enforceDurationAndMinGap(
    AssDocument& doc,
    const DurationEnforceOptions& options
);

// Snaps event start/end timestamps to exact frame boundaries using FrameTimeIndex.
[[nodiscard]] SyncResult snapEventsToFrames(
    AssDocument& doc,
    const FrameTimeIndex& frameIndex,
    const std::vector<size_t>& selectedRows = {}
);

// Scales timestamps by oldFps / newFps around optional anchorMs.
[[nodiscard]] SyncResult changeDocumentFps(
    AssDocument& doc,
    double oldFps,
    double newFps,
    int64_t anchorMs = 0,
    const std::vector<size_t>& selectedRows = {}
);

// Scales timestamps by speedPercent / 100.0 around optional anchorMs.
[[nodiscard]] SyncResult scaleDocumentSpeed(
    AssDocument& doc,
    double speedPercent,
    int64_t anchorMs = 0,
    const std::vector<size_t>& selectedRows = {}
);

} // namespace aegicut::core

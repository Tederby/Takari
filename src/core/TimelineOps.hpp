#pragma once

#include "core/AssDocument.hpp"
#include "core/AssTime.hpp"

#include <cstddef>
#include <set>
#include <string_view>
#include <vector>

namespace aegicut::core {

struct TimelineOpResult {
    bool changed{false};
    size_t activeRow{0};
    std::vector<size_t> affectedRows;
};

// Premiere Pro Ctrl+K (Add Edit) / Razor Tool (C):
// Splits the event at `row` into two contiguous clips [start..splitTime] and [splitTime..end].
[[nodiscard]] TimelineOpResult splitEventAtTime(
    AssDocument& doc,
    size_t row,
    AssTime splitTime,
    bool duplicateText = true
);

// Premiere Pro Q / `[` (Trim Start & Cut Previous Overlap):
// Moves event[row].start to `playhead`. If `cutPreviousOverlap` is true, any earlier event
// on the same layer that extends past `playhead` (start < playhead < end) is trimmed so its
// end equals `playhead`.
[[nodiscard]] TimelineOpResult trimStartToTime(
    AssDocument& doc,
    size_t row,
    AssTime playhead,
    bool cutPreviousOverlap = true
);

// Premiere Pro W / `]` (Trim End / Cut & Discard Right Tail):
// Cuts event[row].end to `playhead` and discards everything to the right.
[[nodiscard]] TimelineOpResult trimEndToTime(
    AssDocument& doc,
    size_t row,
    AssTime playhead
);

// Splits a single stretched event at `row` using a list of timeline markers (M).
// Markers outside (start, end) are ignored; valid markers are sorted and deduplicated.
[[nodiscard]] TimelineOpResult splitEventAtMarkers(
    AssDocument& doc,
    size_t row,
    const std::vector<AssTime>& markerTimes,
    bool duplicateText = true
);

// Premiere Pro Ctrl+Shift+K (Add Edit to All Tracks):
// Splits every event across all layers that strictly spans `splitTime`.
[[nodiscard]] TimelineOpResult splitAllEventsAtTime(
    AssDocument& doc,
    AssTime splitTime,
    bool duplicateText = true
);

// Premiere Pro Alt+Left/Right (Nudge Clip):
// Shifts event[row] start and end by `deltaMs` while preserving clip duration and clamping >= 0.
[[nodiscard]] TimelineOpResult nudgeEventByMs(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs
);

// Premiere Pro Alt+Up/Down & Vertical Lane Drag:
// Changes event[row].layer by `deltaLayer`, clamping at >= 0.
[[nodiscard]] TimelineOpResult changeEventLayer(
    AssDocument& doc,
    size_t row,
    int deltaLayer
);

// Premiere Pro Rolling Edit (N) / Aegisub Ctrl+Drag shared boundary:
// Moves leftRow.end and rightRow.start together to `newBoundary` while keeping both >= 10ms.
[[nodiscard]] TimelineOpResult rollingEditBoundary(
    AssDocument& doc,
    size_t leftRow,
    size_t rightRow,
    AssTime newBoundary
);

// Premiere Pro Ripple Edit (B):
// - When `editStart` is true: adjusts `row.start` to `newEdgeTime` (keeping `row.end` anchored)
//   and shifts all upstream clips (`ev.end <= origStart`) on the same layer (or all unlocked layers
//   if `rippleAllUnlockedLayers` is true) by the exact start delta.
// - When `editStart` is false: adjusts `row.end` to `newEdgeTime` (keeping `row.start` anchored)
//   and shifts all downstream clips (`ev.start >= origEnd`) by the exact end delta.
[[nodiscard]] TimelineOpResult rippleEditEdge(
    AssDocument& doc,
    size_t row,
    bool editStart,
    AssTime newEdgeTime,
    const std::set<int>& lockedLayers = {},
    bool rippleAllUnlockedLayers = false
);

// Rate Stretch (R / Alt+Edge Drag):
// Resizes event[row] to [newStart..newEnd] (clamped to >= 10ms) and, when the event contains
// timed karaoke tags, proportionally scales every syllable duration via scaleKaraokeSyllablesToDuration().
[[nodiscard]] TimelineOpResult rateStretchEvent(
    AssDocument& doc,
    size_t row,
    AssTime newStart,
    AssTime newEnd
);

// Premiere Pro Slide Tool (U):
// Slides `row` by `deltaMs` while trimming the immediately preceding clip's end and
// immediately following clip's start on the same layer to compensate (clamped to >= 10ms).
[[nodiscard]] TimelineOpResult slideEvent(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs,
    const std::set<int>& lockedLayers = {}
);

// Premiere Pro Shift+Delete (Explicit Opt-In Ripple Delete):
// Removes `rows` and shifts downstream clips on the same layer(s) earlier by the removed span.
[[nodiscard]] TimelineOpResult rippleDeleteEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows
);

// Joins 2+ selected events into a single event spanning [minStart..maxEnd], concatenating text with `separator`
// (default "\\N" for multi-line dialogue, or " " for single-line merge). Preserves metadata from the first row.
[[nodiscard]] TimelineOpResult joinEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows,
    std::string_view separator = "\\N"
);

// Stably sorts all events in `doc` chronologically by Start time (then End time, preserving original order on ties).
[[nodiscard]] TimelineOpResult sortEventsByStart(AssDocument& doc);

// Greedy interval-partitioning sub-lane layout for overlapping clips on the same ASS Layer.
struct OverlapLaneLayout {
    struct VisualLane {
        int assLayer{0};
        int subLane{0};
        int totalSubLanes{1};
    };

    std::vector<int> layers;             // Sorted distinct ASS layers (always includes at least 0 and 1)
    std::vector<VisualLane> visualLanes; // Flattened top-to-bottom lanes (S1a, S1b, S2, ...)
    std::vector<int> rowVisualLane;      // Per-event index into `visualLanes`
    std::vector<bool> rowHasOverlap;     // Per-event flag: overlaps another clip on the same layer
};

[[nodiscard]] OverlapLaneLayout computeOverlapSubLanes(const AssDocument& doc);

// Behavior when dragging/moving a subtitle clip so it collides/overlaps another clip on the same layer:
// - MoveToOtherTrack: moves the colliding moved clip onto the lowest free unlocked layer (non-destructive).
// - OverwriteTrim: trims/splits/eats any non-moved clips on the same unlocked layer that overlap the moved clip (Premiere Pro overwrite).
enum class ClipCollisionMode {
    MoveToOtherTrack,
    OverwriteTrim
};

[[nodiscard]] TimelineOpResult resolveClipCollisions(
    AssDocument& doc,
    const std::vector<size_t>& movedRows,
    ClipCollisionMode mode,
    const std::set<int>& lockedLayers = {}
);

// Scene / shot-change snapping modes for subtitle edges and playhead alignment.
enum class SceneSnapMode {
    DragMagnet,           // Snap to nearest scene cut within thresholdMs
    DirectionalPrevNext,  // Snap strictly to previous (<=) or next (>=) cut within thresholdMs
    NearestCutWithMinGap  // Snap to nearest cut within thresholdMs preserving minGapMs breathing room
};

[[nodiscard]] int64_t snapTimestampToSceneCut(
    int64_t rawMs,
    const std::vector<int64_t>& sceneChangeTimesMs,
    SceneSnapMode mode = SceneSnapMode::DragMagnet,
    int64_t thresholdMs = 120,
    int64_t minGapMs = 40,
    bool preferNext = false,
    int64_t* snappedCutOut = nullptr
) noexcept;

[[nodiscard]] TimelineOpResult snapEventEdgesToSceneCuts(
    AssDocument& doc,
    size_t row,
    const std::vector<int64_t>& sceneChangeTimesMs,
    SceneSnapMode mode = SceneSnapMode::DragMagnet,
    int64_t thresholdMs = 120,
    int64_t minGapMs = 40
);

// Premiere Pro Lift (`;`): removes selected clips leaving a gap (no ripple).
[[nodiscard]] TimelineOpResult liftEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows
);

// Premiere Pro Extract (`'`): removes selected clips and ripples subsequent same-layer clips left.
[[nodiscard]] TimelineOpResult extractEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows
);

// Premiere Pro Slip (Y): shifts internal karaoke \kt/syllable timing inside event[row] while
// keeping [start..end] anchored. If the event has no karaoke tags, shifts the clip window by deltaMs.
[[nodiscard]] TimelineOpResult slipEventKaraokeOrContent(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs
);

[[nodiscard]] TimelineOpResult slipEventTiming(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs
);

} // namespace aegicut::core

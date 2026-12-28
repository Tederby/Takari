#include "core/TimelineOps.hpp"

#include <algorithm>

namespace aegicut::core {

namespace {

constexpr int64_t kMinClipDurationMs = 10; // 1 centisecond (ASS minimum resolution)

} // namespace

TimelineOpResult splitEventAtTime(
    AssDocument& doc,
    size_t row,
    AssTime splitTime,
    bool duplicateText
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    if (splitTime.milliseconds() <= orig.start.milliseconds() + kMinClipDurationMs ||
        splitTime.milliseconds() >= orig.end.milliseconds() - kMinClipDurationMs) {
        return res;
    }

    AssEvent left = orig;
    left.end = splitTime;
    doc.setEvent(row, std::move(left));

    AssEvent right = orig;
    right.start = splitTime;
    right.end = orig.end;
    if (!duplicateText) {
        right.text.clear();
    }
    doc.insertEvent(row + 1, std::move(right));

    res.changed = true;
    res.activeRow = row + 1;
    res.affectedRows = {row, row + 1};
    return res;
}

TimelineOpResult trimStartToTime(
    AssDocument& doc,
    size_t row,
    AssTime playhead,
    bool cutPreviousOverlap
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    bool anyChanged = false;

    if (playhead.milliseconds() + kMinClipDurationMs <= orig.end.milliseconds() &&
        playhead != orig.start) {
        AssEvent updated = orig;
        updated.start = playhead;
        doc.setEvent(row, std::move(updated));
        res.affectedRows.push_back(row);
        anyChanged = true;
    }

    if (cutPreviousOverlap) {
        const int targetLayer = orig.layer;
        for (size_t i = 0; i < row; ++i) {
            const AssEvent prev = doc.eventAt(i);
            if (prev.layer != targetLayer) {
                continue;
            }
            if (prev.start.milliseconds() + kMinClipDurationMs <= playhead.milliseconds() &&
                prev.end.milliseconds() > playhead.milliseconds()) {
                AssEvent trimmedPrev = prev;
                trimmedPrev.end = playhead;
                doc.setEvent(i, std::move(trimmedPrev));
                res.affectedRows.push_back(i);
                anyChanged = true;
            }
        }
    }

    res.changed = anyChanged;
    res.activeRow = row;
    return res;
}

TimelineOpResult trimEndToTime(
    AssDocument& doc,
    size_t row,
    AssTime playhead
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    if (playhead.milliseconds() < orig.start.milliseconds() + kMinClipDurationMs ||
        playhead == orig.end) {
        return res;
    }

    AssEvent updated = orig;
    updated.end = playhead;
    doc.setEvent(row, std::move(updated));

    res.changed = true;
    res.activeRow = row;
    res.affectedRows = {row};
    return res;
}

TimelineOpResult splitEventAtMarkers(
    AssDocument& doc,
    size_t row,
    const std::vector<AssTime>& markerTimes,
    bool duplicateText
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount() || markerTimes.empty()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    std::vector<AssTime> valid;
    valid.reserve(markerTimes.size());
    for (const AssTime t : markerTimes) {
        if (t.milliseconds() > orig.start.milliseconds() + kMinClipDurationMs &&
            t.milliseconds() < orig.end.milliseconds() - kMinClipDurationMs) {
            valid.push_back(t);
        }
    }
    if (valid.empty()) {
        return res;
    }

    std::sort(valid.begin(), valid.end());
    std::vector<AssTime> dedup;
    for (const AssTime t : valid) {
        if (dedup.empty() || t.milliseconds() >= dedup.back().milliseconds() + kMinClipDurationMs) {
            dedup.push_back(t);
        }
    }
    if (dedup.empty()) {
        return res;
    }

    // Update first clip
    AssEvent first = orig;
    first.end = dedup.front();
    doc.setEvent(row, std::move(first));
    res.affectedRows.push_back(row);

    // Insert remaining segments
    for (size_t i = 0; i < dedup.size(); ++i) {
        AssEvent seg = orig;
        seg.start = dedup[i];
        seg.end = (i + 1 < dedup.size()) ? dedup[i + 1] : orig.end;
        if (!duplicateText) {
            seg.text.clear();
        }
        const size_t insertRow = row + 1 + i;
        doc.insertEvent(insertRow, std::move(seg));
        res.affectedRows.push_back(insertRow);
    }

    res.changed = true;
    res.activeRow = row + dedup.size();
    return res;
}

} // namespace aegicut::core

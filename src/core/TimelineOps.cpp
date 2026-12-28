#include "core/TimelineOps.hpp"

#include <algorithm>
#include <map>
#include <set>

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

TimelineOpResult splitAllEventsAtTime(
    AssDocument& doc,
    AssTime splitTime,
    bool duplicateText
) {
    TimelineOpResult res;
    if (doc.eventCount() == 0) {
        return res;
    }

    // Iterate backward so insertions do not shift yet-to-visit indices
    for (size_t i = doc.eventCount(); i-- > 0;) {
        const AssEvent orig = doc.eventAt(i);
        if (splitTime.milliseconds() <= orig.start.milliseconds() + kMinClipDurationMs ||
            splitTime.milliseconds() >= orig.end.milliseconds() - kMinClipDurationMs) {
            continue;
        }
        const auto single = splitEventAtTime(doc, i, splitTime, duplicateText);
        if (single.changed) {
            res.changed = true;
            res.activeRow = single.activeRow;
            res.affectedRows.push_back(i);
            res.affectedRows.push_back(i + 1);
        }
    }

    if (res.changed) {
        std::sort(res.affectedRows.begin(), res.affectedRows.end());
    }
    return res;
}

TimelineOpResult nudgeEventByMs(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount() || deltaMs == 0) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    const int64_t dur = std::max<int64_t>(0, orig.end.milliseconds() - orig.start.milliseconds());
    const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + deltaMs);
    const int64_t newEnd = newStart + dur;

    if (newStart == orig.start.milliseconds() && newEnd == orig.end.milliseconds()) {
        return res;
    }

    AssEvent updated = orig;
    updated.start = AssTime(newStart);
    updated.end = AssTime(newEnd);
    doc.setEvent(row, std::move(updated));

    res.changed = true;
    res.activeRow = row;
    res.affectedRows = {row};
    return res;
}

TimelineOpResult changeEventLayer(
    AssDocument& doc,
    size_t row,
    int deltaLayer
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount() || deltaLayer == 0) {
        return res;
    }
    const AssEvent orig = doc.eventAt(row);
    const int nextLayer = std::max(0, orig.layer + deltaLayer);
    if (nextLayer == orig.layer) {
        return res;
    }
    AssEvent updated = orig;
    updated.layer = nextLayer;
    doc.setEvent(row, std::move(updated));
    res.changed = true;
    res.activeRow = row;
    res.affectedRows = {row};
    return res;
}

TimelineOpResult rollingEditBoundary(
    AssDocument& doc,
    size_t leftRow,
    size_t rightRow,
    AssTime newBoundary
) {
    TimelineOpResult res;
    res.activeRow = leftRow;
    if (leftRow >= doc.eventCount() || rightRow >= doc.eventCount() || leftRow == rightRow) {
        return res;
    }
    const AssEvent leftOrig = doc.eventAt(leftRow);
    const AssEvent rightOrig = doc.eventAt(rightRow);
    const int64_t minMs = leftOrig.start.milliseconds() + kMinClipDurationMs;
    const int64_t maxMs = rightOrig.end.milliseconds() - kMinClipDurationMs;
    if (maxMs < minMs) {
        return res;
    }
    const int64_t clamped = std::clamp(newBoundary.milliseconds(), minMs, maxMs);
    if (clamped == leftOrig.end.milliseconds() && clamped == rightOrig.start.milliseconds()) {
        return res;
    }

    AssEvent leftUpdated = leftOrig;
    leftUpdated.end = AssTime(clamped);
    AssEvent rightUpdated = rightOrig;
    rightUpdated.start = AssTime(clamped);

    doc.setEvent(leftRow, std::move(leftUpdated));
    doc.setEvent(rightRow, std::move(rightUpdated));

    res.changed = true;
    res.activeRow = leftRow;
    res.affectedRows = {leftRow, rightRow};
    return res;
}

TimelineOpResult rippleDeleteEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows
) {
    TimelineOpResult res;
    if (rows.empty() || doc.eventCount() == 0) {
        return res;
    }

    std::set<size_t> toRemove;
    for (const size_t r : rows) {
        if (r < doc.eventCount()) {
            toRemove.insert(r);
        }
    }
    if (toRemove.empty()) {
        return res;
    }

    // Per-layer total removed duration & earliest removed start timestamp
    struct LayerRipple {
        int64_t earliestStartMs{0};
        int64_t totalRemovedMs{0};
        bool init{false};
    };
    std::map<int, LayerRipple> layerRipples;
    for (const size_t r : toRemove) {
        const auto& ev = doc.eventAt(r);
        auto& lr = layerRipples[ev.layer];
        if (!lr.init || ev.start.milliseconds() < lr.earliestStartMs) {
            lr.earliestStartMs = ev.start.milliseconds();
            lr.init = true;
        }
        lr.totalRemovedMs += std::max<int64_t>(0, ev.durationMs());
    }

    // Remove rows from back to front so indices stay valid
    for (auto it = toRemove.rbegin(); it != toRemove.rend(); ++it) {
        doc.removeEvent(*it);
    }

    // Shift downstream clips on affected layers earlier by the removed duration
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        const auto& ev = doc.eventAt(i);
        const auto lrIt = layerRipples.find(ev.layer);
        if (lrIt == layerRipples.end() || lrIt->second.totalRemovedMs <= 0) {
            continue;
        }
        if (ev.start.milliseconds() >= lrIt->second.earliestStartMs) {
            const int64_t dur = std::max<int64_t>(0, ev.durationMs());
            const int64_t newStart = std::max<int64_t>(0, ev.start.milliseconds() - lrIt->second.totalRemovedMs);
            AssEvent shifted = ev;
            shifted.start = AssTime(newStart);
            shifted.end = AssTime(newStart + dur);
            doc.setEvent(i, std::move(shifted));
            res.affectedRows.push_back(i);
        }
    }

    res.changed = true;
    const size_t firstRemoved = *toRemove.begin();
    res.activeRow = (doc.eventCount() > 0) ? std::min(firstRemoved, doc.eventCount() - 1) : 0;
    return res;
}

TimelineOpResult joinEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows,
    std::string_view separator
) {
    TimelineOpResult res;
    if (rows.size() < 2 || doc.eventCount() < 2) {
        return res;
    }

    std::set<size_t> uniqueRows;
    for (const size_t r : rows) {
        if (r < doc.eventCount()) {
            uniqueRows.insert(r);
        }
    }
    if (uniqueRows.size() < 2) {
        return res;
    }

    const size_t anchorRow = *uniqueRows.begin();
    AssEvent merged = doc.eventAt(anchorRow);
    int64_t minStartMs = merged.start.milliseconds();
    int64_t maxEndMs = merged.end.milliseconds();

    std::string combinedText;
    bool firstNonEmpty = true;
    for (const size_t r : uniqueRows) {
        const auto& ev = doc.eventAt(r);
        minStartMs = std::min(minStartMs, ev.start.milliseconds());
        maxEndMs = std::max(maxEndMs, ev.end.milliseconds());
        if (!ev.text.empty()) {
            if (!firstNonEmpty) {
                combinedText.append(separator);
            }
            combinedText.append(ev.text);
            firstNonEmpty = false;
        }
    }

    merged.start = AssTime(minStartMs);
    merged.end = AssTime(std::max(minStartMs, maxEndMs));
    merged.text = std::move(combinedText);
    doc.setEvent(anchorRow, std::move(merged));

    // Remove the remaining joined rows back-to-front
    for (auto it = uniqueRows.rbegin(); it != uniqueRows.rend(); ++it) {
        if (*it != anchorRow) {
            doc.removeEvent(*it);
        }
    }

    res.changed = true;
    res.activeRow = anchorRow;
    res.affectedRows = {anchorRow};
    return res;
}

TimelineOpResult sortEventsByStart(AssDocument& doc) {
    TimelineOpResult res;
    const size_t n = doc.eventCount();
    if (n < 2) {
        return res;
    }

    std::vector<size_t> order(n);
    for (size_t i = 0; i < n; ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const auto& ea = doc.eventAt(a);
        const auto& eb = doc.eventAt(b);
        if (ea.start != eb.start) {
            return ea.start < eb.start;
        }
        return ea.end < eb.end;
    });

    bool alreadySorted = true;
    for (size_t i = 0; i < n; ++i) {
        if (order[i] != i) {
            alreadySorted = false;
            break;
        }
    }
    if (alreadySorted) {
        return res;
    }

    std::vector<AssEvent> sortedEvents;
    sortedEvents.reserve(n);
    for (const size_t idx : order) {
        sortedEvents.push_back(doc.eventAt(idx));
    }
    for (size_t i = 0; i < n; ++i) {
        doc.setEvent(i, std::move(sortedEvents[i]));
        res.affectedRows.push_back(i);
    }

    res.changed = true;
    res.activeRow = 0;
    return res;
}

OverlapLaneLayout computeOverlapSubLanes(const AssDocument& doc) {
    OverlapLaneLayout layout;
    const size_t n = doc.eventCount();
    layout.rowVisualLane.assign(n, 0);
    layout.rowHasOverlap.assign(n, false);

    std::set<int> layerSet;
    layerSet.insert(0);
    std::map<int, std::vector<size_t>> rowsByLayer;
    for (size_t i = 0; i < n; ++i) {
        const auto& ev = doc.eventAt(i);
        layerSet.insert(ev.layer);
        rowsByLayer[ev.layer].push_back(i);
    }
    if (layerSet.size() < 2) {
        layerSet.insert(1);
    }
    layout.layers.assign(layerSet.begin(), layerSet.end());

    for (const int layer : layout.layers) {
        auto it = rowsByLayer.find(layer);
        if (it == rowsByLayer.end() || it->second.empty()) {
            layout.visualLanes.push_back(OverlapLaneLayout::VisualLane{layer, 0, 1});
            continue;
        }

        auto& indices = it->second;
        std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
            const auto& ea = doc.eventAt(a);
            const auto& eb = doc.eventAt(b);
            if (ea.start != eb.start) return ea.start < eb.start;
            if (ea.end != eb.end) return ea.end < eb.end;
            return a < b;
        });

        // Greedy interval partitioning into non-overlapping sub-lanes
        std::vector<int64_t> subLaneEndMs;
        std::vector<int> assignedSubLane(indices.size(), 0);
        int64_t runningMaxEnd = -1;
        size_t runningMaxRow = 0;

        for (size_t k = 0; k < indices.size(); ++k) {
            const size_t rowIdx = indices[k];
            const auto& ev = doc.eventAt(rowIdx);
            const int64_t sMs = ev.start.milliseconds();
            const int64_t eMs = std::max(sMs + 1, ev.end.milliseconds());

            if (k > 0 && sMs < runningMaxEnd) {
                layout.rowHasOverlap[rowIdx] = true;
                layout.rowHasOverlap[runningMaxRow] = true;
            }
            if (eMs > runningMaxEnd) {
                runningMaxEnd = eMs;
                runningMaxRow = rowIdx;
            }

            int chosen = -1;
            for (size_t sl = 0; sl < subLaneEndMs.size(); ++sl) {
                if (subLaneEndMs[sl] <= sMs) {
                    chosen = static_cast<int>(sl);
                    subLaneEndMs[sl] = eMs;
                    break;
                }
            }
            if (chosen < 0) {
                chosen = static_cast<int>(subLaneEndMs.size());
                subLaneEndMs.push_back(eMs);
            }
            assignedSubLane[k] = chosen;
        }

        const int totalSub = std::max(1, static_cast<int>(subLaneEndMs.size()));
        const int baseVisualLane = static_cast<int>(layout.visualLanes.size());
        for (int sl = 0; sl < totalSub; ++sl) {
            layout.visualLanes.push_back(OverlapLaneLayout::VisualLane{layer, sl, totalSub});
        }
        for (size_t k = 0; k < indices.size(); ++k) {
            layout.rowVisualLane[indices[k]] = baseVisualLane + assignedSubLane[k];
        }
    }

    return layout;
}

} // namespace aegicut::core

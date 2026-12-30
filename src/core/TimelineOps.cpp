#include "core/TimelineOps.hpp"

#include "core/KaraokeEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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

    // Iterate backward so insertions do not shift yet-to-visit indices;
    // maintain shifted post-split row indices accurately.
    std::vector<size_t> splitIndices;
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
            for (size_t& prev : splitIndices) {
                ++prev;
            }
            splitIndices.push_back(i);
            splitIndices.push_back(i + 1);
        }
    }

    if (res.changed) {
        std::sort(splitIndices.begin(), splitIndices.end());
        res.affectedRows = std::move(splitIndices);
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

TimelineOpResult rippleEditEdge(
    AssDocument& doc,
    size_t row,
    bool editStart,
    AssTime newEdgeTime,
    const std::set<int>& lockedLayers,
    bool rippleAllUnlockedLayers
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    if (lockedLayers.contains(orig.layer)) {
        return res;
    }

    const int64_t origStart = orig.start.milliseconds();
    const int64_t origEnd = orig.end.milliseconds();
    int64_t deltaMs = 0;

    if (editStart) {
        const int64_t clampedStart = std::clamp<int64_t>(
            newEdgeTime.milliseconds(),
            0,
            std::max<int64_t>(0, origEnd - kMinClipDurationMs)
        );
        deltaMs = clampedStart - origStart;
    } else {
        const int64_t clampedEnd = std::max<int64_t>(origStart + kMinClipDurationMs, newEdgeTime.milliseconds());
        deltaMs = clampedEnd - origEnd;
    }

    if (deltaMs == 0) {
        return res;
    }

    auto isAffectedRippleClip = [&](const AssEvent& ev) noexcept -> bool {
        if (lockedLayers.contains(ev.layer)) return false;
        if (!rippleAllUnlockedLayers && ev.layer != orig.layer) return false;
        return editStart ? (ev.end.milliseconds() <= origStart)
                         : (ev.start.milliseconds() >= origEnd);
    };

    // Clamp negative ripple delta so no rippled clip gets pushed below 0ms
    if (deltaMs < 0) {
        for (size_t i = 0; i < doc.eventCount(); ++i) {
            if (i == row) continue;
            const auto& ev = doc.eventAt(i);
            if (isAffectedRippleClip(ev)) {
                deltaMs = std::max(deltaMs, -ev.start.milliseconds());
            }
        }
    }

    if (deltaMs == 0) {
        return res;
    }

    AssEvent updated = orig;
    if (editStart) {
        updated.start = AssTime(origStart + deltaMs);
    } else {
        updated.end = AssTime(origEnd + deltaMs);
    }

    doc.setEvent(row, updated);
    res.affectedRows.push_back(row);

    for (size_t i = 0; i < doc.eventCount(); ++i) {
        if (i == row) continue;
        const auto& ev = doc.eventAt(i);
        if (isAffectedRippleClip(ev)) {
            const int64_t dur = std::max<int64_t>(0, ev.durationMs());
            const int64_t nextStart = std::max<int64_t>(0, ev.start.milliseconds() + deltaMs);
            AssEvent shifted = ev;
            shifted.start = AssTime(nextStart);
            shifted.end = AssTime(nextStart + dur);
            doc.setEvent(i, std::move(shifted));
            res.affectedRows.push_back(i);
        }
    }

    res.changed = true;
    res.activeRow = row;
    return res;
}

TimelineOpResult rateStretchEvent(
    AssDocument& doc,
    size_t row,
    AssTime newStart,
    AssTime newEnd
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    const int64_t clampedStart = std::max<int64_t>(0, newStart.milliseconds());
    const int64_t clampedEnd = std::max<int64_t>(clampedStart + kMinClipDurationMs, newEnd.milliseconds());
    if (clampedStart == orig.start.milliseconds() && clampedEnd == orig.end.milliseconds()) {
        return res;
    }

    AssEvent updated = orig;
    updated.start = AssTime(clampedStart);
    updated.end = AssTime(clampedEnd);

    const auto parsed = parseKaraokeSyllables(orig.text);
    bool hasTimedTags = false;
    for (const auto& s : parsed) {
        if (s.durationCs > 0 || s.startOffsetCs >= 0) {
            hasTimedTags = true;
            break;
        }
    }
    if (hasTimedTags && !parsed.empty()) {
        const auto scaled = scaleKaraokeSyllablesToDuration(parsed, clampedEnd - clampedStart);
        updated.text = buildKaraokeAssText(orig.text, scaled);
        updated.dirty = true;
    }

    doc.setEvent(row, std::move(updated));
    res.changed = true;
    res.activeRow = row;
    res.affectedRows = {row};
    return res;
}

TimelineOpResult slideEvent(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs,
    const std::set<int>& lockedLayers
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount() || deltaMs == 0) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    if (lockedLayers.contains(orig.layer)) {
        return res;
    }

    // Locate immediately adjacent predecessor (end == orig.start within 40ms) and successor (start == orig.end within 40ms)
    size_t prevRow = std::string::npos;
    int64_t prevDist = 41;
    size_t nextRow = std::string::npos;
    int64_t nextDist = 41;
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        if (i == row) continue;
        const auto& ev = doc.eventAt(i);
        if (ev.layer != orig.layer) continue;
        const int64_t dPrev = std::abs(ev.end.milliseconds() - orig.start.milliseconds());
        if (dPrev < prevDist && ev.start.milliseconds() < orig.start.milliseconds()) {
            prevDist = dPrev;
            prevRow = i;
        }
        const int64_t dNext = std::abs(ev.start.milliseconds() - orig.end.milliseconds());
        if (dNext < nextDist && ev.end.milliseconds() > orig.end.milliseconds()) {
            nextDist = dNext;
            nextRow = i;
        }
    }

    int64_t minDelta = -orig.start.milliseconds();
    int64_t maxDelta = deltaMs > 0 ? deltaMs : 0;
    if (prevRow != std::string::npos) {
        const auto& pev = doc.eventAt(prevRow);
        minDelta = std::max(minDelta, (pev.start.milliseconds() + kMinClipDurationMs) - orig.start.milliseconds());
    }
    if (nextRow != std::string::npos) {
        const auto& nev = doc.eventAt(nextRow);
        maxDelta = (nev.end.milliseconds() - kMinClipDurationMs) - orig.end.milliseconds();
    } else if (deltaMs > 0) {
        maxDelta = deltaMs;
    }

    const int64_t clampedDelta = (nextRow != std::string::npos)
                                     ? std::clamp(deltaMs, minDelta, std::max(minDelta, maxDelta))
                                     : std::max(minDelta, deltaMs);
    if (clampedDelta == 0) {
        return res;
    }

    const int64_t dur = std::max<int64_t>(kMinClipDurationMs, orig.durationMs());
    const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + clampedDelta);
    const int64_t newEnd = newStart + dur;

    AssEvent moved = orig;
    moved.start = AssTime(newStart);
    moved.end = AssTime(newEnd);
    doc.setEvent(row, std::move(moved));
    res.affectedRows.push_back(row);

    if (prevRow != std::string::npos) {
        AssEvent pev = doc.eventAt(prevRow);
        pev.end = AssTime(newStart);
        doc.setEvent(prevRow, std::move(pev));
        res.affectedRows.push_back(prevRow);
    }
    if (nextRow != std::string::npos) {
        AssEvent nev = doc.eventAt(nextRow);
        nev.start = AssTime(newEnd);
        doc.setEvent(nextRow, std::move(nev));
        res.affectedRows.push_back(nextRow);
    }

    res.changed = true;
    res.activeRow = row;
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

    // Collect and merge deleted time intervals per layer so overlapping deletions are never double-counted
    // and intermediate clips between non-contiguous deletions only shift by the deleted span preceding them.
    std::map<int, std::vector<std::pair<int64_t, int64_t>>> layerIntervals;
    for (const size_t r : toRemove) {
        const auto& ev = doc.eventAt(r);
        const int64_t s = ev.start.milliseconds();
        const int64_t e = std::max(s, ev.end.milliseconds());
        if (e > s) {
            layerIntervals[ev.layer].emplace_back(s, e);
        }
    }

    for (auto& [layer, intervals] : layerIntervals) {
        (void)layer;
        std::sort(intervals.begin(), intervals.end());
        std::vector<std::pair<int64_t, int64_t>> merged;
        for (const auto& iv : intervals) {
            if (merged.empty() || iv.first > merged.back().second) {
                merged.push_back(iv);
            } else {
                merged.back().second = std::max(merged.back().second, iv.second);
            }
        }
        intervals = std::move(merged);
    }

    // Remove rows from back to front so indices stay valid
    for (auto it = toRemove.rbegin(); it != toRemove.rend(); ++it) {
        doc.removeEvent(*it);
    }

    // Shift each surviving clip on affected layers earlier by the merged deleted span strictly preceding its start
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        const auto& ev = doc.eventAt(i);
        const auto it = layerIntervals.find(ev.layer);
        if (it == layerIntervals.end() || it->second.empty()) {
            continue;
        }
        const int64_t evStart = ev.start.milliseconds();
        int64_t shiftMs = 0;
        for (const auto& [ds, de] : it->second) {
            if (de <= evStart) {
                shiftMs += (de - ds);
            } else if (ds < evStart) {
                shiftMs += (evStart - ds);
            }
        }
        if (shiftMs > 0) {
            const int64_t dur = std::max<int64_t>(0, ev.durationMs());
            const int64_t newStart = std::max<int64_t>(0, evStart - shiftMs);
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

TimelineOpResult resolveClipCollisions(
    AssDocument& doc,
    const std::vector<size_t>& movedRows,
    ClipCollisionMode mode,
    const std::set<int>& lockedLayers
) {
    TimelineOpResult res;
    if (movedRows.empty() || doc.eventCount() <= 1) {
        return res;
    }

    std::set<size_t> movedSet;
    for (const size_t r : movedRows) {
        if (r < doc.eventCount()) {
            movedSet.insert(r);
        }
    }
    if (movedSet.empty()) {
        return res;
    }
    res.activeRow = *movedSet.begin();

    auto overlaps = [](int64_t aStart, int64_t aEnd, int64_t bStart, int64_t bEnd) noexcept {
        return aStart < bEnd && bStart < aEnd;
    };

    if (mode == ClipCollisionMode::MoveToOtherTrack) {
        for (const size_t mr : movedSet) {
            const AssEvent cur = doc.eventAt(mr);
            const int64_t mStart = cur.start.milliseconds();
            const int64_t mEnd = std::max(mStart + kMinClipDurationMs, cur.end.milliseconds());

            auto hasCollisionOnLayer = [&](int layer) -> bool {
                for (size_t i = 0; i < doc.eventCount(); ++i) {
                    if (i == mr || movedSet.contains(i)) {
                        continue;
                    }
                    const auto& other = doc.eventAt(i);
                    if (other.layer != layer) {
                        continue;
                    }
                    if (overlaps(mStart, mEnd, other.start.milliseconds(), other.end.milliseconds())) {
                        return true;
                    }
                }
                return false;
            };

            if (!hasCollisionOnLayer(cur.layer)) {
                continue;
            }
            int candidate = cur.layer + 1;
            while (lockedLayers.contains(candidate) || hasCollisionOnLayer(candidate)) {
                ++candidate;
                if (candidate > 128) {
                    break;
                }
            }
            if (candidate != cur.layer) {
                AssEvent shifted = cur;
                shifted.layer = candidate;
                doc.setEvent(mr, std::move(shifted));
                res.changed = true;
                res.affectedRows.push_back(mr);
            }
        }
        return res;
    }

    // ClipCollisionMode::OverwriteTrim — Premiere Pro overwrite semantics on colliding clips
    // Collect moved intervals per layer before mutating indices
    struct Span {
        int layer{0};
        int64_t startMs{0};
        int64_t endMs{0};
    };
    std::vector<Span> movedSpans;
    movedSpans.reserve(movedSet.size());
    for (const size_t mr : movedSet) {
        const auto& ev = doc.eventAt(mr);
        if (lockedLayers.contains(ev.layer)) {
            continue;
        }
        movedSpans.push_back(Span{
            ev.layer,
            ev.start.milliseconds(),
            std::max(ev.start.milliseconds() + kMinClipDurationMs, ev.end.milliseconds())
        });
    }
    if (movedSpans.empty()) {
        return res;
    }

    // Track moved rows across removals/insertions using stable boolean tags
    std::vector<bool> isMoved(doc.eventCount(), false);
    for (const size_t mr : movedSet) {
        isMoved[mr] = true;
    }

    for (const auto& sp : movedSpans) {
        for (size_t i = doc.eventCount(); i-- > 0;) {
            if (isMoved[i]) {
                continue;
            }
            const AssEvent other = doc.eventAt(i);
            if (other.layer != sp.layer || lockedLayers.contains(other.layer)) {
                continue;
            }
            const int64_t oStart = other.start.milliseconds();
            const int64_t oEnd = other.end.milliseconds();
            if (!overlaps(sp.startMs, sp.endMs, oStart, oEnd)) {
                continue;
            }

            if (sp.startMs <= oStart && sp.endMs >= oEnd) {
                // Completely eaten by moved clip
                doc.removeEvent(i);
                isMoved.erase(isMoved.begin() + static_cast<std::ptrdiff_t>(i));
                res.changed = true;
            } else if (sp.startMs > oStart && sp.endMs < oEnd) {
                // Moved clip sits strictly inside `other`: trim left half and insert right remainder
                const int64_t leftDur = sp.startMs - oStart;
                const int64_t rightDur = oEnd - sp.endMs;
                if (leftDur >= kMinClipDurationMs && rightDur >= kMinClipDurationMs) {
                    AssEvent leftPart = other;
                    leftPart.end = AssTime(sp.startMs);
                    doc.setEvent(i, std::move(leftPart));

                    AssEvent rightPart = other;
                    rightPart.start = AssTime(sp.endMs);
                    doc.insertEvent(i + 1, std::move(rightPart));
                    isMoved.insert(isMoved.begin() + static_cast<std::ptrdiff_t>(i + 1), false);
                } else if (leftDur >= kMinClipDurationMs) {
                    AssEvent leftPart = other;
                    leftPart.end = AssTime(sp.startMs);
                    doc.setEvent(i, std::move(leftPart));
                } else if (rightDur >= kMinClipDurationMs) {
                    AssEvent rightPart = other;
                    rightPart.start = AssTime(sp.endMs);
                    doc.setEvent(i, std::move(rightPart));
                } else {
                    doc.removeEvent(i);
                    isMoved.erase(isMoved.begin() + static_cast<std::ptrdiff_t>(i));
                }
                res.changed = true;
            } else if (oStart < sp.startMs && oEnd > sp.startMs) {
                // Left neighbor overlaps moved clip's left edge -> trim right tail of neighbor
                if (sp.startMs - oStart < kMinClipDurationMs) {
                    doc.removeEvent(i);
                    isMoved.erase(isMoved.begin() + static_cast<std::ptrdiff_t>(i));
                } else {
                    AssEvent trimmed = other;
                    trimmed.end = AssTime(sp.startMs);
                    doc.setEvent(i, std::move(trimmed));
                }
                res.changed = true;
            } else if (oStart < sp.endMs && oEnd > sp.endMs) {
                // Right neighbor overlaps moved clip's right edge -> trim left head of neighbor
                if (oEnd - sp.endMs < kMinClipDurationMs) {
                    doc.removeEvent(i);
                    isMoved.erase(isMoved.begin() + static_cast<std::ptrdiff_t>(i));
                } else {
                    AssEvent trimmed = other;
                    trimmed.start = AssTime(sp.endMs);
                    doc.setEvent(i, std::move(trimmed));
                }
                res.changed = true;
            }
        }
    }

    res.affectedRows.clear();
    for (size_t i = 0; i < isMoved.size(); ++i) {
        if (isMoved[i]) {
            res.affectedRows.push_back(i);
        }
    }
    if (!res.affectedRows.empty()) {
        res.activeRow = res.affectedRows.front();
    }
    return res;
}

int64_t snapTimestampToSceneCut(
    int64_t rawMs,
    const std::vector<int64_t>& sceneChangeTimesMs,
    SceneSnapMode mode,
    int64_t thresholdMs,
    int64_t minGapMs,
    bool preferNext,
    int64_t* snappedCutOut
) noexcept {
    if (snappedCutOut) {
        *snappedCutOut = -1;
    }
    const int64_t clampedRaw = std::max<int64_t>(0, rawMs);
    if (sceneChangeTimesMs.empty()) {
        return clampedRaw;
    }
    const int64_t effThreshold = std::max<int64_t>(0, thresholdMs);
    const int64_t effGap = std::max<int64_t>(0, minGapMs);

    bool found = false;
    int64_t bestCut = -1;
    int64_t bestDist = effThreshold + 1;

    for (const int64_t cut : sceneChangeTimesMs) {
        if (cut < 0) {
            continue;
        }
        if (mode == SceneSnapMode::DirectionalPrevNext) {
            if (preferNext && cut >= clampedRaw) {
                const int64_t dist = cut - clampedRaw;
                if (effThreshold == 0 || dist <= effThreshold) {
                    if (!found || cut < bestCut) {
                        found = true;
                        bestCut = cut;
                        bestDist = dist;
                    }
                }
            } else if (!preferNext && cut <= clampedRaw) {
                const int64_t dist = clampedRaw - cut;
                if (effThreshold == 0 || dist <= effThreshold) {
                    if (!found || cut > bestCut) {
                        found = true;
                        bestCut = cut;
                        bestDist = dist;
                    }
                }
            }
        } else {
            const int64_t dist = std::llabs(clampedRaw - cut);
            if (dist <= effThreshold && (!found || dist < bestDist)) {
                found = true;
                bestCut = cut;
                bestDist = dist;
            }
        }
    }

    if (!found) {
        return clampedRaw;
    }

    if (snappedCutOut) {
        *snappedCutOut = bestCut;
    }
    if (mode == SceneSnapMode::NearestCutWithMinGap) {
        return preferNext ? (bestCut + effGap) : std::max<int64_t>(0, bestCut - effGap);
    }
    return std::max<int64_t>(0, bestCut);
}

TimelineOpResult snapEventEdgesToSceneCuts(
    AssDocument& doc,
    size_t row,
    const std::vector<int64_t>& sceneChangeTimesMs,
    SceneSnapMode mode,
    int64_t thresholdMs,
    int64_t minGapMs
) {
    TimelineOpResult res;
    res.activeRow = row;
    if (row >= doc.eventCount() || sceneChangeTimesMs.empty()) {
        return res;
    }

    const AssEvent orig = doc.eventAt(row);
    const int64_t origStart = orig.start.milliseconds();
    const int64_t origEnd = orig.end.milliseconds();

    int64_t cutStart = -1;
    int64_t cutEnd = -1;
    int64_t newStart = snapTimestampToSceneCut(
        origStart, sceneChangeTimesMs, mode, thresholdMs, minGapMs, /*preferNext=*/true, &cutStart
    );
    int64_t newEnd = snapTimestampToSceneCut(
        origEnd, sceneChangeTimesMs, mode, thresholdMs, minGapMs, /*preferNext=*/false, &cutEnd
    );

    if (newEnd < newStart + kMinClipDurationMs) {
        if (cutStart >= 0 && cutEnd < 0) {
            newEnd = std::max(origEnd, newStart + kMinClipDurationMs);
        } else if (cutEnd >= 0 && cutStart < 0) {
            newStart = std::max<int64_t>(0, std::min(origStart, newEnd - kMinClipDurationMs));
        } else {
            newEnd = newStart + kMinClipDurationMs;
        }
    }

    if (newStart == origStart && newEnd == origEnd) {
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

TimelineOpResult liftEvents(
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

    for (auto it = toRemove.rbegin(); it != toRemove.rend(); ++it) {
        doc.removeEvent(*it);
    }

    res.changed = true;
    const size_t firstRemoved = *toRemove.begin();
    res.activeRow = (doc.eventCount() > 0) ? std::min(firstRemoved, doc.eventCount() - 1) : 0;
    return res;
}

TimelineOpResult extractEvents(
    AssDocument& doc,
    const std::vector<size_t>& rows
) {
    return rippleDeleteEvents(doc, rows);
}

TimelineOpResult slipEventKaraokeOrContent(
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
    const bool hasKaraokeTags = (stripKaraokeTags(orig.text) != orig.text);
    auto syllables = hasKaraokeTags ? parseKaraokeSyllables(orig.text) : std::vector<KaraokeSyllable>{};
    if (!syllables.empty()) {
        const int deltaCs = static_cast<int>(std::llround(static_cast<double>(deltaMs) / 10.0));
        if (deltaCs == 0) {
            return res;
        }

        bool hasKt = false;
        for (const auto& syl : syllables) {
            if (syl.startOffsetCs >= 0) {
                hasKt = true;
                break;
            }
        }

        bool modified = false;
        if (hasKt) {
            for (auto& syl : syllables) {
                if (syl.startOffsetCs >= 0) {
                    const int nextOffset = std::max(0, syl.startOffsetCs + deltaCs);
                    if (nextOffset != syl.startOffsetCs) {
                        syl.startOffsetCs = nextOffset;
                        modified = true;
                    }
                }
            }
        } else {
            const int nextDur = std::max(1, syllables.front().durationCs + deltaCs);
            if (nextDur != syllables.front().durationCs) {
                syllables.front().durationCs = nextDur;
                modified = true;
            }
        }

        if (!modified) {
            return res;
        }

        AssEvent updated = orig;
        updated.text = buildKaraokeAssText(orig.text, syllables);
        doc.setEvent(row, std::move(updated));

        res.changed = true;
        res.activeRow = row;
        res.affectedRows = {row};
        return res;
    }

    return nudgeEventByMs(doc, row, deltaMs);
}

TimelineOpResult slipEventTiming(
    AssDocument& doc,
    size_t row,
    int64_t deltaMs
) {
    return slipEventKaraokeOrContent(doc, row, deltaMs);
}

} // namespace aegicut::core

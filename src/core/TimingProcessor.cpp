#include "core/TimingProcessor.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace aegicut::core {

namespace {

int64_t shiftSingleTimestamp(
    int64_t origMs,
    const ShiftTimesOptions& opt,
    const FrameTimeIndex* frameIndex
) {
    if (opt.byFrames) {
        if (frameIndex && !frameIndex->empty()) {
            return frameIndex->stepFrameTimeMs(origMs, opt.frameDelta);
        }
        // Fallback CFR 23.976 fps when no video frame index is loaded
        const int64_t fallbackMs = static_cast<int64_t>(std::llround(static_cast<double>(opt.frameDelta) * (1000.0 / 23.976)));
        return std::max<int64_t>(0, origMs + fallbackMs);
    }
    return std::max<int64_t>(0, origMs + opt.deltaMs);
}

bool findNearestKeyframe(
    int64_t timeMs,
    const std::vector<int64_t>& sortedKfs,
    int64_t maxBeforeMs,
    int64_t maxAfterMs,
    int64_t& snappedOut
) {
    if (sortedKfs.empty()) {
        return false;
    }
    auto it = std::lower_bound(sortedKfs.begin(), sortedKfs.end(), timeMs);
    int64_t bestDist = std::numeric_limits<int64_t>::max();
    bool found = false;

    // Candidate keyframe >= timeMs (line boundary is BEFORE the keyframe by kf - timeMs)
    if (it != sortedKfs.end()) {
        const int64_t dist = *it - timeMs;
        if (dist <= maxBeforeMs && dist < bestDist) {
            bestDist = dist;
            snappedOut = *it;
            found = true;
        }
    }
    // Candidate keyframe < timeMs (line boundary is AFTER the keyframe by timeMs - kf)
    if (it != sortedKfs.begin()) {
        const int64_t prevKf = *std::prev(it);
        const int64_t dist = timeMs - prevKf;
        if (dist <= maxAfterMs && dist < bestDist) {
            bestDist = dist;
            snappedOut = prevKf;
            found = true;
        }
    }
    return found;
}

} // namespace

TimingProcessResult applyShiftTimes(
    AssDocument& doc,
    const ShiftTimesOptions& options,
    const FrameTimeIndex* frameIndex
) {
    TimingProcessResult result;
    const size_t n = doc.eventCount();
    if (n == 0 || (!options.byFrames && options.deltaMs == 0) || (options.byFrames && options.frameDelta == 0)) {
        return result;
    }

    std::set<size_t> selSet(options.selectedRows.begin(), options.selectedRows.end());
    const size_t onwardStart = selSet.empty() ? 0 : *selSet.begin();

    for (size_t i = 0; i < n; ++i) {
        if (options.scope == ShiftScope::SelectedRows && !selSet.contains(i)) {
            continue;
        }
        if (options.scope == ShiftScope::SelectionOnward && i < onwardStart) {
            continue;
        }

        const AssEvent orig = doc.eventAt(i);
        AssEvent updated = orig;
        const int64_t origStart = orig.start.milliseconds();
        const int64_t origEnd = orig.end.milliseconds();

        if (options.target == ShiftTarget::Both) {
            const int64_t newStart = shiftSingleTimestamp(origStart, options, frameIndex);
            const int64_t newEnd = shiftSingleTimestamp(origEnd, options, frameIndex);
            updated.start = AssTime(newStart);
            updated.end = AssTime(std::max(newStart, newEnd));
        } else if (options.target == ShiftTarget::StartOnly) {
            const int64_t newStart = shiftSingleTimestamp(origStart, options, frameIndex);
            updated.start = AssTime(std::min(newStart, origEnd));
        } else if (options.target == ShiftTarget::EndOnly) {
            const int64_t newEnd = shiftSingleTimestamp(origEnd, options, frameIndex);
            updated.end = AssTime(std::max(origStart, newEnd));
        }

        if (updated.start != orig.start || updated.end != orig.end) {
            doc.setEvent(i, std::move(updated));
            ++result.modifiedLines;
        }
    }

    return result;
}

TimingProcessResult applyTimingPostProcess(
    AssDocument& doc,
    const TimingPostProcessOptions& options,
    const std::vector<int64_t>& keyframeTimesMs
) {
    TimingProcessResult result;
    const size_t n = doc.eventCount();
    if (n == 0) {
        return result;
    }

    std::set<size_t> selSet(options.selectedRows.begin(), options.selectedRows.end());
    std::vector<size_t> targets;
    targets.reserve(n);

    for (size_t i = 0; i < n; ++i) {
        if (options.selectedOnly && !selSet.contains(i)) {
            continue;
        }
        const auto& ev = doc.eventAt(i);
        if (options.skipComments && ev.type != AssEventType::Dialogue) {
            continue;
        }
        if (!options.styleFilter.empty() && !options.styleFilter.contains(ev.style)) {
            continue;
        }
        targets.push_back(i);
    }

    if (targets.empty()) {
        return result;
    }

    // Group target rows by ASS layer and sort chronologically within each layer
    std::map<int, std::vector<size_t>> byLayer;
    for (const size_t r : targets) {
        byLayer[doc.eventAt(r).layer].push_back(r);
    }
    for (auto& [layer, rows] : byLayer) {
        (void)layer;
        std::sort(rows.begin(), rows.end(), [&](size_t a, size_t b) {
            const auto& ea = doc.eventAt(a);
            const auto& eb = doc.eventAt(b);
            if (ea.start != eb.start) return ea.start < eb.start;
            return a < b;
        });
    }

    // Keep working start/end timestamps so all 3 stages compose cleanly
    std::vector<int64_t> starts(n, 0);
    std::vector<int64_t> ends(n, 0);
    std::vector<bool> changed(n, false);
    for (size_t i = 0; i < n; ++i) {
        starts[i] = doc.eventAt(i).start.milliseconds();
        ends[i] = doc.eventAt(i).end.milliseconds();
    }

    // Stage 1: Lead-In / Lead-Out without introducing new overlaps on the same layer
    if ((options.enableLeadIn && options.leadInMs > 0) ||
        (options.enableLeadOut && options.leadOutMs > 0)) {
        for (const auto& [layer, rows] : byLayer) {
            (void)layer;
            for (size_t k = 0; k < rows.size(); ++k) {
                const size_t r = rows[k];
                if (options.enableLeadIn && options.leadInMs > 0) {
                    const int64_t minAllowed = (k > 0) ? ends[rows[k - 1]] : 0;
                    const int64_t targetStart = std::max<int64_t>(0, starts[r] - options.leadInMs);
                    const int64_t clampedStart = (starts[r] >= minAllowed)
                                                     ? std::max(minAllowed, targetStart)
                                                     : starts[r];
                    if (clampedStart < starts[r]) {
                        starts[r] = clampedStart;
                        changed[r] = true;
                        ++result.leadInApplied;
                    }
                }
                if (options.enableLeadOut && options.leadOutMs > 0) {
                    const int64_t targetEnd = ends[r] + options.leadOutMs;
                    int64_t clampedEnd = targetEnd;
                    if (k + 1 < rows.size()) {
                        const int64_t nextStart = starts[rows[k + 1]];
                        if (ends[r] <= nextStart) {
                            clampedEnd = std::min(nextStart, targetEnd);
                        } else {
                            clampedEnd = ends[r];
                        }
                    }
                    if (clampedEnd > ends[r]) {
                        ends[r] = clampedEnd;
                        changed[r] = true;
                        ++result.leadOutApplied;
                    }
                }
            }
        }
    }

    // Stage 2: Make adjacent lines continuous (close gaps <= threshold using Bias)
    if (options.enableAdjacentBias && options.adjacentThresholdMs > 0) {
        const double bias = std::clamp(options.adjacentBias, 0.0, 1.0);
        for (const auto& [layer, rows] : byLayer) {
            (void)layer;
            for (size_t k = 0; k + 1 < rows.size(); ++k) {
                const size_t leftR = rows[k];
                const size_t rightR = rows[k + 1];
                const int64_t gap = starts[rightR] - ends[leftR];
                if (gap > 0 && gap <= options.adjacentThresholdMs) {
                    const int64_t meetMs = ends[leftR] + static_cast<int64_t>(std::llround(static_cast<double>(gap) * bias));
                    if (meetMs != ends[leftR]) {
                        ends[leftR] = meetMs;
                        changed[leftR] = true;
                    }
                    if (meetMs != starts[rightR]) {
                        starts[rightR] = meetMs;
                        changed[rightR] = true;
                    }
                    ++result.gapsClosed;
                }
            }
        }
    }

    // Stage 3: 4-threshold Keyframe Snapping
    if (options.enableKeyframeSnap && !keyframeTimesMs.empty()) {
        std::vector<int64_t> sortedKfs = keyframeTimesMs;
        std::sort(sortedKfs.begin(), sortedKfs.end());
        sortedKfs.erase(std::unique(sortedKfs.begin(), sortedKfs.end()), sortedKfs.end());

        for (const size_t r : targets) {
            int64_t snappedStart = starts[r];
            if (findNearestKeyframe(starts[r], sortedKfs, options.kfStartsBeforeMs, options.kfStartsAfterMs, snappedStart) &&
                snappedStart != starts[r] && snappedStart < ends[r]) {
                starts[r] = snappedStart;
                changed[r] = true;
                ++result.keyframesSnapped;
            }
            int64_t snappedEnd = ends[r];
            if (findNearestKeyframe(ends[r], sortedKfs, options.kfEndsBeforeMs, options.kfEndsAfterMs, snappedEnd) &&
                snappedEnd != ends[r] && snappedEnd > starts[r]) {
                ends[r] = snappedEnd;
                changed[r] = true;
                ++result.keyframesSnapped;
            }
        }
    }

    for (const size_t r : targets) {
        if (!changed[r]) {
            continue;
        }
        AssEvent updated = doc.eventAt(r);
        updated.start = AssTime(std::max<int64_t>(0, starts[r]));
        updated.end = AssTime(std::max(updated.start.milliseconds(), ends[r]));
        if (updated.start != doc.eventAt(r).start || updated.end != doc.eventAt(r).end) {
            doc.setEvent(r, std::move(updated));
            ++result.modifiedLines;
        }
    }

    return result;
}

} // namespace aegicut::core

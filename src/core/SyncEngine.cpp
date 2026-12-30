#include "core/SyncEngine.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace aegicut::core {

namespace {

std::vector<size_t> resolveTargetRows(const AssDocument& doc, const std::vector<size_t>& selectedRows) {
    std::vector<size_t> rows;
    if (selectedRows.empty()) {
        rows.reserve(doc.eventCount());
        for (size_t i = 0; i < doc.eventCount(); ++i) {
            rows.push_back(i);
        }
        return rows;
    }
    std::set<size_t> unique;
    for (size_t r : selectedRows) {
        if (r < doc.eventCount()) {
            unique.insert(r);
        }
    }
    rows.assign(unique.begin(), unique.end());
    return rows;
}

int64_t clampNonNegative(double v) noexcept {
    if (!std::isfinite(v) || v <= 0.0) {
        return 0;
    }
    return static_cast<int64_t>(std::llround(v));
}

int64_t remapPiecewise(int64_t tMs, const std::vector<SyncAnchor>& sortedAnchors) noexcept {
    const double t = static_cast<double>(tMs);
    size_t idx = 0;
    if (tMs <= sortedAnchors.front().origMs) {
        idx = 0;
    } else if (tMs >= sortedAnchors.back().origMs) {
        idx = sortedAnchors.size() - 2;
    } else {
        auto it = std::upper_bound(
            sortedAnchors.begin(),
            sortedAnchors.end(),
            tMs,
            [](int64_t val, const SyncAnchor& a) { return val < a.origMs; }
        );
        idx = static_cast<size_t>(std::distance(sortedAnchors.begin(), it) - 1);
    }

    const SyncAnchor& a0 = sortedAnchors[idx];
    const SyncAnchor& a1 = sortedAnchors[idx + 1];
    const double dx = static_cast<double>(a1.origMs - a0.origMs);
    if (dx == 0.0) {
        return clampNonNegative(static_cast<double>(a0.targetMs));
    }
    const double dy = static_cast<double>(a1.targetMs - a0.targetMs);
    const double mapped = static_cast<double>(a0.targetMs) + (t - static_cast<double>(a0.origMs)) * (dy / dx);
    return clampNonNegative(mapped);
}

int64_t snapSingleTimeMs(int64_t ms, const FrameTimeIndex& frameIndex) noexcept {
    if (frameIndex.empty()) {
        return ms;
    }
    const size_t idx = frameIndex.frameIndexForTimeMs(ms);
    const int64_t t0 = frameIndex.timeMsForFrame(idx);
    if (idx + 1 >= frameIndex.frameCount()) {
        return t0;
    }
    const int64_t t1 = frameIndex.timeMsForFrame(idx + 1);
    const int64_t d0 = (ms >= t0) ? (ms - t0) : (t0 - ms);
    const int64_t d1 = (t1 >= ms) ? (t1 - ms) : (ms - t1);
    return (d0 <= d1) ? t0 : t1;
}

SyncResult scaleByRatio(
    AssDocument& doc,
    double ratio,
    int64_t anchorMs,
    const std::vector<size_t>& selectedRows
) {
    SyncResult res;
    if (!std::isfinite(ratio) || ratio <= 0.0) {
        return res;
    }
    const auto rows = resolveTargetRows(doc, selectedRows);
    const double anchor = static_cast<double>(anchorMs);
    for (size_t row : rows) {
        AssEvent ev = doc.eventAt(row);
        const int64_t oldStart = ev.start.milliseconds();
        const int64_t oldEnd = ev.end.milliseconds();
        const int64_t newStart = clampNonNegative(anchor + (static_cast<double>(oldStart) - anchor) * ratio);
        int64_t newEnd = clampNonNegative(anchor + (static_cast<double>(oldEnd) - anchor) * ratio);
        if (newEnd < newStart) {
            newEnd = newStart;
        }
        if (newStart != oldStart || newEnd != oldEnd) {
            ev.start = AssTime(newStart);
            ev.end = AssTime(newEnd);
            doc.setEvent(row, std::move(ev));
            ++res.modifiedLines;
        }
    }
    res.changed = res.modifiedLines > 0;
    return res;
}

} // namespace

SyncResult applyTwoPointSync(
    AssDocument& doc,
    const SyncAnchor& startAnchor,
    const SyncAnchor& endAnchor,
    const std::vector<size_t>& selectedRows
) {
    SyncResult res;
    if (startAnchor.origMs == endAnchor.origMs) {
        return res;
    }
    std::vector<SyncAnchor> anchors{startAnchor, endAnchor};
    return applyMultiPointSync(doc, std::move(anchors), selectedRows);
}

SyncResult applyMultiPointSync(
    AssDocument& doc,
    std::vector<SyncAnchor> anchors,
    const std::vector<size_t>& selectedRows
) {
    SyncResult res;
    if (anchors.size() < 2) {
        return res;
    }

    std::stable_sort(anchors.begin(), anchors.end(), [](const SyncAnchor& a, const SyncAnchor& b) {
        return a.origMs < b.origMs;
    });

    // Deduplicate identical origMs keeping the last anchor
    std::vector<SyncAnchor> deduped;
    deduped.reserve(anchors.size());
    for (const auto& a : anchors) {
        if (!deduped.empty() && deduped.back().origMs == a.origMs) {
            deduped.back() = a;
        } else {
            deduped.push_back(a);
        }
    }
    if (deduped.size() < 2) {
        return res;
    }

    const auto rows = resolveTargetRows(doc, selectedRows);
    for (size_t row : rows) {
        AssEvent ev = doc.eventAt(row);
        const int64_t oldStart = ev.start.milliseconds();
        const int64_t oldEnd = ev.end.milliseconds();
        const int64_t newStart = remapPiecewise(oldStart, deduped);
        int64_t newEnd = remapPiecewise(oldEnd, deduped);
        if (newEnd < newStart) {
            newEnd = newStart;
        }
        if (newStart != oldStart || newEnd != oldEnd) {
            ev.start = AssTime(newStart);
            ev.end = AssTime(newEnd);
            doc.setEvent(row, std::move(ev));
            ++res.modifiedLines;
        }
    }
    res.changed = res.modifiedLines > 0;
    return res;
}

SyncResult bridgeGaps(AssDocument& doc, const BridgeGapsOptions& options) {
    SyncResult res;
    if (options.maxGapMs <= 0 || options.maxGapMs <= options.minGapMs) {
        return res;
    }
    const double split = std::clamp(options.percentSplit, 0.0, 100.0) / 100.0;
    const int64_t minGap = std::max<int64_t>(0, options.minGapMs);
    const auto rows = resolveTargetRows(doc, options.selectedRows);

    std::map<int, std::vector<size_t>> byLayer;
    for (size_t row : rows) {
        const auto& ev = doc.eventAt(row);
        if (ev.type == AssEventType::Dialogue) {
            byLayer[ev.layer].push_back(row);
        }
    }

    std::set<size_t> modifiedSet;
    for (auto& [layer, layerRows] : byLayer) {
        (void)layer;
        std::sort(layerRows.begin(), layerRows.end(), [&](size_t a, size_t b) {
            const int64_t sa = doc.eventAt(a).start.milliseconds();
            const int64_t sb = doc.eventAt(b).start.milliseconds();
            if (sa != sb) return sa < sb;
            return a < b;
        });

        for (size_t i = 0; i + 1 < layerRows.size(); ++i) {
            const size_t rCur = layerRows[i];
            const size_t rNext = layerRows[i + 1];
            AssEvent cur = doc.eventAt(rCur);
            AssEvent next = doc.eventAt(rNext);

            const int64_t curEnd = cur.end.milliseconds();
            const int64_t nextStart = next.start.milliseconds();
            const int64_t gap = nextStart - curEnd;
            if (gap > minGap && gap <= options.maxGapMs) {
                const int64_t fillable = gap - minGap;
                const int64_t extendCur = static_cast<int64_t>(std::llround(static_cast<double>(fillable) * split));
                const int64_t pullNext = fillable - extendCur;

                const int64_t newCurEnd = curEnd + extendCur;
                const int64_t newNextStart = nextStart - pullNext;

                if (newCurEnd != curEnd) {
                    cur.end = AssTime(newCurEnd);
                    doc.setEvent(rCur, std::move(cur));
                    modifiedSet.insert(rCur);
                }
                if (newNextStart != nextStart) {
                    next.start = AssTime(newNextStart);
                    doc.setEvent(rNext, std::move(next));
                    modifiedSet.insert(rNext);
                }
            }
        }
    }

    res.modifiedLines = modifiedSet.size();
    res.changed = res.modifiedLines > 0;
    return res;
}

SyncResult enforceDurationAndMinGap(AssDocument& doc, const DurationEnforceOptions& options) {
    SyncResult res;
    const int64_t minDur = std::max<int64_t>(0, options.minDurationMs);
    const int64_t maxDur = std::max<int64_t>(0, options.maxDurationMs);
    const int64_t minGap = std::max<int64_t>(0, options.minGapMs);
    const auto rows = resolveTargetRows(doc, options.selectedRows);

    std::map<int, std::vector<size_t>> byLayer;
    for (size_t row : rows) {
        const auto& ev = doc.eventAt(row);
        if (ev.type == AssEventType::Dialogue) {
            byLayer[ev.layer].push_back(row);
        }
    }

    for (auto& [layer, layerRows] : byLayer) {
        (void)layer;
        std::sort(layerRows.begin(), layerRows.end(), [&](size_t a, size_t b) {
            const int64_t sa = doc.eventAt(a).start.milliseconds();
            const int64_t sb = doc.eventAt(b).start.milliseconds();
            if (sa != sb) return sa < sb;
            return a < b;
        });

        for (size_t i = 0; i < layerRows.size(); ++i) {
            const size_t r = layerRows[i];
            AssEvent ev = doc.eventAt(r);
            const int64_t startMs = ev.start.milliseconds();
            const int64_t origEndMs = ev.end.milliseconds();
            int64_t endMs = std::max(startMs, origEndMs);

            if (maxDur > 0 && endMs - startMs > maxDur) {
                endMs = startMs + maxDur;
            }
            if (minDur > 0 && endMs - startMs < minDur) {
                endMs = startMs + minDur;
            }

            if (i + 1 < layerRows.size()) {
                const int64_t nextStartMs = doc.eventAt(layerRows[i + 1]).start.milliseconds();
                const int64_t maxAllowedEnd = nextStartMs - minGap;
                if (endMs > maxAllowedEnd) {
                    endMs = std::max(startMs, maxAllowedEnd);
                }
            }

            if (endMs != origEndMs) {
                ev.end = AssTime(endMs);
                doc.setEvent(r, std::move(ev));
                ++res.modifiedLines;
            }
        }
    }

    res.changed = res.modifiedLines > 0;
    return res;
}

SyncResult snapEventsToFrames(
    AssDocument& doc,
    const FrameTimeIndex& frameIndex,
    const std::vector<size_t>& selectedRows
) {
    SyncResult res;
    if (frameIndex.empty()) {
        return res;
    }
    const auto rows = resolveTargetRows(doc, selectedRows);
    for (size_t row : rows) {
        AssEvent ev = doc.eventAt(row);
        const int64_t oldStart = ev.start.milliseconds();
        const int64_t oldEnd = ev.end.milliseconds();
        const int64_t newStart = snapSingleTimeMs(oldStart, frameIndex);
        int64_t newEnd = snapSingleTimeMs(oldEnd, frameIndex);
        if (newEnd < newStart) {
            newEnd = newStart;
        }
        if (newStart != oldStart || newEnd != oldEnd) {
            ev.start = AssTime(newStart);
            ev.end = AssTime(newEnd);
            doc.setEvent(row, std::move(ev));
            ++res.modifiedLines;
        }
    }
    res.changed = res.modifiedLines > 0;
    return res;
}

SyncResult changeDocumentFps(
    AssDocument& doc,
    double oldFps,
    double newFps,
    int64_t anchorMs,
    const std::vector<size_t>& selectedRows
) {
    if (!std::isfinite(oldFps) || !std::isfinite(newFps) || oldFps <= 0.0 || newFps <= 0.0) {
        return {};
    }
    return scaleByRatio(doc, oldFps / newFps, anchorMs, selectedRows);
}

SyncResult scaleDocumentSpeed(
    AssDocument& doc,
    double speedPercent,
    int64_t anchorMs,
    const std::vector<size_t>& selectedRows
) {
    if (!std::isfinite(speedPercent) || speedPercent <= 0.0) {
        return {};
    }
    return scaleByRatio(doc, speedPercent / 100.0, anchorMs, selectedRows);
}

} // namespace aegicut::core

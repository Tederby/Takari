#include "ui/panels/TimelineCanvas.hpp"

#include "core/AssTime.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QHelpEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace aegicut::ui {

void TimelineCanvasWidget::cancelActiveDrag() {
    if (m_dragMode == DragMode::MarqueeSelect) {
        const int primary = m_marqueeBaseSelection.empty() ? -1 : *m_marqueeBaseSelection.begin();
        writeSelectionToModel(m_marqueeBaseSelection, primary);
        emitSelectionSnapshot();
    }
    m_dragMode = DragMode::None;
    m_dragRow = -1;
    m_rollLeftRow = -1;
    m_rollRightRow = -1;
    m_dragKaraokeIdx = -1;
    m_dragMarkerIdx = -1;
    m_dragThresholdCrossed = false;
    m_dragDuplicateOnRelease = false;
    m_dragRateStretchOnRelease = false;
    m_dragGroupOriginals.clear();
    m_dragGroupDeltaMs = 0;
    m_dragLayerDelta = 0;
    m_dragTargetAssLayer = -1;
    m_rippleDeltaMs = 0;
    m_slipDeltaMs = 0;
    m_slideDeltaMs = 0;
    m_slidePrevRow = -1;
    m_slideNextRow = -1;
    m_activeSnapGuideMs = -1;
    m_dragHudText.clear();
    setTool(m_tool);
    update();
}

bool TimelineCanvasWidget::shouldRenderKaraokeDividers() const noexcept {
    if (m_karaokeTapMs.size() < 2) {
        return false;
    }
    const int64_t spanMs = std::max<int64_t>(10, m_karaokeTapMs.back() - m_karaokeTapMs.front());
    const double spanPx = (static_cast<double>(spanMs) / 1000.0) * m_pxPerSec;
    return spanPx >= 36.0;
}

int TimelineCanvasWidget::assLayerAtY(int y) const {
    rebuildLaneLayout();
    const int virtualY = (y - kRulerHeight) + m_verticalScrollPx;
    if (virtualY < 0 || m_laneLayout.visualLanes.empty()) {
        return 0;
    }
    const int vIdx = std::clamp(
        virtualY / m_laneHeight,
        0,
        static_cast<int>(m_laneLayout.visualLanes.size()) - 1
    );
    return m_laneLayout.visualLanes[static_cast<size_t>(vIdx)].assLayer;
}


TimelineCanvasWidget::ClipHit TimelineCanvasWidget::hitTestClip(const QPoint& pos) const {
    ClipHit hit;
    if (!m_model || pos.x() <= kHeaderWidth || pos.y() <= kRulerHeight) {
        return hit;
    }

    const int subBottom = kRulerHeight + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return hit;
    }

    rebuildLaneLayout();
    const int virtualY = (pos.y() - kRulerHeight) + m_verticalScrollPx;
    if (virtualY < 0) {
        return hit;
    }
    const int visualLaneIdx = virtualY / m_laneHeight;
    if (visualLaneIdx < 0 || static_cast<size_t>(visualLaneIdx) >= m_laneLayout.visualLanes.size()) {
        return hit;
    }

    const int n = m_model->rowCount();
    for (int i = n - 1; i >= 0; --i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev || static_cast<size_t>(i) >= m_laneLayout.rowVisualLane.size() || isLayerHidden(ev->layer)) {
            continue;
        }
        if (m_laneLayout.rowVisualLane[static_cast<size_t>(i)] != visualLaneIdx) {
            continue;
        }
        const int x1 = timeToX(ev->start.milliseconds());
        const int x2 = std::max(x1 + 8, timeToX(ev->end.milliseconds()));
        if (pos.x() >= x1 - 2 && pos.x() <= x2 + 2) {
            hit.row = i;
            if (std::abs(pos.x() - x1) <= kEdgeGrabPx && (x2 - x1) > 14) {
                hit.edgeMode = DragMode::TrimLeft;
            } else if (std::abs(pos.x() - x2) <= kEdgeGrabPx && (x2 - x1) > 14) {
                hit.edgeMode = DragMode::TrimRight;
            } else {
                hit.edgeMode = DragMode::MoveClips;
            }
            return hit;
        }
    }
    return hit;
}

TimelineCanvasWidget::RollingHit TimelineCanvasWidget::hitTestRollingBoundary(const QPoint& pos) const {
    RollingHit hit;
    if (!m_model || pos.x() <= kHeaderWidth || pos.y() <= kRulerHeight) {
        return hit;
    }
    const int subBottom = kRulerHeight + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return hit;
    }
    rebuildLaneLayout();
    const int virtualY = (pos.y() - kRulerHeight) + m_verticalScrollPx;
    const int visualLaneIdx = virtualY / m_laneHeight;
    if (visualLaneIdx < 0 || static_cast<size_t>(visualLaneIdx) >= m_laneLayout.visualLanes.size()) {
        return hit;
    }
    const int targetLayer = m_laneLayout.visualLanes[static_cast<size_t>(visualLaneIdx)].assLayer;
    if (isLayerLocked(targetLayer) || isLayerHidden(targetLayer)) {
        return hit;
    }

    // Single-pass candidate collection near cursor X so RollingEdit hover stays O(n) instead of O(n^2).
    const int n = m_model->rowCount();
    const int maxDistPx = kEdgeGrabPx + 3;
    const int64_t cursorMs = xToTime(pos.x());
    const int64_t rightWindowMs =
        static_cast<int64_t>(std::ceil(static_cast<double>(maxDistPx + 2) * 1000.0 / m_pxPerSec)) + 50;

    struct LeftCand {
        int row{-1};
        int64_t endMs{0};
        int distPx{0};
    };
    struct RightCand {
        int row{-1};
        int64_t startMs{0};
    };
    std::vector<LeftCand> leftCands;
    std::vector<RightCand> rightCands;
    leftCands.reserve(4);
    rightCands.reserve(4);

    for (int i = 0; i < n; ++i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev || ev->layer != targetLayer) {
            continue;
        }
        const int64_t endMs = ev->end.milliseconds();
        const int dist = std::abs(pos.x() - timeToX(endMs));
        if (dist <= maxDistPx) {
            leftCands.push_back(LeftCand{i, endMs, dist});
        }
        const int64_t startMs = ev->start.milliseconds();
        if (std::abs(startMs - cursorMs) <= rightWindowMs) {
            rightCands.push_back(RightCand{i, startMs});
        }
    }

    int bestDist = maxDistPx;
    for (const auto& lc : leftCands) {
        if (lc.distPx > bestDist) {
            continue;
        }
        for (const auto& rc : rightCands) {
            if (rc.row == lc.row) {
                continue;
            }
            if (std::abs(rc.startMs - lc.endMs) <= 40) {
                bestDist = lc.distPx;
                hit.leftRow = lc.row;
                hit.rightRow = rc.row;
                hit.boundaryMs = lc.endMs;
            }
        }
    }
    return hit;
}

int TimelineCanvasWidget::hitTestKaraokeDivider(const QPoint& pos) const {
    if (!shouldRenderKaraokeDividers() || pos.x() <= kHeaderWidth) {
        return -1;
    }
    const int audioY = audioLaneTopY();
    if (pos.y() < audioY || pos.y() > audioY + m_audioLaneHeight) {
        return -1;
    }
    int bestIdx = -1;
    int bestDist = 7;
    for (size_t i = 0; i < m_karaokeTapMs.size(); ++i) {
        const int x = timeToX(m_karaokeTapMs[i]);
        const int dist = std::abs(pos.x() - x);
        if (dist <= bestDist) {
            bestDist = dist;
            bestIdx = static_cast<int>(i);
        }
    }
    return bestIdx;
}

int TimelineCanvasWidget::hitTestMarker(const QPoint& pos) const {
    if (m_markers.empty() || pos.x() <= kHeaderWidth || pos.y() > kRulerHeight + 4) {
        return -1;
    }
    int bestIdx = -1;
    int bestDist = 8;
    for (size_t i = 0; i < m_markers.size(); ++i) {
        const int mx = timeToX(m_markers[i].timeMs);
        const int dist = std::abs(pos.x() - mx);
        if (dist <= bestDist) {
            bestDist = dist;
            bestIdx = static_cast<int>(i);
        }
    }
    return bestIdx;
}

int TimelineCanvasWidget::hitTestHeaderLayer(const QPoint& pos) const {
    const int subTop = tracksTopY();
    if (pos.x() > kHeaderWidth || pos.y() <= subTop) {
        return -1;
    }
    const int subBottom = subTop + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return -1;
    }
    rebuildLaneLayout();
    const int virtualY = (pos.y() - subTop) + m_verticalScrollPx;
    const int vIdx = virtualY / m_laneHeight;
    if (vIdx < 0 || static_cast<size_t>(vIdx) >= m_laneLayout.visualLanes.size()) {
        return -1;
    }
    return m_laneLayout.visualLanes[static_cast<size_t>(vIdx)].assLayer;
}

bool TimelineCanvasWidget::handleTrackHeaderClick(const QPoint& pos) {
    const int subTop = tracksTopY();
    if (pos.x() > kHeaderWidth || pos.y() <= subTop) {
        return false;
    }
    const int subBottom = subTop + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return false;
    }
    rebuildLaneLayout();
    const int virtualY = (pos.y() - subTop) + m_verticalScrollPx;
    const int vIdx = virtualY / m_laneHeight;
    if (vIdx < 0 || static_cast<size_t>(vIdx) >= m_laneLayout.visualLanes.size()) {
        return false;
    }
    const auto& lane = m_laneLayout.visualLanes[static_cast<size_t>(vIdx)];
    if (lane.subLane != 0) {
        return false;
    }

    // Compact track header controls on right side of header: [S] Solo, [M] Mute, [L] Sync-Lock, [T] Target, [V] Eye/Hide
    const int y = subTop + vIdx * m_laneHeight - m_verticalScrollPx;
    const int btnW = 16;
    const int btnH = 18;
    const int cy = y + (m_laneHeight - btnH) / 2;
    const QRect soloRect(kHeaderWidth - 94, cy, btnW, btnH);
    const QRect muteRect(kHeaderWidth - 76, cy, btnW, btnH);
    const QRect syncLockRect(kHeaderWidth - 58, cy, btnW, btnH);
    const QRect targetRect(kHeaderWidth - 40, cy, btnW, btnH);
    const QRect eyeRect(kHeaderWidth - 22, cy, btnW, btnH);

    if (soloRect.contains(pos)) {
        setLayerSoloed(lane.assLayer, !isLayerSoloed(lane.assLayer));
        return true;
    }
    if (muteRect.contains(pos)) {
        setLayerMuted(lane.assLayer, !isLayerMuted(lane.assLayer));
        return true;
    }
    if (syncLockRect.contains(pos)) {
        setLayerSyncLocked(lane.assLayer, !isLayerSyncLocked(lane.assLayer));
        return true;
    }
    if (targetRect.contains(pos)) {
        if (m_untargetedLayers.contains(lane.assLayer)) {
            m_untargetedLayers.erase(lane.assLayer);
        } else {
            m_untargetedLayers.insert(lane.assLayer);
        }
        update();
        return true;
    }
    if (eyeRect.contains(pos)) {
        if (m_hiddenLayers.contains(lane.assLayer)) {
            m_hiddenLayers.erase(lane.assLayer);
        } else {
            m_hiddenLayers.insert(lane.assLayer);
        }
        emit layerVisibilityChanged();
        update();
        return true;
    }

    // Clicking the track label body toggles Follow Target Track (click again -> back to default consistent Follow)
    setFollowTargetLayer((m_followTargetLayer == lane.assLayer) ? -1 : lane.assLayer);
    return true;
}

QString TimelineCanvasWidget::trackHeaderTooltipAt(const QPoint& pos) const {
    const int subTop = tracksTopY();
    if (pos.x() > kHeaderWidth || pos.y() <= subTop) {
        return {};
    }
    const int subBottom = subTop + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return {};
    }
    rebuildLaneLayout();
    const int virtualY = (pos.y() - subTop) + m_verticalScrollPx;
    const int vIdx = virtualY / m_laneHeight;
    if (vIdx < 0 || static_cast<size_t>(vIdx) >= m_laneLayout.visualLanes.size()) {
        return {};
    }
    const auto& lane = m_laneLayout.visualLanes[static_cast<size_t>(vIdx)];
    if (lane.subLane != 0) {
        return QStringLiteral("<b>Overlap Sub-Lane (ASS Layer %1)</b><br>Automatically separates overlapping clips on the same layer.")
            .arg(lane.assLayer);
    }

    const int y = subTop + vIdx * m_laneHeight - m_verticalScrollPx;
    const int btnW = 16;
    const int btnH = 18;
    const int cy = y + (m_laneHeight - btnH) / 2;
    const QRect soloRect(kHeaderWidth - 94, cy, btnW, btnH);
    const QRect muteRect(kHeaderWidth - 76, cy, btnW, btnH);
    const QRect syncLockRect(kHeaderWidth - 58, cy, btnW, btnH);
    const QRect targetRect(kHeaderWidth - 40, cy, btnW, btnH);
    const QRect eyeRect(kHeaderWidth - 22, cy, btnW, btnH);

    if (soloRect.contains(pos)) {
        return QStringLiteral("<b>Solo Track (S)</b> — %1<br>Isolate this subtitle track in the timeline.")
            .arg(isLayerSoloed(lane.assLayer) ? QStringLiteral("ON") : QStringLiteral("OFF"));
    }
    if (muteRect.contains(pos)) {
        return QStringLiteral("<b>Mute Track (M)</b> — %1<br>Mute this track during playback/audition.")
            .arg(isLayerMuted(lane.assLayer) ? QStringLiteral("ON") : QStringLiteral("OFF"));
    }
    if (syncLockRect.contains(pos)) {
        return QStringLiteral("<b>Lock / Sync-Lock Track (L)</b> — %1<br>Prevent edits and ripple shifts on this track.")
            .arg((isLayerSyncLocked(lane.assLayer) || isLayerLocked(lane.assLayer)) ? QStringLiteral("ON") : QStringLiteral("OFF"));
    }
    if (targetRect.contains(pos)) {
        return QStringLiteral("<b>Track Target (T)</b> — %1<br>Include this track when cutting with <b>Ctrl+K</b> (when no single track is pinned).")
            .arg(isLayerTargeted(lane.assLayer) ? QStringLiteral("Targeted") : QStringLiteral("Untargeted"));
    }
    if (eyeRect.contains(pos)) {
        return QStringLiteral("<b>Track Visibility (V)</b> — %1<br>Show or hide subtitles from this track in the Program Monitor.")
            .arg(isLayerHidden(lane.assLayer) ? QStringLiteral("Hidden") : QStringLiteral("Visible"));
    }

    const bool pinned = (m_followTargetLayer == lane.assLayer);
    return QStringLiteral("<b>Track S%1 (ASS Layer %2)</b> — %3<br>Click to pin Follow &amp; <b>Ctrl+K</b> exclusively to this track (click again to clear). Right-click for track options.")
        .arg(lane.assLayer + 1)
        .arg(lane.assLayer)
        .arg(pinned ? QStringLiteral("Pinned") : QStringLiteral("Not pinned"));
}

bool TimelineCanvasWidget::event(QEvent* event) {
    if (event && event->type() == QEvent::ToolTip) {
        auto* he = static_cast<QHelpEvent*>(event);
        const QString tip = trackHeaderTooltipAt(he->pos());
        if (!tip.isEmpty()) {
            QToolTip::showText(he->globalPos(), tip, this);
        } else {
            QToolTip::hideText();
            event->ignore();
        }
        return true;
    }
    return QWidget::event(event);
}

int64_t TimelineCanvasWidget::snapTime(
    int64_t rawMs,
    const std::set<int>& ignoreRows,
    bool snapEnabled,
    bool includePlayhead,
    int64_t* snappedTargetOut
) const {
    if (snappedTargetOut) {
        *snappedTargetOut = -1;
    }
    if (!snapEnabled) {
        return std::max<int64_t>(0, rawMs);
    }

    const int64_t thresholdMs = std::max<int64_t>(20, static_cast<int64_t>(std::llround(8000.0 / m_pxPerSec)));
    int64_t bestMs = rawMs;
    int64_t bestDist = thresholdMs + 1;

    auto consider = [&](int64_t candidate) {
        const int64_t dist = std::abs(rawMs - candidate);
        if (dist < bestDist) {
            bestDist = dist;
            bestMs = candidate;
        }
    };

    if (includePlayhead) {
        consider(m_playheadMs);
    }
    for (const auto& m : m_markers) {
        consider(m.timeMs);
    }
    if (m_audioData) {
        const auto& kf = m_audioData->keyframeTimesMs;
        auto it = std::lower_bound(kf.begin(), kf.end(), rawMs - thresholdMs);
        while (it != kf.end() && *it <= rawMs + thresholdMs) {
            consider(*it);
            ++it;
        }
        if (!m_audioData->sceneChangeTimesMs.empty()) {
            int64_t snappedCut = -1;
            const int64_t sceneTarget = core::snapTimestampToSceneCut(
                rawMs,
                m_audioData->sceneChangeTimesMs,
                m_sceneSnapMode,
                thresholdMs,
                /*minGapMs=*/40,
                /*preferNext=*/false,
                &snappedCut
            );
            if (snappedCut >= 0) {
                consider(sceneTarget);
            }
        }
    }
    if (m_model) {
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            if (ignoreRows.contains(i)) {
                continue;
            }
            if (const auto* ev = m_model->eventAt(i)) {
                consider(ev->start.milliseconds());
                consider(ev->end.milliseconds());
            }
        }
    }

    if (bestDist <= thresholdMs) {
        if (snappedTargetOut) {
            *snappedTargetOut = bestMs;
        }
        return std::max<int64_t>(0, bestMs);
    }
    return std::max<int64_t>(0, rawMs);
}

int64_t TimelineCanvasWidget::applySnap(
    int64_t rawMs,
    const std::set<int>& ignoreRows,
    int64_t* snappedTargetOut
) const {
    return snapTime(rawMs, ignoreRows, m_snapEnabled, true, snappedTargetOut);
}

void TimelineCanvasWidget::selectTrackForwardFrom(int anchorRow, bool singleLayerOnly, bool backward) {
    if (!m_model) {
        return;
    }
    const auto* anchor = m_model->eventAt(anchorRow);
    if (!anchor) {
        return;
    }
    const int64_t pivotMs = anchor->start.milliseconds();
    const int anchorLayer = anchor->layer;
    std::set<int> nextSel;
    const int n = m_model->rowCount();
    for (int i = 0; i < n; ++i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev || isLayerLocked(ev->layer)) {
            continue;
        }
        if (singleLayerOnly && ev->layer != anchorLayer) {
            continue;
        }
        const bool match = backward
                               ? (ev->start.milliseconds() <= pivotMs)
                               : (ev->start.milliseconds() >= pivotMs);
        if (match) {
            nextSel.insert(i);
        }
    }
    writeSelectionToModel(nextSel, anchorRow);
    emitSelectionSnapshot();
}

void TimelineCanvasWidget::updateMarqueeSelection(const QRect& marqueeRect, bool additive) {
    std::set<int> nextSelection = additive ? m_marqueeBaseSelection : std::set<int>{};
    int lastHit = -1;

    if (m_model) {
        rebuildLaneLayout();
        const int subBottom = kRulerHeight + subtitleViewportHeight();
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            const auto* ev = m_model->eventAt(i);
            if (!ev || isLayerLocked(ev->layer) ||
                static_cast<size_t>(i) >= m_laneLayout.rowVisualLane.size()) {
                continue;
            }
            const int visualLaneIdx = m_laneLayout.rowVisualLane[static_cast<size_t>(i)];
            const int y = kRulerHeight + visualLaneIdx * m_laneHeight - m_verticalScrollPx;
            if (y + m_laneHeight < kRulerHeight || y > subBottom) {
                continue;
            }
            const int x1 = timeToX(ev->start.milliseconds());
            const int x2 = std::max(x1 + 6, timeToX(ev->end.milliseconds()));
            const QRect clipRect(x1, y + 3, std::max(6, x2 - x1), m_laneHeight - 6);
            if (clipRect.intersects(marqueeRect)) {
                nextSelection.insert(i);
                lastHit = i;
            }
        }
    }

    int nextPrimary = -1;
    if (lastHit >= 0) {
        nextPrimary = lastHit;
    } else if (!nextSelection.empty()) {
        nextPrimary = *nextSelection.begin();
    }
    writeSelectionToModel(nextSelection, nextPrimary);
    emitSelectionSnapshot();
}


void TimelineCanvasWidget::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    const Qt::KeyboardModifiers mods = event->modifiers();

    // Middle-button pan or Hand tool (H)
    if (event->button() == Qt::MiddleButton ||
        (event->button() == Qt::LeftButton && m_tool == TimelineTool::Hand)) {
        m_dragMode = DragMode::PanView;
        m_panOriginPos = pos;
        m_panOriginStartSec = m_viewStartSec;
        m_panOriginVertScroll = m_verticalScrollPx;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }

    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    // Vertical scrollbar drag / gutter jump on right edge of subtitle track area
    const QRect vThumb = verticalScrollThumbRect();
    if (!vThumb.isNull() && pos.x() >= width() - 12 && pos.y() > kRulerHeight && pos.y() < kRulerHeight + subtitleViewportHeight()) {
        if (!vThumb.contains(pos)) {
            const int maxScroll = maxVerticalScrollPx();
            const int travel = std::max(1, subtitleViewportHeight() - 4 - vThumb.height());
            const int targetTop = std::clamp(pos.y() - kRulerHeight - 2 - vThumb.height() / 2, 0, travel);
            m_verticalScrollPx = std::clamp(
                static_cast<int>(std::lround(static_cast<double>(targetTop) * static_cast<double>(maxScroll) / static_cast<double>(travel))),
                0, maxScroll
            );
            update();
        }
        m_dragMode = DragMode::ScrollVertical;
        m_vScrollDragOriginY = pos.y();
        m_vScrollDragOriginPx = m_verticalScrollPx;
        event->accept();
        return;
    }

    // Track header toggles (Target / Lock / Hide) or resizable V1/A1 divider drag
    const int videoLaneY = kRulerHeight + subtitleViewportHeight();
    if (std::abs(pos.y() - videoLaneY) <= 4) {
        m_dragMode = DragMode::ResizeAudioLane;
        m_audioResizeOriginY = pos.y();
        m_audioResizeOriginH = m_audioLaneHeight;
        setCursor(Qt::SplitVCursor);
        event->accept();
        return;
    }

    if (pos.x() <= kHeaderWidth) {
        if (handleTrackHeaderClick(pos)) {
            event->accept();
        }
        return;
    }

    // Top time ruler: click/drag marker diamond first, otherwise scrub playhead
    if (pos.y() <= kRulerHeight) {
        const int mIdx = hitTestMarker(pos);
        if (mIdx >= 0) {
            m_selectedMarkerIdx = mIdx;
            m_dragMode = DragMode::DragMarker;
            m_dragMarkerIdx = mIdx;
            m_dragMarkerPreviewMs = m_markers[static_cast<size_t>(mIdx)].timeMs;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_playheadMs = m_dragMarkerPreviewMs;
            emit playheadScrubbed(m_playheadMs);
            update();
            return;
        }
        m_selectedMarkerIdx = -1;
        m_dragMode = DragMode::ScrubPlayhead;
        // Playhead mouse scrub is free by default; hold Shift to snap playhead (Premiere Pro style)
        const bool snapOn = ((mods & Qt::ShiftModifier) != 0);
        const int64_t rawMs = xToTime(pos.x());
        int64_t guide = -1;
        m_playheadMs = snapTime(rawMs, {}, snapOn, false, &guide);
        m_activeSnapGuideMs = guide;
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    // Clicking outside ruler deselects any selected marker
    m_selectedMarkerIdx = -1;

    // Zoom Tool (Z): drag marquee region to zoom range to fit, or click / Alt+click to step zoom
    if (m_tool == TimelineTool::Zoom) {
        m_dragMode = DragMode::ZoomMarquee;
        m_marqueeOrigin = pos;
        m_marqueeCurrent = pos;
        m_dragStartPos = pos;
        m_dragThresholdCrossed = false;
        m_lastDragCursorPos = pos;
        m_dragHudText.clear();
        update();
        return;
    }

    // Draggable Karaoke Syllable Divider on A1 waveform/spectrogram lane
    const int kDivIdx = hitTestKaraokeDivider(pos);
    if (kDivIdx >= 0) {
        m_dragMode = DragMode::DragKaraokeDivider;
        m_dragKaraokeIdx = kDivIdx;
        m_dragKaraokePreviewMs = m_karaokeTapMs[static_cast<size_t>(kDivIdx)];
        m_dragStartPos = pos;
        m_dragThresholdCrossed = false;
        setCursor(Qt::SizeHorCursor);
        update();
        return;
    }

    // Empty V1 (Video/KF) or A1 (Audio) lane click/drag scrubs playhead (NEVER starts subtitle marquee!)
    if (pos.y() >= videoLaneY) {
        m_dragMode = DragMode::ScrubPlayhead;
        // Playhead mouse scrub is free by default; hold Shift to snap playhead
        const bool snapOn = ((mods & Qt::ShiftModifier) != 0);
        const int64_t rawMs = xToTime(pos.x());
        int64_t guide = -1;
        m_playheadMs = snapTime(rawMs, {}, snapOn, false, &guide);
        m_activeSnapGuideMs = guide;
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    const bool tlLocked = m_model && m_model->isTranslatorMode();

    // Rolling Edit Tool (N) or Ctrl+Drag shared boundary (Aegisub bridge)
    if (!tlLocked &&
        (m_tool == TimelineTool::RollingEdit || ((mods & Qt::ControlModifier) != 0 && m_tool == TimelineTool::Select))) {
        const auto rollHit = hitTestRollingBoundary(pos);
        if (rollHit.leftRow >= 0 && rollHit.rightRow >= 0) {
            m_dragMode = DragMode::RollingEdit;
            m_rollLeftRow = rollHit.leftRow;
            m_rollRightRow = rollHit.rightRow;
            m_rollPreviewMs = rollHit.boundaryMs;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            setCursor(Qt::SizeHorCursor);
            update();
            return;
        }
    }

    const bool toggleMod = (mods & (Qt::ControlModifier | Qt::ShiftModifier)) != 0;

    // Razor Tool (C): Shift+Click slices across all unlocked tracks
    if (!tlLocked && m_tool == TimelineTool::Razor && (mods & Qt::ShiftModifier) != 0) {
        const int64_t splitMs = applySnap(xToTime(pos.x()), {});
        emit razorSplitAllRequested(splitMs);
        return;
    }

    const ClipHit hit = hitTestClip(pos);
    if (hit.row >= 0) {
        const auto* hitEv = m_model->eventAt(hit.row);
        if (hitEv && isLayerLocked(hitEv->layer)) {
            return;
        }

        if (m_tool == TimelineTool::TrackSelectForward || m_tool == TimelineTool::TrackSelectBackward) {
            const bool singleLayer = (mods & Qt::ShiftModifier) != 0;
            const bool defaultBackward = (m_tool == TimelineTool::TrackSelectBackward);
            const bool backward = ((mods & Qt::AltModifier) != 0) ? !defaultBackward : defaultBackward;
            selectTrackForwardFrom(hit.row, singleLayer, backward);
            return;
        }

        if (m_tool == TimelineTool::Razor) {
            setSelectedRow(hit.row);
            emitSelectionSnapshot();
            if (tlLocked) {
                return;
            }
            const int64_t rawMs = xToTime(pos.x());
            const int64_t splitMs = applySnap(rawMs, {hit.row});
            emit razorSplitRequested(hit.row, splitMs);
            return;
        }

        if (m_tool == TimelineTool::RippleEdit && hitEv) {
            setSelectedRow(hit.row);
            emitSelectionSnapshot();
            if (tlLocked) {
                return;
            }
            const int x1 = timeToX(hitEv->start.milliseconds());
            const int x2 = timeToX(hitEv->end.milliseconds());
            const bool nearerStart = (std::abs(pos.x() - x1) < std::abs(pos.x() - x2));
            m_dragMode = nearerStart ? DragMode::RippleEditLeft : DragMode::RippleEditRight;
            m_dragRow = hit.row;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_dragOriginalEvent = *hitEv;
            m_previewStartMs = hitEv->start.milliseconds();
            m_previewEndMs = hitEv->end.milliseconds();
            m_rippleDeltaMs = 0;
            m_activeSnapGuideMs = -1;
            setCursor(Qt::SizeHorCursor);
            update();
            return;
        }

        if (m_tool == TimelineTool::Slip && hitEv) {
            setSelectedRow(hit.row);
            emitSelectionSnapshot();
            if (tlLocked) {
                return;
            }
            m_dragMode = DragMode::SlipClip;
            m_dragRow = hit.row;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_dragOriginalEvent = *hitEv;
            m_dragAnchorMs = xToTime(pos.x());
            m_slipDeltaMs = 0;
            m_activeSnapGuideMs = -1;
            setCursor(Qt::SizeHorCursor);
            update();
            return;
        }

        if (m_tool == TimelineTool::Slide && hitEv) {
            setSelectedRow(hit.row);
            emitSelectionSnapshot();
            if (tlLocked) {
                return;
            }
            m_dragMode = DragMode::SlideClip;
            m_dragRow = hit.row;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_dragOriginalEvent = *hitEv;
            m_dragAnchorMs = xToTime(pos.x());
            m_slipDeltaMs = 0;
    m_slideDeltaMs = 0;
            m_slidePrevRow = -1;
            m_slideNextRow = -1;
            const int64_t origStart = hitEv->start.milliseconds();
            const int64_t origEnd = hitEv->end.milliseconds();
            int64_t prevDist = 41;
            int64_t nextDist = 41;
            const int nRows = m_model->rowCount();
            for (int r = 0; r < nRows; ++r) {
                if (r == hit.row) continue;
                const auto* ev = m_model->eventAt(r);
                if (!ev || ev->layer != hitEv->layer) continue;
                const int64_t dPrev = std::abs(ev->end.milliseconds() - origStart);
                if (dPrev < prevDist && ev->start.milliseconds() < origStart) {
                    prevDist = dPrev;
                    m_slidePrevRow = r;
                }
                const int64_t dNext = std::abs(ev->start.milliseconds() - origEnd);
                if (dNext < nextDist && ev->end.milliseconds() > origEnd) {
                    nextDist = dNext;
                    m_slideNextRow = r;
                }
            }
            m_activeSnapGuideMs = -1;
            setCursor(Qt::SizeHorCursor);
            update();
            return;
        }

        if (toggleMod) {
            std::set<int> nextSel = selectedRows();
            int nextPrimary = -1;
            if (nextSel.contains(hit.row)) {
                nextSel.erase(hit.row);
                nextPrimary = nextSel.empty() ? -1 : *nextSel.rbegin();
            } else {
                nextSel.insert(hit.row);
                nextPrimary = hit.row;
            }
            writeSelectionToModel(nextSel, nextPrimary);
            emitSelectionSnapshot();
            return;
        }

        // Preserve multi-selection if clicking an already-selected clip to group-drag or group-trim it
        if (!selectedRows().contains(hit.row)) {
            writeSelectionToModel({hit.row}, hit.row);
            emitSelectionSnapshot();
        } else {
            writeSelectionToModel(selectedRows(), hit.row);
            emitSelectionSnapshot();
        }

        if (tlLocked) {
            return;
        }

        if (const auto* ev = m_model->eventAt(hit.row)) {
            m_dragMode = hit.edgeMode;
            m_dragRow = hit.row;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_dragDuplicateOnRelease = (m_dragMode == DragMode::MoveClips && (mods & Qt::AltModifier) != 0);
            m_dragRateStretchOnRelease =
                ((m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight) &&
                 (mods & Qt::AltModifier) != 0);
            m_dragOriginalEvent = *ev;
            m_dragAnchorMs = xToTime(pos.x());
            m_previewStartMs = ev->start.milliseconds();
            m_previewEndMs = ev->end.milliseconds();
            m_activeSnapGuideMs = -1;
            m_dragGroupDeltaMs = 0;
            m_dragLayerDelta = 0;
            m_dragTargetAssLayer = ev->layer;
            m_dragGroupOriginals.clear();
            for (const int r : selectedRows()) {
                if (const auto* sev = m_model->eventAt(r); sev && !isLayerLocked(sev->layer)) {
                    m_dragGroupOriginals.emplace(r, *sev);
                }
            }
            update();
        }
        return;
    }

    // Do not clear selection with marquee when non-Select tools click empty subtitle area
    if (m_tool != TimelineTool::Select) {
        return;
    }

    // Empty subtitle area: Marquee / Rubber-Band selection (does NOT move playhead)
    m_dragMode = DragMode::MarqueeSelect;
    m_marqueeOrigin = pos;
    m_marqueeCurrent = pos;
    m_marqueeAdditive = toggleMod;
    m_marqueeBaseSelection = selectedRows();
    if (!m_marqueeAdditive) {
        writeSelectionToModel({}, -1);
        emitSelectionSnapshot();
    }
    update();
}

void TimelineCanvasWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();

    if (m_dragMode == DragMode::ScrollVertical) {
        const int maxScroll = maxVerticalScrollPx();
        const QRect vThumb = verticalScrollThumbRect();
        const int travel = std::max(1, subtitleViewportHeight() - 4 - vThumb.height());
        const int dy = pos.y() - m_vScrollDragOriginY;
        const int nextPx = m_vScrollDragOriginPx +
                           static_cast<int>(std::lround(static_cast<double>(dy) * static_cast<double>(maxScroll) / static_cast<double>(travel)));
        m_verticalScrollPx = std::clamp(nextPx, 0, maxScroll);
        update();
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::ResizeAudioLane) {
        const int dy = m_audioResizeOriginY - pos.y();
        setAudioLaneHeight(m_audioResizeOriginH + dy);
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::PanView) {
        const int dx = pos.x() - m_panOriginPos.x();
        const int dy = pos.y() - m_panOriginPos.y();
        m_viewStartSec = m_panOriginStartSec - static_cast<double>(dx) / m_pxPerSec;
        clampViewStart();
        m_verticalScrollPx = std::clamp(m_panOriginVertScroll - dy, 0, maxVerticalScrollPx());
        emit viewRangeChanged();
        update();
        return;
    }

    if (m_dragMode == DragMode::ScrubPlayhead) {
        // Playhead mouse scrub is free by default; hold Shift to snap playhead
        const bool snapOn = ((event->modifiers() & Qt::ShiftModifier) != 0);
        const int64_t rawMs = xToTime(pos.x());
        int64_t guide = -1;
        m_playheadMs = snapTime(rawMs, {}, snapOn, false, &guide);
        m_activeSnapGuideMs = guide;
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    if (m_dragMode == DragMode::DragMarker && m_dragMarkerIdx >= 0) {
        if (!m_dragThresholdCrossed) {
            if ((pos - m_dragStartPos).manhattanLength() < 4) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        const bool snapOn = effectiveSnapEnabled(event->modifiers());
        int64_t guide = -1;
        m_dragMarkerPreviewMs = snapTime(xToTime(pos.x()), {}, snapOn, true, &guide);
        m_activeSnapGuideMs = guide;
        m_playheadMs = m_dragMarkerPreviewMs;
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    if (m_dragMode == DragMode::MarqueeSelect) {
        m_marqueeCurrent = pos;
        const QRect box = QRect(m_marqueeOrigin, m_marqueeCurrent).normalized();
        updateMarqueeSelection(box, m_marqueeAdditive);
        update();
        return;
    }

    if (m_dragMode == DragMode::ZoomMarquee) {
        m_marqueeCurrent = pos;
        m_lastDragCursorPos = pos;
        if (!m_dragThresholdCrossed && std::abs(pos.x() - m_dragStartPos.x()) >= 8) {
            m_dragThresholdCrossed = true;
        }
        if (m_dragThresholdCrossed) {
            const int64_t t1 = xToTime(std::min(m_marqueeOrigin.x(), m_marqueeCurrent.x()));
            const int64_t t2 = xToTime(std::max(m_marqueeOrigin.x(), m_marqueeCurrent.x()));
            m_dragHudText = QStringLiteral("Zoom %1 → %2")
                                .arg(QString::fromStdString(core::AssTime(t1).toString()),
                                     QString::fromStdString(core::AssTime(t2).toString()));
        }
        update();
        return;
    }

    if (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx >= 0) {
        if (!m_dragThresholdCrossed) {
            if ((pos - m_dragStartPos).manhattanLength() < 3) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        const bool snapOn = ((event->modifiers() & Qt::ShiftModifier) != 0) ? !m_snapEnabled : m_snapEnabled;
        int64_t guide = -1;
        m_dragKaraokePreviewMs = snapTime(xToTime(pos.x()), {}, snapOn, true, &guide);
        m_activeSnapGuideMs = guide;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("Syllable %1")
                            .arg(QString::fromStdString(core::AssTime(m_dragKaraokePreviewMs).toString()));
        emit karaokeBoundaryDragged(m_dragKaraokeIdx, m_dragKaraokePreviewMs, false);
        update();
        return;
    }

    if ((m_dragMode == DragMode::RippleEditLeft || m_dragMode == DragMode::RippleEditRight) && m_dragRow >= 0) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(4, QApplication::startDragDistance() / 2);
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        const bool snapOn = effectiveSnapEnabled(event->modifiers());
        int64_t guide = -1;
        const int64_t snapped = snapTime(xToTime(pos.x()), {m_dragRow}, snapOn, true, &guide);
        const int64_t origStart = m_dragOriginalEvent.start.milliseconds();
        const int64_t origEnd = m_dragOriginalEvent.end.milliseconds();
        if (m_dragMode == DragMode::RippleEditLeft) {
            const int64_t clampedStart = std::clamp<int64_t>(snapped, 0, std::max<int64_t>(0, origEnd - 10));
            int64_t delta = clampedStart - origStart;
            if (delta < 0 && m_model) {
                const int n = m_model->rowCount();
                for (int i = 0; i < n; ++i) {
                    if (i == m_dragRow) continue;
                    const auto* ev = m_model->eventAt(i);
                    if (!ev || ev->layer != m_dragOriginalEvent.layer || isLayerLocked(ev->layer)) continue;
                    if (ev->end.milliseconds() <= origStart) {
                        delta = std::max(delta, -ev->start.milliseconds());
                    }
                }
            }
            m_previewStartMs = origStart + delta;
            m_previewEndMs = origEnd;
            m_rippleDeltaMs = delta;
        } else {
            m_previewStartMs = origStart;
            m_previewEndMs = std::max<int64_t>(origStart + 10, snapped);
            m_rippleDeltaMs = m_previewEndMs - origEnd;
        }
        m_activeSnapGuideMs = guide;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("Ripple Δ %1%2s")
                            .arg(m_rippleDeltaMs >= 0 ? QStringLiteral("+") : QString())
                            .arg(static_cast<double>(m_rippleDeltaMs) / 1000.0, 0, 'f', 2);
        update();
        return;
    }

    if (m_dragMode == DragMode::SlipClip && m_dragRow >= 0) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(4, QApplication::startDragDistance() / 2);
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        const int64_t rawDelta = xToTime(pos.x()) - m_dragAnchorMs;
        m_slipDeltaMs = rawDelta;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("Slip Δ %1%2ms")
                            .arg(m_slipDeltaMs >= 0 ? QStringLiteral("+") : QString())
                            .arg(m_slipDeltaMs);
        emit clipSlipped(m_dragRow, m_slipDeltaMs, false);
        update();
        return;
    }

    if (m_dragMode == DragMode::SlideClip && m_dragRow >= 0) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(4, QApplication::startDragDistance() / 2);
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        const int64_t origStart = m_dragOriginalEvent.start.milliseconds();
        const int64_t origEnd = m_dragOriginalEvent.end.milliseconds();
        const int64_t rawDelta = std::max(xToTime(pos.x()) - m_dragAnchorMs, -origStart);
        const bool snapOn = ((event->modifiers() & Qt::ShiftModifier) != 0) ? !m_snapEnabled : m_snapEnabled;

        const std::set<int> ignored{m_dragRow};
        const int64_t candLeft = origStart + rawDelta;
        const int64_t candRight = origEnd + rawDelta;
        int64_t guideLeft = -1;
        int64_t guideRight = -1;
        const int64_t snappedLeft = snapTime(candLeft, ignored, snapOn, true, &guideLeft);
        const int64_t snappedRight = snapTime(candRight, ignored, snapOn, true, &guideRight);

        int64_t finalDelta = rawDelta;
        int64_t chosenGuide = -1;
        if (guideLeft >= 0 && guideRight >= 0) {
            if (std::abs(snappedLeft - candLeft) <= std::abs(snappedRight - candRight)) {
                finalDelta = snappedLeft - origStart;
                chosenGuide = guideLeft;
            } else {
                finalDelta = snappedRight - origEnd;
                chosenGuide = guideRight;
            }
        } else if (guideLeft >= 0) {
            finalDelta = snappedLeft - origStart;
            chosenGuide = guideLeft;
        } else if (guideRight >= 0) {
            finalDelta = snappedRight - origEnd;
            chosenGuide = guideRight;
        }

        int64_t minDelta = -origStart;
        if (m_slidePrevRow >= 0 && m_model) {
            if (const auto* pev = m_model->eventAt(m_slidePrevRow)) {
                minDelta = std::max(minDelta, (pev->start.milliseconds() + 10) - origStart);
            }
        }
        int64_t clampedDelta = std::max(finalDelta, minDelta);
        if (m_slideNextRow >= 0 && m_model) {
            if (const auto* nev = m_model->eventAt(m_slideNextRow)) {
                const int64_t maxDelta = (nev->end.milliseconds() - 10) - origEnd;
                clampedDelta = std::clamp(clampedDelta, minDelta, std::max(minDelta, maxDelta));
            }
        }
        m_slideDeltaMs = clampedDelta;
        m_activeSnapGuideMs = chosenGuide;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("Slide Δ %1%2s")
                            .arg(m_slideDeltaMs >= 0 ? QStringLiteral("+") : QString())
                            .arg(static_cast<double>(m_slideDeltaMs) / 1000.0, 0, 'f', 2);
        update();
        return;
    }

    if (m_dragMode == DragMode::RollingEdit && m_rollLeftRow >= 0 && m_rollRightRow >= 0) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(4, QApplication::startDragDistance() / 2);
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        const bool snapOn = effectiveSnapEnabled(event->modifiers());
        int64_t guide = -1;
        const int64_t snapped = snapTime(xToTime(pos.x()), {m_rollLeftRow, m_rollRightRow}, snapOn, true, &guide);
        const auto* leftEv = m_model->eventAt(m_rollLeftRow);
        const auto* rightEv = m_model->eventAt(m_rollRightRow);
        if (leftEv && rightEv) {
            const int64_t minMs = leftEv->start.milliseconds() + 10;
            const int64_t maxMs = rightEv->end.milliseconds() - 10;
            m_rollPreviewMs = std::clamp(snapped, minMs, std::max(minMs, maxMs));
            m_activeSnapGuideMs = guide;
            m_lastDragCursorPos = pos;
            m_dragHudText = QStringLiteral("Roll %1")
                                .arg(QString::fromStdString(core::AssTime(m_rollPreviewMs).toString()));
            update();
        }
        return;
    }

    if (m_dragMode == DragMode::MoveClips && m_dragRow >= 0 && !m_dragGroupOriginals.empty()) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(6, QApplication::startDragDistance());
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        // Re-evaluate Alt (Duplicate) live mid-drag!
        m_dragDuplicateOnRelease = ((event->modifiers() & Qt::AltModifier) != 0);

        const int64_t curMs = xToTime(pos.x());
        int64_t rawDelta = curMs - m_dragAnchorMs;

        // Clamp horizontal delta so earliest selected clip never moves below 0ms
        int64_t earliestStart = std::numeric_limits<int64_t>::max();
        int lowestLayer = std::numeric_limits<int>::max();
        for (const auto& [r, orig] : m_dragGroupOriginals) {
            earliestStart = std::min(earliestStart, orig.start.milliseconds());
            lowestLayer = std::min(lowestLayer, orig.layer);
        }
        rawDelta = std::max(rawDelta, -earliestStart);

        // Accurate ASS layer mapping across overlap sub-lanes (respects locked destination layers!)
        const int hoveredAssLayer = assLayerAtY(pos.y());
        const int candidateLayerDelta = std::max(hoveredAssLayer - m_dragOriginalEvent.layer, -lowestLayer);
        bool destLocked = false;
        for (const auto& [r, orig] : m_dragGroupOriginals) {
            (void)r;
            if (isLayerLocked(std::max(0, orig.layer + candidateLayerDelta))) {
                destLocked = true;
                break;
            }
        }
        m_dragLayerDelta = destLocked ? 0 : candidateLayerDelta;

        // Dual-edge magnetic snap
        std::set<int> ignored;
        for (const auto& [r, _] : m_dragGroupOriginals) {
            ignored.insert(r);
        }

        const bool snapOn = effectiveSnapEnabled(event->modifiers());
        const int64_t candLeft = m_dragOriginalEvent.start.milliseconds() + rawDelta;
        const int64_t candRight = m_dragOriginalEvent.end.milliseconds() + rawDelta;
        int64_t guideLeft = -1;
        int64_t guideRight = -1;
        const int64_t snappedLeft = snapTime(candLeft, ignored, snapOn, true, &guideLeft);
        const int64_t snappedRight = snapTime(candRight, ignored, snapOn, true, &guideRight);

        int64_t finalDelta = rawDelta;
        int64_t chosenGuide = -1;
        if (guideLeft >= 0 && guideRight >= 0) {
            if (std::abs(snappedLeft - candLeft) <= std::abs(snappedRight - candRight)) {
                finalDelta = snappedLeft - m_dragOriginalEvent.start.milliseconds();
                chosenGuide = guideLeft;
            } else {
                finalDelta = snappedRight - m_dragOriginalEvent.end.milliseconds();
                chosenGuide = guideRight;
            }
        } else if (guideLeft >= 0) {
            finalDelta = snappedLeft - m_dragOriginalEvent.start.milliseconds();
            chosenGuide = guideLeft;
        } else if (guideRight >= 0) {
            finalDelta = snappedRight - m_dragOriginalEvent.end.milliseconds();
            chosenGuide = guideRight;
        }

        m_dragGroupDeltaMs = std::max(finalDelta, -earliestStart);
        m_activeSnapGuideMs = chosenGuide;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("%1 Δ %2%3s%4")
                            .arg(m_dragDuplicateOnRelease ? QStringLiteral("Dup") : QStringLiteral("Move"))
                            .arg(m_dragGroupDeltaMs >= 0 ? QStringLiteral("+") : QString())
                            .arg(static_cast<double>(m_dragGroupDeltaMs) / 1000.0, 0, 'f', 2)
                            .arg(m_dragLayerDelta != 0
                                     ? QStringLiteral("  L%1").arg(std::max(0, m_dragOriginalEvent.layer + m_dragLayerDelta))
                                     : QString());
        update();
        return;
    }

    if (m_dragMode == DragMode::TrimLeft && m_dragRow >= 0) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(6, QApplication::startDragDistance());
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        m_dragRateStretchOnRelease = ((event->modifiers() & Qt::AltModifier) != 0);
        const bool snapOn = effectiveSnapEnabled(event->modifiers());
        int64_t snappedGuide = -1;
        const int64_t raw = xToTime(pos.x());
        std::set<int> ignored;
        for (const auto& kv : m_dragGroupOriginals) ignored.insert(kv.first);
        if (ignored.empty()) ignored.insert(m_dragRow);
        const int64_t snapped = snapTime(raw, ignored, snapOn, true, &snappedGuide);
        m_previewStartMs = std::clamp<int64_t>(snapped, 0, std::max<int64_t>(0, m_dragOriginalEvent.end.milliseconds() - 10));
        m_previewEndMs = m_dragOriginalEvent.end.milliseconds();
        m_dragGroupDeltaMs = m_previewStartMs - m_dragOriginalEvent.start.milliseconds();
        m_activeSnapGuideMs = snappedGuide;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("%1 %2 (%3%4s)")
                            .arg(m_dragRateStretchOnRelease ? QStringLiteral("Stretch Start") : QStringLiteral("Start"))
                            .arg(QString::fromStdString(core::AssTime(m_previewStartMs).toString()))
                            .arg(m_dragGroupDeltaMs >= 0 ? QStringLiteral("+") : QString())
                            .arg(static_cast<double>(m_dragGroupDeltaMs) / 1000.0, 0, 'f', 2);
        update();
        return;
    }

    if (m_dragMode == DragMode::TrimRight && m_dragRow >= 0) {
        if (!m_dragThresholdCrossed) {
            const int threshold = std::max(6, QApplication::startDragDistance());
            if ((pos - m_dragStartPos).manhattanLength() < threshold) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        m_dragRateStretchOnRelease = ((event->modifiers() & Qt::AltModifier) != 0);
        const bool snapOn = effectiveSnapEnabled(event->modifiers());
        int64_t snappedGuide = -1;
        const int64_t raw = xToTime(pos.x());
        std::set<int> ignored;
        for (const auto& kv : m_dragGroupOriginals) ignored.insert(kv.first);
        if (ignored.empty()) ignored.insert(m_dragRow);
        const int64_t snapped = snapTime(raw, ignored, snapOn, true, &snappedGuide);
        m_previewStartMs = m_dragOriginalEvent.start.milliseconds();
        m_previewEndMs = std::max<int64_t>(m_dragOriginalEvent.start.milliseconds() + 10, snapped);
        m_dragGroupDeltaMs = m_previewEndMs - m_dragOriginalEvent.end.milliseconds();
        m_activeSnapGuideMs = snappedGuide;
        m_lastDragCursorPos = pos;
        m_dragHudText = QStringLiteral("%1 %2 (%3%4s)")
                            .arg(m_dragRateStretchOnRelease ? QStringLiteral("Stretch End") : QStringLiteral("End"))
                            .arg(QString::fromStdString(core::AssTime(m_previewEndMs).toString()))
                            .arg(m_dragGroupDeltaMs >= 0 ? QStringLiteral("+") : QString())
                            .arg(static_cast<double>(m_dragGroupDeltaMs) / 1000.0, 0, 'f', 2);
        update();
        return;
    }

    // Hover feedback (locked tracks -> ForbiddenCursor, karaoke dividers, clips, rolling edges)
    const int kHover = hitTestKaraokeDivider(pos);
    const ClipHit clipHover = hitTestClip(pos);
    const int videoLaneY = kRulerHeight + subtitleViewportHeight();
    const bool inRazorBody = (m_tool == TimelineTool::Razor &&
                              pos.x() > kHeaderWidth && pos.x() < width() &&
                              pos.y() > kRulerHeight && pos.y() < videoLaneY);
    const int nextHoverX = inRazorBody ? pos.x() : -1;
    const bool hoverChanged = (kHover != m_hoverKaraokeIdx || clipHover.row != m_hoverRow || nextHoverX != m_hoverX);
    m_hoverKaraokeIdx = kHover;
    m_hoverRow = clipHover.row;
    m_hoverX = nextHoverX;
    if (hoverChanged) {
        update();
    }

    const bool hoveredLocked = (clipHover.row >= 0 && m_model && m_model->eventAt(clipHover.row) &&
                                isLayerLocked(m_model->eventAt(clipHover.row)->layer));
    if (std::abs(pos.y() - videoLaneY) <= 4) {
        setCursor(Qt::SplitVCursor);
    } else if (kHover >= 0) {
        setCursor(Qt::SizeHorCursor);
    } else if (hoveredLocked) {
        setCursor(Qt::ForbiddenCursor);
    } else if (m_tool == TimelineTool::Razor) {
        setCursor(Qt::SplitHCursor);
    } else if (m_tool == TimelineTool::Hand) {
        setCursor(Qt::OpenHandCursor);
    } else if (m_tool == TimelineTool::Zoom) {
        setCursor(Qt::CrossCursor);
    } else if (m_tool == TimelineTool::RippleEdit || m_tool == TimelineTool::Slide) {
        setCursor(clipHover.row >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
    } else if (m_tool == TimelineTool::RollingEdit) {
        const auto roll = hitTestRollingBoundary(pos);
        setCursor(roll.leftRow >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
    } else if (pos.y() <= kRulerHeight && pos.x() > kHeaderWidth) {
        setCursor(Qt::PointingHandCursor);
    } else if (clipHover.edgeMode == DragMode::TrimLeft || clipHover.edgeMode == DragMode::TrimRight) {
        setCursor(Qt::SizeHorCursor);
    } else if (clipHover.edgeMode == DragMode::MoveClips) {
        setCursor(Qt::OpenHandCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

void TimelineCanvasWidget::mouseReleaseEvent(QMouseEvent* event) {
    if ((m_dragMode == DragMode::ResizeAudioLane || m_dragMode == DragMode::ScrollVertical) &&
        event->button() == Qt::LeftButton) {
        m_dragMode = DragMode::None;
        setTool(m_tool);
        event->accept();
        return;
    }

    if (m_dragMode == DragMode::PanView &&
        (event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton)) {
        m_dragMode = DragMode::None;
        setTool(m_tool);
        event->accept();
        return;
    }

    if (event->button() == Qt::LeftButton) {
        if (m_dragMode == DragMode::ScrubPlayhead) {
            const int64_t finalMs = m_playheadMs;
            m_dragMode = DragMode::None;
            m_activeSnapGuideMs = -1;
            emit playheadScrubFinished(finalMs);
            update();
            QWidget::mouseReleaseEvent(event);
            return;
        }
        if (m_dragMode == DragMode::ZoomMarquee) {
            if (m_dragThresholdCrossed) {
                const int x1 = std::max(kHeaderWidth + 1, std::min(m_marqueeOrigin.x(), m_marqueeCurrent.x()));
                const int x2 = std::max(x1 + 8, std::max(m_marqueeOrigin.x(), m_marqueeCurrent.x()));
                const double tStart = static_cast<double>(xToTime(x1)) / 1000.0;
                const double tEnd = static_cast<double>(xToTime(x2)) / 1000.0;
                if (tEnd - tStart >= 0.2) {
                    setViewRange(tStart, tEnd - tStart);
                }
            } else {
                const QPoint pos = event->position().toPoint();
                const double anchorSec = static_cast<double>(xToTime(pos.x())) / 1000.0;
                const double factor = ((event->modifiers() & Qt::AltModifier) != 0) ? (1.0 / 1.4) : 1.4;
                const double minPx = minPixelsPerSecond();
                m_pxPerSec = std::clamp(m_pxPerSec * factor, minPx, 600.0);
                if (m_pxPerSec <= minPx + 1e-6) {
                    m_viewStartSec = 0.0;
                } else {
                    m_viewStartSec = anchorSec - static_cast<double>(pos.x() - kHeaderWidth) / m_pxPerSec;
                }
                clampViewStart();
                emit viewRangeChanged();
            }
        } else if (m_dragMode == DragMode::DragMarker && m_dragMarkerIdx >= 0) {
            if (m_dragThresholdCrossed) {
                emit markerMoved(m_dragMarkerIdx, m_dragMarkerPreviewMs);
            } else {
                emit playheadScrubFinished(m_playheadMs);
            }
        } else if (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx >= 0) {
            if (m_dragThresholdCrossed) {
                emit karaokeBoundaryDragged(m_dragKaraokeIdx, m_dragKaraokePreviewMs, true);
            }
        } else if (m_dragThresholdCrossed &&
                   (m_dragMode == DragMode::RippleEditLeft || m_dragMode == DragMode::RippleEditRight) &&
                   m_dragRow >= 0 && m_rippleDeltaMs != 0 && m_model && m_undoStack) {
            core::AssDocument before = m_model->document();
            core::AssDocument after = before;
            const bool editStart = (m_dragMode == DragMode::RippleEditLeft);
            const core::AssTime edgeTarget(editStart ? m_previewStartMs : m_previewEndMs);
            const auto res = core::rippleEditEdge(
                after, static_cast<size_t>(m_dragRow), editStart, edgeTarget, m_lockedLayers, false
            );
            if (res.changed) {
                m_undoStack->push(new DocumentSnapshotCommand(
                    m_model, std::move(before), std::move(after), QStringLiteral("Ripple Edit Clip")
                ));
            }
        } else if (m_dragThresholdCrossed && m_dragMode == DragMode::SlipClip &&
                   m_dragRow >= 0 && m_slipDeltaMs != 0 && m_model && m_undoStack) {
            core::AssDocument before = m_model->document();
            core::AssDocument after = before;
            const auto res = core::slipEventKaraokeOrContent(after, static_cast<size_t>(m_dragRow), m_slipDeltaMs);
            if (res.changed) {
                m_undoStack->push(new DocumentSnapshotCommand(
                    m_model, std::move(before), std::move(after), QStringLiteral("Slip Subtitle Clip")
                ));
            }
            emit clipSlipped(m_dragRow, m_slipDeltaMs, true);
        } else if (m_dragThresholdCrossed && m_dragMode == DragMode::SlideClip &&
                   m_dragRow >= 0 && m_slideDeltaMs != 0 && m_model && m_undoStack) {
            core::AssDocument before = m_model->document();
            core::AssDocument after = before;
            const auto res = core::slideEvent(after, static_cast<size_t>(m_dragRow), m_slideDeltaMs, m_lockedLayers);
            if (res.changed) {
                m_undoStack->push(new DocumentSnapshotCommand(
                    m_model, std::move(before), std::move(after), QStringLiteral("Slide Subtitle Clip")
                ));
            }
        } else if (m_dragThresholdCrossed && m_dragMode == DragMode::RollingEdit &&
                   m_rollLeftRow >= 0 && m_rollRightRow >= 0 && m_model && m_undoStack) {
            core::AssDocument before = m_model->document();
            core::AssDocument after = before;
            const auto res = core::rollingEditBoundary(
                after,
                static_cast<size_t>(m_rollLeftRow),
                static_cast<size_t>(m_rollRightRow),
                core::AssTime(m_rollPreviewMs)
            );
            if (res.changed) {
                m_undoStack->push(new DocumentSnapshotCommand(
                    m_model,
                    std::move(before),
                    std::move(after),
                    QStringLiteral("Rolling Edit Boundary")
                ));
            }
        } else if (m_dragThresholdCrossed && m_dragMode == DragMode::MoveClips &&
                   (m_dragGroupDeltaMs != 0 || m_dragLayerDelta != 0) &&
                   !m_dragGroupOriginals.empty() && m_model && m_undoStack) {
            if (m_dragDuplicateOnRelease) {
                // Alt+Drag: duplicate selected clips at new time/layer
                core::AssDocument before = m_model->document();
                core::AssDocument after = before;
                std::set<int> newSelection;
                size_t insertPos = after.eventCount();
                for (const auto& [row, orig] : m_dragGroupOriginals) {
                    (void)row;
                    core::AssEvent dup = orig;
                    const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                    dup.start = core::AssTime(newStart);
                    dup.end = core::AssTime(newStart + orig.durationMs());
                    dup.layer = std::max(0, orig.layer + m_dragLayerDelta);
                    after.insertEvent(insertPos, std::move(dup));
                    newSelection.insert(static_cast<int>(insertPos));
                    ++insertPos;
                }
                m_undoStack->push(new DocumentSnapshotCommand(
                    m_model,
                    std::move(before),
                    std::move(after),
                    QStringLiteral("Duplicate %1 Subtitle Clip%2")
                        .arg(m_dragGroupOriginals.size())
                        .arg(m_dragGroupOriginals.size() == 1 ? QString() : QStringLiteral("s"))
                ));
                const int nextPrimary = newSelection.empty() ? -1 : *newSelection.begin();
                writeSelectionToModel(newSelection, nextPrimary);
                emitSelectionSnapshot();
            } else {
                // Apply moves and check for collisions against non-moved clips on the same layer
                const int64_t deltaMs = m_dragGroupDeltaMs;
                const int layerDelta = m_dragLayerDelta;
                bool anyMoved = false;
                bool hasCollision = false;
                std::vector<size_t> movedIndices;
                movedIndices.reserve(m_dragGroupOriginals.size());
                for (const auto& [row, orig] : m_dragGroupOriginals) {
                    const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + deltaMs);
                    const int64_t newEnd = newStart + orig.durationMs();
                    const int newLayer = std::max(0, orig.layer + layerDelta);
                    if (newStart != orig.start.milliseconds() || newEnd != orig.end.milliseconds() || newLayer != orig.layer) {
                        anyMoved = true;
                    }
                    movedIndices.push_back(static_cast<size_t>(row));
                    const int n = m_model->rowCount();
                    for (int otherIdx = 0; otherIdx < n; ++otherIdx) {
                        if (m_dragGroupOriginals.contains(otherIdx)) {
                            continue;
                        }
                        if (const auto* other = m_model->eventAt(otherIdx);
                            other && other->layer == newLayer &&
                            newStart < other->end.milliseconds() && other->start.milliseconds() < newEnd) {
                            hasCollision = true;
                        }
                    }
                }

                if (anyMoved && hasCollision) {
                    core::AssDocument before = m_model->document();
                    core::AssDocument after = before;
                    for (const auto& [row, orig] : m_dragGroupOriginals) {
                        if (row < 0 || static_cast<size_t>(row) >= after.eventCount()) continue;
                        core::AssEvent updated = orig;
                        const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + deltaMs);
                        updated.start = core::AssTime(newStart);
                        updated.end = core::AssTime(newStart + orig.durationMs());
                        updated.layer = std::max(0, orig.layer + layerDelta);
                        after.setEvent(static_cast<size_t>(row), std::move(updated));
                    }
                    const auto colRes = core::resolveClipCollisions(after, movedIndices, m_collisionMode, m_lockedLayers);
                    const QString desc = (m_collisionMode == core::ClipCollisionMode::OverwriteTrim)
                                             ? QStringLiteral("Move & Overwrite Subtitle Clip%1").arg(m_dragGroupOriginals.size() == 1 ? QString() : QStringLiteral("s"))
                                             : QStringLiteral("Move Subtitle Clip%1 to Free Track").arg(m_dragGroupOriginals.size() == 1 ? QString() : QStringLiteral("s"));
                    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after), desc));
                    if (!colRes.affectedRows.empty()) {
                        std::set<int> nextSel;
                        for (const size_t r : colRes.affectedRows) {
                            nextSel.insert(static_cast<int>(r));
                        }
                        writeSelectionToModel(nextSel, static_cast<int>(colRes.activeRow));
                        emitSelectionSnapshot();
                    }
                } else if (anyMoved && m_dragGroupOriginals.size() == 1) {
                    const auto& [row, orig] = *m_dragGroupOriginals.begin();
                    core::AssEvent updated = orig;
                    const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + deltaMs);
                    updated.start = core::AssTime(newStart);
                    updated.end = core::AssTime(newStart + orig.durationMs());
                    updated.layer = std::max(0, orig.layer + layerDelta);
                    m_undoStack->push(new EditEventCommand(
                        m_model,
                        row,
                        orig,
                        updated,
                        QStringLiteral("Move Subtitle Clip")
                    ));
                } else if (anyMoved) {
                    std::vector<BatchEditEventsCommand::RowChange> changes;
                    changes.reserve(m_dragGroupOriginals.size());
                    for (const auto& [row, orig] : m_dragGroupOriginals) {
                        core::AssEvent updated = orig;
                        const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + deltaMs);
                        updated.start = core::AssTime(newStart);
                        updated.end = core::AssTime(newStart + orig.durationMs());
                        updated.layer = std::max(0, orig.layer + layerDelta);
                        if (updated.start != orig.start || updated.end != orig.end || updated.layer != orig.layer) {
                            changes.push_back(BatchEditEventsCommand::RowChange{row, orig, std::move(updated)});
                        }
                    }
                    if (!changes.empty()) {
                        const size_t count = changes.size();
                        m_undoStack->push(new BatchEditEventsCommand(
                            m_model,
                            std::move(changes),
                            QStringLiteral("Move %1 Subtitle Clips").arg(count)
                        ));
                    }
                }
            }
        } else if (m_dragThresholdCrossed &&
                   (m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight) &&
                   m_dragRow >= 0 && m_model && m_undoStack) {
            if (m_dragGroupOriginals.size() > 1) {
                if (m_dragRateStretchOnRelease) {
                    core::AssDocument before = m_model->document();
                    core::AssDocument after = before;
                    bool anyChanged = false;
                    for (const auto& [row, orig] : m_dragGroupOriginals) {
                        core::AssTime nextStart = orig.start;
                        core::AssTime nextEnd = orig.end;
                        if (m_dragMode == DragMode::TrimLeft) {
                            nextStart = core::AssTime(std::clamp<int64_t>(
                                orig.start.milliseconds() + m_dragGroupDeltaMs,
                                0,
                                std::max<int64_t>(0, orig.end.milliseconds() - 10)
                            ));
                        } else {
                            nextEnd = core::AssTime(std::max<int64_t>(
                                orig.start.milliseconds() + 10,
                                orig.end.milliseconds() + m_dragGroupDeltaMs
                            ));
                        }
                        if (core::rateStretchEvent(after, static_cast<size_t>(row), nextStart, nextEnd).changed) {
                            anyChanged = true;
                        }
                    }
                    if (anyChanged) {
                        const size_t count = m_dragGroupOriginals.size();
                        m_undoStack->push(new DocumentSnapshotCommand(
                            m_model,
                            std::move(before),
                            std::move(after),
                            QStringLiteral("Rate Stretch %1 Subtitle Clips").arg(count)
                        ));
                    }
                } else {
                    std::vector<BatchEditEventsCommand::RowChange> changes;
                    changes.reserve(m_dragGroupOriginals.size());
                    for (const auto& [row, orig] : m_dragGroupOriginals) {
                        core::AssEvent updated = orig;
                        if (m_dragMode == DragMode::TrimLeft) {
                            const int64_t nextStart = std::clamp<int64_t>(
                                orig.start.milliseconds() + m_dragGroupDeltaMs,
                                0,
                                std::max<int64_t>(0, orig.end.milliseconds() - 10)
                            );
                            updated.start = core::AssTime(nextStart);
                        } else {
                            const int64_t nextEnd = std::max<int64_t>(
                                orig.start.milliseconds() + 10,
                                orig.end.milliseconds() + m_dragGroupDeltaMs
                            );
                            updated.end = core::AssTime(nextEnd);
                        }
                        if (updated.start != orig.start || updated.end != orig.end) {
                            changes.push_back(BatchEditEventsCommand::RowChange{row, orig, std::move(updated)});
                        }
                    }
                    if (!changes.empty()) {
                        const size_t count = changes.size();
                        m_undoStack->push(new BatchEditEventsCommand(
                            m_model,
                            std::move(changes),
                            QStringLiteral("Trim %1 Subtitle Clips").arg(count)
                        ));
                    }
                }
            } else if (m_dragRateStretchOnRelease) {
                core::AssDocument before = m_model->document();
                core::AssDocument after = before;
                const auto res = core::rateStretchEvent(
                    after,
                    static_cast<size_t>(m_dragRow),
                    core::AssTime(m_previewStartMs),
                    core::AssTime(m_previewEndMs)
                );
                if (res.changed) {
                    m_undoStack->push(new DocumentSnapshotCommand(
                        m_model,
                        std::move(before),
                        std::move(after),
                        QStringLiteral("Rate Stretch Subtitle Clip")
                    ));
                }
            } else {
                core::AssEvent updated = m_dragOriginalEvent;
                updated.start = core::AssTime(m_previewStartMs);
                updated.end = core::AssTime(m_previewEndMs);
                if (updated.start != m_dragOriginalEvent.start || updated.end != m_dragOriginalEvent.end) {
                    m_undoStack->push(new EditEventCommand(
                        m_model,
                        m_dragRow,
                        m_dragOriginalEvent,
                        updated,
                        QStringLiteral("Trim Subtitle Clip")
                    ));
                }
            }
        }

        m_dragMode = DragMode::None;
        m_dragRow = -1;
        m_rollLeftRow = -1;
        m_rollRightRow = -1;
        m_dragKaraokeIdx = -1;
        m_dragMarkerIdx = -1;
        m_dragThresholdCrossed = false;
        m_dragDuplicateOnRelease = false;
        m_dragRateStretchOnRelease = false;
        m_dragGroupOriginals.clear();
        m_dragGroupDeltaMs = 0;
        m_dragLayerDelta = 0;
        m_dragTargetAssLayer = -1;
        m_rippleDeltaMs = 0;
        m_slipDeltaMs = 0;
    m_slideDeltaMs = 0;
        m_slidePrevRow = -1;
        m_slideNextRow = -1;
        m_activeSnapGuideMs = -1;
        m_dragHudText.clear();
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

void TimelineCanvasWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QPoint pos = event->position().toPoint();
        const int mIdx = hitTestMarker(pos);
        if (mIdx >= 0 && static_cast<size_t>(mIdx) < m_markers.size()) {
            cancelActiveDrag();
            bool ok = false;
            const QString newLabel = QInputDialog::getText(
                this,
                QStringLiteral("Rename Marker"),
                QStringLiteral("Marker label:"),
                QLineEdit::Normal,
                m_markers[static_cast<size_t>(mIdx)].label,
                &ok
            );
            if (ok) {
                emit markerRenamed(mIdx, newLabel.trimmed());
            }
            event->accept();
            return;
        }
        const ClipHit hit = hitTestClip(pos);
        if (hit.row >= 0) {
            cancelActiveDrag();
            emit clipDoubleClicked(hit.row);
            event->accept();
            return;
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

void TimelineCanvasWidget::contextMenuEvent(QContextMenuEvent* event) {
    const QPoint pos = event->pos();

    // 1. Right-click on Track Header column (Premiere Pro track management menu)
    if (pos.x() <= kHeaderWidth) {
        const int clickedLayer = hitTestHeaderLayer(pos);
        QMenu menu(this);
        menu.addAction(QStringLiteral("Add Subtitle Track"), this, [this]() {
            addNewSubtitleTrack();
        });
        menu.addAction(QStringLiteral("Delete Empty Tracks"), this, [this]() {
            deleteEmptyTracks();
        });

        if (clickedLayer >= 0) {
            menu.addSeparator();
            menu.addAction(QStringLiteral("Select All Clips on Layer %1").arg(clickedLayer), this, [this, clickedLayer]() {
                selectAllClipsOnLayer(clickedLayer);
            });
            auto* targetAct = menu.addAction(QStringLiteral("Target Track (Layer %1)").arg(clickedLayer));
            targetAct->setCheckable(true);
            targetAct->setChecked(isLayerTargeted(clickedLayer));
            connect(targetAct, &QAction::triggered, this, [this, clickedLayer](bool checked) {
                if (checked) m_untargetedLayers.erase(clickedLayer);
                else m_untargetedLayers.insert(clickedLayer);
                update();
            });

            auto* lockAct = menu.addAction(QStringLiteral("Lock Track (Layer %1)").arg(clickedLayer));
            lockAct->setCheckable(true);
            lockAct->setChecked(isLayerLocked(clickedLayer));
            connect(lockAct, &QAction::triggered, this, [this, clickedLayer](bool checked) {
                if (checked) m_lockedLayers.insert(clickedLayer);
                else m_lockedLayers.erase(clickedLayer);
                update();
            });

            auto* hideAct = menu.addAction(QStringLiteral("Hide Track Output (Layer %1)").arg(clickedLayer));
            hideAct->setCheckable(true);
            hideAct->setChecked(isLayerHidden(clickedLayer));
            connect(hideAct, &QAction::triggered, this, [this, clickedLayer](bool checked) {
                if (checked) m_hiddenLayers.insert(clickedLayer);
                else m_hiddenLayers.erase(clickedLayer);
                emit layerVisibilityChanged();
                update();
            });

            menu.addSeparator();
            auto* delTrackAct = menu.addAction(QStringLiteral("Delete Track Layer %1 (and its clips)").arg(clickedLayer));
            connect(delTrackAct, &QAction::triggered, this, [this, clickedLayer]() {
                emit deleteTrackRequested(clickedLayer);
            });
        }

        menu.addSeparator();
        auto* heightMenu = menu.addMenu(QStringLiteral("Track Height"));
        heightMenu->addAction(QStringLiteral("Compact (24 px)"), this, [this]() { setLaneHeight(24); });
        heightMenu->addAction(QStringLiteral("Normal (28 px)"), this, [this]() { setLaneHeight(28); });
        heightMenu->addAction(QStringLiteral("Expanded (40 px)"), this, [this]() { setLaneHeight(40); });

        menu.exec(event->globalPos());
        event->accept();
        return;
    }

    // 2. Right-click on Marker diamond or Top Ruler
    if (pos.y() <= kRulerHeight + 4) {
        const int mIdx = hitTestMarker(pos);
        QMenu menu(this);
        if (mIdx >= 0 && static_cast<size_t>(mIdx) < m_markers.size()) {
            m_selectedMarkerIdx = mIdx;
            update();
            const int64_t mMs = m_markers[static_cast<size_t>(mIdx)].timeMs;
            menu.addAction(QStringLiteral("Jump to Marker (%1)")
                               .arg(QString::fromStdString(core::AssTime(mMs).toString())),
                           this, [this, mMs]() {
                               m_playheadMs = mMs;
                               emit playheadScrubbed(mMs);
                               update();
                           });
            menu.addAction(QStringLiteral("Rename Marker..."), this, [this, mIdx]() {
                if (static_cast<size_t>(mIdx) >= m_markers.size()) return;
                bool ok = false;
                const QString lbl = QInputDialog::getText(
                    this,
                    QStringLiteral("Rename Marker"),
                    QStringLiteral("Marker label:"),
                    QLineEdit::Normal,
                    m_markers[static_cast<size_t>(mIdx)].label,
                    &ok
                );
                if (ok) {
                    emit markerRenamed(mIdx, lbl.trimmed());
                }
            });
            menu.addAction(QStringLiteral("Split Active Clip at This Marker"), this, [this, mMs]() {
                emit splitAtSingleMarkerRequested(mMs);
            });
            menu.addSeparator();
            menu.addAction(QStringLiteral("Delete Marker\tDel"), this, [this, mIdx]() {
                emit markerDeleted(mIdx);
            });
            menu.addAction(QStringLiteral("Clear All Markers"), this, [this]() {
                emit clearAllMarkersRequested();
            });
        } else {
            const int64_t clickMs = xToTime(pos.x());
            menu.addAction(QStringLiteral("Add Marker Here (%1)")
                               .arg(QString::fromStdString(core::AssTime(clickMs).toString())),
                           this, [this, clickMs]() {
                               emit markerAddedAt(clickMs);
                           });
            if (!m_markers.empty()) {
                menu.addAction(QStringLiteral("Clear All Markers"), this, [this]() {
                    emit clearAllMarkersRequested();
                });
            }
        }
        menu.exec(event->globalPos());
        event->accept();
        return;
    }

    // 3. Right-click on A1 Audio / V1 Video lane
    const int videoLaneY = kRulerHeight + subtitleViewportHeight();
    if (pos.y() >= videoLaneY) {
        QMenu menu(this);
        auto* waveAct = menu.addAction(QStringLiteral("A1: PCM Waveform"));
        waveAct->setCheckable(true);
        waveAct->setChecked(m_audioMode == AudioDisplayMode::Waveform);
        connect(waveAct, &QAction::triggered, this, [this]() {
            setAudioDisplayMode(AudioDisplayMode::Waveform);
            emit audioDisplayModeChanged(AudioDisplayMode::Waveform);
        });
        auto* specAct = menu.addAction(QStringLiteral("A1: 64-bin FFT Spectrogram"));
        specAct->setCheckable(true);
        specAct->setChecked(m_audioMode == AudioDisplayMode::Spectrogram);
        connect(specAct, &QAction::triggered, this, [this]() {
            setAudioDisplayMode(AudioDisplayMode::Spectrogram);
            emit audioDisplayModeChanged(AudioDisplayMode::Spectrogram);
        });
        menu.addSeparator();
        auto* snapAct = menu.addAction(QStringLiteral("Magnetic Snapping\tS"));
        snapAct->setCheckable(true);
        snapAct->setChecked(m_snapEnabled);
        connect(snapAct, &QAction::triggered, this, &TimelineCanvasWidget::snappingToggledRequested);
        menu.addAction(QStringLiteral("Zoom to Fit\t\\"), this, &TimelineCanvasWidget::zoomToFit);
        menu.exec(event->globalPos());
        event->accept();
        return;
    }

    // 4. Right-click on a Subtitle Clip (single or multi-selected)
    const ClipHit hit = hitTestClip(pos);
    if (hit.row >= 0 && m_model) {
        if (!selectedRows().contains(hit.row)) {
            writeSelectionToModel({hit.row}, hit.row);
            emitSelectionSnapshot();
        }
        const int64_t clickMs = applySnap(xToTime(pos.x()), {hit.row});
        QMenu menu(this);
        menu.addAction(QStringLiteral("Split at Cursor (%1)")
                           .arg(QString::fromStdString(core::AssTime(clickMs).toString())),
                       this, [this, row = hit.row, clickMs]() {
                           emit razorSplitRequested(row, clickMs);
                       });
        menu.addAction(QStringLiteral("Split at Playhead\tCtrl+K"), this, &TimelineCanvasWidget::clipSplitAtPlayheadRequested);
        menu.addSeparator();
        menu.addAction(QStringLiteral("Duplicate Selected\tCtrl+D"), this, &TimelineCanvasWidget::clipDuplicateRequested);
        menu.addAction(QStringLiteral("Enable / Disable (Comment)\tShift+E"), this, &TimelineCanvasWidget::clipToggleCommentRequested);

        auto* styleMenu = menu.addMenu(QStringLiteral("Assign Style"));
        for (const auto& st : m_model->document().styles()) {
            const QString sName = QString::fromStdString(st.name);
            styleMenu->addAction(sName, this, [this, sName]() {
                emit clipAssignStyleRequested(sName);
            });
        }

        menu.addSeparator();
        menu.addAction(QStringLiteral("Delete Selected\tDel"), this, &TimelineCanvasWidget::clipDeleteRequested);
        menu.addAction(QStringLiteral("Ripple Delete Selected\tShift+Del"), this, &TimelineCanvasWidget::clipRippleDeleteRequested);
        menu.exec(event->globalPos());
        event->accept();
        return;
    }

    // 5. Right-click on Empty Subtitle Lane space
    {
        const int64_t clickMs = applySnap(xToTime(pos.x()), {});
        const int layer = assLayerAtY(pos.y());
        QMenu menu(this);
        menu.addAction(QStringLiteral("Insert Subtitle Here (%1, L%2)")
                           .arg(QString::fromStdString(core::AssTime(clickMs).toString()))
                           .arg(layer),
                       this, [this, clickMs, layer]() {
                           emit clipInsertRequested(clickMs, layer);
                       });
        menu.addAction(QStringLiteral("Add Subtitle Track"), this, [this]() {
            addNewSubtitleTrack();
        });
        menu.addSeparator();
        menu.addAction(QStringLiteral("Zoom to Fit\t\\"), this, &TimelineCanvasWidget::zoomToFit);
        menu.exec(event->globalPos());
        event->accept();
        return;
    }
}

void TimelineCanvasWidget::focusOutEvent(QFocusEvent* event) {
    if (m_dragMode != DragMode::None) {
        cancelActiveDrag();
    }
    QWidget::focusOutEvent(event);
}

void TimelineCanvasWidget::leaveEvent(QEvent* event) {
    if (m_hoverRow >= 0 || m_hoverKaraokeIdx >= 0 || m_hoverX >= 0) {
        m_hoverRow = -1;
        m_hoverKaraokeIdx = -1;
        m_hoverX = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

void TimelineCanvasWidget::wheelEvent(QWheelEvent* event) {
    const QPoint angle = event->angleDelta();
    const int deltaY = angle.y();
    const int deltaX = angle.x();
    if (deltaY == 0 && deltaX == 0) {
        return;
    }

    const Qt::KeyboardModifiers mods = event->modifiers();
    const QPoint pos = event->position().toPoint();
    const bool overHeader = (pos.x() <= kHeaderWidth);
    const int altDelta = (std::abs(deltaY) >= std::abs(deltaX)) ? deltaY : deltaX;

    // 2D HoverZone Routing (Zero ambiguous modifier flips):
    // Zone A: Left Track Header Column
    if (overHeader) {
        if ((mods & Qt::AltModifier) != 0 && altDelta != 0) {
            // Alt+Wheel over Track Header -> resize subtitle track height
            setLaneHeight(m_laneHeight + (altDelta > 0 ? 4 : -4));
        } else if ((mods & Qt::ShiftModifier) != 0 && altDelta != 0) {
            // Shift+Wheel over Track Header -> resize A1 audio lane height
            setAudioLaneHeight(m_audioLaneHeight + (altDelta > 0 ? 8 : -8));
        } else if (deltaY != 0) {
            // Bare / Ctrl Wheel over Track Header -> vertical track scroll
            m_verticalScrollPx = std::clamp(
                m_verticalScrollPx + (deltaY > 0 ? -m_laneHeight : m_laneHeight),
                0, maxVerticalScrollPx()
            );
            update();
        }
        event->accept();
        return;
    }

    // Zone B: Timeline Canvas & Ruler (x > kHeaderWidth)
    // Alt + Wheel = Horizontal Zoom anchored under mouse cursor (zooms out all the way to full sequence fit)
    if ((mods & Qt::AltModifier) != 0 && (mods & Qt::ShiftModifier) == 0 && altDelta != 0) {
        const int cursorX = static_cast<int>(event->position().x());
        const double anchorSec = static_cast<double>(xToTime(cursorX)) / 1000.0;
        const double factor = (altDelta > 0) ? 1.2 : (1.0 / 1.2);
        const double minPx = minPixelsPerSecond();
        m_pxPerSec = std::clamp(m_pxPerSec * factor, minPx, 600.0);
        if (m_pxPerSec <= minPx + 1e-6) {
            m_viewStartSec = 0.0;
        } else {
            m_viewStartSec = anchorSec - static_cast<double>(cursorX - kHeaderWidth) / m_pxPerSec;
        }
        clampViewStart();
        emit viewRangeChanged();
        update();
        event->accept();
        return;
    }

    // Ctrl + Wheel = Vertical Track Scroll ALWAYS (never silently swaps to lane height resize)
    if ((mods & Qt::ControlModifier) != 0 && deltaY != 0) {
        const int maxV = maxVerticalScrollPx();
        if (maxV > 0) {
            const int stepPx = (deltaY > 0) ? -m_laneHeight : m_laneHeight;
            m_verticalScrollPx = std::clamp(m_verticalScrollPx + stepPx, 0, maxV);
            update();
        }
        event->accept();
        return;
    }

    // Shift + Wheel over A1 Audio lane = resize A1 height; elsewhere = 3x fast horizontal pan
    if ((mods & Qt::ShiftModifier) != 0 && pos.y() >= audioLaneTopY() && deltaY != 0) {
        setAudioLaneHeight(m_audioLaneHeight + (deltaY > 0 ? 8 : -8));
        event->accept();
        return;
    }

    // Bare Wheel = horizontal pan; Shift+Wheel = 3x fast horizontal pan; touchpad horizontal wheel
    const int primaryDelta = (deltaX != 0 && deltaY == 0) ? deltaX : deltaY;
    const double speedMult = ((mods & Qt::ShiftModifier) != 0) ? 3.0 : 1.0;
    const double stepSec = (primaryDelta > 0 ? -1.0 : 1.0) * (120.0 * speedMult / m_pxPerSec);
    m_viewStartSec += stepSec;
    clampViewStart();
    emit viewRangeChanged();
    update();
    event->accept();
}

} // namespace aegicut::ui

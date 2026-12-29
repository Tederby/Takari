#include "ui/panels/TimelineCanvas.hpp"

#include "core/AssTime.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace aegicut::ui {

void TimelineCanvasWidget::cancelActiveDrag() {
    if (m_dragMode == DragMode::MarqueeSelect) {
        m_selectedRows = m_marqueeBaseSelection;
        m_selectedRow = m_selectedRows.empty() ? -1 : *m_selectedRows.begin();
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
    m_dragGroupOriginals.clear();
    m_dragGroupDeltaMs = 0;
    m_dragLayerDelta = 0;
    m_activeSnapGuideMs = -1;
    setTool(m_tool);
    update();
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
        if (!ev || static_cast<size_t>(i) >= m_laneLayout.rowVisualLane.size()) {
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
    if (isLayerLocked(targetLayer)) {
        return hit;
    }

    // Find a left clip whose end is near pos.x() AND a right clip on the same layer whose start matches it
    const int n = m_model->rowCount();
    int bestDist = kEdgeGrabPx + 3;
    for (int i = 0; i < n; ++i) {
        const auto* leftEv = m_model->eventAt(i);
        if (!leftEv || leftEv->layer != targetLayer) {
            continue;
        }
        const int endX = timeToX(leftEv->end.milliseconds());
        const int dist = std::abs(pos.x() - endX);
        if (dist > bestDist) {
            continue;
        }
        for (int j = 0; j < n; ++j) {
            if (i == j) continue;
            const auto* rightEv = m_model->eventAt(j);
            if (!rightEv || rightEv->layer != targetLayer) {
                continue;
            }
            if (std::abs(rightEv->start.milliseconds() - leftEv->end.milliseconds()) <= 40) {
                bestDist = dist;
                hit.leftRow = i;
                hit.rightRow = j;
                hit.boundaryMs = leftEv->end.milliseconds();
            }
        }
    }
    return hit;
}

int TimelineCanvasWidget::hitTestKaraokeDivider(const QPoint& pos) const {
    if (m_karaokeTapMs.empty() || pos.x() <= kHeaderWidth) {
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
    if (pos.x() > kHeaderWidth || pos.y() <= kRulerHeight) {
        return -1;
    }
    const int subBottom = kRulerHeight + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return -1;
    }
    rebuildLaneLayout();
    const int virtualY = (pos.y() - kRulerHeight) + m_verticalScrollPx;
    const int vIdx = virtualY / m_laneHeight;
    if (vIdx < 0 || static_cast<size_t>(vIdx) >= m_laneLayout.visualLanes.size()) {
        return -1;
    }
    return m_laneLayout.visualLanes[static_cast<size_t>(vIdx)].assLayer;
}

bool TimelineCanvasWidget::handleTrackHeaderClick(const QPoint& pos) {
    if (pos.x() > kHeaderWidth || pos.y() <= kRulerHeight) {
        return false;
    }
    const int subBottom = kRulerHeight + subtitleViewportHeight();
    if (pos.y() >= subBottom) {
        return false;
    }
    rebuildLaneLayout();
    const int virtualY = (pos.y() - kRulerHeight) + m_verticalScrollPx;
    const int vIdx = virtualY / m_laneHeight;
    if (vIdx < 0 || static_cast<size_t>(vIdx) >= m_laneLayout.visualLanes.size()) {
        return false;
    }
    const auto& lane = m_laneLayout.visualLanes[static_cast<size_t>(vIdx)];
    if (lane.subLane != 0) {
        return false;
    }

    // Compact track header controls on right side of header: [T] [L] [E]
    const int y = kRulerHeight + vIdx * m_laneHeight - m_verticalScrollPx;
    const int btnSize = 18;
    const int cy = y + (m_laneHeight - btnSize) / 2;
    const QRect targetRect(kHeaderWidth - 62, cy, btnSize, btnSize);
    const QRect lockRect(kHeaderWidth - 42, cy, btnSize, btnSize);
    const QRect eyeRect(kHeaderWidth - 22, cy, btnSize, btnSize);

    if (targetRect.contains(pos)) {
        if (m_untargetedLayers.contains(lane.assLayer)) {
            m_untargetedLayers.erase(lane.assLayer);
        } else {
            m_untargetedLayers.insert(lane.assLayer);
        }
        update();
        return true;
    }
    if (lockRect.contains(pos)) {
        if (m_lockedLayers.contains(lane.assLayer)) {
            m_lockedLayers.erase(lane.assLayer);
        } else {
            m_lockedLayers.insert(lane.assLayer);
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
    return false;
}

int64_t TimelineCanvasWidget::applySnap(
    int64_t rawMs,
    const std::set<int>& ignoreRows,
    int64_t* snappedTargetOut
) const {
    if (snappedTargetOut) {
        *snappedTargetOut = -1;
    }
    if (!m_snapEnabled) {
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

    consider(m_playheadMs);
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
    m_selectedRows = std::move(nextSel);
    m_selectedRow = anchorRow;
    emitSelectionSnapshot();
    update();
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

    m_selectedRows = std::move(nextSelection);
    if (lastHit >= 0) {
        m_selectedRow = lastHit;
    } else if (!m_selectedRows.empty()) {
        m_selectedRow = *m_selectedRows.begin();
    } else {
        m_selectedRow = -1;
    }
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

    // Vertical scrollbar drag on right edge of subtitle track area
    const QRect vThumb = verticalScrollThumbRect();
    if (!vThumb.isNull() && pos.x() >= width() - 12 && pos.y() > kRulerHeight && pos.y() < kRulerHeight + subtitleViewportHeight()) {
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
        m_playheadMs = xToTime(pos.x());
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    // Clicking outside ruler deselects any selected marker
    m_selectedMarkerIdx = -1;

    // Zoom Tool (Z): click zooms in, Alt+click zooms out anchored on cursor
    if (m_tool == TimelineTool::Zoom) {
        const double anchorSec = static_cast<double>(xToTime(pos.x())) / 1000.0;
        const double factor = ((mods & Qt::AltModifier) != 0) ? (1.0 / 1.4) : 1.4;
        m_pxPerSec = std::clamp(m_pxPerSec * factor, 8.0, 600.0);
        m_viewStartSec = std::max(0.0, anchorSec - static_cast<double>(pos.x() - kHeaderWidth) / m_pxPerSec);
        emit viewRangeChanged();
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

    // Rolling Edit Tool (N) or Ctrl+Drag shared boundary (Aegisub bridge)
    if (m_tool == TimelineTool::RollingEdit || ((mods & Qt::ControlModifier) != 0 && m_tool == TimelineTool::Select)) {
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
    if (m_tool == TimelineTool::Razor && (mods & Qt::ShiftModifier) != 0) {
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

        if (m_tool == TimelineTool::TrackSelectForward) {
            const bool singleLayer = (mods & Qt::ShiftModifier) != 0;
            const bool backward = (mods & Qt::AltModifier) != 0;
            selectTrackForwardFrom(hit.row, singleLayer, backward);
            return;
        }

        if (m_tool == TimelineTool::Razor) {
            setSelectedRow(hit.row);
            emitSelectionSnapshot();
            const int64_t rawMs = xToTime(pos.x());
            const int64_t splitMs = applySnap(rawMs, {hit.row});
            emit razorSplitRequested(hit.row, splitMs);
            return;
        }

        if (toggleMod) {
            if (m_selectedRows.contains(hit.row)) {
                m_selectedRows.erase(hit.row);
                m_selectedRow = m_selectedRows.empty() ? -1 : *m_selectedRows.rbegin();
            } else {
                m_selectedRows.insert(hit.row);
                m_selectedRow = hit.row;
            }
            emitSelectionSnapshot();
            update();
            return;
        }

        // Preserve multi-selection if clicking an already-selected clip to group-drag it
        if (!m_selectedRows.contains(hit.row)) {
            m_selectedRows.clear();
            m_selectedRows.insert(hit.row);
            m_selectedRow = hit.row;
            emitSelectionSnapshot();
        } else {
            m_selectedRow = hit.row;
            emitSelectionSnapshot();
        }

        if (const auto* ev = m_model->eventAt(hit.row)) {
            const bool multiSelected = m_selectedRows.size() > 1;
            m_dragMode = (multiSelected && hit.edgeMode != DragMode::MoveClips)
                             ? DragMode::MoveClips
                             : hit.edgeMode;
            m_dragRow = hit.row;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_dragDuplicateOnRelease = (m_dragMode == DragMode::MoveClips && (mods & Qt::AltModifier) != 0);
            m_dragOriginalEvent = *ev;
            m_dragAnchorMs = xToTime(pos.x());
            m_previewStartMs = ev->start.milliseconds();
            m_previewEndMs = ev->end.milliseconds();
            m_activeSnapGuideMs = -1;
            m_dragGroupDeltaMs = 0;
            m_dragLayerDelta = 0;
            m_dragGroupOriginals.clear();
            if (m_dragMode == DragMode::MoveClips) {
                for (const int r : m_selectedRows) {
                    if (const auto* sev = m_model->eventAt(r); sev && !isLayerLocked(sev->layer)) {
                        m_dragGroupOriginals.emplace(r, *sev);
                    }
                }
            }
            update();
        }
        return;
    }

    // Empty area below ruler: Marquee / Rubber-Band selection (does NOT move playhead)
    m_dragMode = DragMode::MarqueeSelect;
    m_marqueeOrigin = pos;
    m_marqueeCurrent = pos;
    m_marqueeAdditive = toggleMod;
    m_marqueeBaseSelection = m_selectedRows;
    if (!m_marqueeAdditive) {
        m_selectedRows.clear();
        m_selectedRow = -1;
        emitSelectionSnapshot();
    }
    update();
}

void TimelineCanvasWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    m_hoverX = pos.x();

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
        m_viewStartSec = std::max(0.0, m_panOriginStartSec - static_cast<double>(dx) / m_pxPerSec);
        m_verticalScrollPx = std::clamp(m_panOriginVertScroll - dy, 0, maxVerticalScrollPx());
        emit viewRangeChanged();
        update();
        return;
    }

    if (m_dragMode == DragMode::ScrubPlayhead) {
        m_playheadMs = xToTime(pos.x());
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
        int64_t guide = -1;
        m_dragMarkerPreviewMs = applySnap(xToTime(pos.x()), {}, &guide);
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

    if (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx >= 0) {
        if (!m_dragThresholdCrossed) {
            if ((pos - m_dragStartPos).manhattanLength() < 3) {
                return;
            }
            m_dragThresholdCrossed = true;
        }
        m_dragKaraokePreviewMs = xToTime(pos.x());
        emit karaokeBoundaryDragged(m_dragKaraokeIdx, m_dragKaraokePreviewMs, false);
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
        int64_t guide = -1;
        const int64_t snapped = applySnap(xToTime(pos.x()), {m_rollLeftRow, m_rollRightRow}, &guide);
        const auto* leftEv = m_model->eventAt(m_rollLeftRow);
        const auto* rightEv = m_model->eventAt(m_rollRightRow);
        if (leftEv && rightEv) {
            const int64_t minMs = leftEv->start.milliseconds() + 10;
            const int64_t maxMs = rightEv->end.milliseconds() - 10;
            m_rollPreviewMs = std::clamp(snapped, minMs, std::max(minMs, maxMs));
            m_activeSnapGuideMs = guide;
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

        // Vertical drag across ASS layers (clamped >= 0)
        const int rawLayerDelta = (pos.y() - m_dragStartPos.y()) / m_laneHeight;
        m_dragLayerDelta = std::max(rawLayerDelta, -lowestLayer);

        // Dual-edge magnetic snap
        std::set<int> ignored;
        for (const auto& [r, _] : m_dragGroupOriginals) {
            ignored.insert(r);
        }

        const int64_t candLeft = m_dragOriginalEvent.start.milliseconds() + rawDelta;
        const int64_t candRight = m_dragOriginalEvent.end.milliseconds() + rawDelta;
        int64_t guideLeft = -1;
        int64_t guideRight = -1;
        const int64_t snappedLeft = applySnap(candLeft, ignored, &guideLeft);
        const int64_t snappedRight = applySnap(candRight, ignored, &guideRight);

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
        int64_t snappedGuide = -1;
        const int64_t raw = xToTime(pos.x());
        const int64_t snapped = applySnap(raw, {m_dragRow}, &snappedGuide);
        m_previewStartMs = std::clamp<int64_t>(snapped, 0, std::max<int64_t>(0, m_dragOriginalEvent.end.milliseconds() - 10));
        m_previewEndMs = m_dragOriginalEvent.end.milliseconds();
        m_activeSnapGuideMs = snappedGuide;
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
        int64_t snappedGuide = -1;
        const int64_t raw = xToTime(pos.x());
        const int64_t snapped = applySnap(raw, {m_dragRow}, &snappedGuide);
        m_previewStartMs = m_dragOriginalEvent.start.milliseconds();
        m_previewEndMs = std::max<int64_t>(m_dragOriginalEvent.start.milliseconds() + 10, snapped);
        m_activeSnapGuideMs = snappedGuide;
        update();
        return;
    }

    // Hover feedback (karaoke dividers, clips, rolling edges)
    const int kHover = hitTestKaraokeDivider(pos);
    const ClipHit clipHover = hitTestClip(pos);
    const bool hoverChanged = (kHover != m_hoverKaraokeIdx || clipHover.row != m_hoverRow);
    m_hoverKaraokeIdx = kHover;
    m_hoverRow = clipHover.row;
    if (hoverChanged) {
        update();
    }

    const int videoLaneY = kRulerHeight + subtitleViewportHeight();
    if (std::abs(pos.y() - videoLaneY) <= 4) {
        setCursor(Qt::SplitVCursor);
    } else if (kHover >= 0) {
        setCursor(Qt::SizeHorCursor);
    } else if (m_tool == TimelineTool::Razor) {
        setCursor(Qt::SplitHCursor);
        update();
    } else if (m_tool == TimelineTool::Hand) {
        setCursor(Qt::OpenHandCursor);
    } else if (m_tool == TimelineTool::Zoom) {
        setCursor(Qt::CrossCursor);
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
        if (m_dragMode == DragMode::DragMarker && m_dragMarkerIdx >= 0) {
            if (m_dragThresholdCrossed) {
                emit markerMoved(m_dragMarkerIdx, m_dragMarkerPreviewMs);
            }
        } else if (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx >= 0) {
            if (m_dragThresholdCrossed) {
                emit karaokeBoundaryDragged(m_dragKaraokeIdx, m_dragKaraokePreviewMs, true);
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
                m_selectedRows = newSelection;
                m_selectedRow = newSelection.empty() ? -1 : *newSelection.begin();
                emitSelectionSnapshot();
            } else if (m_dragGroupOriginals.size() == 1) {
                const auto& [row, orig] = *m_dragGroupOriginals.begin();
                core::AssEvent updated = orig;
                const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                updated.start = core::AssTime(newStart);
                updated.end = core::AssTime(newStart + orig.durationMs());
                updated.layer = std::max(0, orig.layer + m_dragLayerDelta);
                if (updated.start != orig.start || updated.end != orig.end || updated.layer != orig.layer) {
                    m_undoStack->push(new EditEventCommand(
                        m_model,
                        row,
                        orig,
                        updated,
                        QStringLiteral("Move Subtitle Clip"),
                        EditMergeGroup::TimelineDrag
                    ));
                }
            } else {
                core::AssDocument before = m_model->document();
                core::AssDocument after = before;
                for (const auto& [row, orig] : m_dragGroupOriginals) {
                    if (row < 0 || static_cast<size_t>(row) >= after.eventCount()) {
                        continue;
                    }
                    core::AssEvent updated = orig;
                    const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                    updated.start = core::AssTime(newStart);
                    updated.end = core::AssTime(newStart + orig.durationMs());
                    updated.layer = std::max(0, orig.layer + m_dragLayerDelta);
                    after.setEvent(static_cast<size_t>(row), std::move(updated));
                }
                m_undoStack->push(new DocumentSnapshotCommand(
                    m_model,
                    std::move(before),
                    std::move(after),
                    QStringLiteral("Move %1 Subtitle Clips").arg(m_dragGroupOriginals.size())
                ));
            }
        } else if (m_dragThresholdCrossed &&
                   (m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight) &&
                   m_dragRow >= 0 && m_model && m_undoStack) {
            core::AssEvent updated = m_dragOriginalEvent;
            updated.start = core::AssTime(m_previewStartMs);
            updated.end = core::AssTime(m_previewEndMs);
            if (updated.start != m_dragOriginalEvent.start || updated.end != m_dragOriginalEvent.end) {
                m_undoStack->push(new EditEventCommand(
                    m_model,
                    m_dragRow,
                    m_dragOriginalEvent,
                    updated,
                    QStringLiteral("Trim Subtitle Clip"),
                    EditMergeGroup::TimelineDrag
                ));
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
        m_dragGroupOriginals.clear();
        m_dragGroupDeltaMs = 0;
        m_dragLayerDelta = 0;
        m_activeSnapGuideMs = -1;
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

    QWidget::contextMenuEvent(event);
}

void TimelineCanvasWidget::focusOutEvent(QFocusEvent* event) {
    if (m_dragMode != DragMode::None) {
        cancelActiveDrag();
    }
    QWidget::focusOutEvent(event);
}

void TimelineCanvasWidget::leaveEvent(QEvent* event) {
    if (m_hoverRow >= 0 || m_hoverKaraokeIdx >= 0) {
        m_hoverRow = -1;
        m_hoverKaraokeIdx = -1;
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

    // Premiere Pro Windows: Alt + Wheel = Horizontal Zoom anchored under mouse cursor.
    // On Windows, Qt swaps angleDelta().y() into angleDelta().x() when Alt is held.
    const int altZoomDelta = (deltaY != 0) ? deltaY : deltaX;
    if ((mods & Qt::AltModifier) != 0 && (mods & Qt::ShiftModifier) == 0 && altZoomDelta != 0) {
        const int cursorX = static_cast<int>(event->position().x());
        const double anchorSec = static_cast<double>(xToTime(cursorX)) / 1000.0;
        const double factor = (altZoomDelta > 0) ? 1.2 : (1.0 / 1.2);
        m_pxPerSec = std::clamp(m_pxPerSec * factor, 8.0, 600.0);
        if (cursorX > kHeaderWidth) {
            m_viewStartSec = std::max(0.0, anchorSec - static_cast<double>(cursorX - kHeaderWidth) / m_pxPerSec);
        }
        emit viewRangeChanged();
        update();
        event->accept();
        return;
    }

    // Premiere Pro Windows: Ctrl + Wheel = Vertical Track Scroll (or Track Height resize when all tracks fit)
    if ((mods & Qt::ControlModifier) != 0 && deltaY != 0) {
        const int maxV = maxVerticalScrollPx();
        const int cursorX = static_cast<int>(event->position().x());
        if (maxV > 0 && cursorX > kHeaderWidth) {
            const int stepPx = (deltaY > 0) ? -m_laneHeight : m_laneHeight;
            m_verticalScrollPx = std::clamp(m_verticalScrollPx + stepPx, 0, maxV);
            update();
        } else {
            setLaneHeight(m_laneHeight + (deltaY > 0 ? 4 : -4));
        }
        event->accept();
        return;
    }

    // Vertical track scrolling when wheeling over the left Track Header column (or with Shift+Alt)
    if ((pos.x() <= kHeaderWidth || ((mods & (Qt::ShiftModifier | Qt::AltModifier)) == (Qt::ShiftModifier | Qt::AltModifier))) &&
        maxVerticalScrollPx() > 0) {
        const int delta = (deltaY != 0) ? deltaY : deltaX;
        m_verticalScrollPx = std::clamp(m_verticalScrollPx + (delta > 0 ? -m_laneHeight : m_laneHeight), 0, maxVerticalScrollPx());
        update();
        event->accept();
        return;
    }

    // Horizontal scrolling: bare Wheel (Premiere Pro Windows default), Shift+Wheel (fast 3x), or touchpad horizontal wheel
    const int primaryDelta = (deltaX != 0 && deltaY == 0) ? deltaX : deltaY;
    const double speedMult = ((mods & Qt::ShiftModifier) != 0) ? 3.0 : 1.0;
    const double stepSec = (primaryDelta > 0 ? -1.0 : 1.0) * (120.0 * speedMult / m_pxPerSec);
    m_viewStartSec = std::max(0.0, m_viewStartSec + stepSec);
    emit viewRangeChanged();
    update();
    event->accept();
}

} // namespace aegicut::ui

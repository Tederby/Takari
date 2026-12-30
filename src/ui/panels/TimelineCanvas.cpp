#include "ui/panels/TimelineCanvas.hpp"

#include "core/AssTime.hpp"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <utility>

namespace aegicut::ui {

namespace {

std::pair<QColor, QColor> styleClipColors(const std::string& styleName) noexcept {
    // Muted broadcast/NLE label palette (fill, 2px top accent): high contrast for white text, zero neon glare
    if (styleName.empty() || styleName == "Default" || styleName == "default") {
        return {QColor(36, 56, 84), QColor(59, 142, 234)}; // NLE Slate Blue
    }
    static constexpr std::array<std::pair<QRgb, QRgb>, 6> kPalette = {{
        {qRgb(32, 68, 66), qRgb(68, 178, 152)}, // Teal (Signs / Captions)
        {qRgb(74, 58, 34), qRgb(218, 158, 62)}, // Ochre (OP/ED / Karaoke)
        {qRgb(64, 42, 76), qRgb(166, 112, 204)}, // Plum (Thoughts / Insert)
        {qRgb(42, 68, 46), qRgb(106, 184, 118)}, // Sage (Notes / Secondary)
        {qRgb(78, 44, 46), qRgb(208, 102, 108)}, // Terracotta (Titles / SFX)
        {qRgb(48, 56, 74), qRgb(124, 152, 204)}  // Steel (Alt Dialogue)
    }};
    size_t h = 2166136261u;
    for (const char ch : styleName) {
        h ^= static_cast<size_t>(static_cast<unsigned char>(ch));
        h *= 16777619u;
    }
    const auto& entry = kPalette[h % kPalette.size()];
    return {QColor::fromRgb(entry.first), QColor::fromRgb(entry.second)};
}

QColor spectrogramHeatColor(uint8_t intensity) noexcept {
    // Deep obsidian -> steel cyan -> Takari amber -> warm cream
    const int v = static_cast<int>(intensity);
    if (v < 64) {
        return QColor(14, 20 + v, 44 + v * 2);
    }
    if (v < 144) {
        const int t = v - 64;
        return QColor(14 + t * 2, 84 + t, 172 - t);
    }
    const int t = v - 144;
    return QColor(std::min(255, 176 + t), std::min(255, 160 + t), std::max(28, 92 - t / 2));
}

} // namespace

// ---------------- TimelineZoomScrollBar ----------------

TimelineZoomScrollBar::TimelineZoomScrollBar(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(18);
    setMouseTracking(true);
    setToolTip(QStringLiteral("Drag center to pan timeline • Drag left/right handles to zoom • Double-click to Zoom to Fit"));
}

void TimelineZoomScrollBar::setViewRange(double totalSec, double viewStartSec, double visibleSec) {
    m_totalSec = std::max(1.0, totalSec);
    m_visibleSec = std::clamp(visibleSec, 0.5, m_totalSec);
    const double maxStart = (m_visibleSec >= m_totalSec - 1e-3)
                                ? 0.0
                                : std::max(0.0, m_totalSec - m_visibleSec);
    m_viewStartSec = std::clamp(viewStartSec, 0.0, maxStart);
    update();
}

TimelineZoomScrollBar::ThumbGeom TimelineZoomScrollBar::computeGeometry() const noexcept {
    ThumbGeom g;
    constexpr int kPad = 8;
    constexpr int kHandleRadius = 6;
    g.trackLeft = kPad;
    g.trackWidth = std::max(20, width() - kPad * 2);

    const double span = std::max(m_totalSec, m_viewStartSec + m_visibleSec);
    const double startFrac = std::clamp(m_viewStartSec / span, 0.0, 1.0);
    const double endFrac = std::clamp((m_viewStartSec + m_visibleSec) / span, startFrac, 1.0);

    g.thumbLeft = g.trackLeft + static_cast<int>(std::lround(startFrac * static_cast<double>(g.trackWidth)));
    g.thumbRight = g.trackLeft + static_cast<int>(std::lround(endFrac * static_cast<double>(g.trackWidth)));

    // Ensure minimum thumb width so left/right circular handles remain distinct and grabbable
    constexpr int kMinThumbW = 30;
    if (g.thumbRight - g.thumbLeft < kMinThumbW) {
        const int mid = (g.thumbLeft + g.thumbRight) / 2;
        g.thumbLeft = std::clamp(mid - kMinThumbW / 2, g.trackLeft, g.trackLeft + g.trackWidth - kMinThumbW);
        g.thumbRight = g.thumbLeft + kMinThumbW;
    }

    const int cy = height() / 2;
    g.leftCircle = QRect(g.thumbLeft - kHandleRadius, cy - kHandleRadius, kHandleRadius * 2, kHandleRadius * 2);
    g.rightCircle = QRect(g.thumbRight - kHandleRadius, cy - kHandleRadius, kHandleRadius * 2, kHandleRadius * 2);
    g.thumbRect = QRect(g.thumbLeft, 3, std::max(1, g.thumbRight - g.thumbLeft), height() - 6);
    return g;
}

TimelineZoomScrollBar::DragPart TimelineZoomScrollBar::hitTest(const QPoint& pos) const noexcept {
    const auto g = computeGeometry();
    if (g.leftCircle.adjusted(-3, -3, 3, 3).contains(pos)) {
        return DragPart::LeftHandle;
    }
    if (g.rightCircle.adjusted(-3, -3, 3, 3).contains(pos)) {
        return DragPart::RightHandle;
    }
    if (g.thumbRect.adjusted(0, -2, 0, 2).contains(pos)) {
        return DragPart::ThumbPan;
    }
    return DragPart::None;
}

void TimelineZoomScrollBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const auto g = computeGeometry();

    // Track trough
    const QRectF trackRect(g.trackLeft, 5.0, g.trackWidth, static_cast<qreal>(height() - 10));
    p.setPen(QColor(45, 49, 66));
    p.setBrush(QColor(19, 20, 26));
    p.drawRoundedRect(trackRect, 4.0, 4.0);

    // Thumb center bar
    const bool thumbActive = (m_dragPart == DragPart::ThumbPan || m_hoverPart == DragPart::ThumbPan);
    p.setPen(Qt::NoPen);
    p.setBrush(thumbActive ? QColor(68, 76, 102) : QColor(50, 55, 74));
    p.drawRoundedRect(QRectF(g.thumbRect), 5.0, 5.0);

    // Subtle grip lines inside thumb
    if (g.thumbRect.width() > 44) {
        const int cx = g.thumbRect.center().x();
        p.setPen(QColor(120, 128, 152, 140));
        p.drawLine(cx - 4, 6, cx - 4, height() - 6);
        p.drawLine(cx, 6, cx, height() - 6);
        p.drawLine(cx + 4, 6, cx + 4, height() - 6);
    }

    // Left & Right circular zoom handles (Premiere Pro style)
    auto drawHandle = [&](const QRect& circle, DragPart part) {
        const bool active = (m_dragPart == part || m_hoverPart == part);
        p.setPen(QPen(active ? QColor(255, 178, 36) : QColor(142, 149, 171), 1.5));
        p.setBrush(active ? QColor(255, 178, 36) : QColor(33, 36, 48));
        p.drawEllipse(QRectF(circle).adjusted(0.5, 0.5, -0.5, -0.5));
    };
    drawHandle(g.leftCircle, DragPart::LeftHandle);
    drawHandle(g.rightCircle, DragPart::RightHandle);
}

void TimelineZoomScrollBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint pos = event->position().toPoint();
    const DragPart part = hitTest(pos);
    if (part != DragPart::None) {
        m_dragPart = part;
        m_dragOriginX = pos.x();
        m_dragOriginStartSec = m_viewStartSec;
        m_dragOriginVisibleSec = m_visibleSec;
        update();
        event->accept();
        return;
    }

    // Clicking track jumps view centered on click position
    const auto g = computeGeometry();
    const double frac = std::clamp(
        static_cast<double>(pos.x() - g.trackLeft) / static_cast<double>(g.trackWidth),
        0.0,
        1.0
    );
    const double maxStart = std::max(0.0, m_totalSec - m_visibleSec);
    const double targetStart = std::clamp(frac * m_totalSec - m_visibleSec * 0.5, 0.0, maxStart);
    emit viewRangeRequested(targetStart, m_visibleSec);
    event->accept();
}

void TimelineZoomScrollBar::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    const auto g = computeGeometry();

    if (m_dragPart != DragPart::None) {
        const double span = std::max(m_totalSec, m_dragOriginStartSec + m_dragOriginVisibleSec);
        const double deltaSec =
            (static_cast<double>(pos.x() - m_dragOriginX) / static_cast<double>(g.trackWidth)) * span;
        constexpr double kMinVisibleSec = 0.8;

        if (m_dragPart == DragPart::ThumbPan) {
            const double maxStart = std::max(0.0, m_totalSec - m_dragOriginVisibleSec);
            const double newStart = std::clamp(m_dragOriginStartSec + deltaSec, 0.0, maxStart);
            emit viewRangeRequested(newStart, m_dragOriginVisibleSec);
        } else if (m_dragPart == DragPart::LeftHandle) {
            const double anchoredEnd = m_dragOriginStartSec + m_dragOriginVisibleSec;
            const double newStart = std::clamp(m_dragOriginStartSec + deltaSec, 0.0, std::max(0.0, anchoredEnd - kMinVisibleSec));
            const double newVisible = std::clamp(anchoredEnd - newStart, kMinVisibleSec, m_totalSec);
            emit viewRangeRequested(newStart, newVisible);
        } else if (m_dragPart == DragPart::RightHandle) {
            const double newVisible = std::clamp(m_dragOriginVisibleSec + deltaSec, kMinVisibleSec, m_totalSec);
            const double newStart = std::clamp(m_dragOriginStartSec, 0.0, std::max(0.0, m_totalSec - newVisible));
            emit viewRangeRequested(newStart, newVisible);
        }
        event->accept();
        return;
    }

    const DragPart hover = hitTest(pos);
    if (hover != m_hoverPart) {
        m_hoverPart = hover;
        if (hover == DragPart::LeftHandle || hover == DragPart::RightHandle) {
            setCursor(Qt::SizeHorCursor);
        } else if (hover == DragPart::ThumbPan) {
            setCursor(Qt::OpenHandCursor);
        } else {
            setCursor(Qt::ArrowCursor);
        }
        update();
    }
}

void TimelineZoomScrollBar::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_dragPart != DragPart::None) {
        m_dragPart = DragPart::None;
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void TimelineZoomScrollBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit zoomToFitRequested();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void TimelineZoomScrollBar::leaveEvent(QEvent* event) {
    if (m_hoverPart != DragPart::None) {
        m_hoverPart = DragPart::None;
        setCursor(Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------- TimelineCanvasWidget ----------------

TimelineCanvasWidget::TimelineCanvasWidget(
    SubtitleTableModel* model,
    QUndoStack* undoStack,
    QWidget* parent
)
    : QWidget(parent), m_model(model), m_undoStack(undoStack) {
    setMinimumHeight(110);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);

    if (m_model) {
        connect(m_model, &QAbstractItemModel::modelReset, this, [this]() {
            m_laneLayoutDirty = true;
            cancelActiveDrag();
            update();
            emit viewRangeChanged();
        });
        connect(m_model, &QAbstractItemModel::dataChanged, this, [this]() {
            m_laneLayoutDirty = true;
            update();
        });
        connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() {
            m_laneLayoutDirty = true;
            update();
            emit viewRangeChanged();
        });
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() {
            m_laneLayoutDirty = true;
            cancelActiveDrag();
            update();
            emit viewRangeChanged();
        });
    }
}

void TimelineCanvasWidget::rebuildLaneLayout() const {
    if (!m_laneLayoutDirty) {
        return;
    }
    if (m_model) {
        m_laneLayout = core::computeOverlapSubLanes(m_model->document());
    } else {
        m_laneLayout = core::OverlapLaneLayout{};
        m_laneLayout.layers = {0, 1};
        m_laneLayout.visualLanes = {{0, 0, 1}, {1, 0, 1}};
    }
    // Include explicitly added empty tracks in sorted ASS layer order while keeping rowVisualLane indices aligned
    for (const int extraLayer : m_explicitLayers) {
        if (std::find(m_laneLayout.layers.begin(), m_laneLayout.layers.end(), extraLayer) == m_laneLayout.layers.end()) {
            m_laneLayout.layers.push_back(extraLayer);
            auto insertIt = std::find_if(
                m_laneLayout.visualLanes.begin(),
                m_laneLayout.visualLanes.end(),
                [extraLayer](const core::OverlapLaneLayout::VisualLane& vl) {
                    return vl.assLayer > extraLayer;
                }
            );
            const int insertIdx = static_cast<int>(std::distance(m_laneLayout.visualLanes.begin(), insertIt));
            m_laneLayout.visualLanes.insert(insertIt, core::OverlapLaneLayout::VisualLane{extraLayer, 0, 1});
            for (int& rowLane : m_laneLayout.rowVisualLane) {
                if (rowLane >= insertIdx) {
                    ++rowLane;
                }
            }
        }
    }
    std::sort(m_laneLayout.layers.begin(), m_laneLayout.layers.end());
    m_laneLayoutDirty = false;
}

int TimelineCanvasWidget::addNewSubtitleTrack() {
    rebuildLaneLayout();
    int nextLayer = 0;
    for (const int l : m_laneLayout.layers) {
        nextLayer = std::max(nextLayer, l + 1);
    }
    m_explicitLayers.insert(nextLayer);
    m_laneLayoutDirty = true;
    rebuildLaneLayout();
    update();
    return nextLayer;
}

void TimelineCanvasWidget::deleteEmptyTracks() {
    std::set<int> usedLayers;
    if (m_model) {
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            if (const auto* ev = m_model->eventAt(i)) {
                usedLayers.insert(ev->layer);
            }
        }
    }
    std::erase_if(m_explicitLayers, [&](int l) { return !usedLayers.contains(l); });
    m_laneLayoutDirty = true;
    rebuildLaneLayout();
    m_verticalScrollPx = std::clamp(m_verticalScrollPx, 0, maxVerticalScrollPx());
    update();
}

void TimelineCanvasWidget::removeExplicitLayer(int assLayer) {
    m_explicitLayers.erase(assLayer);
    m_hiddenLayers.erase(assLayer);
    m_lockedLayers.erase(assLayer);
    m_untargetedLayers.erase(assLayer);
    m_laneLayoutDirty = true;
    update();
}

void TimelineCanvasWidget::selectAllClipsOnLayer(int assLayer) {
    if (!m_model) {
        return;
    }
    std::set<int> sel;
    const int n = m_model->rowCount();
    for (int i = 0; i < n; ++i) {
        if (const auto* ev = m_model->eventAt(i); ev && ev->layer == assLayer) {
            sel.insert(i);
        }
    }
    m_selectedRows = std::move(sel);
    m_selectedRow = m_selectedRows.empty() ? -1 : *m_selectedRows.begin();
    emitSelectionSnapshot();
    update();
}

void TimelineCanvasWidget::setSelectedRow(int row) {
    m_selectedRows.clear();
    m_selectedRow = row;
    if (row >= 0) {
        m_selectedRows.insert(row);
    }
    update();
}

void TimelineCanvasWidget::setSelectedRows(const std::set<int>& rows, int primaryRow) {
    m_selectedRows = rows;
    if (primaryRow >= 0) {
        m_selectedRow = primaryRow;
        m_selectedRows.insert(primaryRow);
    } else if (!m_selectedRows.empty()) {
        m_selectedRow = *m_selectedRows.begin();
    } else {
        m_selectedRow = -1;
    }
    update();
}

void TimelineCanvasWidget::setPlayheadMs(int64_t ms) {
    m_playheadMs = std::max<int64_t>(0, ms);
    if (m_dragMode != DragMode::ScrubPlayhead && m_dragMode != DragMode::DragMarker) {
        ensureTimeVisible(m_playheadMs);
    }
    update();
}

void TimelineCanvasWidget::setFollowTargetLayer(int assLayer) {
    const int normalized = (assLayer >= 0) ? assLayer : -1;
    if (m_followTargetLayer == normalized) {
        return;
    }
    m_followTargetLayer = normalized;
    emit followTargetLayerChanged(m_followTargetLayer);
    update();
}

void TimelineCanvasWidget::ensureTimeVisible(int64_t ms) {
    const int px = timeToX(ms);
    if (px > width() - 24 && width() > kHeaderWidth + 40) {
        const double visSec = visibleTimelineSeconds();
        m_viewStartSec = static_cast<double>(ms) / 1000.0 - visSec * 0.2;
        clampViewStart();
        emit viewRangeChanged();
    } else if (px < kHeaderWidth && m_viewStartSec > 0.0) {
        m_viewStartSec = static_cast<double>(ms) / 1000.0 - 0.5;
        clampViewStart();
        emit viewRangeChanged();
    }
}

void TimelineCanvasWidget::setTool(TimelineTool tool) {
    m_tool = tool;
    switch (tool) {
        case TimelineTool::Razor:
            setCursor(Qt::SplitHCursor);
            break;
        case TimelineTool::Hand:
            setCursor(Qt::OpenHandCursor);
            break;
        case TimelineTool::RippleEdit:
        case TimelineTool::RollingEdit:
        case TimelineTool::Slide:
            setCursor(Qt::SizeHorCursor);
            break;
        case TimelineTool::Zoom:
            setCursor(Qt::CrossCursor);
            break;
        case TimelineTool::TrackSelectForward:
        case TimelineTool::TrackSelectBackward:
        case TimelineTool::Select:
            setCursor(Qt::ArrowCursor);
            break;
    }
    update();
}

void TimelineCanvasWidget::setSnappingEnabled(bool enabled) {
    m_snapEnabled = enabled;
}

void TimelineCanvasWidget::setAudioDisplayMode(AudioDisplayMode mode) {
    m_audioMode = mode;
    update();
}

void TimelineCanvasWidget::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    m_audioData = std::move(data);
    clampViewStart();
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::setMarkers(const std::vector<TimelineMarker>& markers) {
    m_markers = markers;
    if (m_selectedMarkerIdx >= static_cast<int>(m_markers.size())) {
        m_selectedMarkerIdx = -1;
    }
    update();
}

void TimelineCanvasWidget::setKaraokeTapMarkers(
    const std::vector<int64_t>& tapTimesMs,
    const std::vector<std::string>& syllables
) {
    m_karaokeTapMs = tapTimesMs;
    m_karaokeSyllables = syllables;
    update();
}

void TimelineCanvasWidget::setLoopRange(int64_t inMs, int64_t outMs) {
    m_loopInMs = inMs;
    m_loopOutMs = outMs;
    update();
}

double TimelineCanvasWidget::minPixelsPerSecond() const {
    const int availW = std::max(40, width() - kHeaderWidth);
    const double total = std::max(5.0, totalTimelineSeconds());
    return std::clamp(static_cast<double>(availW) / total, 0.05, 8.0);
}

double TimelineCanvasWidget::maxViewStartSeconds() const {
    const double total = std::max(5.0, totalTimelineSeconds());
    return std::max(0.0, total - visibleTimelineSeconds());
}

void TimelineCanvasWidget::clampViewStart() {
    m_viewStartSec = std::clamp(m_viewStartSec, 0.0, maxViewStartSeconds());
}

void TimelineCanvasWidget::zoomIn() {
    const double anchorSec = static_cast<double>(m_playheadMs) / 1000.0;
    const int anchorX = timeToX(m_playheadMs);
    const bool keepPlayheadInPlace = (anchorX > kHeaderWidth && anchorX < width());
    m_pxPerSec = std::clamp(m_pxPerSec * 1.25, minPixelsPerSecond(), 600.0);
    if (keepPlayheadInPlace) {
        m_viewStartSec = anchorSec - static_cast<double>(anchorX - kHeaderWidth) / m_pxPerSec;
    }
    clampViewStart();
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::zoomOut() {
    const double anchorSec = static_cast<double>(m_playheadMs) / 1000.0;
    const int anchorX = timeToX(m_playheadMs);
    const bool keepPlayheadInPlace = (anchorX > kHeaderWidth && anchorX < width());
    const double minPx = minPixelsPerSecond();
    m_pxPerSec = std::clamp(m_pxPerSec / 1.25, minPx, 600.0);
    if (m_pxPerSec <= minPx + 1e-6) {
        m_viewStartSec = 0.0;
    } else if (keepPlayheadInPlace) {
        m_viewStartSec = anchorSec - static_cast<double>(anchorX - kHeaderWidth) / m_pxPerSec;
    }
    clampViewStart();
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::zoomToFit() {
    const double total = std::max(5.0, totalTimelineSeconds());
    const int availW = std::max(40, width() - kHeaderWidth);
    m_viewStartSec = 0.0;
    setPixelsPerSecond(static_cast<double>(availW) / total);
}

void TimelineCanvasWidget::setPixelsPerSecond(double pxPerSec) {
    const double minPx = minPixelsPerSecond();
    m_pxPerSec = std::clamp(pxPerSec, minPx, 600.0);
    if (m_pxPerSec <= minPx + 1e-6) {
        m_viewStartSec = 0.0;
    }
    clampViewStart();
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::setViewStartSeconds(double sec) {
    const double next = std::clamp(sec, 0.0, maxViewStartSeconds());
    if (std::abs(next - m_viewStartSec) > 1e-6) {
        m_viewStartSec = next;
        emit viewRangeChanged();
    }
    update();
}

void TimelineCanvasWidget::setViewRange(double viewStartSec, double visibleSec) {
    const int availW = std::max(40, width() - kHeaderWidth);
    const double total = std::max(5.0, totalTimelineSeconds());
    const double clampedVis = std::clamp(visibleSec, 0.5, total);
    const double minPx = minPixelsPerSecond();
    m_pxPerSec = std::clamp(static_cast<double>(availW) / clampedVis, minPx, 600.0);
    m_viewStartSec = viewStartSec;
    clampViewStart();
    emit viewRangeChanged();
    update();
}

double TimelineCanvasWidget::visibleTimelineSeconds() const noexcept {
    const int availW = std::max(40, width() - kHeaderWidth);
    return static_cast<double>(availW) / m_pxPerSec;
}

double TimelineCanvasWidget::totalTimelineSeconds() const {
    double maxSec = 30.0;
    if (m_audioData && m_audioData->durationMs > 0) {
        maxSec = std::max(maxSec, static_cast<double>(m_audioData->durationMs) / 1000.0);
    }
    if (m_model) {
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            if (const auto* ev = m_model->eventAt(i)) {
                maxSec = std::max(maxSec, ev->end.seconds() + 5.0);
            }
        }
    }
    return maxSec;
}

void TimelineCanvasWidget::setLaneHeight(int px) {
    m_laneHeight = std::clamp(px, 22, 52);
    rebuildLaneLayout();
    m_verticalScrollPx = std::clamp(m_verticalScrollPx, 0, maxVerticalScrollPx());
    update();
}

void TimelineCanvasWidget::setAudioLaneHeight(int px) {
    const int clamped = std::clamp(px, 42, 220);
    if (m_audioLaneHeight == clamped) {
        return;
    }
    m_audioLaneHeight = clamped;
    m_verticalScrollPx = std::clamp(m_verticalScrollPx, 0, maxVerticalScrollPx());
    update();
}


int TimelineCanvasWidget::timeToX(int64_t ms) const noexcept {
    const double sec = static_cast<double>(ms) / 1000.0;
    return kHeaderWidth + static_cast<int>(std::lround((sec - m_viewStartSec) * m_pxPerSec));
}

int64_t TimelineCanvasWidget::xToTime(int x) const noexcept {
    const double sec = m_viewStartSec + static_cast<double>(x - kHeaderWidth) / m_pxPerSec;
    return std::max<int64_t>(0, static_cast<int64_t>(std::llround(sec * 1000.0)));
}

int TimelineCanvasWidget::subtitleViewportHeight() const noexcept {
    return std::max(m_laneHeight, height() - kRulerHeight - kVideoLaneHeight - m_audioLaneHeight);
}

int TimelineCanvasWidget::maxVerticalScrollPx() const noexcept {
    rebuildLaneLayout();
    const int contentH = static_cast<int>(m_laneLayout.visualLanes.size()) * m_laneHeight;
    return std::max(0, contentH - subtitleViewportHeight());
}

QRect TimelineCanvasWidget::verticalScrollThumbRect() const noexcept {
    const int maxScroll = maxVerticalScrollPx();
    if (maxScroll <= 0) {
        return {};
    }
    const int trackTop = kRulerHeight + 2;
    const int trackH = std::max(16, subtitleViewportHeight() - 4);
    const int contentH = trackH + maxScroll;
    const int thumbH = std::clamp((trackH * trackH) / std::max(1, contentH), 22, trackH);
    const int travel = std::max(1, trackH - thumbH);
    const double ratio = static_cast<double>(m_verticalScrollPx) / static_cast<double>(maxScroll);
    const int thumbY = trackTop + static_cast<int>(std::lround(ratio * static_cast<double>(travel)));
    return QRect(width() - 9, thumbY, 7, thumbH);
}

int TimelineCanvasWidget::audioLaneTopY() const noexcept {
    return kRulerHeight + subtitleViewportHeight() + kVideoLaneHeight;
}


void TimelineCanvasWidget::emitSelectionSnapshot() {
    QVector<int> rows;
    rows.reserve(static_cast<qsizetype>(m_selectedRows.size()));
    for (const int r : m_selectedRows) {
        rows.push_back(r);
    }
    emit selectionChanged(rows, m_selectedRow);
}

void TimelineCanvasWidget::drawAudioTrack(QPainter& p, const QRect& rect) const {
    if (rect.width() <= 0 || rect.height() <= 0) {
        return;
    }
    p.save();
    p.setClipRect(rect);
    p.fillRect(rect, QColor(17, 19, 25));
    if (!m_audioData) {
        p.setPen(QColor(102, 108, 128));
        p.drawText(rect.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Drop media or open Video/Audio (Ctrl+Shift+O) for Waveform & FFT Spectrogram"));
        p.restore();
        return;
    }

    if (m_audioMode == AudioDisplayMode::Spectrogram && !m_audioData->spectrogramData.empty()) {
        const int bins = m_audioData->spectrogramBins;
        const int colsPerSec = m_audioData->spectrogramColumnsPerSecond;
        const size_t totalCols = m_audioData->spectrogramData.size() / static_cast<size_t>(bins);

        for (int x = rect.left(); x < rect.right(); x += 2) {
            const int64_t tMs = xToTime(x);
            const size_t col = static_cast<size_t>((static_cast<double>(tMs) / 1000.0) * static_cast<double>(colsPerSec));
            if (col >= totalCols) {
                continue;
            }
            for (int b = 0; b < bins; ++b) {
                const uint8_t val = m_audioData->spectrogramData[col * static_cast<size_t>(bins) + static_cast<size_t>(b)];
                if (val < 18) {
                    continue;
                }
                const int y = rect.bottom() - ((b + 1) * rect.height()) / bins;
                const int bh = std::max(1, rect.height() / bins + 1);
                p.fillRect(x, y, 2, bh, spectrogramHeatColor(val));
            }
        }
        p.restore();
        return;
    }

    if (m_audioData->peakMax.empty()) {
        p.restore();
        return;
    }
    const int midY = rect.center().y();
    const double halfH = std::max(2.0, static_cast<double>(rect.height() - 6) * 0.5);
    p.setPen(QColor(68, 178, 146));
    const double peaksPerSec = static_cast<double>(m_audioData->peaksPerSecond);

    for (int x = rect.left(); x < rect.right(); ++x) {
        const double t0 = m_viewStartSec + static_cast<double>(x - kHeaderWidth) / m_pxPerSec;
        const double t1 = m_viewStartSec + static_cast<double>(x + 1 - kHeaderWidth) / m_pxPerSec;
        if (t1 < 0.0) {
            continue;
        }
        const size_t idx0 = static_cast<size_t>(std::max(0.0, t0 * peaksPerSec));
        const size_t idx1 = std::min(
            m_audioData->peakMax.size(),
            std::max(idx0 + 1, static_cast<size_t>(std::max(0.0, t1 * peaksPerSec)))
        );
        if (idx0 >= m_audioData->peakMax.size()) {
            break;
        }
        float mn = 0.0f;
        float mx = 0.0f;
        for (size_t k = idx0; k < idx1; ++k) {
            mn = std::min(mn, std::clamp(m_audioData->peakMin[k], -1.0f, 1.0f));
            mx = std::max(mx, std::clamp(m_audioData->peakMax[k], -1.0f, 1.0f));
        }
        const int yTop = std::clamp(midY - static_cast<int>(std::lround(static_cast<double>(mx) * halfH)),
                                    rect.top() + 1, rect.bottom() - 1);
        const int yBot = std::clamp(midY - static_cast<int>(std::lround(static_cast<double>(mn) * halfH)),
                                    rect.top() + 1, rect.bottom() - 1);
        p.drawLine(x, yTop, x, std::max(yTop + 1, yBot));
    }

    p.setPen(QColor(46, 98, 84, 150));
    p.drawLine(rect.left(), midY, rect.right(), midY);
    p.restore();
}

void TimelineCanvasWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    rebuildLaneLayout();

    const int w = width();
    const int h = height();
    const int subTrackCount = static_cast<int>(m_laneLayout.visualLanes.size());
    const int subViewportH = subtitleViewportHeight();
    const int videoLaneY = kRulerHeight + subViewportH;
    const int audioLaneY = videoLaneY + kVideoLaneHeight;

    // Obsidian Takari Canvas & Left Header Column
    p.fillRect(rect(), QColor(19, 20, 26));
    p.fillRect(0, 0, kHeaderWidth, h, QColor(25, 27, 35));
    p.setPen(QColor(45, 49, 66));
    p.drawLine(kHeaderWidth, 0, kHeaderWidth, h);

    // Top Ruler (Playhead scrub bar)
    p.fillRect(kHeaderWidth + 1, 0, w - kHeaderWidth - 1, kRulerHeight, QColor(27, 30, 40));
    p.setPen(QColor(45, 49, 66));
    p.drawLine(0, kRulerHeight, w, kRulerHeight);
    p.setPen(QColor(142, 149, 171));
    QFont smallFont = p.font();
    smallFont.setPointSizeF(8.5);
    smallFont.setWeight(QFont::DemiBold);
    p.setFont(smallFont);
    p.drawText(QRect(10, 0, kHeaderWidth - 14, kRulerHeight), Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("TRACKS"));

    // Loop In/Out highlight band on ruler
    if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs) {
        const int lx1 = std::max(kHeaderWidth + 1, timeToX(m_loopInMs));
        const int lx2 = std::min(w, timeToX(m_loopOutMs));
        if (lx2 > lx1) {
            p.fillRect(lx1, 0, lx2 - lx1, kRulerHeight, QColor(255, 178, 36, 48));
            p.setPen(QColor(255, 178, 36, 180));
            p.drawLine(lx1, 0, lx2, 0);
        }
    }

    // Adaptive ruler ticks (major + subtle minor ticks across full zoom span up to multi-hour media)
    const double rawStep = 84.0 / m_pxPerSec;
    double stepSec = 1.0;
    if (rawStep <= 0.25) stepSec = 0.25;
    else if (rawStep <= 0.5) stepSec = 0.5;
    else if (rawStep <= 1.0) stepSec = 1.0;
    else if (rawStep <= 2.0) stepSec = 2.0;
    else if (rawStep <= 5.0) stepSec = 5.0;
    else if (rawStep <= 10.0) stepSec = 10.0;
    else if (rawStep <= 15.0) stepSec = 15.0;
    else if (rawStep <= 30.0) stepSec = 30.0;
    else if (rawStep <= 60.0) stepSec = 60.0;
    else if (rawStep <= 120.0) stepSec = 120.0;
    else if (rawStep <= 300.0) stepSec = 300.0;
    else stepSec = 600.0;

    const int64_t firstTickIdx = std::max<int64_t>(0, static_cast<int64_t>(std::floor(m_viewStartSec / stepSec)));
    const double endSec = m_viewStartSec + static_cast<double>(w - kHeaderWidth) / m_pxPerSec;
    const int64_t endTickIdx = static_cast<int64_t>(std::ceil(endSec / stepSec)) + 1;
    QFont tickFont = p.font();
    tickFont.setWeight(QFont::Normal);
    p.setFont(tickFont);
    for (int64_t tickIdx = firstTickIdx; tickIdx <= endTickIdx; ++tickIdx) {
        const double t = static_cast<double>(tickIdx) * stepSec;
        const int x = kHeaderWidth + static_cast<int>(std::lround((t - m_viewStartSec) * m_pxPerSec));
        if (x >= kHeaderWidth) {
            p.setPen(QColor(82, 88, 112));
            p.drawLine(x, kRulerHeight - 14, x, kRulerHeight);
            p.setPen(QColor(148, 156, 178));
            p.drawText(x + 4, 13,
                       QString::fromStdString(core::AssTime(static_cast<int64_t>(std::llround(t * 1000.0))).toString()));
        }
        // Minor half-step tick
        const int mx = kHeaderWidth + static_cast<int>(std::lround((t + stepSec * 0.5 - m_viewStartSec) * m_pxPerSec));
        if (mx > kHeaderWidth && mx < w) {
            p.setPen(QColor(55, 60, 78));
            p.drawLine(mx, kRulerHeight - 7, mx, kRulerHeight);
        }
    }

    // Subtitle track lanes (including auto sub-lanes S1a, S1b for overlapping clips)
    p.save();
    p.setClipRect(0, kRulerHeight, w, subViewportH);
    for (int i = 0; i < subTrackCount; ++i) {
        const auto& lane = m_laneLayout.visualLanes[static_cast<size_t>(i)];
        const int y = kRulerHeight + i * m_laneHeight - m_verticalScrollPx;
        if (y + m_laneHeight < kRulerHeight || y > videoLaneY) {
            continue;
        }
        const bool locked = isLayerLocked(lane.assLayer);
        const bool hidden = isLayerHidden(lane.assLayer);
        const bool targeted = isLayerTargeted(lane.assLayer);
        const bool followPinned = (m_followTargetLayer == lane.assLayer);

        QColor laneBg = (i % 2 == 0) ? QColor(23, 25, 33) : QColor(20, 22, 29);
        if (locked) {
            laneBg = QColor(26, 23, 27);
        } else if (followPinned) {
            laneBg = QColor(24, 32, 46);
        }
        p.fillRect(kHeaderWidth + 1, y, w - kHeaderWidth - 1, m_laneHeight, laneBg);
        p.fillRect(0, y, kHeaderWidth, m_laneHeight, followPinned ? QColor(32, 44, 64) : QColor(25, 27, 35));
        if (followPinned) {
            p.fillRect(0, y, 3, m_laneHeight, QColor(255, 178, 36));
        }
        p.setPen(QColor(38, 41, 56));
        p.drawLine(0, y + m_laneHeight, w, y + m_laneHeight);

        // Layer label (e.g. "L0" or "L0a" / "L0b" when stacked for overlap)
        QString laneTitle;
        if (lane.totalSubLanes > 1) {
            const QChar subChar = QChar::fromLatin1(static_cast<char>('a' + (lane.subLane % 26)));
            laneTitle = QStringLiteral("L%1%2").arg(lane.assLayer).arg(subChar);
        } else {
            laneTitle = QStringLiteral("S%1  L%2").arg(lane.assLayer + 1).arg(lane.assLayer);
        }
        p.setPen(hidden ? QColor(98, 104, 124) : QColor(214, 218, 230));
        p.drawText(QRect(10, y, kHeaderWidth - 76, m_laneHeight), Qt::AlignVCenter | Qt::AlignLeft, laneTitle);

        // Track header mini toggles on first sub-lane: [T] Target, [L] Lock, [E] Eye/Hide
        if (lane.subLane == 0) {
            const int btnSize = 18;
            const int cy = y + (m_laneHeight - btnSize) / 2;
            auto drawMiniToggle = [&](int x, const QString& glyph, bool active, const QColor& activeColor) {
                const QRect r(x, cy, btnSize, btnSize);
                p.setPen(QColor(52, 57, 76));
                p.setBrush(active ? activeColor : QColor(31, 34, 46));
                p.drawRect(r);
                p.setPen(active ? QColor(255, 255, 255) : QColor(126, 132, 152));
                p.drawText(r, Qt::AlignCenter, glyph);
            };
            drawMiniToggle(kHeaderWidth - 62, QStringLiteral("T"), targeted, QColor(59, 142, 234));
            drawMiniToggle(kHeaderWidth - 42, QStringLiteral("L"), locked, QColor(212, 92, 92));
            drawMiniToggle(kHeaderWidth - 22, hidden ? QStringLiteral("-") : QStringLiteral("V"), !hidden, QColor(58, 72, 96));
        }
    }

    // Subtitle clips (viewport culled, rounded 3px with top accent strip & elided text)
    const int64_t viewStartMs = xToTime(kHeaderWidth);
    const int64_t viewEndMs = xToTime(w);
    const QFontMetrics fm(p.font());

    if (m_model) {
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            const auto* ev = m_model->eventAt(i);
            if (!ev || static_cast<size_t>(i) >= m_laneLayout.rowVisualLane.size()) {
                continue;
            }
            const bool isMovingGroup =
                (m_dragMode == DragMode::MoveClips && m_dragThresholdCrossed && m_dragGroupOriginals.contains(i));
            const bool isTrimmingGroup =
                ((m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight) &&
                 m_dragThresholdCrossed &&
                 (m_dragRow == i || m_dragGroupOriginals.contains(i)));
            const bool isRipplingThis =
                ((m_dragMode == DragMode::RippleEditLeft || m_dragMode == DragMode::RippleEditRight) &&
                 m_dragThresholdCrossed && m_dragRow == i);
            const bool isRippleAffected =
                (m_dragThresholdCrossed && m_dragRow >= 0 && i != m_dragRow &&
                 ev->layer == m_dragOriginalEvent.layer && !isLayerLocked(ev->layer) &&
                 ((m_dragMode == DragMode::RippleEditRight &&
                   ev->start.milliseconds() >= m_dragOriginalEvent.end.milliseconds()) ||
                  (m_dragMode == DragMode::RippleEditLeft &&
                   ev->end.milliseconds() <= m_dragOriginalEvent.start.milliseconds())));
            const bool isSlidingThis =
                (m_dragMode == DragMode::SlideClip && m_dragThresholdCrossed && m_dragRow == i);
            const bool isRollingLeft = (m_dragMode == DragMode::RollingEdit && m_rollLeftRow == i);
            const bool isRollingRight = (m_dragMode == DragMode::RollingEdit && m_rollRightRow == i);

            int64_t sMs = ev->start.milliseconds();
            int64_t eMs = ev->end.milliseconds();
            int visualLaneIdx = m_laneLayout.rowVisualLane[static_cast<size_t>(i)];

            if (isMovingGroup) {
                const auto& orig = m_dragGroupOriginals.at(i);
                sMs = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                eMs = sMs + orig.durationMs();
                if (m_dragLayerDelta != 0) {
                    const int targetAss = std::max(0, orig.layer + m_dragLayerDelta);
                    for (size_t vl = 0; vl < m_laneLayout.visualLanes.size(); ++vl) {
                        if (m_laneLayout.visualLanes[vl].assLayer == targetAss) {
                            visualLaneIdx = static_cast<int>(vl);
                            break;
                        }
                    }
                }
            } else if (isTrimmingGroup) {
                if (m_dragGroupOriginals.size() > 1 && m_dragGroupOriginals.contains(i)) {
                    const auto& orig = m_dragGroupOriginals.at(i);
                    if (m_dragMode == DragMode::TrimLeft) {
                        sMs = std::clamp<int64_t>(orig.start.milliseconds() + m_dragGroupDeltaMs, 0,
                                                  std::max<int64_t>(0, orig.end.milliseconds() - 10));
                        eMs = orig.end.milliseconds();
                    } else {
                        sMs = orig.start.milliseconds();
                        eMs = std::max<int64_t>(orig.start.milliseconds() + 10, orig.end.milliseconds() + m_dragGroupDeltaMs);
                    }
                } else {
                    sMs = m_previewStartMs;
                    eMs = m_previewEndMs;
                }
            } else if (isRipplingThis) {
                sMs = m_previewStartMs;
                eMs = m_previewEndMs;
            } else if (isRippleAffected) {
                const int64_t dur = std::max<int64_t>(0, ev->durationMs());
                sMs = std::max<int64_t>(0, ev->start.milliseconds() + m_rippleDeltaMs);
                eMs = sMs + dur;
            } else if (isSlidingThis) {
                const int64_t dur = std::max<int64_t>(10, m_dragOriginalEvent.durationMs());
                sMs = std::max<int64_t>(0, m_dragOriginalEvent.start.milliseconds() + m_slideDeltaMs);
                eMs = sMs + dur;
            } else if (isRollingLeft) {
                eMs = m_rollPreviewMs;
            } else if (isRollingRight) {
                sMs = m_rollPreviewMs;
            }

            if (eMs < viewStartMs || sMs > viewEndMs) {
                continue;
            }

            const int y = kRulerHeight + visualLaneIdx * m_laneHeight - m_verticalScrollPx;
            if (y + m_laneHeight < kRulerHeight || y > videoLaneY) {
                continue;
            }

            const int x1 = std::max(kHeaderWidth + 1, timeToX(sMs));
            const int x2 = std::min(w, std::max(x1 + 6, timeToX(eMs)));
            const QRect clipRect(x1, y + 3, std::max(6, x2 - x1), m_laneHeight - 6);

            const bool selected = m_selectedRows.contains(i);
            const bool primary = (i == m_selectedRow);
            const bool hidden = isLayerHidden(ev->layer);
            const bool isComment = (ev->type == core::AssEventType::Comment);
            const bool overlaps = m_laneLayout.rowHasOverlap[static_cast<size_t>(i)];

            QColor fillColor;
            QColor accentColor;
            if (isRipplingThis || isRippleAffected) {
                fillColor = QColor(84, 72, 34);
                accentColor = QColor(255, 206, 68);
            } else if (isMovingGroup || isTrimmingGroup || isSlidingThis || isRollingLeft || isRollingRight) {
                fillColor = QColor(49, 108, 178);
                accentColor = QColor(255, 178, 36);
            } else if (selected) {
                fillColor = primary ? QColor(45, 98, 168) : QColor(39, 82, 138);
                accentColor = primary ? QColor(110, 184, 255) : QColor(59, 142, 234);
            } else if (isComment) {
                fillColor = QColor(42, 44, 52);
                accentColor = QColor(102, 108, 124);
            } else {
                const auto [sFill, sAccent] = styleClipColors(ev->style);
                fillColor = sFill;
                accentColor = sAccent;
            }
            if (hidden) {
                fillColor.setAlpha(95);
                accentColor.setAlpha(110);
            }

            p.save();
            p.setRenderHint(QPainter::Antialiasing, true);
            QPainterPath path;
            path.addRoundedRect(QRectF(clipRect), 3.0, 3.0);
            p.fillPath(path, fillColor);

            // Top 2px semantic accent bar & edge indicators strictly intersected with subtitle viewport clip
            p.save();
            p.setClipPath(path, Qt::IntersectClip);
            p.fillRect(clipRect.left(), clipRect.top(), clipRect.width(), 2, accentColor);

            // Overlap awareness left edge indicator (amber pip)
            if (overlaps) {
                p.fillRect(clipRect.left(), clipRect.top() + 2, 3, clipRect.height() - 2, QColor(255, 178, 36));
            }

            // Hover trim grip handles at left & right edges
            if (m_hoverRow == i && clipRect.width() > 20 && m_tool == TimelineTool::Select) {
                p.fillRect(clipRect.left(), clipRect.top() + 3, 2, clipRect.height() - 6, QColor(233, 234, 240, 160));
                p.fillRect(clipRect.right() - 1, clipRect.top() + 3, 2, clipRect.height() - 6, QColor(233, 234, 240, 160));
            }
            p.restore();

            p.setPen(primary ? QColor(233, 234, 240)
                             : (selected ? QColor(125, 188, 255) : QColor(24, 28, 38)));
            p.drawPath(path);
            p.restore();

            if (clipRect.width() > 22) {
                const int leftPad = overlaps ? 7 : 5;
                const QString rawLabel = QString::fromStdString(ev->visibleText());
                const QString elided = fm.elidedText(rawLabel, Qt::ElideRight, std::max(8, clipRect.width() - leftPad - 4));
                p.setPen(hidden ? QColor(145, 150, 168) : QColor(233, 234, 240));
                p.drawText(clipRect.adjusted(leftPad, 1, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, elided);
            }
        }
    }
    p.restore();

    // Crisp vertical scrollbar on right edge of subtitle tracks whenever tracks overflow
    const QRect vThumb = verticalScrollThumbRect();
    if (!vThumb.isNull()) {
        p.fillRect(width() - 10, kRulerHeight, 10, subViewportH, QColor(17, 18, 23, 180));
        p.fillRect(vThumb, (m_dragMode == DragMode::ScrollVertical) ? QColor(96, 168, 245) : QColor(72, 78, 96));
    }

    // Crisp horizontal splitter bar separating Subtitle tracks from pinned V1/A1 media tracks
    p.fillRect(0, videoLaneY - 1, w, 2, QColor(58, 65, 86));
    p.setPen(QColor(110, 120, 148));
    p.drawLine(kHeaderWidth / 2 - 14, videoLaneY, kHeaderWidth / 2 + 14, videoLaneY);

    // Pinned V1 Video & Keyframes lane
    p.fillRect(0, videoLaneY + 1, kHeaderWidth, kVideoLaneHeight - 1, QColor(25, 27, 35));
    p.fillRect(kHeaderWidth + 1, videoLaneY + 1, w - kHeaderWidth - 1, kVideoLaneHeight - 1, QColor(21, 24, 32));
    p.setPen(QColor(42, 46, 62));
    p.drawLine(0, videoLaneY + kVideoLaneHeight, w, videoLaneY + kVideoLaneHeight);
    p.setPen(QColor(138, 174, 222));
    p.drawText(QRect(10, videoLaneY + 1, kHeaderWidth - 14, kVideoLaneHeight - 1), Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("V1  Video / KF"));

    if (m_audioData) {
        p.setPen(QColor(225, 130, 195, 170));
        for (const int64_t kfMs : m_audioData->keyframeTimesMs) {
            const int x = timeToX(kfMs);
            if (x <= kHeaderWidth || x >= w) {
                continue;
            }
            p.drawLine(x, videoLaneY + 4, x, videoLaneY + kVideoLaneHeight - 4);
        }
    }

    // Pinned A1 Audio Waveform / Spectrogram lane (strictly bounded to visible canvas height)
    const int visibleAudioH = std::max(1, std::min(m_audioLaneHeight, h - audioLaneY));
    p.fillRect(0, audioLaneY + 1, kHeaderWidth, std::max(1, visibleAudioH - 1), QColor(23, 25, 31));
    const QRect audioRect(kHeaderWidth + 1, audioLaneY + 1, std::max(1, w - kHeaderWidth - 1), std::max(1, visibleAudioH - 1));
    drawAudioTrack(p, audioRect);
    p.setPen(QColor(38, 41, 56));
    p.drawLine(0, audioLaneY + visibleAudioH, w, audioLaneY + visibleAudioH);
    p.setPen(QColor(110, 196, 162));
    p.drawText(QRect(10, audioLaneY + 1, kHeaderWidth - 14, std::max(1, visibleAudioH - 1)), Qt::AlignVCenter | Qt::AlignLeft,
               m_audioMode == AudioDisplayMode::Waveform ? QStringLiteral("A1  Waveform") : QStringLiteral("A1  Spectrum"));

    // Timeline Markers (M) — rendered in lower ruler band (y=19..33) so upper timecode stays unobstructed
    int lastMarkerLabelRightX = kHeaderWidth;
    const QFontMetrics markerFm(p.font());
    for (size_t i = 0; i < m_markers.size(); ++i) {
        const bool draggingThis = (m_dragMode == DragMode::DragMarker && m_dragMarkerIdx == static_cast<int>(i));
        const bool selectedThis = (m_selectedMarkerIdx == static_cast<int>(i));
        const int64_t mMs = draggingThis ? m_dragMarkerPreviewMs : m_markers[i].timeMs;
        const int x = timeToX(mMs);
        if (x <= kHeaderWidth || x >= w) {
            continue;
        }
        const QColor baseCol = m_markers[i].color.isValid() ? m_markers[i].color : QColor(88, 206, 138);
        QColor lineCol = selectedThis ? baseCol.lighter(125) : baseCol;
        lineCol.setAlpha(selectedThis ? 225 : 150);
        p.setPen(QPen(lineCol, selectedThis ? 2 : 1, Qt::DashLine));
        p.drawLine(x, kRulerHeight, x, h);
        p.setBrush(selectedThis ? baseCol.lighter(125) : baseCol);
        p.setPen(selectedThis ? QPen(QColor(255, 255, 255), 1.5) : QPen(baseCol.darker(260), 1.0));
        const QPolygon diamond({QPoint(x, 19), QPoint(x + 6, 26), QPoint(x, 33), QPoint(x - 6, 26)});
        p.drawPolygon(diamond);
        if (!m_markers[i].label.isEmpty() && x + 8 > lastMarkerLabelRightX) {
            const QString lbl = markerFm.elidedText(m_markers[i].label, Qt::ElideRight, 110);
            const int lblW = markerFm.horizontalAdvance(lbl);
            const QRect pillRect(x + 7, 19, lblW + 8, 14);
            p.setPen(Qt::NoPen);
            QColor bgCol = baseCol.darker(320);
            bgCol.setAlpha(215);
            p.setBrush(bgCol);
            p.drawRoundedRect(pillRect, 3, 3);
            p.setPen(baseCol.lighter(155));
            p.drawText(pillRect.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, lbl);
            lastMarkerLabelRightX = pillRect.right() + 4;
        }
    }

    // Integrated Sequence Timeline Karaoke Syllable Cells & Draggable Dividers on A1 lane
    // Shares the exact same `shouldRenderKaraokeDividers()` predicate as `hitTestKaraokeDivider()`.
    if (shouldRenderKaraokeDividers()) {
        const int kBarH = std::min(16, std::max(12, m_audioLaneHeight / 3));
        QFont kFont = p.font();
        kFont.setPointSizeF(7.8);
        kFont.setWeight(QFont::DemiBold);
        p.setFont(kFont);
        const QFontMetrics kfm(kFont);

        p.save();
        p.setClipRect(audioRect);
        for (size_t i = 0; i < m_karaokeSyllables.size() && i + 1 < m_karaokeTapMs.size(); ++i) {
            const int64_t tStart = (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx == static_cast<int>(i))
                                       ? m_dragKaraokePreviewMs
                                       : m_karaokeTapMs[i];
            const int64_t tEnd = (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx == static_cast<int>(i + 1))
                                     ? m_dragKaraokePreviewMs
                                     : m_karaokeTapMs[i + 1];
            const int x1 = std::max(audioRect.left(), timeToX(tStart));
            const int x2 = std::min(audioRect.right(), timeToX(tEnd));
            if (x2 <= x1 + 1) continue;

            const bool singing = (m_playheadMs >= tStart && m_playheadMs < tEnd);
            const QRect band(x1, audioLaneY + 1, x2 - x1, kBarH);
            p.fillRect(band, singing ? QColor(255, 178, 36, 125)
                                     : ((i % 2 == 0) ? QColor(34, 48, 66, 175) : QColor(26, 36, 52, 175)));
            if (band.width() >= 18) {
                const QString lbl = kfm.elidedText(
                    QString::fromStdString(m_karaokeSyllables[i]).trimmed(),
                    Qt::ElideRight,
                    band.width() - 4
                );
                p.setPen(singing ? QColor(18, 20, 24) : QColor(232, 238, 248));
                p.drawText(band.adjusted(2, 0, -2, 0), Qt::AlignCenter, lbl);
            }
        }

        for (size_t i = 0; i < m_karaokeTapMs.size(); ++i) {
            const bool active = (m_hoverKaraokeIdx == static_cast<int>(i) ||
                                 (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx == static_cast<int>(i)));
            const int64_t tMs = (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx == static_cast<int>(i))
                                    ? m_dragKaraokePreviewMs
                                    : m_karaokeTapMs[i];
            const int x = timeToX(tMs);
            if (x <= audioRect.left() || x >= audioRect.right()) continue;
            p.setPen(QPen(active ? QColor(255, 236, 148) : QColor(255, 178, 36, 200), active ? 2 : 1));
            p.drawLine(x, audioLaneY + 1, x, audioLaneY + m_audioLaneHeight - 1);
        }
        p.restore();
    }

    // Marquee Rubber-Band Selection Box or Zoom Marquee Region Box
    if (m_dragMode == DragMode::MarqueeSelect) {
        const QRect box = QRect(m_marqueeOrigin, m_marqueeCurrent).normalized();
        p.fillRect(box, QColor(59, 142, 234, 44));
        p.setPen(QPen(QColor(96, 172, 255), 1));
        p.drawRect(box);
    } else if (m_dragMode == DragMode::ZoomMarquee && m_dragThresholdCrossed) {
        const int zx1 = std::max(kHeaderWidth + 1, std::min(m_marqueeOrigin.x(), m_marqueeCurrent.x()));
        const int zx2 = std::min(w - 1, std::max(m_marqueeOrigin.x(), m_marqueeCurrent.x()));
        const QRect zBox(zx1, kRulerHeight, std::max(2, zx2 - zx1), h - kRulerHeight);
        p.fillRect(zBox, QColor(255, 178, 36, 36));
        p.setPen(QPen(QColor(255, 178, 36, 200), 1, Qt::DashLine));
        p.drawRect(zBox);
    }

    // Magnetic snap guideline
    if (m_activeSnapGuideMs >= 0) {
        const int sx = timeToX(m_activeSnapGuideMs);
        if (sx > kHeaderWidth && sx < w) {
            p.setPen(QPen(QColor(255, 225, 110), 1, Qt::DotLine));
            p.drawLine(sx, kRulerHeight, sx, h);
        }
    }

    // Razor hover indicator
    if (m_tool == TimelineTool::Razor && m_hoverX > kHeaderWidth && m_hoverX < w) {
        p.setPen(QColor(235, 92, 92, 210));
        p.drawLine(m_hoverX, kRulerHeight, m_hoverX, videoLaneY);
    }

    // Playhead (Takari Amber cap + hairline)
    const int playheadX = timeToX(m_playheadMs);
    if (playheadX >= kHeaderWidth && playheadX <= w) {
        p.setBrush(QColor(255, 178, 36));
        p.setPen(Qt::NoPen);
        // Bottom-anchored playhead cap in lower ruler band (y=19..36) so top timecode labels remain crisp
        const QPolygon head({
            QPoint(playheadX - 6, 19),
            QPoint(playheadX + 6, 19),
            QPoint(playheadX + 6, 28),
            QPoint(playheadX, kRulerHeight),
            QPoint(playheadX - 6, 28)
        });
        p.drawPolygon(head);
        p.setPen(QColor(255, 178, 36));
        p.drawLine(playheadX, kRulerHeight, playheadX, h);
    }

    // Floating Drag Delta HUD Tooltip (Move / Trim / Ripple / Roll / Slide / Zoom)
    drawDragHudBadge(p);
}

void TimelineCanvasWidget::drawDragHudBadge(QPainter& p) const {
    if (!m_dragThresholdCrossed || m_dragHudText.isEmpty()) {
        return;
    }
    QFont f = p.font();
    f.setPointSizeF(8.5);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(m_dragHudText) + 14;
    const int th = 20;
    const int bx = std::clamp(m_lastDragCursorPos.x() + 14, kHeaderWidth + 4, std::max(kHeaderWidth + 4, width() - tw - 6));
    const int by = std::clamp(m_lastDragCursorPos.y() - th - 10, kRulerHeight + 4, std::max(kRulerHeight + 4, height() - th - 4));
    const QRect box(bx, by, tw, th);
    p.setPen(QColor(255, 178, 36, 200));
    p.setBrush(QColor(18, 20, 27, 235));
    p.drawRoundedRect(box, 3.0, 3.0);
    p.setPen(QColor(242, 244, 250));
    p.drawText(box, Qt::AlignCenter, m_dragHudText);
}


} // namespace aegicut::ui

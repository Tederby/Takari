#include "ui/TimelinePanel.hpp"

#include "core/AssTime.hpp"
#include "ui/UndoCommands.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace aegicut::ui {

namespace {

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

QFrame* makeHeaderDivider(QWidget* parent) {
    auto* sep = new QFrame(parent);
    sep->setObjectName(QStringLiteral("toolbarDivider"));
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedWidth(1);
    sep->setFixedHeight(18);
    return sep;
}

QPushButton* makeToolPaletteButton(
    const QString& iconPath,
    const QString& fallbackGlyph,
    const QString& tooltipHtml,
    QWidget* parent
) {
    auto* btn = new QPushButton(parent);
    btn->setProperty("toolPalette", true);
    btn->setCheckable(true);
    btn->setFixedSize(28, 28);
    btn->setToolTip(tooltipHtml);
    btn->setFocusPolicy(Qt::NoFocus);
    const QIcon icon(iconPath);
    if (!icon.isNull()) {
        btn->setIcon(icon);
        btn->setIconSize(QSize(15, 15));
    } else {
        btn->setText(fallbackGlyph);
    }
    return btn;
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
    m_viewStartSec = std::clamp(viewStartSec, 0.0, std::max(0.0, m_totalSec - m_visibleSec * 0.25));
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
    const double targetStart = std::max(0.0, frac * m_totalSec - m_visibleSec * 0.5);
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
            const double maxStart = std::max(0.0, m_totalSec - m_dragOriginVisibleSec * 0.25);
            const double newStart = std::clamp(m_dragOriginStartSec + deltaSec, 0.0, maxStart);
            emit viewRangeRequested(newStart, m_dragOriginVisibleSec);
        } else if (m_dragPart == DragPart::LeftHandle) {
            const double anchoredEnd = m_dragOriginStartSec + m_dragOriginVisibleSec;
            const double newStart = std::clamp(m_dragOriginStartSec + deltaSec, 0.0, std::max(0.0, anchoredEnd - kMinVisibleSec));
            const double newVisible = std::max(kMinVisibleSec, anchoredEnd - newStart);
            emit viewRangeRequested(newStart, newVisible);
        } else if (m_dragPart == DragPart::RightHandle) {
            const double newVisible = std::clamp(m_dragOriginVisibleSec + deltaSec, kMinVisibleSec, std::max(m_totalSec, m_dragOriginVisibleSec));
            emit viewRangeRequested(m_dragOriginStartSec, newVisible);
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
    setMinimumHeight(165);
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
    ensureTimeVisible(m_playheadMs);
    update();
}

void TimelineCanvasWidget::ensureTimeVisible(int64_t ms) {
    const int px = timeToX(ms);
    if (px > width() - 24 && width() > kHeaderWidth + 40) {
        const double visSec = visibleTimelineSeconds();
        m_viewStartSec = std::max(0.0, static_cast<double>(ms) / 1000.0 - visSec * 0.2);
        emit viewRangeChanged();
    } else if (px < kHeaderWidth && m_viewStartSec > 0.0) {
        m_viewStartSec = std::max(0.0, static_cast<double>(ms) / 1000.0 - 0.5);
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
        case TimelineTool::RollingEdit:
            setCursor(Qt::SizeHorCursor);
            break;
        case TimelineTool::Zoom:
            setCursor(Qt::CrossCursor);
            break;
        case TimelineTool::TrackSelectForward:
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

void TimelineCanvasWidget::zoomIn() {
    const double anchorSec = static_cast<double>(m_playheadMs) / 1000.0;
    const int anchorX = timeToX(m_playheadMs);
    const bool keepPlayheadInPlace = (anchorX > kHeaderWidth && anchorX < width());
    m_pxPerSec = std::clamp(m_pxPerSec * 1.25, 8.0, 600.0);
    if (keepPlayheadInPlace) {
        m_viewStartSec = std::max(0.0, anchorSec - static_cast<double>(anchorX - kHeaderWidth) / m_pxPerSec);
    }
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::zoomOut() {
    const double anchorSec = static_cast<double>(m_playheadMs) / 1000.0;
    const int anchorX = timeToX(m_playheadMs);
    const bool keepPlayheadInPlace = (anchorX > kHeaderWidth && anchorX < width());
    m_pxPerSec = std::clamp(m_pxPerSec / 1.25, 8.0, 600.0);
    if (keepPlayheadInPlace) {
        m_viewStartSec = std::max(0.0, anchorSec - static_cast<double>(anchorX - kHeaderWidth) / m_pxPerSec);
    }
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::zoomToFit() {
    const double total = std::max(5.0, totalTimelineSeconds());
    const int availW = std::max(200, width() - kHeaderWidth - 20);
    m_viewStartSec = 0.0;
    setPixelsPerSecond(static_cast<double>(availW) / total);
}

void TimelineCanvasWidget::setPixelsPerSecond(double pxPerSec) {
    m_pxPerSec = std::clamp(pxPerSec, 8.0, 600.0);
    emit viewRangeChanged();
    update();
}

void TimelineCanvasWidget::setViewStartSeconds(double sec) {
    m_viewStartSec = std::max(0.0, sec);
    update();
}

void TimelineCanvasWidget::setViewRange(double viewStartSec, double visibleSec) {
    const int availW = std::max(40, width() - kHeaderWidth);
    const double clampedVis = std::max(0.5, visibleSec);
    m_pxPerSec = std::clamp(static_cast<double>(availW) / clampedVis, 8.0, 600.0);
    m_viewStartSec = std::max(0.0, viewStartSec);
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

int TimelineCanvasWidget::timeToX(int64_t ms) const noexcept {
    const double sec = static_cast<double>(ms) / 1000.0;
    return kHeaderWidth + static_cast<int>(std::lround((sec - m_viewStartSec) * m_pxPerSec));
}

int64_t TimelineCanvasWidget::xToTime(int x) const noexcept {
    const double sec = m_viewStartSec + static_cast<double>(x - kHeaderWidth) / m_pxPerSec;
    return std::max<int64_t>(0, static_cast<int64_t>(std::llround(sec * 1000.0)));
}

int TimelineCanvasWidget::subtitleViewportHeight() const noexcept {
    return std::max(m_laneHeight, height() - kRulerHeight - kVideoLaneHeight - kAudioLaneHeight);
}

int TimelineCanvasWidget::maxVerticalScrollPx() const noexcept {
    rebuildLaneLayout();
    const int contentH = static_cast<int>(m_laneLayout.visualLanes.size()) * m_laneHeight;
    return std::max(0, contentH - subtitleViewportHeight());
}

int TimelineCanvasWidget::audioLaneTopY() const noexcept {
    return kRulerHeight + subtitleViewportHeight() + kVideoLaneHeight;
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
    if (pos.y() < audioY || pos.y() > audioY + kAudioLaneHeight) {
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

void TimelineCanvasWidget::emitSelectionSnapshot() {
    QVector<int> rows;
    rows.reserve(static_cast<qsizetype>(m_selectedRows.size()));
    for (const int r : m_selectedRows) {
        rows.push_back(r);
    }
    emit selectionChanged(rows, m_selectedRow);
}

void TimelineCanvasWidget::drawAudioTrack(QPainter& p, const QRect& rect) const {
    p.fillRect(rect, QColor(17, 19, 25));
    if (!m_audioData) {
        p.setPen(QColor(102, 108, 128));
        p.drawText(rect.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Drop media or open Video/Audio (Ctrl+Shift+O) for Waveform & FFT Spectrogram"));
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
        return;
    }

    if (m_audioData->peakMax.empty()) {
        return;
    }
    const int midY = rect.center().y();
    const double halfH = static_cast<double>(rect.height() - 6) * 0.5;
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
            mn = std::min(mn, m_audioData->peakMin[k]);
            mx = std::max(mx, m_audioData->peakMax[k]);
        }
        const int yTop = midY - static_cast<int>(std::lround(static_cast<double>(mx) * halfH));
        const int yBot = midY - static_cast<int>(std::lround(static_cast<double>(mn) * halfH));
        p.drawLine(x, yTop, x, std::max(yTop + 1, yBot));
    }

    p.setPen(QColor(46, 98, 84, 150));
    p.drawLine(rect.left(), midY, rect.right(), midY);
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

    // Adaptive ruler ticks (major + subtle minor ticks)
    const double rawStep = 84.0 / m_pxPerSec;
    double stepSec = 1.0;
    if (rawStep <= 0.25) stepSec = 0.25;
    else if (rawStep <= 0.5) stepSec = 0.5;
    else if (rawStep <= 1.0) stepSec = 1.0;
    else if (rawStep <= 2.0) stepSec = 2.0;
    else if (rawStep <= 5.0) stepSec = 5.0;
    else stepSec = 10.0;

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
            p.drawLine(x, kRulerHeight - 10, x, kRulerHeight);
            p.setPen(QColor(142, 149, 171));
            p.drawText(x + 4, kRulerHeight - 12,
                       QString::fromStdString(core::AssTime(static_cast<int64_t>(std::llround(t * 1000.0))).toString()));
        }
        // Minor half-step tick
        const int mx = kHeaderWidth + static_cast<int>(std::lround((t + stepSec * 0.5 - m_viewStartSec) * m_pxPerSec));
        if (mx > kHeaderWidth && mx < w) {
            p.setPen(QColor(55, 60, 78));
            p.drawLine(mx, kRulerHeight - 5, mx, kRulerHeight);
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

        QColor laneBg = (i % 2 == 0) ? QColor(23, 25, 33) : QColor(20, 22, 29);
        if (locked) {
            laneBg = QColor(26, 23, 27);
        }
        p.fillRect(kHeaderWidth + 1, y, w - kHeaderWidth - 1, m_laneHeight, laneBg);
        p.fillRect(0, y, kHeaderWidth, m_laneHeight, QColor(25, 27, 35));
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
            const bool isTrimmingThis =
                (m_dragRow == i && m_dragThresholdCrossed &&
                 (m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight));
            const bool isRollingLeft = (m_dragMode == DragMode::RollingEdit && m_rollLeftRow == i);
            const bool isRollingRight = (m_dragMode == DragMode::RollingEdit && m_rollRightRow == i);

            int64_t sMs = ev->start.milliseconds();
            int64_t eMs = ev->end.milliseconds();
            int visualLaneIdx = m_laneLayout.rowVisualLane[static_cast<size_t>(i)];

            if (isMovingGroup) {
                const auto& orig = m_dragGroupOriginals.at(i);
                sMs = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                eMs = sMs + orig.durationMs();
                visualLaneIdx = std::clamp(visualLaneIdx + m_dragLayerDelta, 0, std::max(0, subTrackCount - 1));
            } else if (isTrimmingThis) {
                sMs = m_previewStartMs;
                eMs = m_previewEndMs;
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
            if (isMovingGroup || isTrimmingThis || isRollingLeft || isRollingRight) {
                fillColor = QColor(49, 108, 178);
                accentColor = QColor(255, 178, 36);
            } else if (selected) {
                fillColor = primary ? QColor(45, 98, 168) : QColor(39, 82, 138);
                accentColor = primary ? QColor(110, 184, 255) : QColor(59, 142, 234);
            } else if (isComment) {
                fillColor = QColor(44, 47, 60);
                accentColor = QColor(110, 116, 138);
            } else {
                fillColor = QColor(38, 60, 92);
                accentColor = QColor(59, 142, 234);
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

            // Top 2px semantic accent bar
            p.setClipPath(path);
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

            p.setClipping(false);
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

    // Pinned V1 Video & Keyframes lane
    p.setPen(QColor(45, 49, 66));
    p.drawLine(0, videoLaneY, w, videoLaneY);
    p.fillRect(0, videoLaneY, kHeaderWidth, kVideoLaneHeight, QColor(25, 27, 35));
    p.fillRect(kHeaderWidth + 1, videoLaneY, w - kHeaderWidth - 1, kVideoLaneHeight, QColor(21, 24, 32));
    p.setPen(QColor(38, 41, 56));
    p.drawLine(0, videoLaneY + kVideoLaneHeight, w, videoLaneY + kVideoLaneHeight);
    p.setPen(QColor(138, 174, 222));
    p.drawText(QRect(10, videoLaneY, kHeaderWidth - 14, kVideoLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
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

    // Pinned A1 Audio Waveform / Spectrogram lane
    p.fillRect(0, audioLaneY, kHeaderWidth, kAudioLaneHeight, QColor(25, 27, 35));
    const QRect audioRect(kHeaderWidth + 1, audioLaneY, std::max(1, w - kHeaderWidth - 1), kAudioLaneHeight);
    drawAudioTrack(p, audioRect);
    p.setPen(QColor(38, 41, 56));
    p.drawLine(0, audioLaneY + kAudioLaneHeight, w, audioLaneY + kAudioLaneHeight);
    p.setPen(QColor(110, 196, 162));
    p.drawText(QRect(10, audioLaneY, kHeaderWidth - 14, kAudioLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
               m_audioMode == AudioDisplayMode::Waveform ? QStringLiteral("A1  Waveform") : QStringLiteral("A1  Spectrum"));

    // Timeline Markers (M) — interactive, selectable, draggable, with optional labels
    for (size_t i = 0; i < m_markers.size(); ++i) {
        const bool draggingThis = (m_dragMode == DragMode::DragMarker && m_dragMarkerIdx == static_cast<int>(i));
        const bool selectedThis = (m_selectedMarkerIdx == static_cast<int>(i));
        const int64_t mMs = draggingThis ? m_dragMarkerPreviewMs : m_markers[i].timeMs;
        const int x = timeToX(mMs);
        if (x <= kHeaderWidth || x >= w) {
            continue;
        }
        const QColor lineCol = selectedThis ? QColor(145, 240, 180, 220) : QColor(95, 210, 145, 145);
        p.setPen(QPen(lineCol, selectedThis ? 2 : 1, Qt::DashLine));
        p.drawLine(x, kRulerHeight, x, h);
        p.setBrush(selectedThis ? QColor(125, 245, 175) : QColor(88, 206, 138));
        p.setPen(selectedThis ? QPen(QColor(255, 255, 255), 1.5) : QPen(QColor(20, 48, 32), 1.0));
        const QPolygon diamond({QPoint(x, 5), QPoint(x + 6, 12), QPoint(x, 19), QPoint(x - 6, 12)});
        p.drawPolygon(diamond);
        if (!m_markers[i].label.isEmpty()) {
            p.setPen(QColor(175, 242, 200));
            p.drawText(x + 8, 16, m_markers[i].label);
        }
    }

    // Draggable Karaoke Syllable Dividers overlaid on A1 audio track
    for (size_t i = 0; i < m_karaokeTapMs.size(); ++i) {
        const bool draggingThis = (m_dragMode == DragMode::DragKaraokeDivider && m_dragKaraokeIdx == static_cast<int>(i));
        const bool hoveredThis = (m_hoverKaraokeIdx == static_cast<int>(i));
        const int64_t tMs = draggingThis ? m_dragKaraokePreviewMs : m_karaokeTapMs[i];
        const int x = timeToX(tMs);
        if (x <= kHeaderWidth || x >= w) {
            continue;
        }
        const QColor divColor = (draggingThis || hoveredThis) ? QColor(255, 224, 120) : QColor(255, 178, 36);
        p.setPen(QPen(divColor, (draggingThis || hoveredThis) ? 2 : 1));
        p.drawLine(x, kRulerHeight, x, audioLaneY + kAudioLaneHeight);

        // Top drag pill on A1 lane
        p.setBrush(divColor);
        p.setPen(Qt::NoPen);
        p.drawRect(x - 3, audioLaneY, 7, 5);

        if (i < m_karaokeSyllables.size()) {
            p.setPen(QColor(255, 232, 164));
            p.drawText(x + 4, audioLaneY + 15, QString::fromStdString(m_karaokeSyllables[i]));
        }
    }

    // Marquee Rubber-Band Selection Box
    if (m_dragMode == DragMode::MarqueeSelect) {
        const QRect box = QRect(m_marqueeOrigin, m_marqueeCurrent).normalized();
        p.fillRect(box, QColor(59, 142, 234, 44));
        p.setPen(QPen(QColor(96, 172, 255), 1));
        p.drawRect(box);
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
        const QPolygon head({
            QPoint(playheadX - 6, 0),
            QPoint(playheadX + 6, 0),
            QPoint(playheadX + 6, 9),
            QPoint(playheadX, 17),
            QPoint(playheadX - 6, 9)
        });
        p.drawPolygon(head);
        p.setPen(QColor(255, 178, 36));
        p.drawLine(playheadX, 16, playheadX, h);
    }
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

    // Track header toggles (Target / Lock / Hide)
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

    if (kHover >= 0) {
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

    // Premiere Pro Windows: Alt + Wheel = Horizontal Zoom anchored under mouse cursor.
    // On Windows, Qt swaps angleDelta().y() into angleDelta().x() when Alt is held.
    const int altZoomDelta = (deltaY != 0) ? deltaY : deltaX;
    if ((mods & Qt::AltModifier) != 0 && altZoomDelta != 0) {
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

    // Horizontal scrolling: bare Wheel (Premiere Pro Windows default), Shift+Wheel (fast 3x), or touchpad horizontal wheel
    const int primaryDelta = (deltaX != 0 && deltaY == 0) ? deltaX : deltaY;
    const double speedMult = ((mods & Qt::ShiftModifier) != 0) ? 3.0 : 1.0;
    const double stepSec = (primaryDelta > 0 ? -1.0 : 1.0) * (120.0 * speedMult / m_pxPerSec);
    m_viewStartSec = std::max(0.0, m_viewStartSec + stepSec);
    emit viewRangeChanged();
    update();
    event->accept();
}

// ---------------- KaraokeSyllableStripWidget ----------------

KaraokeSyllableStripWidget::KaraokeSyllableStripWidget(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(44);
    setMouseTracking(true);
    setToolTip(QStringLiteral("Click any syllable card to jump & re-tap from that syllable"));
}

void KaraokeSyllableStripWidget::clearSession() {
    m_chips.clear();
    m_hasSession = false;
    m_isComplete = false;
    m_scrollOffsetX = 0;
    m_hoverChipIdx = -1;
    update();
}

void KaraokeSyllableStripWidget::updateFromSession(const core::KaraokeTapSession& session) {
    m_chips.clear();
    m_hasSession = session.isActive();
    m_isComplete = session.isComplete();
    if (!m_hasSession) {
        update();
        return;
    }

    const auto& syls = session.syllables();
    const auto& taps = session.tapTimes();
    const size_t nextIdx = session.nextSyllableIndex();
    const bool hasSinging = session.hasSingingSyllable();
    const size_t singingIdx = session.currentSingingSyllableIndex();

    m_chips.reserve(syls.size());
    for (size_t i = 0; i < syls.size(); ++i) {
        ChipInfo chip;
        const QString trimmed = QString::fromStdString(syls[i]).trimmed();
        chip.text = trimmed.isEmpty() ? QStringLiteral("␣") : trimmed;
        chip.isSinging = hasSinging && (i == singingIdx);
        chip.isNextTarget = !m_isComplete && (i == nextIdx);
        if (i + 1 < taps.size()) {
            const int64_t durMs = std::max<int64_t>(10, taps[i + 1].milliseconds() - taps[i].milliseconds());
            chip.isTimed = true;
            chip.timingText = QStringLiteral("%1ms").arg(durMs);
        } else if (chip.isSinging) {
            chip.timingText = QStringLiteral("SINGING");
        } else if (chip.isNextTarget) {
            chip.timingText = QStringLiteral("TAP [M]");
        } else {
            chip.timingText = QStringLiteral("•");
        }
        m_chips.push_back(std::move(chip));
    }

    recomputeLayout();
    update();
}

void KaraokeSyllableStripWidget::recomputeLayout() const {
    const QFontMetrics fm(font());
    int x = 6;
    constexpr int kGap = 6;
    constexpr int kCardH = 36;
    const int y = (height() - kCardH) / 2;
    int focusCenterX = -1;

    for (auto& chip : m_chips) {
        const int textW = fm.horizontalAdvance(chip.text);
        const int subW = fm.horizontalAdvance(chip.timingText);
        const int cardW = std::max({46, textW + 18, subW + 14});
        chip.rect = QRect(x, y, cardW, kCardH);
        if (chip.isNextTarget || chip.isSinging) {
            focusCenterX = chip.rect.center().x();
        }
        x += cardW + kGap;
    }

    const int totalW = x + 6;
    const int maxScroll = std::max(0, totalW - width());
    if (focusCenterX >= 0 && maxScroll > 0) {
        m_scrollOffsetX = std::clamp(focusCenterX - width() / 2, 0, maxScroll);
    } else {
        m_scrollOffsetX = std::clamp(m_scrollOffsetX, 0, maxScroll);
    }
}

void KaraokeSyllableStripWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setPen(QColor(42, 46, 62));
    p.setBrush(QColor(17, 18, 24));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 4.0, 4.0);

    if (!m_hasSession || m_chips.empty()) {
        p.setPen(QColor(124, 130, 152));
        p.drawText(rect().adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Select a subtitle line with lyrics to start Karaoke timing — tap [M] on each syllable transition."));
        return;
    }

    recomputeLayout();

    QFont titleFont = p.font();
    titleFont.setWeight(QFont::DemiBold);
    titleFont.setPointSizeF(9.5);

    QFont subFont = p.font();
    subFont.setPointSizeF(7.5);
    subFont.setWeight(QFont::Medium);

    p.save();
    p.setClipRect(rect().adjusted(2, 2, -2, -2));
    for (size_t i = 0; i < m_chips.size(); ++i) {
        const auto& chip = m_chips[i];
        const QRect r = chip.rect.translated(-m_scrollOffsetX, 0);
        if (r.right() < 0 || r.left() > width()) {
            continue;
        }
        const bool hovered = (m_hoverChipIdx == static_cast<int>(i));

        QColor bg;
        QColor border;
        QColor mainTxt;
        QColor subTxt;

        if (chip.isSinging) {
            bg = QColor(255, 178, 36);
            border = QColor(255, 212, 118);
            mainTxt = QColor(20, 22, 28);
            subTxt = QColor(48, 38, 16);
        } else if (chip.isNextTarget) {
            bg = QColor(29, 46, 70);
            border = QColor(59, 142, 234);
            mainTxt = QColor(235, 244, 255);
            subTxt = QColor(126, 192, 255);
        } else if (chip.isTimed) {
            bg = hovered ? QColor(34, 52, 58) : QColor(26, 40, 46);
            border = hovered ? QColor(88, 168, 148) : QColor(48, 84, 90);
            mainTxt = QColor(233, 234, 240);
            subTxt = QColor(123, 214, 162);
        } else {
            bg = hovered ? QColor(34, 38, 52) : QColor(26, 28, 38);
            border = hovered ? QColor(84, 92, 120) : QColor(48, 52, 70);
            mainTxt = QColor(172, 178, 198);
            subTxt = QColor(108, 114, 136);
        }

        p.setPen(QPen(border, (chip.isSinging || chip.isNextTarget) ? 1.6 : 1.0));
        p.setBrush(bg);
        p.drawRoundedRect(QRectF(r), 5.0, 5.0);

        p.setFont(titleFont);
        p.setPen(mainTxt);
        p.drawText(QRect(r.left() + 4, r.top() + 2, r.width() - 8, 18), Qt::AlignCenter, chip.text);

        p.setFont(subFont);
        p.setPen(subTxt);
        p.drawText(QRect(r.left() + 4, r.top() + 20, r.width() - 8, 14), Qt::AlignCenter, chip.timingText);
    }
    p.restore();
}

void KaraokeSyllableStripWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_hasSession) {
        const QPoint pos = event->position().toPoint();
        for (size_t i = 0; i < m_chips.size(); ++i) {
            if (m_chips[i].rect.translated(-m_scrollOffsetX, 0).contains(pos)) {
                emit syllableClicked(static_cast<int>(i));
                event->accept();
                return;
            }
        }
    }
    QWidget::mousePressEvent(event);
}

void KaraokeSyllableStripWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    int hit = -1;
    for (size_t i = 0; i < m_chips.size(); ++i) {
        if (m_chips[i].rect.translated(-m_scrollOffsetX, 0).contains(pos)) {
            hit = static_cast<int>(i);
            break;
        }
    }
    if (hit != m_hoverChipIdx) {
        m_hoverChipIdx = hit;
        setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void KaraokeSyllableStripWidget::leaveEvent(QEvent* event) {
    if (m_hoverChipIdx >= 0) {
        m_hoverChipIdx = -1;
        setCursor(Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------- TimelinePanel ----------------

TimelinePanel::TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent)
    : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(4, 4, 4, 4);
    rootLayout->setSpacing(4);

    // Row 1: Grouped Header Bar (no [V] bracket clutter; icons + rich tooltips)
    auto* headerBar = new QHBoxLayout();
    headerBar->setContentsMargins(2, 0, 2, 0);
    headerBar->setSpacing(4);

    m_snapBtn = new QPushButton(QStringLiteral("Snap"), this);
    m_snapBtn->setCheckable(true);
    m_snapBtn->setChecked(true);
    m_snapBtn->setProperty("compact", true);
    m_snapBtn->setIcon(QIcon(QStringLiteral(":/icons/snap.svg")));
    m_snapBtn->setToolTip(QStringLiteral("<b>Magnetic Snapping</b> (S)<br>Snap clips to playhead, keyframes, markers, and edges."));

    m_followPlayheadBtn = new QPushButton(QStringLiteral("Follow"), this);
    m_followPlayheadBtn->setCheckable(true);
    m_followPlayheadBtn->setChecked(false);
    m_followPlayheadBtn->setProperty("compact", true);
    m_followPlayheadBtn->setFixedWidth(104);
    m_followPlayheadBtn->setIcon(QIcon(QStringLiteral(":/icons/follow.svg")));
    m_followPlayheadBtn->setToolTip(QStringLiteral("<b>Selection Follows Playhead</b><br>Automatically select the subtitle clip under the playhead during scrub or playback."));

    auto* trimLeftBtn = new QPushButton(QStringLiteral("Trim L"), this);
    trimLeftBtn->setProperty("compact", true);
    trimLeftBtn->setToolTip(QStringLiteral("<b>Trim Start to Playhead</b> (Q or [)<br>Sets clip start to playhead and cuts any preceding overlap on the same layer."));

    auto* splitBtn = new QPushButton(QStringLiteral("Split"), this);
    splitBtn->setProperty("compact", true);
    splitBtn->setIcon(QIcon(QStringLiteral(":/icons/split.svg")));
    splitBtn->setToolTip(QStringLiteral("<b>Add Edit / Split</b> (Ctrl+K)<br>Splits the active subtitle clip at the playhead."));

    auto* trimRightBtn = new QPushButton(QStringLiteral("Trim R"), this);
    trimRightBtn->setProperty("compact", true);
    trimRightBtn->setToolTip(QStringLiteral("<b>Trim End to Playhead</b> (W or ])<br>Cuts the clip at the playhead and discards the right tail."));

    auto* markerBtn = new QPushButton(QStringLiteral("Marker"), this);
    markerBtn->setProperty("compact", true);
    markerBtn->setIcon(QIcon(QStringLiteral(":/icons/marker.svg")));
    markerBtn->setToolTip(QStringLiteral("<b>Add Marker</b> (M)<br>Drop a timeline marker at the playhead (or tap syllable in Karaoke Mode)."));

    auto* splitMarkersBtn = new QPushButton(QStringLiteral("Split @ M"), this);
    splitMarkersBtn->setProperty("compact", true);
    splitMarkersBtn->setToolTip(QStringLiteral("<b>Split Clip at Markers</b><br>Slices the active subtitle into sequential lines at every marker inside it."));

    auto* clearMarkersBtn = new QPushButton(QStringLiteral("Clear M"), this);
    clearMarkersBtn->setProperty("compact", true);
    clearMarkersBtn->setToolTip(QStringLiteral("<b>Clear All Markers</b> (Ctrl+Alt+M)"));

    m_karaokeModeBtn = new QPushButton(QStringLiteral("Karaoke"), this);
    m_karaokeModeBtn->setObjectName(QStringLiteral("karaokeToggleBtn"));
    m_karaokeModeBtn->setCheckable(true);
    m_karaokeModeBtn->setProperty("compact", true);
    m_karaokeModeBtn->setIcon(QIcon(QStringLiteral(":/icons/karaoke.svg")));
    m_karaokeModeBtn->setToolTip(QStringLiteral("<b>Karaoke Tap Mode</b><br>Live 1-button syllable timing with latency compensation & waveform dividers (Esc to exit)."));

    m_audioModeBtn = new QPushButton(QStringLiteral("Spectrum"), this);
    m_audioModeBtn->setCheckable(true);
    m_audioModeBtn->setProperty("compact", true);
    m_audioModeBtn->setIcon(QIcon(QStringLiteral(":/icons/spectrum.svg")));
    m_audioModeBtn->setToolTip(QStringLiteral("<b>Audio Display</b><br>Toggle A1 between PCM Waveform and 64-bin FFT Spectrogram."));

    auto* zoomOutBtn = new QPushButton(QStringLiteral("-"), this);
    zoomOutBtn->setProperty("compact", true);
    zoomOutBtn->setFixedWidth(24);
    zoomOutBtn->setToolTip(QStringLiteral("<b>Zoom Out</b> (-)"));

    auto* zoomInBtn = new QPushButton(QStringLiteral("+"), this);
    zoomInBtn->setProperty("compact", true);
    zoomInBtn->setFixedWidth(24);
    zoomInBtn->setToolTip(QStringLiteral("<b>Zoom In</b> (=)"));

    auto* zoomFitBtn = new QPushButton(QStringLiteral("Fit"), this);
    zoomFitBtn->setProperty("compact", true);
    zoomFitBtn->setToolTip(QStringLiteral("<b>Zoom to Fit</b> (\\)"));

    headerBar->addWidget(m_snapBtn);
    headerBar->addWidget(m_followPlayheadBtn);
    headerBar->addWidget(makeHeaderDivider(this));
    headerBar->addWidget(trimLeftBtn);
    headerBar->addWidget(splitBtn);
    headerBar->addWidget(trimRightBtn);
    headerBar->addWidget(makeHeaderDivider(this));
    headerBar->addWidget(markerBtn);
    headerBar->addWidget(splitMarkersBtn);
    headerBar->addWidget(clearMarkersBtn);
    headerBar->addWidget(makeHeaderDivider(this));
    headerBar->addWidget(m_karaokeModeBtn);
    headerBar->addWidget(m_audioModeBtn);
    headerBar->addStretch();
    headerBar->addWidget(zoomOutBtn);
    headerBar->addWidget(zoomInBtn);
    headerBar->addWidget(zoomFitBtn);

    // Row 2: First-Class Visual Karaoke Workbench (3 clean rows, hidden when inactive)
    m_karaokeBar = new QWidget(this);
    m_karaokeBar->setObjectName(QStringLiteral("karaokeBar"));
    auto* kRoot = new QVBoxLayout(m_karaokeBar);
    kRoot->setContentsMargins(8, 6, 8, 6);
    kRoot->setSpacing(5);

    auto* kRow1 = new QHBoxLayout();
    kRow1->setSpacing(6);

    auto* kBannerPill = new QLabel(QStringLiteral("KARAOKE WORKBENCH"), m_karaokeBar);
    kBannerPill->setObjectName(QStringLiteral("karaokeBannerPill"));

    m_karaokeTagCombo = new QComboBox(m_karaokeBar);
    m_karaokeTagCombo->addItems({QStringLiteral("\\kf Sweep"), QStringLiteral("\\k Instant"), QStringLiteral("\\ko Outline")});
    m_karaokeTagCombo->setToolTip(QStringLiteral("Karaoke Animation Style — switches \\kf / \\k / \\ko live on the current lyric"));

    m_karaokeAnchorBtn = new QPushButton(QStringLiteral("Anchor Start"), m_karaokeBar);
    m_karaokeAnchorBtn->setCheckable(true);
    m_karaokeAnchorBtn->setChecked(true);
    m_karaokeAnchorBtn->setProperty("compact", true);
    m_karaokeAnchorBtn->setToolTip(QStringLiteral(
        "<b>Anchor Syllable 1 to Line Start</b><br>"
        "ON: Syllable 1 starts at clip start; your 1st tap marks Syllable 1 → 2.<br>"
        "OFF: Your 1st tap sets the line start for Syllable 1."
    ));

    auto* offsetLbl = new QLabel(QStringLiteral("Offset:"), m_karaokeBar);
    offsetLbl->setObjectName(QStringLiteral("subtleLabel"));
    m_karaokeOffsetSpin = new QSpinBox(m_karaokeBar);
    m_karaokeOffsetSpin->setRange(-250, 100);
    m_karaokeOffsetSpin->setSingleStep(10);
    m_karaokeOffsetSpin->setValue(-80);
    m_karaokeOffsetSpin->setSuffix(QStringLiteral(" ms"));
    m_karaokeOffsetSpin->setFixedWidth(78);
    m_karaokeOffsetSpin->setToolTip(QStringLiteral("Human reaction latency offset applied while playing (default -80 ms)."));

    auto* shiftEarlyBtn = new QPushButton(QStringLiteral("-20ms"), m_karaokeBar);
    shiftEarlyBtn->setProperty("compact", true);
    shiftEarlyBtn->setToolTip(QStringLiteral("Shift all syllable boundaries 20 ms earlier"));

    auto* shiftLateBtn = new QPushButton(QStringLiteral("+20ms"), m_karaokeBar);
    shiftLateBtn->setProperty("compact", true);
    shiftLateBtn->setToolTip(QStringLiteral("Shift all syllable boundaries 20 ms later"));

    auto* tapNowBtn = new QPushButton(QStringLiteral("Tap [M]"), m_karaokeBar);
    tapNowBtn->setProperty("compact", true);

    auto* undoTapBtn = new QPushButton(QStringLiteral("Undo Tap [Bksp]"), m_karaokeBar);
    undoTapBtn->setProperty("compact", true);
    undoTapBtn->setToolTip(QStringLiteral("Undo last syllable tap (Backspace or Ctrl+Z) and sync subtitle immediately"));

    auto* clearTapsBtn = new QPushButton(QStringLiteral("Clear Taps"), m_karaokeBar);
    clearTapsBtn->setProperty("compact", true);
    clearTapsBtn->setToolTip(QStringLiteral("Reset all taps on this lyric line to re-tap from the beginning"));

    auto* stripKaraokeBtn = new QPushButton(QStringLiteral("Remove Karaoke"), m_karaokeBar);
    stripKaraokeBtn->setProperty("compact", true);
    stripKaraokeBtn->setToolTip(QStringLiteral("Strip all \\k / \\kf / \\ko tags from selected line(s), restoring clean subtitle text"));

    auto* finalizeBtn = new QPushButton(QStringLiteral("Finalize []]"), m_karaokeBar);
    finalizeBtn->setProperty("compact", true);
    finalizeBtn->setToolTip(QStringLiteral("Finalize final syllable at playhead (] or W) and auto-advance to next line"));

    auto* exitKaraokeBtn = new QPushButton(QStringLiteral("Exit [Esc]"), m_karaokeBar);
    exitKaraokeBtn->setProperty("compact", true);

    kRow1->addWidget(kBannerPill);
    kRow1->addWidget(m_karaokeTagCombo);
    kRow1->addWidget(m_karaokeAnchorBtn);
    kRow1->addWidget(offsetLbl);
    kRow1->addWidget(m_karaokeOffsetSpin);
    kRow1->addWidget(shiftEarlyBtn);
    kRow1->addWidget(shiftLateBtn);
    kRow1->addStretch();
    kRow1->addWidget(tapNowBtn);
    kRow1->addWidget(undoTapBtn);
    kRow1->addWidget(clearTapsBtn);
    kRow1->addWidget(stripKaraokeBtn);
    kRow1->addWidget(finalizeBtn);
    kRow1->addWidget(exitKaraokeBtn);

    // Row 2: Wide Full-Width Custom Split Editor + Status Badge
    auto* kRow2 = new QHBoxLayout();
    kRow2->setSpacing(6);

    auto* splitLbl = new QLabel(QStringLiteral("Syllables (|):"), m_karaokeBar);
    splitLbl->setObjectName(QStringLiteral("subtleLabel"));

    m_karaokeSplitEdit = new QLineEdit(m_karaokeBar);
    m_karaokeSplitEdit->setPlaceholderText(QStringLiteral("Edit syllable breaks with '|' e.g. Fu|ke|ba |a|o |a|ra|shi (Enter to apply)"));
    m_karaokeSplitEdit->setToolTip(QStringLiteral("Type or move '|' separators to customize syllable breaks, then press Enter or click Apply."));

    auto* applySplitBtn = new QPushButton(QStringLiteral("Apply Split"), m_karaokeBar);
    applySplitBtn->setProperty("compact", true);

    auto* autoSylBtn = new QPushButton(QStringLiteral("Auto-Split"), m_karaokeBar);
    autoSylBtn->setProperty("compact", true);
    autoSylBtn->setToolTip(QStringLiteral("Re-detect syllables automatically (Romaji, Kana/Kanji, Indonesian)"));

    m_karaokeStatusLabel = new QLabel(QStringLiteral("Ready"), m_karaokeBar);
    m_karaokeStatusLabel->setProperty("badge", QStringLiteral("info"));
    m_karaokeStatusLabel->setFixedWidth(170);
    m_karaokeStatusLabel->setAlignment(Qt::AlignCenter);

    kRow2->addWidget(splitLbl);
    kRow2->addWidget(m_karaokeSplitEdit, 1);
    kRow2->addWidget(applySplitBtn);
    kRow2->addWidget(autoSylBtn);
    kRow2->addWidget(m_karaokeStatusLabel);

    // Row 3: Interactive Visual Syllable Card Strip
    m_karaokeStrip = new KaraokeSyllableStripWidget(m_karaokeBar);

    kRoot->addLayout(kRow1);
    kRoot->addLayout(kRow2);
    kRoot->addWidget(m_karaokeStrip);
    m_karaokeBar->setVisible(false);

    // Body: Left Premiere Vertical Tools Palette + Right (Canvas + Zoom Scroll Bar)
    auto* bodyRow = new QHBoxLayout();
    bodyRow->setContentsMargins(0, 0, 0, 0);
    bodyRow->setSpacing(4);

    auto* toolsFrame = new QFrame(this);
    toolsFrame->setObjectName(QStringLiteral("toolsPalette"));
    toolsFrame->setFixedWidth(36);
    auto* toolsLayout = new QVBoxLayout(toolsFrame);
    toolsLayout->setContentsMargins(4, 4, 4, 4);
    toolsLayout->setSpacing(4);

    auto* toolGroup = new QButtonGroup(this);
    toolGroup->setExclusive(true);

    m_selectBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-select.svg"), QStringLiteral("V"),
        QStringLiteral("<b>Selection Tool</b> (V)<br>Select, move, trim edges, Alt+Drag to duplicate, or marquee-select clips."),
        toolsFrame
    );
    m_selectBtn->setChecked(true);

    m_trackSelectBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-track-select.svg"), QStringLiteral("A"),
        QStringLiteral("<b>Track Select Forward</b> (A)<br>Select clicked clip and all downstream clips (hold Shift for single layer, Alt for backward)."),
        toolsFrame
    );

    m_rollingBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-rolling.svg"), QStringLiteral("N"),
        QStringLiteral("<b>Rolling Edit Tool</b> (N)<br>Drag a shared boundary between two adjacent subtitles simultaneously without creating gaps."),
        toolsFrame
    );

    m_razorBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-razor.svg"), QStringLiteral("C"),
        QStringLiteral("<b>Razor Tool</b> (C)<br>Click any clip to split it (Shift+Click slices all unlocked tracks)."),
        toolsFrame
    );

    m_handBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-hand.svg"), QStringLiteral("H"),
        QStringLiteral("<b>Hand Tool</b> (H)<br>Drag to pan timeline horizontally and vertically (or hold Middle Mouse)."),
        toolsFrame
    );

    m_zoomToolBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-zoom.svg"), QStringLiteral("Z"),
        QStringLiteral("<b>Zoom Tool</b> (Z)<br>Click to zoom in anchored on cursor; Alt+Click to zoom out."),
        toolsFrame
    );

    toolGroup->addButton(m_selectBtn);
    toolGroup->addButton(m_trackSelectBtn);
    toolGroup->addButton(m_rollingBtn);
    toolGroup->addButton(m_razorBtn);
    toolGroup->addButton(m_handBtn);
    toolGroup->addButton(m_zoomToolBtn);

    toolsLayout->addWidget(m_selectBtn);
    toolsLayout->addWidget(m_trackSelectBtn);
    toolsLayout->addWidget(m_rollingBtn);
    toolsLayout->addWidget(m_razorBtn);
    toolsLayout->addWidget(m_handBtn);
    toolsLayout->addWidget(m_zoomToolBtn);
    toolsLayout->addStretch();

    auto* canvasCol = new QVBoxLayout();
    canvasCol->setContentsMargins(0, 0, 0, 0);
    canvasCol->setSpacing(3);

    m_canvas = new TimelineCanvasWidget(model, undoStack, this);
    m_zoomScrollBar = new TimelineZoomScrollBar(this);

    canvasCol->addWidget(m_canvas, 1);
    canvasCol->addWidget(m_zoomScrollBar);

    bodyRow->addWidget(toolsFrame);
    bodyRow->addLayout(canvasCol, 1);

    rootLayout->addLayout(headerBar);
    rootLayout->addWidget(m_karaokeBar);
    rootLayout->addLayout(bodyRow, 1);

    connect(m_selectBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Select); });
    connect(m_trackSelectBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::TrackSelectForward); });
    connect(m_rollingBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::RollingEdit); });
    connect(m_razorBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Razor); });
    connect(m_handBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Hand); });
    connect(m_zoomToolBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Zoom); });

    connect(m_snapBtn, &QPushButton::toggled, this, [this](bool checked) { m_canvas->setSnappingEnabled(checked); });
    connect(m_followPlayheadBtn, &QPushButton::toggled, this, &TimelinePanel::selectionFollowsPlayheadToggled);
    connect(m_audioModeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_canvas->setAudioDisplayMode(checked ? AudioDisplayMode::Spectrogram : AudioDisplayMode::Waveform);
    });
    connect(m_karaokeModeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_karaokeTapMode = checked;
        m_karaokeBar->setVisible(checked);
        updateFollowButtonForKaraokeMode();
        if (!checked && m_canvas) {
            m_canvas->setKaraokeTapMarkers({}, {});
        }
        emit karaokeTapModeToggled(checked);
    });

    connect(trimLeftBtn, &QPushButton::clicked, this, &TimelinePanel::liveTrimStartRequested);
    connect(splitBtn, &QPushButton::clicked, this, &TimelinePanel::liveSplitAtPlayheadRequested);
    connect(trimRightBtn, &QPushButton::clicked, this, &TimelinePanel::liveTrimEndRequested);
    connect(markerBtn, &QPushButton::clicked, this, &TimelinePanel::addMarkerOrTapRequested);
    connect(splitMarkersBtn, &QPushButton::clicked, this, &TimelinePanel::splitAtMarkersRequested);
    connect(clearMarkersBtn, &QPushButton::clicked, this, &TimelinePanel::clearMarkers);

    connect(m_karaokeTagCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        emit karaokeTagTypeChanged(selectedKaraokeTagType());
    });
    connect(m_karaokeAnchorBtn, &QPushButton::toggled, this, &TimelinePanel::karaokeAnchorStartToggled);
    connect(shiftEarlyBtn, &QPushButton::clicked, this, [this]() { emit karaokeShiftTimingRequested(-20); });
    connect(shiftLateBtn, &QPushButton::clicked, this, [this]() { emit karaokeShiftTimingRequested(20); });
    connect(autoSylBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeAutoSyllabifyRequested);
    connect(applySplitBtn, &QPushButton::clicked, this, [this]() {
        emit karaokeCustomSplitApplied(m_karaokeSplitEdit->text());
    });
    connect(tapNowBtn, &QPushButton::clicked, this, &TimelinePanel::addMarkerOrTapRequested);
    connect(undoTapBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeUndoTapRequested);
    connect(clearTapsBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeClearTapsRequested);
    connect(stripKaraokeBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeStripTagsRequested);
    connect(finalizeBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeFinalizeRequested);
    connect(exitKaraokeBtn, &QPushButton::clicked, this, [this]() {
        if (m_karaokeModeBtn) {
            m_karaokeModeBtn->setChecked(false);
        }
    });
    connect(m_karaokeSplitEdit, &QLineEdit::returnPressed, this, [this]() {
        emit karaokeCustomSplitApplied(m_karaokeSplitEdit->text());
    });
    connect(m_karaokeStrip, &KaraokeSyllableStripWidget::syllableClicked, this, &TimelinePanel::karaokeSyllableChipClicked);

    connect(zoomOutBtn, &QPushButton::clicked, this, &TimelinePanel::zoomOut);
    connect(zoomInBtn, &QPushButton::clicked, this, &TimelinePanel::zoomIn);
    connect(zoomFitBtn, &QPushButton::clicked, this, &TimelinePanel::zoomToFit);

    connect(m_canvas, &TimelineCanvasWidget::playheadScrubbed, this, &TimelinePanel::playheadScrubbed);
    connect(m_canvas, &TimelineCanvasWidget::rowSelected, this, &TimelinePanel::rowSelected);
    connect(m_canvas, &TimelineCanvasWidget::selectionChanged, this, &TimelinePanel::selectionChanged);
    connect(m_canvas, &TimelineCanvasWidget::razorSplitRequested, this, &TimelinePanel::razorSplitRequested);
    connect(m_canvas, &TimelineCanvasWidget::razorSplitAllRequested, this, &TimelinePanel::razorSplitAllRequested);
    connect(m_canvas, &TimelineCanvasWidget::karaokeBoundaryDragged, this, &TimelinePanel::karaokeBoundaryDragged);
    connect(m_canvas, &TimelineCanvasWidget::layerVisibilityChanged, this, &TimelinePanel::layerVisibilityChanged);
    connect(m_canvas, &TimelineCanvasWidget::deleteTrackRequested, this, &TimelinePanel::deleteTrackRequested);
    connect(m_canvas, &TimelineCanvasWidget::markerAddedAt, this, [this](int64_t ms) { addMarkerAt(ms); });
    connect(m_canvas, &TimelineCanvasWidget::markerMoved, this, &TimelinePanel::moveMarker);
    connect(m_canvas, &TimelineCanvasWidget::markerDeleted, this, &TimelinePanel::deleteMarkerAt);
    connect(m_canvas, &TimelineCanvasWidget::markerRenamed, this, &TimelinePanel::renameMarker);
    connect(m_canvas, &TimelineCanvasWidget::splitAtSingleMarkerRequested, this, &TimelinePanel::splitAtSingleMarkerRequested);
    connect(m_canvas, &TimelineCanvasWidget::clearAllMarkersRequested, this, &TimelinePanel::clearMarkers);
    connect(m_canvas, &TimelineCanvasWidget::viewRangeChanged, this, &TimelinePanel::syncScrollBar);

    connect(m_zoomScrollBar, &TimelineZoomScrollBar::viewRangeRequested, this, [this](double startSec, double visSec) {
        m_canvas->setViewRange(startSec, visSec);
    });
    connect(m_zoomScrollBar, &TimelineZoomScrollBar::zoomToFitRequested, this, &TimelinePanel::zoomToFit);

    syncScrollBar();
}

void TimelinePanel::setSelectedRow(int row) {
    if (m_canvas) {
        m_canvas->setSelectedRow(row);
    }
}

void TimelinePanel::setSelectedRows(const std::set<int>& rows, int primaryRow) {
    if (m_canvas) {
        m_canvas->setSelectedRows(rows, primaryRow);
    }
}

void TimelinePanel::setPlayheadMs(int64_t ms) {
    if (m_canvas) {
        m_canvas->setPlayheadMs(ms);
    }
}

int64_t TimelinePanel::playheadMs() const noexcept {
    return m_canvas ? m_canvas->playheadMs() : 0;
}

void TimelinePanel::ensureTimeVisible(int64_t ms) {
    if (m_canvas) {
        m_canvas->ensureTimeVisible(ms);
    }
}

void TimelinePanel::setTool(TimelineTool tool) {
    if (m_selectBtn && m_trackSelectBtn && m_rollingBtn && m_razorBtn && m_handBtn && m_zoomToolBtn) {
        const QSignalBlocker b1(m_selectBtn);
        const QSignalBlocker b2(m_trackSelectBtn);
        const QSignalBlocker b3(m_rollingBtn);
        const QSignalBlocker b4(m_razorBtn);
        const QSignalBlocker b5(m_handBtn);
        const QSignalBlocker b6(m_zoomToolBtn);
        m_selectBtn->setChecked(tool == TimelineTool::Select);
        m_trackSelectBtn->setChecked(tool == TimelineTool::TrackSelectForward);
        m_rollingBtn->setChecked(tool == TimelineTool::RollingEdit);
        m_razorBtn->setChecked(tool == TimelineTool::Razor);
        m_handBtn->setChecked(tool == TimelineTool::Hand);
        m_zoomToolBtn->setChecked(tool == TimelineTool::Zoom);
    }
    if (m_canvas) {
        m_canvas->setTool(tool);
    }
}

TimelineTool TimelinePanel::tool() const noexcept {
    return m_canvas ? m_canvas->tool() : TimelineTool::Select;
}

void TimelinePanel::setSnappingEnabled(bool enabled) {
    if (m_snapBtn) {
        const QSignalBlocker b(m_snapBtn);
        m_snapBtn->setChecked(enabled);
    }
    if (m_canvas) {
        m_canvas->setSnappingEnabled(enabled);
    }
}

void TimelinePanel::toggleSnapping() {
    if (m_canvas) {
        setSnappingEnabled(!m_canvas->isSnappingEnabled());
    }
}

void TimelinePanel::setSelectionFollowsPlayhead(bool enabled) {
    if (m_followPlayheadBtn) {
        const QSignalBlocker b(m_followPlayheadBtn);
        m_followPlayheadBtn->setChecked(enabled);
    }
    m_savedFollowBeforeKaraoke = enabled;
}

bool TimelinePanel::isSelectionFollowsPlayhead() const noexcept {
    return m_followPlayheadBtn && m_followPlayheadBtn->isChecked();
}

void TimelinePanel::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    if (m_canvas) {
        m_canvas->setAudioAnalysis(std::move(data));
    }
}

void TimelinePanel::setLoopRange(int64_t inMs, int64_t outMs) {
    if (m_canvas) {
        m_canvas->setLoopRange(inMs, outMs);
    }
}

void TimelinePanel::addMarkerAt(int64_t ms, const QString& label) {
    m_markers.push_back(TimelineMarker{std::max<int64_t>(0, ms), label});
    std::sort(m_markers.begin(), m_markers.end(), [](const TimelineMarker& a, const TimelineMarker& b) {
        return a.timeMs < b.timeMs;
    });
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
}

bool TimelinePanel::deleteSelectedMarker() {
    if (!m_canvas) {
        return false;
    }
    const int idx = m_canvas->selectedMarkerIndex();
    if (idx < 0 || static_cast<size_t>(idx) >= m_markers.size()) {
        return false;
    }
    return deleteMarkerAt(idx);
}

bool TimelinePanel::deleteMarkerAt(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return false;
    }
    m_markers.erase(m_markers.begin() + index);
    if (m_canvas) {
        m_canvas->clearSelectedMarker();
        m_canvas->setMarkers(m_markers);
    }
    return true;
}

bool TimelinePanel::deleteMarkerNear(int64_t ms, int64_t toleranceMs) {
    int bestIdx = -1;
    int64_t bestDist = toleranceMs + 1;
    for (size_t i = 0; i < m_markers.size(); ++i) {
        const int64_t d = std::abs(m_markers[i].timeMs - ms);
        if (d < bestDist) {
            bestDist = d;
            bestIdx = static_cast<int>(i);
        }
    }
    return (bestIdx >= 0) ? deleteMarkerAt(bestIdx) : false;
}

void TimelinePanel::moveMarker(int index, int64_t newMs) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    const bool wasSelected = m_canvas && (m_canvas->selectedMarkerIndex() == index);
    TimelineMarker moved = m_markers[static_cast<size_t>(index)];
    moved.timeMs = std::max<int64_t>(0, newMs);
    m_markers.erase(m_markers.begin() + index);
    auto insertIt = std::upper_bound(
        m_markers.begin(),
        m_markers.end(),
        moved.timeMs,
        [](int64_t t, const TimelineMarker& m) { return t < m.timeMs; }
    );
    const int newIdx = static_cast<int>(std::distance(m_markers.begin(), insertIt));
    m_markers.insert(insertIt, std::move(moved));
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
        if (wasSelected) {
            m_canvas->setSelectedMarkerIndex(newIdx);
        }
    }
}

void TimelinePanel::renameMarker(int index, const QString& label) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].label = label;
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
}

void TimelinePanel::clearMarkers() {
    m_markers.clear();
    if (m_canvas) {
        m_canvas->clearSelectedMarker();
        m_canvas->setMarkers(m_markers);
    }
}

std::vector<int64_t> TimelinePanel::markersMs() const {
    std::vector<int64_t> out;
    out.reserve(m_markers.size());
    for (const auto& m : m_markers) {
        out.push_back(m.timeMs);
    }
    return out;
}

void TimelinePanel::updateFollowButtonForKaraokeMode() {
    if (!m_followPlayheadBtn) {
        return;
    }
    if (m_karaokeTapMode) {
        m_savedFollowBeforeKaraoke = m_followPlayheadBtn->isChecked();
        m_followPlayheadBtn->setText(QStringLiteral("Follow: Karaoke"));
        m_followPlayheadBtn->setEnabled(false);
        m_followPlayheadBtn->setToolTip(QStringLiteral(
            "<b>Karaoke Auto-Advance Active</b><br>"
            "Row tracking is managed by Karaoke Mode while active. Exit Karaoke Mode (Esc) to use manual Follow."
        ));
    } else {
        m_followPlayheadBtn->setText(QStringLiteral("Follow"));
        m_followPlayheadBtn->setEnabled(true);
        const QSignalBlocker b(m_followPlayheadBtn);
        m_followPlayheadBtn->setChecked(m_savedFollowBeforeKaraoke);
        m_followPlayheadBtn->setToolTip(QStringLiteral(
            "<b>Selection Follows Playhead</b><br>"
            "Automatically select the subtitle clip under the playhead during scrub or playback."
        ));
    }
}

void TimelinePanel::setKaraokeTapMode(bool enabled) {
    if (m_karaokeTapMode == enabled) {
        return;
    }
    m_karaokeTapMode = enabled;
    if (m_karaokeModeBtn) {
        const QSignalBlocker b(m_karaokeModeBtn);
        m_karaokeModeBtn->setChecked(enabled);
    }
    if (m_karaokeBar) {
        m_karaokeBar->setVisible(enabled);
    }
    updateFollowButtonForKaraokeMode();
    if (!enabled && m_canvas) {
        m_canvas->setKaraokeTapMarkers({}, {});
    }
}

void TimelinePanel::updateKaraokeHud(const core::KaraokeTapSession& session) {
    if (!session.isActive()) {
        if (m_karaokeStatusLabel) {
            m_karaokeStatusLabel->setText(QStringLiteral("No Lyrics"));
        }
        if (m_karaokeSplitEdit && !m_karaokeSplitEdit->hasFocus()) {
            const QSignalBlocker b(m_karaokeSplitEdit);
            m_karaokeSplitEdit->clear();
        }
        if (m_karaokeStrip) {
            m_karaokeStrip->clearSession();
        }
        if (m_canvas) {
            m_canvas->setKaraokeTapMarkers({}, {});
        }
        return;
    }

    const auto& syls = session.syllables();
    const size_t nextIdx = session.nextSyllableIndex();

    if (m_karaokeSplitEdit && !m_karaokeSplitEdit->hasFocus()) {
        const QSignalBlocker b(m_karaokeSplitEdit);
        m_karaokeSplitEdit->setText(QString::fromStdString(core::formatPipeSyllables(syls)));
    }

    setSelectedKaraokeTagType(session.tagType());

    if (m_karaokeStatusLabel) {
        if (session.isComplete()) {
            m_karaokeStatusLabel->setText(QStringLiteral("Timed %1/%1 • Click chip or drag A1").arg(syls.size()));
        } else {
            const size_t timedCount = (session.tapCount() > 0) ? std::min(session.tapCount() - 1, syls.size()) : 0;
            m_karaokeStatusLabel->setText(QStringLiteral("%1 / %2 timed").arg(timedCount).arg(syls.size()));
        }
    }

    if (m_karaokeStrip) {
        m_karaokeStrip->updateFromSession(session);
    }

    if (m_canvas) {
        std::vector<int64_t> tapsMs;
        tapsMs.reserve(session.tapTimes().size());
        for (const auto& t : session.tapTimes()) {
            tapsMs.push_back(t.milliseconds());
        }
        m_canvas->setKaraokeTapMarkers(tapsMs, syls);
    }
    (void)nextIdx;
}

core::KaraokeTagType TimelinePanel::selectedKaraokeTagType() const {
    if (!m_karaokeTagCombo) {
        return core::KaraokeTagType::Kf;
    }
    switch (m_karaokeTagCombo->currentIndex()) {
        case 1: return core::KaraokeTagType::K;
        case 2: return core::KaraokeTagType::Ko;
        default: return core::KaraokeTagType::Kf;
    }
}

void TimelinePanel::setSelectedKaraokeTagType(core::KaraokeTagType type) {
    if (!m_karaokeTagCombo) {
        return;
    }
    int idx = 0;
    if (type == core::KaraokeTagType::K) idx = 1;
    else if (type == core::KaraokeTagType::Ko) idx = 2;
    if (m_karaokeTagCombo->currentIndex() != idx) {
        const QSignalBlocker b(m_karaokeTagCombo);
        m_karaokeTagCombo->setCurrentIndex(idx);
    }
}

bool TimelinePanel::isKaraokeAnchorStartEnabled() const noexcept {
    return !m_karaokeAnchorBtn || m_karaokeAnchorBtn->isChecked();
}

void TimelinePanel::setKaraokeAnchorStartEnabled(bool enabled) {
    if (m_karaokeAnchorBtn) {
        const QSignalBlocker b(m_karaokeAnchorBtn);
        m_karaokeAnchorBtn->setChecked(enabled);
    }
}

int TimelinePanel::karaokeLatencyOffsetMs() const noexcept {
    return m_karaokeOffsetSpin ? m_karaokeOffsetSpin->value() : -80;
}

void TimelinePanel::setKaraokeLatencyOffsetMs(int offsetMs) {
    if (m_karaokeOffsetSpin) {
        const QSignalBlocker b(m_karaokeOffsetSpin);
        m_karaokeOffsetSpin->setValue(std::clamp(offsetMs, -250, 100));
    }
}

void TimelinePanel::zoomIn() {
    if (m_canvas) m_canvas->zoomIn();
}

void TimelinePanel::zoomOut() {
    if (m_canvas) m_canvas->zoomOut();
}

void TimelinePanel::zoomToFit() {
    if (m_canvas) m_canvas->zoomToFit();
}

void TimelinePanel::cancelActiveDrag() {
    if (m_canvas) m_canvas->cancelActiveDrag();
}

bool TimelinePanel::isDragging() const noexcept {
    return m_canvas && m_canvas->isDragging();
}

bool TimelinePanel::isDraggingClipsOrMarquee() const noexcept {
    return m_canvas && m_canvas->isDraggingClipsOrMarquee();
}

bool TimelinePanel::isScrubbingPlayhead() const noexcept {
    return m_canvas && m_canvas->isScrubbingPlayhead();
}

void TimelinePanel::syncScrollBar() {
    if (!m_canvas || !m_zoomScrollBar) {
        return;
    }
    const QSignalBlocker b(m_zoomScrollBar);
    m_zoomScrollBar->setViewRange(
        m_canvas->totalTimelineSeconds(),
        m_canvas->viewStartSeconds(),
        m_canvas->visibleTimelineSeconds()
    );
}

} // namespace aegicut::ui

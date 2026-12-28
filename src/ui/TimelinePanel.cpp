#include "ui/TimelinePanel.hpp"

#include "core/AssTime.hpp"
#include "ui/UndoCommands.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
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
    // Dark navy -> cyan -> amber -> bright yellow
    const int v = static_cast<int>(intensity);
    if (v < 64) {
        return QColor(12, 18 + v, 40 + v * 2);
    }
    if (v < 144) {
        const int t = v - 64;
        return QColor(12 + t * 2, 82 + t, 168 - t);
    }
    const int t = v - 144;
    return QColor(std::min(255, 172 + t), std::min(255, 162 + t), std::max(20, 88 - t / 2));
}

} // namespace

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
            cancelActiveDrag();
            update();
            emit viewRangeChanged();
        });
        connect(m_model, &QAbstractItemModel::dataChanged, this, qOverload<>(&QWidget::update));
        connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() {
            update();
            emit viewRangeChanged();
        });
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() {
            cancelActiveDrag();
            update();
            emit viewRangeChanged();
        });
    }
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
    if (tool == TimelineTool::Razor) {
        setCursor(Qt::SplitHCursor);
    } else if (tool == TimelineTool::Hand) {
        setCursor(Qt::OpenHandCursor);
    } else {
        setCursor(Qt::ArrowCursor);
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

void TimelineCanvasWidget::setMarkers(const std::vector<int64_t>& markerTimesMs) {
    m_markersMs = markerTimesMs;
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
    setPixelsPerSecond(m_pxPerSec * 1.25);
}

void TimelineCanvasWidget::zoomOut() {
    setPixelsPerSecond(m_pxPerSec / 1.25);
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
    const auto layers = distinctLayers();
    m_verticalScrollPx = std::clamp(m_verticalScrollPx, 0, maxVerticalScrollPx(layers));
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
    m_dragThresholdCrossed = false;
    m_dragGroupOriginals.clear();
    m_dragGroupDeltaMs = 0;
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

std::vector<int> TimelineCanvasWidget::distinctLayers() const {
    std::set<int> layerSet;
    layerSet.insert(0);
    if (m_model) {
        const int n = std::min(m_model->rowCount(), 4000);
        for (int i = 0; i < n; ++i) {
            if (const auto* ev = m_model->eventAt(i)) {
                layerSet.insert(ev->layer);
            }
        }
    }
    if (layerSet.size() < 2) {
        layerSet.insert(1);
    }
    return std::vector<int>(layerSet.begin(), layerSet.end());
}

int TimelineCanvasWidget::laneIndexForLayer(const std::vector<int>& layers, int layer) const {
    for (size_t i = 0; i < layers.size(); ++i) {
        if (layers[i] == layer) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

int TimelineCanvasWidget::subtitleViewportHeight() const noexcept {
    return std::max(m_laneHeight, height() - kRulerHeight - kVideoLaneHeight - kAudioLaneHeight);
}

int TimelineCanvasWidget::maxVerticalScrollPx(const std::vector<int>& layers) const noexcept {
    const int contentH = static_cast<int>(layers.size()) * m_laneHeight;
    return std::max(0, contentH - subtitleViewportHeight());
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

    const auto layers = distinctLayers();
    const int virtualY = (pos.y() - kRulerHeight) + m_verticalScrollPx;
    if (virtualY < 0) {
        return hit;
    }
    const int laneIdx = virtualY / m_laneHeight;
    if (laneIdx < 0 || static_cast<size_t>(laneIdx) >= layers.size()) {
        return hit;
    }
    const int targetLayer = layers[static_cast<size_t>(laneIdx)];

    const int n = m_model->rowCount();
    for (int i = n - 1; i >= 0; --i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev || ev->layer != targetLayer) {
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
    for (const int64_t m : m_markersMs) {
        consider(m);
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

void TimelineCanvasWidget::updateMarqueeSelection(const QRect& marqueeRect, bool additive) {
    std::set<int> nextSelection = additive ? m_marqueeBaseSelection : std::set<int>{};
    int lastHit = -1;

    if (m_model) {
        const auto layers = distinctLayers();
        const int subBottom = kRulerHeight + subtitleViewportHeight();
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            const auto* ev = m_model->eventAt(i);
            if (!ev) {
                continue;
            }
            const int laneIdx = laneIndexForLayer(layers, ev->layer);
            const int y = kRulerHeight + laneIdx * m_laneHeight - m_verticalScrollPx;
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
    p.fillRect(rect, QColor(20, 24, 28));
    if (!m_audioData) {
        p.setPen(QColor(85, 95, 105));
        p.drawText(rect.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Load Video/Audio (Ctrl+Shift+O) for Waveform & FFT Spectrogram"));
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
    p.setPen(QColor(52, 168, 130));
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

    p.setPen(QColor(40, 95, 78));
    p.drawLine(rect.left(), midY, rect.right(), midY);
}

void TimelineCanvasWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int w = width();
    const int h = height();
    const auto layers = distinctLayers();
    const int subTrackCount = static_cast<int>(layers.size());
    const int subViewportH = subtitleViewportHeight();
    const int videoLaneY = kRulerHeight + subViewportH;
    const int audioLaneY = videoLaneY + kVideoLaneHeight;

    // Background & left header column
    p.fillRect(rect(), QColor(24, 24, 24));
    p.fillRect(0, 0, kHeaderWidth, h, QColor(33, 33, 33));
    p.setPen(QColor(18, 18, 18));
    p.drawLine(kHeaderWidth, 0, kHeaderWidth, h);

    // Ruler (Playhead scrub bar)
    p.fillRect(kHeaderWidth + 1, 0, w - kHeaderWidth - 1, kRulerHeight, QColor(32, 32, 32));
    p.setPen(QColor(72, 72, 72));
    p.drawLine(0, kRulerHeight, w, kRulerHeight);
    p.setPen(QColor(145, 145, 145));
    p.drawText(QRect(8, 0, kHeaderWidth - 12, kRulerHeight), Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("TIMELINE"));

    // Loop In/Out highlight band on ruler
    if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs) {
        const int lx1 = std::max(kHeaderWidth + 1, timeToX(m_loopInMs));
        const int lx2 = std::min(w, timeToX(m_loopOutMs));
        if (lx2 > lx1) {
            p.fillRect(lx1, 0, lx2 - lx1, kRulerHeight, QColor(235, 185, 85, 55));
        }
    }

    // Adaptive ruler ticks
    const double rawStep = 80.0 / m_pxPerSec;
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
    p.setPen(QColor(140, 140, 140));
    for (int64_t tickIdx = firstTickIdx; tickIdx <= endTickIdx; ++tickIdx) {
        const double t = static_cast<double>(tickIdx) * stepSec;
        const int x = kHeaderWidth + static_cast<int>(std::lround((t - m_viewStartSec) * m_pxPerSec));
        if (x < kHeaderWidth) {
            continue;
        }
        p.drawLine(x, kRulerHeight - 9, x, kRulerHeight);
        p.drawText(x + 3, kRulerHeight - 11, QString::fromStdString(core::AssTime(static_cast<int64_t>(std::llround(t * 1000.0))).toString()));
    }

    // Subtitle track lanes & clips (clipped to scrollable subtitle viewport)
    p.save();
    p.setClipRect(0, kRulerHeight, w, subViewportH);
    for (int i = 0; i < subTrackCount; ++i) {
        const int y = kRulerHeight + i * m_laneHeight - m_verticalScrollPx;
        if (y + m_laneHeight < kRulerHeight || y > videoLaneY) {
            continue;
        }
        p.fillRect(kHeaderWidth + 1, y, w - kHeaderWidth - 1, m_laneHeight,
                   (i % 2 == 0) ? QColor(28, 28, 28) : QColor(25, 25, 25));
        p.fillRect(0, y, kHeaderWidth, m_laneHeight, QColor(33, 33, 33));
        p.setPen(QColor(44, 44, 44));
        p.drawLine(0, y + m_laneHeight, w, y + m_laneHeight);
        p.setPen(QColor(195, 195, 195));
        p.drawText(QRect(8, y, kHeaderWidth - 12, m_laneHeight), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("S%1  Layer %2").arg(i + 1).arg(layers[static_cast<size_t>(i)]));
    }

    // Subtitle clips (viewport culled)
    const int64_t viewStartMs = xToTime(kHeaderWidth);
    const int64_t viewEndMs = xToTime(w);
    if (m_model) {
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            const auto* ev = m_model->eventAt(i);
            if (!ev) {
                continue;
            }
            const bool isMovingGroup = (m_dragMode == DragMode::MoveClips && m_dragThresholdCrossed && m_dragGroupOriginals.contains(i));
            const bool isTrimmingThis = (m_dragRow == i && m_dragThresholdCrossed && (m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight));

            int64_t sMs = ev->start.milliseconds();
            int64_t eMs = ev->end.milliseconds();
            if (isMovingGroup) {
                const auto& orig = m_dragGroupOriginals.at(i);
                sMs = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                eMs = sMs + orig.durationMs();
            } else if (isTrimmingThis) {
                sMs = m_previewStartMs;
                eMs = m_previewEndMs;
            }

            if (eMs < viewStartMs || sMs > viewEndMs) {
                continue;
            }

            const int laneIdx = laneIndexForLayer(layers, ev->layer);
            const int y = kRulerHeight + laneIdx * m_laneHeight - m_verticalScrollPx;
            if (y + m_laneHeight < kRulerHeight || y > videoLaneY) {
                continue;
            }

            const int x1 = std::max(kHeaderWidth + 1, timeToX(sMs));
            const int x2 = std::min(w, std::max(x1 + 6, timeToX(eMs)));
            const QRect clipRect(x1, y + 3, std::max(6, x2 - x1), m_laneHeight - 6);

            const bool selected = m_selectedRows.contains(i);
            const bool primary = (i == m_selectedRow);
            QColor fillColor = selected
                                   ? (primary ? QColor(45, 140, 235) : QColor(38, 114, 196))
                                   : (ev->type == core::AssEventType::Comment ? QColor(72, 76, 92) : QColor(58, 108, 158));
            if (isMovingGroup || isTrimmingThis) {
                fillColor = QColor(75, 168, 255);
            }
            p.fillRect(clipRect, fillColor);
            p.setPen(primary ? QColor(255, 255, 255) : (selected ? QColor(175, 218, 255) : QColor(28, 46, 68)));
            p.drawRect(clipRect);

            if (clipRect.width() > 22) {
                p.setPen(QColor(245, 245, 245));
                p.drawText(clipRect.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                           QString::fromStdString(ev->visibleText()));
            }
        }
    }
    p.restore();

    // Pinned V1 Video & Keyframes lane
    p.setPen(QColor(58, 58, 58));
    p.drawLine(0, videoLaneY, w, videoLaneY);
    p.fillRect(0, videoLaneY, kHeaderWidth, kVideoLaneHeight, QColor(33, 33, 33));
    p.fillRect(kHeaderWidth + 1, videoLaneY, w - kHeaderWidth - 1, kVideoLaneHeight, QColor(26, 29, 34));
    p.setPen(QColor(44, 44, 44));
    p.drawLine(0, videoLaneY + kVideoLaneHeight, w, videoLaneY + kVideoLaneHeight);
    p.setPen(QColor(150, 185, 225));
    p.drawText(QRect(8, videoLaneY, kHeaderWidth - 12, kVideoLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("V1  Video / KF"));

    if (m_audioData) {
        p.setPen(QColor(210, 165, 60, 160));
        for (const int64_t kfMs : m_audioData->keyframeTimesMs) {
            const int x = timeToX(kfMs);
            if (x <= kHeaderWidth || x >= w) {
                continue;
            }
            p.drawLine(x, videoLaneY + 4, x, videoLaneY + kVideoLaneHeight - 4);
        }
    }

    // Pinned A1 Audio Waveform / Spectrogram lane
    p.fillRect(0, audioLaneY, kHeaderWidth, kAudioLaneHeight, QColor(33, 33, 33));
    const QRect audioRect(kHeaderWidth + 1, audioLaneY, std::max(1, w - kHeaderWidth - 1), kAudioLaneHeight);
    drawAudioTrack(p, audioRect);
    p.setPen(QColor(44, 44, 44));
    p.drawLine(0, audioLaneY + kAudioLaneHeight, w, audioLaneY + kAudioLaneHeight);
    p.setPen(QColor(115, 200, 155));
    p.drawText(QRect(8, audioLaneY, kHeaderWidth - 12, kAudioLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
               m_audioMode == AudioDisplayMode::Waveform ? QStringLiteral("A1  Waveform") : QStringLiteral("A1  Spectrum"));

    // Timeline Markers (M)
    for (const int64_t mMs : m_markersMs) {
        const int x = timeToX(mMs);
        if (x <= kHeaderWidth || x >= w) {
            continue;
        }
        p.setPen(QPen(QColor(95, 210, 125, 150), 1, Qt::DashLine));
        p.drawLine(x, kRulerHeight, x, h);
        p.setBrush(QColor(95, 210, 125));
        p.setPen(Qt::NoPen);
        const QPolygon diamond({QPoint(x, 6), QPoint(x + 5, 12), QPoint(x, 18), QPoint(x - 5, 12)});
        p.drawPolygon(diamond);
    }

    // Karaoke Tap Syllable Markers overlaid directly on audio track
    for (size_t i = 0; i < m_karaokeTapMs.size(); ++i) {
        const int x = timeToX(m_karaokeTapMs[i]);
        if (x <= kHeaderWidth || x >= w) {
            continue;
        }
        p.setPen(QColor(255, 195, 65));
        p.drawLine(x, kRulerHeight, x, audioLaneY + kAudioLaneHeight);
        if (i < m_karaokeSyllables.size()) {
            p.setPen(QColor(255, 230, 140));
            p.drawText(x + 3, audioLaneY + 13, QString::fromStdString(m_karaokeSyllables[i]));
        }
    }

    // Marquee Rubber-Band Selection Box (Premiere Pro style)
    if (m_dragMode == DragMode::MarqueeSelect) {
        const QRect box = QRect(m_marqueeOrigin, m_marqueeCurrent).normalized();
        p.fillRect(box, QColor(45, 140, 235, 48));
        p.setPen(QPen(QColor(77, 166, 255), 1));
        p.drawRect(box);
    }

    // Magnetic snap guideline
    if (m_activeSnapGuideMs >= 0) {
        const int sx = timeToX(m_activeSnapGuideMs);
        if (sx > kHeaderWidth && sx < w) {
            p.setPen(QPen(QColor(255, 225, 90), 1, Qt::DotLine));
            p.drawLine(sx, kRulerHeight, sx, h);
        }
    }

    // Razor hover indicator
    if (m_tool == TimelineTool::Razor && m_hoverX > kHeaderWidth && m_hoverX < w) {
        p.setPen(QColor(235, 85, 85, 200));
        p.drawLine(m_hoverX, kRulerHeight, m_hoverX, videoLaneY);
    }

    // Playhead (Premiere Pro blue cap + vertical line)
    const int playheadX = timeToX(m_playheadMs);
    if (playheadX >= kHeaderWidth && playheadX <= w) {
        p.setBrush(QColor(45, 140, 235));
        p.setPen(Qt::NoPen);
        const QPolygon head({
            QPoint(playheadX - 7, 0),
            QPoint(playheadX + 7, 0),
            QPoint(playheadX + 7, 10),
            QPoint(playheadX, 18),
            QPoint(playheadX - 7, 10)
        });
        p.drawPolygon(head);
        p.setPen(QColor(45, 140, 235));
        p.drawLine(playheadX, 17, playheadX, h);
    }
}

void TimelineCanvasWidget::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();

    // Middle-button pan (Premiere Pro / NLE standard)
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

    if (pos.x() <= kHeaderWidth) {
        return;
    }

    // Premiere Pro behavior: ONLY the top time ruler moves/scrubs the playhead
    if (pos.y() <= kRulerHeight) {
        m_dragMode = DragMode::ScrubPlayhead;
        m_playheadMs = xToTime(pos.x());
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool toggleMod = (mods & (Qt::ControlModifier | Qt::ShiftModifier)) != 0;

    const ClipHit hit = hitTestClip(pos);
    if (hit.row >= 0) {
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
            // Trim only applies cleanly to single clip edge; group drag moves all selected clips
            const bool multiSelected = m_selectedRows.size() > 1;
            m_dragMode = (multiSelected && hit.edgeMode != DragMode::MoveClips)
                             ? DragMode::MoveClips
                             : hit.edgeMode;
            m_dragRow = hit.row;
            m_dragStartPos = pos;
            m_dragThresholdCrossed = false;
            m_dragOriginalEvent = *ev;
            m_dragAnchorMs = xToTime(pos.x());
            m_previewStartMs = ev->start.milliseconds();
            m_previewEndMs = ev->end.milliseconds();
            m_activeSnapGuideMs = -1;
            m_dragGroupDeltaMs = 0;
            m_dragGroupOriginals.clear();
            if (m_dragMode == DragMode::MoveClips) {
                for (const int r : m_selectedRows) {
                    if (const auto* sev = m_model->eventAt(r)) {
                        m_dragGroupOriginals.emplace(r, *sev);
                    }
                }
            }
            update();
        }
        return;
    }

    // Empty area below ruler: Marquee / Rubber-Band selection (does NOT move playhead!)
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
        const auto layers = distinctLayers();
        m_verticalScrollPx = std::clamp(m_panOriginVertScroll - dy, 0, maxVerticalScrollPx(layers));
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

    if (m_dragMode == DragMode::MarqueeSelect) {
        m_marqueeCurrent = pos;
        const QRect box = QRect(m_marqueeOrigin, m_marqueeCurrent).normalized();
        updateMarqueeSelection(box, m_marqueeAdditive);
        update();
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

        // Clamp delta so earliest selected clip never moves below 0ms
        int64_t earliestStart = std::numeric_limits<int64_t>::max();
        for (const auto& [r, orig] : m_dragGroupOriginals) {
            earliestStart = std::min(earliestStart, orig.start.milliseconds());
        }
        rawDelta = std::max(rawDelta, -earliestStart);

        // Dual-edge magnetic snap (check both left and right edge of dragged anchor clip)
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

    // Hover cursor feedback
    if (m_tool == TimelineTool::Razor) {
        setCursor(Qt::SplitHCursor);
        update();
    } else if (m_tool == TimelineTool::Hand) {
        setCursor(Qt::OpenHandCursor);
    } else if (pos.y() <= kRulerHeight && pos.x() > kHeaderWidth) {
        setCursor(Qt::PointingHandCursor);
    } else {
        const ClipHit hit = hitTestClip(pos);
        if (hit.edgeMode == DragMode::TrimLeft || hit.edgeMode == DragMode::TrimRight) {
            setCursor(Qt::SizeHorCursor);
        } else if (hit.edgeMode == DragMode::MoveClips) {
            setCursor(Qt::OpenHandCursor);
        } else {
            setCursor(Qt::ArrowCursor);
        }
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
        if (m_dragThresholdCrossed && m_dragMode == DragMode::MoveClips && m_dragGroupDeltaMs != 0 &&
            !m_dragGroupOriginals.empty() && m_model && m_undoStack) {
            if (m_dragGroupOriginals.size() == 1) {
                const auto& [row, orig] = *m_dragGroupOriginals.begin();
                core::AssEvent updated = orig;
                const int64_t newStart = std::max<int64_t>(0, orig.start.milliseconds() + m_dragGroupDeltaMs);
                updated.start = core::AssTime(newStart);
                updated.end = core::AssTime(newStart + orig.durationMs());
                if (updated.start != orig.start || updated.end != orig.end) {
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
        m_dragThresholdCrossed = false;
        m_dragGroupOriginals.clear();
        m_dragGroupDeltaMs = 0;
        m_activeSnapGuideMs = -1;
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

void TimelineCanvasWidget::focusOutEvent(QFocusEvent* event) {
    if (m_dragMode != DragMode::None) {
        cancelActiveDrag();
    }
    QWidget::focusOutEvent(event);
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
        const auto layers = distinctLayers();
        const int maxV = maxVerticalScrollPx(layers);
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

// ---------------- TimelinePanel ----------------

TimelinePanel::TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent)
    : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 6);
    layout->setSpacing(4);

    // Row 1: Premiere Pro NLE Toolbar
    auto* toolbar = new QHBoxLayout();
    toolbar->setSpacing(4);

    auto* toolGroup = new QButtonGroup(this);
    toolGroup->setExclusive(true);

    m_selectBtn = new QPushButton(QStringLiteral("Select [V]"), this);
    m_selectBtn->setCheckable(true);
    m_selectBtn->setChecked(true);

    m_razorBtn = new QPushButton(QStringLiteral("Razor [C]"), this);
    m_razorBtn->setCheckable(true);

    m_handBtn = new QPushButton(QStringLiteral("Hand [H]"), this);
    m_handBtn->setCheckable(true);
    m_handBtn->setToolTip(QStringLiteral("Hand Pan Tool (H or Middle-Mouse Drag)"));

    toolGroup->addButton(m_selectBtn);
    toolGroup->addButton(m_razorBtn);
    toolGroup->addButton(m_handBtn);

    m_snapBtn = new QPushButton(QStringLiteral("Snap [S]"), this);
    m_snapBtn->setCheckable(true);
    m_snapBtn->setChecked(true);

    m_followPlayheadBtn = new QPushButton(QStringLiteral("Follow"), this);
    m_followPlayheadBtn->setCheckable(true);
    m_followPlayheadBtn->setChecked(false);
    m_followPlayheadBtn->setToolTip(QStringLiteral("Selection Follows Playhead: auto-select subtitle under playhead cursor"));

    auto* trimLeftBtn = new QPushButton(QStringLiteral("Trim L [ / Q"), this);
    trimLeftBtn->setToolTip(QStringLiteral("Cut previous overlap & set start to playhead ([ or Q)"));
    auto* splitBtn = new QPushButton(QStringLiteral("Split [Ctrl+K]"), this);
    splitBtn->setToolTip(QStringLiteral("Add Edit: split subtitle at playhead (Ctrl+K)"));
    auto* trimRightBtn = new QPushButton(QStringLiteral("Trim R ] / W"), this);
    trimRightBtn->setToolTip(QStringLiteral("Cut at playhead & discard right tail (] or W)"));

    auto* markerBtn = new QPushButton(QStringLiteral("Marker [M]"), this);
    auto* splitMarkersBtn = new QPushButton(QStringLiteral("Split @ M"), this);
    auto* clearMarkersBtn = new QPushButton(QStringLiteral("Clear M"), this);

    m_karaokeModeBtn = new QPushButton(QStringLiteral("Karaoke Tap"), this);
    m_karaokeModeBtn->setCheckable(true);
    m_karaokeModeBtn->setToolTip(QStringLiteral("1-button live syllable timing while playing (press M per syllable)"));

    m_audioModeBtn = new QPushButton(QStringLiteral("Spectrum"), this);
    m_audioModeBtn->setCheckable(true);

    auto* zoomOutBtn = new QPushButton(QStringLiteral("-"), this);
    zoomOutBtn->setFixedWidth(26);
    auto* zoomInBtn = new QPushButton(QStringLiteral("+"), this);
    zoomInBtn->setFixedWidth(26);
    auto* zoomFitBtn = new QPushButton(QStringLiteral("Fit [\\]"), this);

    toolbar->addWidget(m_selectBtn);
    toolbar->addWidget(m_razorBtn);
    toolbar->addWidget(m_handBtn);
    toolbar->addWidget(m_snapBtn);
    toolbar->addWidget(m_followPlayheadBtn);
    toolbar->addSpacing(6);
    toolbar->addWidget(trimLeftBtn);
    toolbar->addWidget(splitBtn);
    toolbar->addWidget(trimRightBtn);
    toolbar->addSpacing(6);
    toolbar->addWidget(markerBtn);
    toolbar->addWidget(splitMarkersBtn);
    toolbar->addWidget(clearMarkersBtn);
    toolbar->addSpacing(6);
    toolbar->addWidget(m_karaokeModeBtn);
    toolbar->addWidget(m_audioModeBtn);
    toolbar->addStretch();
    toolbar->addWidget(zoomOutBtn);
    toolbar->addWidget(zoomInBtn);
    toolbar->addWidget(zoomFitBtn);

    // Row 2: Live Karaoke Tap-to-Syllable HUD (shown when Karaoke Tap Mode active)
    m_karaokeBar = new QWidget(this);
    m_karaokeBar->setStyleSheet(QStringLiteral("background-color: #232830; border: 1px solid #354152; border-radius: 3px;"));
    auto* kLayout = new QHBoxLayout(m_karaokeBar);
    kLayout->setContentsMargins(8, 4, 8, 4);
    kLayout->setSpacing(6);

    auto* kTitle = new QLabel(QStringLiteral("KARAOKE TAP:"), m_karaokeBar);
    kTitle->setStyleSheet(QStringLiteral("color: #FFC341; font-weight: 700; border: none;"));

    m_karaokeTagCombo = new QComboBox(m_karaokeBar);
    m_karaokeTagCombo->addItems({QStringLiteral("\\kf (Sweep)"), QStringLiteral("\\k (Instant)"), QStringLiteral("\\ko (Outline)")});

    auto* autoSylBtn = new QPushButton(QStringLiteral("Auto-Syllabify"), m_karaokeBar);
    auto* tapNowBtn = new QPushButton(QStringLiteral("Tap Beat [M]"), m_karaokeBar);
    auto* undoTapBtn = new QPushButton(QStringLiteral("Undo Tap"), m_karaokeBar);
    auto* finalizeBtn = new QPushButton(QStringLiteral("Finalize [ ] ]"), m_karaokeBar);

    m_karaokeHudLabel = new QLabel(QStringLiteral("Click Auto-Syllabify, press Space to play, then tap [M] on each syllable!"), m_karaokeBar);
    m_karaokeHudLabel->setStyleSheet(QStringLiteral("color: #E8E8E8; font-family: monospace; font-size: 12px; border: none;"));

    kLayout->addWidget(kTitle);
    kLayout->addWidget(m_karaokeTagCombo);
    kLayout->addWidget(autoSylBtn);
    kLayout->addWidget(tapNowBtn);
    kLayout->addWidget(undoTapBtn);
    kLayout->addWidget(finalizeBtn);
    kLayout->addWidget(m_karaokeHudLabel, 1);
    m_karaokeBar->setVisible(false);

    // Canvas & Horizontal Scrollbar
    m_canvas = new TimelineCanvasWidget(model, undoStack, this);
    m_hScrollBar = new QScrollBar(Qt::Horizontal, this);

    layout->addLayout(toolbar);
    layout->addWidget(m_karaokeBar);
    layout->addWidget(m_canvas, 1);
    layout->addWidget(m_hScrollBar);

    connect(m_selectBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Select); });
    connect(m_razorBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Razor); });
    connect(m_handBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Hand); });
    connect(m_snapBtn, &QPushButton::toggled, this, [this](bool checked) { m_canvas->setSnappingEnabled(checked); });
    connect(m_followPlayheadBtn, &QPushButton::toggled, this, &TimelinePanel::selectionFollowsPlayheadToggled);
    connect(m_audioModeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_canvas->setAudioDisplayMode(checked ? AudioDisplayMode::Spectrogram : AudioDisplayMode::Waveform);
    });
    connect(m_karaokeModeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_karaokeTapMode = checked;
        m_karaokeBar->setVisible(checked);
        emit karaokeTapModeToggled(checked);
    });

    connect(trimLeftBtn, &QPushButton::clicked, this, &TimelinePanel::liveTrimStartRequested);
    connect(splitBtn, &QPushButton::clicked, this, &TimelinePanel::liveSplitAtPlayheadRequested);
    connect(trimRightBtn, &QPushButton::clicked, this, &TimelinePanel::liveTrimEndRequested);
    connect(markerBtn, &QPushButton::clicked, this, &TimelinePanel::addMarkerOrTapRequested);
    connect(splitMarkersBtn, &QPushButton::clicked, this, &TimelinePanel::splitAtMarkersRequested);
    connect(clearMarkersBtn, &QPushButton::clicked, this, &TimelinePanel::clearMarkers);

    connect(autoSylBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeAutoSyllabifyRequested);
    connect(tapNowBtn, &QPushButton::clicked, this, &TimelinePanel::addMarkerOrTapRequested);
    connect(undoTapBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeUndoTapRequested);
    connect(finalizeBtn, &QPushButton::clicked, this, &TimelinePanel::karaokeFinalizeRequested);

    connect(zoomOutBtn, &QPushButton::clicked, this, &TimelinePanel::zoomOut);
    connect(zoomInBtn, &QPushButton::clicked, this, &TimelinePanel::zoomIn);
    connect(zoomFitBtn, &QPushButton::clicked, this, &TimelinePanel::zoomToFit);

    connect(m_canvas, &TimelineCanvasWidget::playheadScrubbed, this, &TimelinePanel::playheadScrubbed);
    connect(m_canvas, &TimelineCanvasWidget::rowSelected, this, &TimelinePanel::rowSelected);
    connect(m_canvas, &TimelineCanvasWidget::selectionChanged, this, &TimelinePanel::selectionChanged);
    connect(m_canvas, &TimelineCanvasWidget::razorSplitRequested, this, &TimelinePanel::razorSplitRequested);
    connect(m_canvas, &TimelineCanvasWidget::viewRangeChanged, this, &TimelinePanel::syncScrollBar);

    connect(m_hScrollBar, &QScrollBar::valueChanged, this, [this](int val) {
        m_canvas->setViewStartSeconds(static_cast<double>(val) / 10.0);
    });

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
    if (m_selectBtn && m_razorBtn && m_handBtn) {
        const QSignalBlocker b1(m_selectBtn);
        const QSignalBlocker b2(m_razorBtn);
        const QSignalBlocker b3(m_handBtn);
        m_selectBtn->setChecked(tool == TimelineTool::Select);
        m_razorBtn->setChecked(tool == TimelineTool::Razor);
        m_handBtn->setChecked(tool == TimelineTool::Hand);
    }
    if (m_canvas) {
        m_canvas->setTool(tool);
    }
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

void TimelinePanel::addMarkerAt(int64_t ms) {
    m_markersMs.push_back(std::max<int64_t>(0, ms));
    std::sort(m_markersMs.begin(), m_markersMs.end());
    if (m_canvas) {
        m_canvas->setMarkers(m_markersMs);
    }
}

void TimelinePanel::clearMarkers() {
    m_markersMs.clear();
    if (m_canvas) {
        m_canvas->setMarkers(m_markersMs);
    }
}

void TimelinePanel::setKaraokeTapMode(bool enabled) {
    m_karaokeTapMode = enabled;
    if (m_karaokeModeBtn) {
        const QSignalBlocker b(m_karaokeModeBtn);
        m_karaokeModeBtn->setChecked(enabled);
    }
    if (m_karaokeBar) {
        m_karaokeBar->setVisible(enabled);
    }
    if (!enabled && m_canvas) {
        m_canvas->setKaraokeTapMarkers({}, {});
    }
}

void TimelinePanel::updateKaraokeHud(const core::KaraokeTapSession& session) {
    if (!session.isActive()) {
        m_karaokeHudLabel->setText(QStringLiteral("No active syllable session. Click Auto-Syllabify to start."));
        if (m_canvas) {
            m_canvas->setKaraokeTapMarkers({}, {});
        }
        return;
    }

    const auto& syls = session.syllables();
    const size_t nextIdx = session.nextSyllableIndex();

    QString preview;
    for (size_t i = 0; i < syls.size(); ++i) {
        const QString s = QString::fromStdString(syls[i]).trimmed();
        const QString display = s.isEmpty() ? QStringLiteral("_") : s;
        if (i == nextIdx) {
            preview += QStringLiteral("[>>> %1 <<<] ").arg(display);
        } else {
            preview += QStringLiteral("%1 ").arg(display);
        }
    }
    if (nextIdx == syls.size()) {
        preview += QStringLiteral("[>>> PRESS M or ] TO END <<<]");
    } else if (session.isComplete()) {
        preview += QStringLiteral("  (DONE!)");
    }

    m_karaokeHudLabel->setText(preview.trimmed());

    if (m_canvas) {
        std::vector<int64_t> tapsMs;
        tapsMs.reserve(session.tapTimes().size());
        for (const auto& t : session.tapTimes()) {
            tapsMs.push_back(t.milliseconds());
        }
        m_canvas->setKaraokeTapMarkers(tapsMs, syls);
    }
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
    if (!m_canvas || !m_hScrollBar) {
        return;
    }
    const QSignalBlocker b(m_hScrollBar);
    const int totalTenths = std::max(10, static_cast<int>(std::ceil(m_canvas->totalTimelineSeconds() * 10.0)));
    const int pageTenths = std::max(10, static_cast<int>(std::lround(m_canvas->visibleTimelineSeconds() * 10.0)));
    const int maxStart = std::max(0, totalTenths - pageTenths / 2);
    m_hScrollBar->setPageStep(pageTenths);
    m_hScrollBar->setRange(0, maxStart);
    m_hScrollBar->setValue(std::clamp(static_cast<int>(std::lround(m_canvas->viewStartSeconds() * 10.0)), 0, maxStart));
}

} // namespace aegicut::ui

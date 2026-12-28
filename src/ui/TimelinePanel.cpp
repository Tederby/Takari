#include "ui/TimelinePanel.hpp"

#include "core/AssTime.hpp"
#include "ui/UndoCommands.hpp"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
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
    setMinimumHeight(150);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);

    if (m_model) {
        connect(m_model, &QAbstractItemModel::modelReset, this, [this]() {
            update();
            emit viewRangeChanged();
        });
        connect(m_model, &QAbstractItemModel::dataChanged, this, qOverload<>(&QWidget::update));
        connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() {
            update();
            emit viewRangeChanged();
        });
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() {
            update();
            emit viewRangeChanged();
        });
    }
}

void TimelineCanvasWidget::setSelectedRow(int row) {
    m_selectedRow = row;
    update();
}

void TimelineCanvasWidget::setPlayheadMs(int64_t ms) {
    m_playheadMs = std::max<int64_t>(0, ms);
    // Gentle auto-scroll to keep playhead inside viewport
    const int px = timeToX(m_playheadMs);
    if (px > width() - 24 && width() > kHeaderWidth + 40) {
        const double visSec = static_cast<double>(width() - kHeaderWidth) / m_pxPerSec;
        m_viewStartSec = std::max(0.0, static_cast<double>(m_playheadMs) / 1000.0 - visSec * 0.2);
        emit viewRangeChanged();
    } else if (px < kHeaderWidth && m_viewStartSec > 0.0) {
        m_viewStartSec = std::max(0.0, static_cast<double>(m_playheadMs) / 1000.0 - 0.5);
        emit viewRangeChanged();
    }
    update();
}

void TimelineCanvasWidget::setTool(TimelineTool tool) {
    m_tool = tool;
    setCursor(tool == TimelineTool::Razor ? Qt::SplitHCursor : Qt::ArrowCursor);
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

TimelineCanvasWidget::ClipHit TimelineCanvasWidget::hitTestClip(const QPoint& pos) const {
    ClipHit hit;
    if (!m_model || pos.x() <= kHeaderWidth || pos.y() <= kRulerHeight) {
        return hit;
    }

    const auto layers = distinctLayers();
    const int subAreaHeight = static_cast<int>(layers.size()) * kLaneHeight;
    if (pos.y() >= kRulerHeight + subAreaHeight) {
        return hit;
    }

    const int laneIdx = (pos.y() - kRulerHeight) / kLaneHeight;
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
                hit.edgeMode = DragMode::MoveClip;
            }
            return hit;
        }
    }
    return hit;
}

int64_t TimelineCanvasWidget::applySnap(int64_t rawMs, int ignoreRow, int64_t* snappedTargetOut) const {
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
        // Binary search nearby video keyframes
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
            if (i == ignoreRow) {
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

    // Waveform mode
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

    // Center zero line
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
    const int videoLaneY = kRulerHeight + subTrackCount * kLaneHeight;
    const int audioLaneY = videoLaneY + kLaneHeight;

    // Background & left header column
    p.fillRect(rect(), QColor(24, 24, 24));
    p.fillRect(0, 0, kHeaderWidth, h, QColor(33, 33, 33));
    p.setPen(QColor(18, 18, 18));
    p.drawLine(kHeaderWidth, 0, kHeaderWidth, h);

    // Ruler
    p.fillRect(kHeaderWidth + 1, 0, w - kHeaderWidth - 1, kRulerHeight, QColor(30, 30, 30));
    p.setPen(QColor(60, 60, 60));
    p.drawLine(0, kRulerHeight, w, kRulerHeight);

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

    const double firstTick = std::floor(m_viewStartSec / stepSec) * stepSec;
    const double endSec = m_viewStartSec + static_cast<double>(w - kHeaderWidth) / m_pxPerSec;
    p.setPen(QColor(135, 135, 135));
    for (double t = firstTick; t <= endSec + stepSec; t += stepSec) {
        if (t < 0.0) {
            continue;
        }
        const int x = kHeaderWidth + static_cast<int>(std::lround((t - m_viewStartSec) * m_pxPerSec));
        if (x < kHeaderWidth) {
            continue;
        }
        p.drawLine(x, kRulerHeight - 8, x, kRulerHeight);
        p.drawText(x + 3, kRulerHeight - 10, QString::fromStdString(core::AssTime(static_cast<int64_t>(std::llround(t * 1000.0))).toString()));
    }

    // Subtitle track lanes
    for (int i = 0; i < subTrackCount; ++i) {
        const int y = kRulerHeight + i * kLaneHeight;
        p.fillRect(kHeaderWidth + 1, y, w - kHeaderWidth - 1, kLaneHeight,
                   (i % 2 == 0) ? QColor(28, 28, 28) : QColor(25, 25, 25));
        p.setPen(QColor(44, 44, 44));
        p.drawLine(0, y + kLaneHeight, w, y + kLaneHeight);
        p.setPen(QColor(195, 195, 195));
        p.drawText(QRect(8, y, kHeaderWidth - 12, kLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("S%1  Layer %2").arg(i + 1).arg(layers[static_cast<size_t>(i)]));
    }

    // V1 Video & Keyframes lane
    p.fillRect(kHeaderWidth + 1, videoLaneY, w - kHeaderWidth - 1, kLaneHeight, QColor(26, 29, 34));
    p.setPen(QColor(44, 44, 44));
    p.drawLine(0, videoLaneY + kLaneHeight, w, videoLaneY + kLaneHeight);
    p.setPen(QColor(150, 185, 225));
    p.drawText(QRect(8, videoLaneY, kHeaderWidth - 12, kLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("V1  Video / KF"));

    if (m_audioData) {
        p.setPen(QColor(210, 165, 60, 160));
        for (const int64_t kfMs : m_audioData->keyframeTimesMs) {
            const int x = timeToX(kfMs);
            if (x <= kHeaderWidth || x >= w) {
                continue;
            }
            p.drawLine(x, videoLaneY + 4, x, videoLaneY + kLaneHeight - 4);
        }
    }

    // A1 Audio Waveform / Spectrogram lane
    const QRect audioRect(kHeaderWidth + 1, audioLaneY, std::max(1, w - kHeaderWidth - 1), kAudioLaneHeight);
    drawAudioTrack(p, audioRect);
    p.setPen(QColor(44, 44, 44));
    p.drawLine(0, audioLaneY + kAudioLaneHeight, w, audioLaneY + kAudioLaneHeight);
    p.setPen(QColor(115, 200, 155));
    p.drawText(QRect(8, audioLaneY, kHeaderWidth - 12, kAudioLaneHeight), Qt::AlignVCenter | Qt::AlignLeft,
               m_audioMode == AudioDisplayMode::Waveform ? QStringLiteral("A1  Waveform") : QStringLiteral("A1  Spectrum"));

    // Subtitle clips (with viewport culling!)
    const int64_t viewStartMs = xToTime(kHeaderWidth);
    const int64_t viewEndMs = xToTime(w);
    if (m_model) {
        const int n = m_model->rowCount();
        for (int i = 0; i < n; ++i) {
            const auto* ev = m_model->eventAt(i);
            if (!ev) {
                continue;
            }
            const bool isDraggingThis = (m_dragRow == i && (m_dragMode == DragMode::MoveClip ||
                                                            m_dragMode == DragMode::TrimLeft ||
                                                            m_dragMode == DragMode::TrimRight));
            const int64_t sMs = isDraggingThis ? m_previewStartMs : ev->start.milliseconds();
            const int64_t eMs = isDraggingThis ? m_previewEndMs : ev->end.milliseconds();
            if (eMs < viewStartMs || sMs > viewEndMs) {
                continue;
            }

            const int laneIdx = laneIndexForLayer(layers, ev->layer);
            const int y = kRulerHeight + laneIdx * kLaneHeight;
            const int x1 = std::max(kHeaderWidth + 1, timeToX(sMs));
            const int x2 = std::min(w, std::max(x1 + 6, timeToX(eMs)));
            const QRect clipRect(x1, y + 3, std::max(6, x2 - x1), kLaneHeight - 6);

            const bool selected = (i == m_selectedRow);
            QColor fillColor = selected ? QColor(45, 140, 235)
                                        : (ev->type == core::AssEventType::Comment ? QColor(72, 76, 92) : QColor(58, 108, 158));
            if (isDraggingThis) {
                fillColor = QColor(75, 168, 255);
            }
            p.fillRect(clipRect, fillColor);
            p.setPen(selected ? QColor(255, 255, 255) : QColor(28, 46, 68));
            p.drawRect(clipRect);

            if (clipRect.width() > 22) {
                p.setPen(QColor(245, 245, 245));
                p.drawText(clipRect.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                           QString::fromStdString(ev->visibleText()));
            }
        }
    }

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
        const QPolygon diamond({QPoint(x, 4), QPoint(x + 5, 10), QPoint(x, 16), QPoint(x - 5, 10)});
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
        p.drawLine(m_hoverX, kRulerHeight, m_hoverX, audioLaneY);
    }

    // Playhead (Premiere Pro blue cap + vertical line)
    const int playheadX = timeToX(m_playheadMs);
    if (playheadX >= kHeaderWidth && playheadX <= w) {
        p.setBrush(QColor(45, 140, 235));
        p.setPen(Qt::NoPen);
        const QPolygon head({
            QPoint(playheadX - 6, 0),
            QPoint(playheadX + 6, 0),
            QPoint(playheadX + 6, 9),
            QPoint(playheadX, 16),
            QPoint(playheadX - 6, 9)
        });
        p.drawPolygon(head);
        p.setPen(QColor(45, 140, 235));
        p.drawLine(playheadX, 15, playheadX, h);
    }
}

void TimelineCanvasWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    const QPoint pos = event->position().toPoint();
    if (pos.x() <= kHeaderWidth) {
        return;
    }

    // Click in ruler -> scrub playhead
    if (pos.y() <= kRulerHeight) {
        m_dragMode = DragMode::ScrubPlayhead;
        m_playheadMs = xToTime(pos.x());
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    const ClipHit hit = hitTestClip(pos);
    if (hit.row >= 0) {
        emit rowSelected(hit.row);
        if (m_tool == TimelineTool::Razor) {
            const int64_t rawMs = xToTime(pos.x());
            const int64_t splitMs = applySnap(rawMs, hit.row);
            emit razorSplitRequested(hit.row, splitMs);
            return;
        }
        if (const auto* ev = m_model->eventAt(hit.row)) {
            m_dragMode = hit.edgeMode;
            m_dragRow = hit.row;
            m_dragOriginalEvent = *ev;
            m_dragAnchorMs = xToTime(pos.x());
            m_previewStartMs = ev->start.milliseconds();
            m_previewEndMs = ev->end.milliseconds();
            m_activeSnapGuideMs = -1;
            update();
        }
        return;
    }

    // Clicking empty area in timeline scrubs playhead
    m_dragMode = DragMode::ScrubPlayhead;
    m_playheadMs = xToTime(pos.x());
    emit playheadScrubbed(m_playheadMs);
    update();
}

void TimelineCanvasWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    m_hoverX = pos.x();

    if (m_dragMode == DragMode::ScrubPlayhead) {
        m_playheadMs = xToTime(pos.x());
        emit playheadScrubbed(m_playheadMs);
        update();
        return;
    }

    if (m_dragMode == DragMode::MoveClip && m_dragRow >= 0) {
        const int64_t curMs = xToTime(pos.x());
        const int64_t delta = curMs - m_dragAnchorMs;
        const int64_t dur = m_dragOriginalEvent.durationMs();
        int64_t snappedGuide = -1;
        const int64_t candidateStart = std::max<int64_t>(0, m_dragOriginalEvent.start.milliseconds() + delta);
        const int64_t snappedStart = applySnap(candidateStart, m_dragRow, &snappedGuide);
        m_previewStartMs = snappedStart;
        m_previewEndMs = snappedStart + dur;
        m_activeSnapGuideMs = snappedGuide;
        update();
        return;
    }

    if (m_dragMode == DragMode::TrimLeft && m_dragRow >= 0) {
        int64_t snappedGuide = -1;
        const int64_t raw = xToTime(pos.x());
        const int64_t snapped = applySnap(raw, m_dragRow, &snappedGuide);
        m_previewStartMs = std::clamp<int64_t>(snapped, 0, std::max<int64_t>(0, m_dragOriginalEvent.end.milliseconds() - 10));
        m_previewEndMs = m_dragOriginalEvent.end.milliseconds();
        m_activeSnapGuideMs = snappedGuide;
        update();
        return;
    }

    if (m_dragMode == DragMode::TrimRight && m_dragRow >= 0) {
        int64_t snappedGuide = -1;
        const int64_t raw = xToTime(pos.x());
        const int64_t snapped = applySnap(raw, m_dragRow, &snappedGuide);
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
    } else {
        const ClipHit hit = hitTestClip(pos);
        if (hit.edgeMode == DragMode::TrimLeft || hit.edgeMode == DragMode::TrimRight) {
            setCursor(Qt::SizeHorCursor);
        } else if (hit.edgeMode == DragMode::MoveClip) {
            setCursor(Qt::OpenHandCursor);
        } else {
            setCursor(Qt::ArrowCursor);
        }
    }
}

void TimelineCanvasWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if ((m_dragMode == DragMode::MoveClip || m_dragMode == DragMode::TrimLeft || m_dragMode == DragMode::TrimRight) &&
            m_dragRow >= 0 && m_model && m_undoStack) {
            core::AssEvent updated = m_dragOriginalEvent;
            updated.start = core::AssTime(m_previewStartMs);
            updated.end = core::AssTime(m_previewEndMs);
            if (updated.start != m_dragOriginalEvent.start || updated.end != m_dragOriginalEvent.end) {
                const QString label = (m_dragMode == DragMode::MoveClip)
                                          ? QStringLiteral("Move Subtitle Clip")
                                          : QStringLiteral("Trim Subtitle Clip");
                m_undoStack->push(new EditEventCommand(
                    m_model,
                    m_dragRow,
                    m_dragOriginalEvent,
                    updated,
                    label,
                    EditMergeGroup::TimelineDrag
                ));
            }
        }
        m_dragMode = DragMode::None;
        m_dragRow = -1;
        m_activeSnapGuideMs = -1;
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

void TimelineCanvasWidget::wheelEvent(QWheelEvent* event) {
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        return;
    }

    if ((event->modifiers() & Qt::AltModifier) != 0 || (event->modifiers() & Qt::ControlModifier) != 0) {
        // Premiere Pro Alt+Wheel zoom anchored under mouse cursor
        const int cursorX = static_cast<int>(event->position().x());
        const double anchorSec = static_cast<double>(xToTime(cursorX)) / 1000.0;
        const double factor = (delta > 0) ? 1.2 : (1.0 / 1.2);
        const double newPps = std::clamp(m_pxPerSec * factor, 8.0, 600.0);
        m_pxPerSec = newPps;
        if (cursorX > kHeaderWidth) {
            m_viewStartSec = std::max(0.0, anchorSec - static_cast<double>(cursorX - kHeaderWidth) / m_pxPerSec);
        }
        emit viewRangeChanged();
        update();
        event->accept();
        return;
    }

    // Horizontal scroll
    const double stepSec = (delta > 0 ? -1.0 : 1.0) * (120.0 / m_pxPerSec);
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

    toolGroup->addButton(m_selectBtn);
    toolGroup->addButton(m_razorBtn);

    m_snapBtn = new QPushButton(QStringLiteral("Snap [S]"), this);
    m_snapBtn->setCheckable(true);
    m_snapBtn->setChecked(true);

    auto* trimLeftBtn = new QPushButton(QStringLiteral("Trim L [ / Q"), this);
    trimLeftBtn->setToolTip(QStringLiteral("Cut previous overlap & set start to playhead ([ or Q)"));
    auto* splitBtn = new QPushButton(QStringLiteral("Split [Ctrl+K]"), this);
    splitBtn->setToolTip(QStringLiteral("Add Edit: split subtitle at playhead (Ctrl+K)"));
    auto* trimRightBtn = new QPushButton(QStringLiteral("Trim R ] / W"), this);
    trimRightBtn->setToolTip(QStringLiteral("Cut at playhead & discard right tail (] or W)"));

    auto* markerBtn = new QPushButton(QStringLiteral("Marker [M]"), this);
    auto* splitMarkersBtn = new QPushButton(QStringLiteral("Split @ Markers"), this);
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
    toolbar->addWidget(m_snapBtn);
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
    connect(m_snapBtn, &QPushButton::toggled, this, [this](bool checked) { m_canvas->setSnappingEnabled(checked); });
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

void TimelinePanel::setPlayheadMs(int64_t ms) {
    if (m_canvas) {
        m_canvas->setPlayheadMs(ms);
    }
}

int64_t TimelinePanel::playheadMs() const noexcept {
    return m_canvas ? m_canvas->playheadMs() : 0;
}

void TimelinePanel::setTool(TimelineTool tool) {
    if (m_selectBtn && m_razorBtn) {
        const QSignalBlocker b1(m_selectBtn);
        const QSignalBlocker b2(m_razorBtn);
        m_selectBtn->setChecked(tool == TimelineTool::Select);
        m_razorBtn->setChecked(tool == TimelineTool::Razor);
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
        if (i < nextIdx) {
            preview += QStringLiteral("%1 ").arg(display);
        } else if (i == nextIdx) {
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

void TimelinePanel::syncScrollBar() {
    if (!m_canvas || !m_hScrollBar) {
        return;
    }
    const QSignalBlocker b(m_hScrollBar);
    const int maxTenths = std::max(0, static_cast<int>(std::ceil(m_canvas->totalTimelineSeconds() * 10.0)));
    m_hScrollBar->setRange(0, maxTenths);
    m_hScrollBar->setValue(static_cast<int>(std::lround(m_canvas->viewStartSeconds() * 10.0)));
}

} // namespace aegicut::ui

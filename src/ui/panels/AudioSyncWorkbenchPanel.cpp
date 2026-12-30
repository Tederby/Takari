#include "ui/panels/AudioSyncWorkbenchPanel.hpp"

#include "core/AssTime.hpp"

#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace aegicut::ui {

namespace {

QWidget* wrapInScrollArea(QWidget* inner, QWidget* parent) {
    auto* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(inner);
    return scroll;
}

} // namespace

// ---------------- AudioUnitStripWidget ----------------

AudioUnitStripWidget::AudioUnitStripWidget(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(42);
    setMouseTracking(true);
    setToolTip(QStringLiteral(
        "Click chip: seek / punch-in from here\n"
        "Middle or Right-click: audition single word/syllable\n"
        "Alt+Click: split unit in half  •  Ctrl+Click: merge with next\n"
        "Scroll wheel: pan long lines"
    ));
}

void AudioUnitStripWidget::clearSession() {
    m_chips.clear();
    m_hasSession = false;
    m_isComplete = false;
    m_scrollOffsetX = 0;
    m_totalWidth = 0;
    m_hoverChipIdx = -1;
    update();
}

void AudioUnitStripWidget::updateFromSession(const core::KaraokeTapSession& session) {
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
            chip.timingText = QStringLiteral("LIVE");
        } else if (chip.isNextTarget) {
            chip.timingText = QStringLiteral("TAP");
        } else {
            chip.timingText = QStringLiteral("—");
        }
        m_chips.push_back(std::move(chip));
    }

    recomputeLayout(true);
    update();
}

void AudioUnitStripWidget::recomputeLayout(bool centerActive) const {
    const QFontMetrics fm(font());
    int x = 4;
    constexpr int kGap = 3;
    constexpr int kCardH = 34;
    const int y = (height() - kCardH) / 2;
    int focusCenterX = -1;

    for (auto& chip : m_chips) {
        const int textW = fm.horizontalAdvance(chip.text);
        const int subW = fm.horizontalAdvance(chip.timingText);
        const int cardW = std::max({38, textW + 14, subW + 10});
        chip.rect = QRect(x, y, cardW, kCardH);
        if (chip.isNextTarget || chip.isSinging) {
            focusCenterX = chip.rect.center().x();
        }
        x += cardW + kGap;
    }

    m_totalWidth = x + 4;
    const int maxScroll = std::max(0, m_totalWidth - width());
    if (centerActive && focusCenterX >= 0 && maxScroll > 0) {
        m_scrollOffsetX = std::clamp(focusCenterX - width() / 2, 0, maxScroll);
    } else {
        m_scrollOffsetX = std::clamp(m_scrollOffsetX, 0, maxScroll);
    }
}

void AudioUnitStripWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    p.fillRect(rect(), QColor(15, 16, 20));
    p.setPen(QColor(38, 41, 50));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    if (!m_hasSession || m_chips.empty()) {
        p.setPen(QColor(118, 124, 140));
        p.drawText(rect().adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Select a subtitle line to inspect, split, or tap word/syllable timing."));
        return;
    }

    recomputeLayout(false);

    QFont titleFont = p.font();
    titleFont.setWeight(QFont::DemiBold);
    titleFont.setPointSizeF(9.0);

    QFont subFont = p.font();
    subFont.setPointSizeF(7.2);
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

        QColor bg, border, mainTxt, subTxt;
        if (chip.isSinging) {
            bg = QColor(255, 178, 36);
            border = QColor(255, 212, 118);
            mainTxt = QColor(18, 19, 23);
            subTxt = QColor(44, 34, 14);
        } else if (chip.isNextTarget) {
            bg = QColor(26, 42, 64);
            border = QColor(59, 142, 234);
            mainTxt = QColor(235, 244, 255);
            subTxt = QColor(126, 192, 255);
        } else if (chip.isTimed) {
            bg = hovered ? QColor(32, 48, 52) : QColor(24, 36, 40);
            border = hovered ? QColor(88, 168, 148) : QColor(46, 78, 82);
            mainTxt = QColor(230, 232, 238);
            subTxt = QColor(118, 206, 158);
        } else {
            bg = hovered ? QColor(32, 35, 44) : QColor(24, 26, 33);
            border = hovered ? QColor(78, 84, 104) : QColor(44, 48, 60);
            mainTxt = QColor(168, 174, 190);
            subTxt = QColor(102, 108, 124);
        }

        p.fillRect(r, bg);
        p.setPen(QPen(border, (chip.isSinging || chip.isNextTarget) ? 1.5 : 1.0));
        p.drawRect(r);

        p.setFont(titleFont);
        p.setPen(mainTxt);
        p.drawText(QRect(r.left() + 2, r.top() + 1, r.width() - 4, 17), Qt::AlignCenter, chip.text);

        p.setFont(subFont);
        p.setPen(subTxt);
        p.drawText(QRect(r.left() + 2, r.top() + 18, r.width() - 4, 14), Qt::AlignCenter, chip.timingText);
    }
    p.restore();

    const int maxScroll = std::max(0, m_totalWidth - width());
    if (maxScroll > 0) {
        const int barW = std::max(24, (width() * width()) / std::max(1, m_totalWidth));
        const int barX = static_cast<int>(
            std::lround(static_cast<double>(m_scrollOffsetX) / static_cast<double>(maxScroll) * static_cast<double>(width() - barW))
        );
        p.fillRect(barX, height() - 3, barW, 2, QColor(90, 98, 120));
    }
}

void AudioUnitStripWidget::mousePressEvent(QMouseEvent* event) {
    if (!m_hasSession) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint pos = event->position().toPoint();
    int hit = -1;
    for (size_t i = 0; i < m_chips.size(); ++i) {
        if (m_chips[i].rect.translated(-m_scrollOffsetX, 0).contains(pos)) {
            hit = static_cast<int>(i);
            break;
        }
    }
    if (hit < 0) {
        QWidget::mousePressEvent(event);
        return;
    }
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) {
        emit unitAuditionRequested(hit);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const Qt::KeyboardModifiers mods = event->modifiers();
        if ((mods & Qt::AltModifier) != 0) {
            emit unitSplitRequested(hit);
        } else if ((mods & Qt::ControlModifier) != 0) {
            emit unitMergeWithNextRequested(hit);
        } else {
            emit unitClicked(hit);
        }
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void AudioUnitStripWidget::mouseMoveEvent(QMouseEvent* event) {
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

void AudioUnitStripWidget::wheelEvent(QWheelEvent* event) {
    const int maxScroll = std::max(0, m_totalWidth - width());
    if (maxScroll > 0) {
        const int delta = (event->angleDelta().x() != 0) ? event->angleDelta().x() : event->angleDelta().y();
        m_scrollOffsetX = std::clamp(m_scrollOffsetX - delta / 2, 0, maxScroll);
        update();
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}

void AudioUnitStripWidget::leaveEvent(QEvent* event) {
    if (m_hoverChipIdx >= 0) {
        m_hoverChipIdx = -1;
        setCursor(Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------- PrecisionAudioZoomWidget ----------------

PrecisionAudioZoomWidget::PrecisionAudioZoomWidget(QWidget* parent)
    : QWidget(parent) {
    setMinimumHeight(112);
    setMaximumHeight(220);
    setMouseTracking(true);
    setToolTip(QStringLiteral(
        "Precision Audio & Sync Focus Stage\n"
        "• Drag Green (Start) / Red (End) handles to sync line boundaries (snaps to magenta keyframes)\n"
        "• Drag Amber dividers to adjust word/syllable timing (Shift+Drag ripples downstream dividers)\n"
        "• Alt+Click header/wave: inline split  •  Ctrl+Click divider: merge  •  Middle-click cell: audition unit\n"
        "• Alt+Wheel: zoom  •  Wheel / Middle-drag: pan"
    ));
}

void PrecisionAudioZoomWidget::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    m_audio = std::move(data);
    m_spectrogramCache.rebuild(m_audio.get(), true);
    clampViewWindow(m_viewStartMs, m_viewEndMs - m_viewStartMs);
    update();
}

void PrecisionAudioZoomWidget::setKeyframesMs(const std::vector<int64_t>& keyframesMs) {
    m_keyframesMs = keyframesMs;
    if (!std::is_sorted(m_keyframesMs.begin(), m_keyframesMs.end())) {
        std::sort(m_keyframesMs.begin(), m_keyframesMs.end());
    }
    update();
}

void PrecisionAudioZoomWidget::setSpeechRegions(const std::vector<core::SpeechRegion>& regions) {
    m_speechRegions = regions;
    const auto cmpStart = [](const core::SpeechRegion& a, const core::SpeechRegion& b) noexcept {
        return a.startMs < b.startMs;
    };
    if (!std::is_sorted(m_speechRegions.begin(), m_speechRegions.end(), cmpStart)) {
        std::sort(m_speechRegions.begin(), m_speechRegions.end(), cmpStart);
    }
    update();
}

void PrecisionAudioZoomWidget::setOnsetTimesMs(const std::vector<int64_t>& onsetsMs) {
    m_onsetsMs = onsetsMs;
    if (!std::is_sorted(m_onsetsMs.begin(), m_onsetsMs.end())) {
        std::sort(m_onsetsMs.begin(), m_onsetsMs.end());
    }
    update();
}

void PrecisionAudioZoomWidget::setDisplayMode(AudioZoomDisplayMode mode) {
    if (m_displayMode != mode) {
        m_displayMode = mode;
        update();
    }
}

void PrecisionAudioZoomWidget::setVerticalGain(double gain) {
    const double clamped = std::clamp(std::isfinite(gain) ? gain : 1.0, 0.25, 4.0);
    if (std::abs(clamped - m_verticalGain) > 1e-4) {
        m_verticalGain = clamped;
        update();
    }
}

void PrecisionAudioZoomWidget::setSpectrogramColormap(SpectrogramColormap map) {
    if (m_spectrogramCache.colormap() != map) {
        m_spectrogramCache.setColormap(map);
        update();
    }
}

void PrecisionAudioZoomWidget::setSpectrogramGainDb(double gainDb) {
    const double prev = m_spectrogramCache.gainDb();
    m_spectrogramCache.setGainDb(gainDb);
    if (std::abs(m_spectrogramCache.gainDb() - prev) > 1e-4) {
        update();
    }
}

void PrecisionAudioZoomWidget::setSpectrogramFloorDb(double floorDb) {
    const double prev = m_spectrogramCache.floorDb();
    m_spectrogramCache.setFloorDb(floorDb);
    if (std::abs(m_spectrogramCache.floorDb() - prev) > 1e-4) {
        update();
    }
}

void PrecisionAudioZoomWidget::setShowSubLineDividers(bool show) {
    if (m_showDividers != show) {
        m_showDividers = show;
        update();
    }
}

void PrecisionAudioZoomWidget::setPlayheadMs(int64_t ms) {
    if (m_playheadMs != ms) {
        m_playheadMs = ms;
        update();
    }
}

void PrecisionAudioZoomWidget::setActiveLineBounds(
    int64_t lineStartMs,
    int64_t lineEndMs,
    int64_t prevEndMs,
    int64_t nextStartMs,
    bool reframe
) {
    const int64_t clampedStart = std::max<int64_t>(0, lineStartMs);
    const int64_t clampedEnd = std::max(clampedStart + 50, lineEndMs);
    const bool lineChanged = !m_hasLine ||
                             m_lastFramedLineStartMs != clampedStart ||
                             m_lastFramedLineEndMs != clampedEnd;
    m_hasLine = (lineEndMs > lineStartMs);
    m_lineStartMs = clampedStart;
    m_lineEndMs = clampedEnd;
    m_prevEndMs = prevEndMs;
    m_nextStartMs = nextStartMs;
    if (m_suppressReframe) {
        m_lastFramedLineStartMs = m_lineStartMs;
        m_lastFramedLineEndMs = m_lineEndMs;
    } else if (reframe && m_dragTarget == DragTarget::None && lineChanged) {
        const int64_t pad = std::clamp<int64_t>((m_lineEndMs - m_lineStartMs) / 4, 350, 900);
        const int64_t desiredStart = std::max<int64_t>(0, m_lineStartMs - pad);
        const int64_t desiredEnd = m_lineEndMs + pad;
        clampViewWindow(desiredStart, desiredEnd - desiredStart);
        m_lastFramedLineStartMs = m_lineStartMs;
        m_lastFramedLineEndMs = m_lineEndMs;
    }
    update();
}

void PrecisionAudioZoomWidget::updateLineBoundsQuiet(int64_t lineStartMs, int64_t lineEndMs) {
    m_hasLine = (lineEndMs > lineStartMs);
    m_lineStartMs = std::max<int64_t>(0, lineStartMs);
    m_lineEndMs = std::max(m_lineStartMs + 20, lineEndMs);
    m_lastFramedLineStartMs = m_lineStartMs;
    m_lastFramedLineEndMs = m_lineEndMs;
    update();
}

void PrecisionAudioZoomWidget::clearSession() {
    m_hasSession = false;
    m_tapTimesMs.clear();
    m_syllables.clear();
    m_pendingHoldReleaseMs = -1;
    m_hoverDivIdx = -1;
    m_dragDivIdx = -1;
    m_dragTarget = DragTarget::None;
    update();
}

void PrecisionAudioZoomWidget::setPendingHoldReleaseMs(int64_t ms) {
    m_pendingHoldReleaseMs = std::max<int64_t>(0, ms);
    update();
}

void PrecisionAudioZoomWidget::clearPendingHoldRelease() {
    if (m_pendingHoldReleaseMs >= 0) {
        m_pendingHoldReleaseMs = -1;
        update();
    }
}

void PrecisionAudioZoomWidget::updateFromSession(
    const core::KaraokeTapSession& session,
    int64_t lineStartMs,
    int64_t lineEndMs
) {
    m_hasSession = session.isActive();
    std::vector<int64_t> nextTaps;
    nextTaps.reserve(session.tapTimes().size());
    for (const auto& t : session.tapTimes()) {
        nextTaps.push_back(t.milliseconds());
    }
    if (nextTaps != m_tapTimesMs || session.syllables() != m_syllables || !m_hasSession || session.isComplete()) {
        m_pendingHoldReleaseMs = -1;
    }
    m_syllables = session.syllables();
    m_tapTimesMs = std::move(nextTaps);

    const int64_t effStart = (lineStartMs >= 0) ? lineStartMs : session.effectiveStart().milliseconds();
    const int64_t effEnd = (lineEndMs > effStart)
                               ? lineEndMs
                               : std::max(effStart + 1000, session.effectiveEnd().milliseconds());
    const bool lineChanged = !m_hasLine ||
                             m_lastFramedLineStartMs != effStart ||
                             m_lastFramedLineEndMs != effEnd;
    m_hasLine = true;
    m_lineStartMs = effStart;
    m_lineEndMs = effEnd;
    if (m_suppressReframe) {
        m_lastFramedLineStartMs = effStart;
        m_lastFramedLineEndMs = effEnd;
    } else if (m_dragTarget == DragTarget::None && lineChanged) {
        const int64_t pad = std::clamp<int64_t>((effEnd - effStart) / 4, 350, 900);
        const int64_t desiredStart = std::max<int64_t>(0, effStart - pad);
        const int64_t desiredEnd = effEnd + pad;
        clampViewWindow(desiredStart, desiredEnd - desiredStart);
        m_lastFramedLineStartMs = effStart;
        m_lastFramedLineEndMs = effEnd;
    }
    update();
}

void PrecisionAudioZoomWidget::setGhostPreviewBounds(int64_t startMs, int64_t endMs) {
    m_hasGhostPreview = (endMs > startMs);
    m_ghostStartMs = std::max<int64_t>(0, startMs);
    m_ghostEndMs = std::max(m_ghostStartMs + 10, endMs);
    update();
}

void PrecisionAudioZoomWidget::clearGhostPreview() {
    if (m_hasGhostPreview) {
        m_hasGhostPreview = false;
        update();
    }
}

int PrecisionAudioZoomWidget::msToX(int64_t ms) const noexcept {
    const int64_t span = std::max<int64_t>(100, m_viewEndMs - m_viewStartMs);
    const double frac = static_cast<double>(ms - m_viewStartMs) / static_cast<double>(span);
    return static_cast<int>(std::lround(frac * static_cast<double>(std::max(1, width() - 2)))) + 1;
}

int64_t PrecisionAudioZoomWidget::xToMs(int x) const noexcept {
    const int64_t span = std::max<int64_t>(100, m_viewEndMs - m_viewStartMs);
    const double frac = std::clamp(static_cast<double>(x - 1) / static_cast<double>(std::max(1, width() - 2)), 0.0, 1.0);
    return std::max<int64_t>(0, m_viewStartMs + static_cast<int64_t>(std::llround(frac * static_cast<double>(span))));
}

int64_t PrecisionAudioZoomWidget::maxTimelineMs() const noexcept {
    int64_t limit = 30000;
    if (m_audio && m_audio->durationMs > 0) {
        limit = m_audio->durationMs;
    }
    if (m_hasLine) {
        limit = std::max<int64_t>(limit, m_lineEndMs + 1000);
    }
    return std::max<int64_t>(1000, limit);
}

void PrecisionAudioZoomWidget::clampViewWindow(int64_t desiredStartMs, int64_t spanMs) noexcept {
    const int64_t safeSpan = std::max<int64_t>(100, spanMs);
    const int64_t maxStart = std::max<int64_t>(0, maxTimelineMs() - safeSpan);
    m_viewStartMs = std::clamp<int64_t>(desiredStartMs, 0, maxStart);
    m_viewEndMs = m_viewStartMs + safeSpan;
}

int PrecisionAudioZoomWidget::hitTestDivider(const QPoint& pos) const noexcept {
    if (!m_showDividers || !m_hasSession || m_tapTimesMs.empty()) {
        return -1;
    }
    int best = -1;
    int bestDist = 7;
    for (size_t i = 0; i < m_tapTimesMs.size(); ++i) {
        const int x = msToX(m_tapTimesMs[i]);
        const int d = std::abs(pos.x() - x);
        if (d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

int PrecisionAudioZoomWidget::unitIndexAtX(int x) const noexcept {
    if (!m_hasSession || m_syllables.empty() || m_tapTimesMs.empty()) {
        return -1;
    }
    const int64_t ms = xToMs(x);
    for (size_t i = 0; i < m_syllables.size() && i < m_tapTimesMs.size(); ++i) {
        const int64_t t0 = m_tapTimesMs[i];
        const int64_t t1 = (i + 1 < m_tapTimesMs.size()) ? m_tapTimesMs[i + 1] : m_lineEndMs;
        if (ms >= t0 && ms < t1) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int64_t PrecisionAudioZoomWidget::snapToNearestKeyframe(int64_t rawMs) const noexcept {
    if (m_keyframesMs.empty()) {
        return rawMs;
    }
    const int rawX = msToX(rawMs);
    const int64_t spanMs = std::max<int64_t>(100, m_viewEndMs - m_viewStartMs);
    const double msPerPx = static_cast<double>(spanMs) / static_cast<double>(std::max(1, width() - 2));
    const int64_t searchPadMs = std::max<int64_t>(20, static_cast<int64_t>(std::ceil(msPerPx * 9.0)));
    const int64_t loMs = std::max(m_viewStartMs, rawMs - searchPadMs);
    const int64_t hiMs = std::min(m_viewEndMs, rawMs + searchPadMs);
    if (loMs > hiMs) {
        return rawMs;
    }
    int64_t bestMs = rawMs;
    int bestPx = 8;
    auto it = std::lower_bound(m_keyframesMs.begin(), m_keyframesMs.end(), loMs);
    for (; it != m_keyframesMs.end() && *it <= hiMs; ++it) {
        const int dPx = std::abs(msToX(*it) - rawX);
        if (dPx < bestPx) {
            bestPx = dPx;
            bestMs = *it;
        }
    }
    return bestMs;
}

void PrecisionAudioZoomWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int w = width();
    const int h = height();

    p.fillRect(rect(), QColor(13, 14, 18));
    p.fillRect(1, 1, w - 2, kSylHeaderH, QColor(22, 24, 31));
    p.setPen(QColor(38, 41, 50));
    p.drawLine(0, kSylHeaderH, w, kSylHeaderH);

    const QRect waveRect(1, kSylHeaderH + 1, std::max(1, w - 2), std::max(1, h - kSylHeaderH - 2));

    // 1. Spectrogram background (opaque in both Spectrogram and HybridOverlay modes) — cached Indexed8 QImage blit
    const bool showSpectrogram =
        m_spectrogramCache.isValid() &&
        (m_displayMode == AudioZoomDisplayMode::Spectrogram || m_displayMode == AudioZoomDisplayMode::HybridOverlay);
    if (showSpectrogram) {
        const double viewStartSec = static_cast<double>(m_viewStartMs) / 1000.0;
        const double viewEndSec = static_cast<double>(m_viewEndMs) / 1000.0;
        m_spectrogramCache.draw(p, QRectF(waveRect), viewStartSec, viewEndSec, 1.0);

        // 1b. Faint Hz reference gridlines positioned accurately on the log/mel axis
        static constexpr std::array<std::pair<double, const char*>, 6> kFreqTicks = {{
            {200.0, "200 Hz"},
            {500.0, "500 Hz"},
            {1000.0, "1 kHz"},
            {2000.0, "2 kHz"},
            {4000.0, "4 kHz"},
            {8000.0, "8 kHz"}
        }};
        const double minHz = static_cast<double>(m_spectrogramCache.minHz());
        const double maxHz = static_cast<double>(m_spectrogramCache.maxHz());
        const bool logScale = m_spectrogramCache.isLogScale();

        QFont hzFont = p.font();
        hzFont.setPointSizeF(7.0);
        p.setFont(hzFont);

        for (const auto& [hz, label] : kFreqTicks) {
            if (hz < minHz - 1.0 || hz > maxHz + 1.0) {
                continue;
            }
            const double normY = logScale
                                     ? core::hzToSpectrogramNormY(hz, minHz, maxHz)
                                     : std::clamp((hz - minHz) / std::max(1.0, maxHz - minHz), 0.0, 1.0);
            const int gy = static_cast<int>(
                std::lround(static_cast<double>(waveRect.bottom()) - normY * static_cast<double>(waveRect.height()))
            );
            if (gy < waveRect.top() || gy > waveRect.bottom()) {
                continue;
            }
            p.setPen(QColor(255, 255, 255, 30));
            p.drawLine(waveRect.left(), gy, waveRect.right(), gy);
            const int textY = std::clamp(gy - 2, waveRect.top() + 9, waveRect.bottom() - 2);
            p.setPen(QColor(232, 238, 248, 130));
            p.drawText(waveRect.right() - 48, textY - 9, 44, 11, Qt::AlignRight | Qt::AlignBottom, QString::fromLatin1(label));
        }
    }

    // 2. VAD speech regions subtle shading (binary search to visible window)
    if (!m_speechRegions.empty()) {
        auto it = std::lower_bound(
            m_speechRegions.begin(),
            m_speechRegions.end(),
            m_viewStartMs,
            [](const core::SpeechRegion& sr, int64_t t) noexcept { return sr.startMs < t; }
        );
        while (it != m_speechRegions.begin() && std::prev(it)->endMs >= m_viewStartMs) {
            --it;
        }
        for (; it != m_speechRegions.end() && it->startMs <= m_viewEndMs; ++it) {
            if (it->endMs < m_viewStartMs) continue;
            const int x1 = std::clamp(msToX(it->startMs), waveRect.left(), waveRect.right());
            const int x2 = std::clamp(msToX(it->endMs), x1, waveRect.right());
            p.fillRect(x1, waveRect.bottom() - 7, std::max(1, x2 - x1), 6, QColor(72, 200, 148, 120));
        }
    }

    // 3. Adjacent previous/next line ghost bounds
    if (m_prevEndMs >= 0 && m_prevEndMs > m_viewStartMs) {
        const int px = std::clamp(msToX(m_prevEndMs), waveRect.left(), waveRect.right());
        p.fillRect(waveRect.left(), waveRect.top(), std::max(0, px - waveRect.left()), waveRect.height(), QColor(50, 62, 86, 48));
    }
    if (m_nextStartMs >= 0 && m_nextStartMs < m_viewEndMs) {
        const int nx = std::clamp(msToX(m_nextStartMs), waveRect.left(), waveRect.right());
        p.fillRect(nx, waveRect.top(), std::max(0, waveRect.right() - nx), waveRect.height(), QColor(50, 62, 86, 48));
    }

    // 4. Active line span highlight
    const int64_t dispStart = (m_dragTarget == DragTarget::LineStart) ? m_dragPreviewMs : m_lineStartMs;
    const int64_t dispEnd = (m_dragTarget == DragTarget::LineEnd) ? m_dragPreviewMs : m_lineEndMs;
    if (m_hasLine) {
        const int lx1 = std::clamp(msToX(dispStart), waveRect.left(), waveRect.right());
        const int lx2 = std::clamp(msToX(dispEnd), lx1, waveRect.right());
        p.fillRect(lx1, waveRect.top(), lx2 - lx1, waveRect.height(), QColor(255, 178, 36, 22));
    }

    // 5. PCM Waveform (solid fill in Waveform mode; crisp polyline outline in HybridOverlay mode)
    if (m_audio && !m_audio->peakMax.empty()) {
        if (m_displayMode == AudioZoomDisplayMode::Waveform) {
            const int midY = waveRect.center().y();
            const double halfH = static_cast<double>(waveRect.height() - 10) * 0.5;
            const double peaksPerSec = static_cast<double>(m_audio->peaksPerSecond);
            p.setPen(QColor(68, 178, 146));
            for (int x = waveRect.left(); x < waveRect.right(); ++x) {
                const double t0 = static_cast<double>(xToMs(x)) / 1000.0;
                const double t1 = static_cast<double>(xToMs(x + 1)) / 1000.0;
                const size_t idx0 = static_cast<size_t>(std::max(0.0, t0 * peaksPerSec));
                const size_t idx1 = std::min(
                    m_audio->peakMax.size(),
                    std::max(idx0 + 1, static_cast<size_t>(std::max(0.0, t1 * peaksPerSec)))
                );
                if (idx0 >= m_audio->peakMax.size()) break;
                float mn = 0.0f;
                float mx = 0.0f;
                for (size_t k = idx0; k < idx1; ++k) {
                    mn = std::min(mn, m_audio->peakMin[k]);
                    mx = std::max(mx, m_audio->peakMax[k]);
                }
                const double scaledMx = std::clamp(static_cast<double>(mx) * m_verticalGain, -1.0, 1.0);
                const double scaledMn = std::clamp(static_cast<double>(mn) * m_verticalGain, -1.0, 1.0);
                const int yTop = midY - static_cast<int>(std::lround(scaledMx * halfH));
                const int yBot = midY - static_cast<int>(std::lround(scaledMn * halfH));
                p.drawLine(x, yTop, x, std::max(yTop + 1, yBot));
            }
            p.setPen(QColor(46, 98, 84, 130));
            p.drawLine(waveRect.left(), midY, waveRect.right(), midY);
        } else if (m_displayMode == AudioZoomDisplayMode::HybridOverlay) {
            const double midY = static_cast<double>(waveRect.center().y());
            const double halfH = static_cast<double>(waveRect.height() - 10) * 0.5;
            const double peaksPerSec = static_cast<double>(m_audio->peaksPerSecond);

            QPolygonF upperLine;
            QPolygonF lowerLine;
            const int reserveCount = std::max(0, waveRect.width());
            upperLine.reserve(reserveCount);
            lowerLine.reserve(reserveCount);

            for (int x = waveRect.left(); x < waveRect.right(); ++x) {
                const double t0 = static_cast<double>(xToMs(x)) / 1000.0;
                const double t1 = static_cast<double>(xToMs(x + 1)) / 1000.0;
                const size_t idx0 = static_cast<size_t>(std::max(0.0, t0 * peaksPerSec));
                const size_t idx1 = std::min(
                    m_audio->peakMax.size(),
                    std::max(idx0 + 1, static_cast<size_t>(std::max(0.0, t1 * peaksPerSec)))
                );
                if (idx0 >= m_audio->peakMax.size()) break;
                float mn = 0.0f;
                float mx = 0.0f;
                for (size_t k = idx0; k < idx1; ++k) {
                    mn = std::min(mn, m_audio->peakMin[k]);
                    mx = std::max(mx, m_audio->peakMax[k]);
                }
                const double scaledMx = std::clamp(static_cast<double>(mx) * m_verticalGain, -1.0, 1.0);
                const double scaledMn = std::clamp(static_cast<double>(mn) * m_verticalGain, -1.0, 1.0);
                const double xd = static_cast<double>(x);
                upperLine.append(QPointF(xd, midY - scaledMx * halfH));
                lowerLine.append(QPointF(xd, midY - scaledMn * halfH));
            }

            if (upperLine.size() >= 2) {
                p.save();
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setPen(QPen(QColor(0, 0, 0, 150), 2.2));
                p.drawPolyline(upperLine);
                p.drawPolyline(lowerLine);
                p.setPen(QPen(QColor(112, 245, 206, 235), 1.1));
                p.drawPolyline(upperLine);
                p.drawPolyline(lowerLine);
                p.restore();
            }
            p.setPen(QColor(112, 245, 206, 75));
            p.drawLine(waveRect.left(), static_cast<int>(std::lround(midY)), waveRect.right(), static_cast<int>(std::lround(midY)));
        }
    } else {
        p.setPen(QColor(96, 102, 118));
        p.drawText(waveRect, Qt::AlignCenter, QStringLiteral("Load Video/Audio to view precision waveform & spectrogram"));
    }

    // 6. Video Keyframe vertical magenta ticks (binary search to visible window)
    if (!m_keyframesMs.empty()) {
        p.setPen(QPen(QColor(214, 92, 232, 180), 1, Qt::DashLine));
        auto it = std::lower_bound(m_keyframesMs.begin(), m_keyframesMs.end(), m_viewStartMs);
        for (; it != m_keyframesMs.end() && *it <= m_viewEndMs; ++it) {
            const int kx = msToX(*it);
            if (kx > 1 && kx < w - 1) {
                p.drawLine(kx, waveRect.top(), kx, waveRect.bottom());
            }
        }
    }

    // 7. Vocal Onset / Beat guide ticks (binary search to visible window)
    if (!m_onsetsMs.empty()) {
        p.setPen(QColor(88, 198, 255, 135));
        auto it = std::lower_bound(m_onsetsMs.begin(), m_onsetsMs.end(), m_viewStartMs);
        for (; it != m_onsetsMs.end() && *it <= m_viewEndMs; ++it) {
            const int ox = msToX(*it);
            if (ox > 1 && ox < w - 1) {
                p.drawLine(ox, waveRect.bottom() - 14, ox, waveRect.bottom());
            }
        }
    }

    // 8. Ghost Preview Bounds (non-destructive preview for Post-Process / VAD / Drift)
    if (m_hasGhostPreview) {
        const int gx1 = std::clamp(msToX(m_ghostStartMs), 1, w - 1);
        const int gx2 = std::clamp(msToX(m_ghostEndMs), gx1, w - 1);
        p.fillRect(gx1, waveRect.top(), gx2 - gx1, waveRect.height(), QColor(59, 142, 234, 34));
        p.setPen(QPen(QColor(92, 178, 255, 220), 1.5, Qt::DotLine));
        p.drawLine(gx1, waveRect.top(), gx1, waveRect.bottom());
        p.drawLine(gx2, waveRect.top(), gx2, waveRect.bottom());
    }

    // 9. Sub-line syllable/word cells & draggable amber dividers
    if (m_showDividers && m_hasSession && !m_tapTimesMs.empty()) {
        QFont f = p.font();
        f.setPointSizeF(8.5);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        const QFontMetrics fm(f);

        for (size_t i = 0; i < m_syllables.size() && i < m_tapTimesMs.size(); ++i) {
            const int64_t tStart = (m_dragTarget == DragTarget::SubDivider && m_dragDivIdx == static_cast<int>(i))
                                       ? m_dragPreviewMs
                                       : m_tapTimesMs[i];
            const int64_t tEnd = (i + 1 < m_tapTimesMs.size())
                                     ? ((m_dragTarget == DragTarget::SubDivider && m_dragDivIdx == static_cast<int>(i + 1))
                                            ? m_dragPreviewMs
                                            : m_tapTimesMs[i + 1])
                                     : dispEnd;
            const int x1 = std::clamp(msToX(tStart), 1, w - 1);
            const int x2 = std::clamp(msToX(tEnd), x1 + 2, w - 1);
            const QRect cell(x1, 1, x2 - x1, kSylHeaderH - 1);

            const bool isCurrentPlay = (m_playheadMs >= tStart && m_playheadMs < tEnd);
            p.fillRect(cell, isCurrentPlay ? QColor(255, 178, 36, 78) : ((i % 2 == 0) ? QColor(28, 34, 46) : QColor(24, 29, 39)));
            if (cell.width() >= 14) {
                const QString trimmed = QString::fromStdString(m_syllables[i]).trimmed();
                const QString lbl = fm.elidedText(trimmed.isEmpty() ? QStringLiteral("␣") : trimmed, Qt::ElideRight, cell.width() - 4);
                p.setPen(isCurrentPlay ? QColor(255, 224, 140) : QColor(222, 226, 236));
                p.drawText(cell.adjusted(2, 0, -2, 0), Qt::AlignCenter, lbl);
            }
        }

        for (size_t i = 0; i < m_tapTimesMs.size(); ++i) {
            const bool active = ((m_dragTarget == DragTarget::SubDivider && m_dragDivIdx == static_cast<int>(i)) ||
                                 m_hoverDivIdx == static_cast<int>(i));
            const int64_t tMs = (m_dragTarget == DragTarget::SubDivider && m_dragDivIdx == static_cast<int>(i))
                                    ? m_dragPreviewMs
                                    : m_tapTimesMs[i];
            const int x = msToX(tMs);
            if (x <= 1 || x >= w - 1) continue;
            p.setPen(QPen(active ? QColor(255, 232, 132) : QColor(255, 178, 36, 195), active ? 2 : 1));
            p.drawLine(x, 1, x, h - 2);
        }
    } else if (m_hasLine) {
        // Dialogue Sync header readout
        QFont f = p.font();
        f.setPointSizeF(8.2);
        p.setFont(f);
        p.setPen(QColor(178, 188, 206));
        const QString hdr = QStringLiteral("Line: %1 → %2  (%3 ms)")
                                .arg(QString::fromStdString(core::AssTime(dispStart).toString()))
                                .arg(QString::fromStdString(core::AssTime(dispEnd).toString()))
                                .arg(std::max<int64_t>(0, dispEnd - dispStart));
        p.drawText(QRect(8, 1, w - 16, kSylHeaderH - 1), Qt::AlignVCenter | Qt::AlignLeft, hdr);
    }

    // 10. Draggable Green Line-Start & Red Line-End handles (Aegisub Audio Box style)
    if (m_hasLine) {
        const int sx = msToX(dispStart);
        const int ex = msToX(dispEnd);
        if (sx >= 1 && sx <= w - 1) {
            p.setPen(QPen(QColor(72, 214, 128), m_dragTarget == DragTarget::LineStart ? 2.5 : 2.0));
            p.drawLine(sx, 1, sx, h - 2);
            p.fillRect(sx, 1, 7, 10, QColor(72, 214, 128));
        }
        if (ex >= 1 && ex <= w - 1) {
            p.setPen(QPen(QColor(238, 86, 86), m_dragTarget == DragTarget::LineEnd ? 2.5 : 2.0));
            p.drawLine(ex, 1, ex, h - 2);
            p.fillRect(ex - 7, 1, 7, 10, QColor(238, 86, 86));
        }
    }

    // 10b. Pending Hold-to-Sing release indicator
    if (m_pendingHoldReleaseMs >= m_viewStartMs && m_pendingHoldReleaseMs <= m_viewEndMs) {
        const int rx = msToX(m_pendingHoldReleaseMs);
        if (rx > 1 && rx < w - 1) {
            p.setPen(QPen(QColor(88, 226, 255, 220), 1.5, Qt::DashLine));
            p.drawLine(rx, 1, rx, h - 2);
            p.fillRect(rx - 3, kSylHeaderH - 5, 6, 5, QColor(88, 226, 255));
        }
    }

    // 11. Playhead hairline
    if (m_playheadMs >= m_viewStartMs && m_playheadMs <= m_viewEndMs) {
        const int px = msToX(m_playheadMs);
        p.setPen(QPen(QColor(255, 255, 255, 230), 1.5));
        p.drawLine(px, 1, px, h - 2);
    }

    p.setPen(QColor(42, 45, 56));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void PrecisionAudioZoomWidget::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    const Qt::KeyboardModifiers mods = event->modifiers();

    // Middle-click inside a syllable/word cell auditions that single unit; elsewhere pans view
    if (event->button() == Qt::MiddleButton) {
        if (m_showDividers && pos.y() <= kSylHeaderH) {
            const int u = unitIndexAtX(pos.x());
            if (u >= 0) {
                emit unitAuditionRequested(u);
                event->accept();
                return;
            }
        }
        m_dragTarget = DragTarget::PanView;
        m_panOriginX = pos.x();
        m_panOriginStartMs = m_viewStartMs;
        m_panOriginEndMs = m_viewEndMs;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }

    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    // Alt+Click: inline split at clicked time in Word/Syllable mode
    if ((mods & Qt::AltModifier) != 0 && m_showDividers && m_hasSession) {
        emit inlineSplitAtTimeRequested(xToMs(pos.x()));
        event->accept();
        return;
    }

    // Check sub-line dividers first (with Ctrl+Click = inline merge!)
    const int divIdx = hitTestDivider(pos);
    if (divIdx >= 0) {
        if ((mods & Qt::ControlModifier) != 0) {
            emit inlineMergeDividerRequested(divIdx);
            event->accept();
            return;
        }
        m_dragTarget = DragTarget::SubDivider;
        m_dragDivIdx = divIdx;
        m_dragRipple = (mods & Qt::ShiftModifier) != 0;
        m_dragPreviewMs = m_tapTimesMs[static_cast<size_t>(divIdx)];
        setCursor(Qt::SizeHorCursor);
        update();
        event->accept();
        return;
    }

    // Check Green Start / Red End handles
    if (m_hasLine) {
        const int sx = msToX(m_lineStartMs);
        const int ex = msToX(m_lineEndMs);
        if (std::abs(pos.x() - sx) <= 8) {
            m_dragTarget = DragTarget::LineStart;
            m_dragPreviewMs = m_lineStartMs;
            setCursor(Qt::SizeHorCursor);
            update();
            event->accept();
            return;
        }
        if (std::abs(pos.x() - ex) <= 8) {
            m_dragTarget = DragTarget::LineEnd;
            m_dragPreviewMs = m_lineEndMs;
            setCursor(Qt::SizeHorCursor);
            update();
            event->accept();
            return;
        }
    }

    // Otherwise click seeks playhead directly
    const int64_t seekMs = xToMs(pos.x());
    m_playheadMs = seekMs;
    emit seekRequested(seekMs);
    update();
    event->accept();
}

void PrecisionAudioZoomWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    if (m_dragTarget == DragTarget::PanView) {
        const int64_t span = std::max<int64_t>(100, m_panOriginEndMs - m_panOriginStartMs);
        const double deltaMs = -static_cast<double>(pos.x() - m_panOriginX) * static_cast<double>(span) /
                               static_cast<double>(std::max(1, width() - 2));
        const int64_t desiredStart = m_panOriginStartMs + static_cast<int64_t>(std::llround(deltaMs));
        clampViewWindow(desiredStart, span);
        update();
        event->accept();
        return;
    }
    if (m_dragTarget == DragTarget::SubDivider && m_dragDivIdx >= 0) {
        m_dragPreviewMs = xToMs(pos.x());
        emit boundaryDragged(m_dragDivIdx, m_dragPreviewMs, m_dragRipple, false);
        update();
        event->accept();
        return;
    }
    if (m_dragTarget == DragTarget::LineStart) {
        const int64_t snapped = snapToNearestKeyframe(xToMs(pos.x()));
        m_dragPreviewMs = std::clamp<int64_t>(snapped, 0, std::max<int64_t>(0, m_lineEndMs - 20));
        emit lineBoundsDragged(m_dragPreviewMs, m_lineEndMs, false);
        update();
        event->accept();
        return;
    }
    if (m_dragTarget == DragTarget::LineEnd) {
        const int64_t snapped = snapToNearestKeyframe(xToMs(pos.x()));
        m_dragPreviewMs = std::max<int64_t>(m_lineStartMs + 20, snapped);
        emit lineBoundsDragged(m_lineStartMs, m_dragPreviewMs, false);
        update();
        event->accept();
        return;
    }

    const int hit = hitTestDivider(pos);
    const bool overEdge = m_hasLine && (std::abs(pos.x() - msToX(m_lineStartMs)) <= 8 ||
                                        std::abs(pos.x() - msToX(m_lineEndMs)) <= 8);
    if (hit != m_hoverDivIdx) {
        m_hoverDivIdx = hit;
        update();
    }
    setCursor((hit >= 0 || overEdge) ? Qt::SizeHorCursor : Qt::PointingHandCursor);
}

void PrecisionAudioZoomWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragTarget == DragTarget::PanView && event->button() == Qt::MiddleButton) {
        m_dragTarget = DragTarget::None;
        setCursor(Qt::ArrowCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_dragTarget != DragTarget::None) {
        const DragTarget target = m_dragTarget;
        const int idx = m_dragDivIdx;
        const bool ripple = m_dragRipple;
        const int64_t finalMs = m_dragPreviewMs;
        m_dragTarget = DragTarget::None;
        m_dragDivIdx = -1;
        m_dragRipple = false;
        setCursor(Qt::ArrowCursor);

        if (target == DragTarget::SubDivider && idx >= 0) {
            m_suppressReframe = true;
            emit boundaryDragged(idx, finalMs, ripple, true);
            m_suppressReframe = false;
        } else if (target == DragTarget::LineStart) {
            m_lineStartMs = finalMs;
            m_lastFramedLineStartMs = m_lineStartMs;
            m_lastFramedLineEndMs = m_lineEndMs;
            m_suppressReframe = true;
            emit lineBoundsDragged(m_lineStartMs, m_lineEndMs, true);
            m_suppressReframe = false;
        } else if (target == DragTarget::LineEnd) {
            m_lineEndMs = finalMs;
            m_lastFramedLineStartMs = m_lineStartMs;
            m_lastFramedLineEndMs = m_lineEndMs;
            m_suppressReframe = true;
            emit lineBoundsDragged(m_lineStartMs, m_lineEndMs, true);
            m_suppressReframe = false;
        }
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void PrecisionAudioZoomWidget::wheelEvent(QWheelEvent* event) {
    const int delta = (event->angleDelta().y() != 0) ? event->angleDelta().y() : event->angleDelta().x();
    if (delta == 0) {
        QWidget::wheelEvent(event);
        return;
    }
    const int64_t span = std::max<int64_t>(200, m_viewEndMs - m_viewStartMs);
    if ((event->modifiers() & Qt::AltModifier) != 0) {
        // Cursor-anchored horizontal zoom
        const int mouseX = static_cast<int>(event->position().x());
        const double frac = std::clamp(static_cast<double>(mouseX - 1) / static_cast<double>(std::max(1, width() - 2)), 0.0, 1.0);
        const int64_t anchorMs = m_viewStartMs + static_cast<int64_t>(std::llround(frac * static_cast<double>(span)));
        const double factor = (delta > 0) ? 0.80 : 1.25;
        const int64_t nextSpan = std::clamp<int64_t>(static_cast<int64_t>(std::llround(static_cast<double>(span) * factor)), 250, 60000);
        const int64_t desiredStart = anchorMs - static_cast<int64_t>(std::llround(frac * static_cast<double>(nextSpan)));
        clampViewWindow(desiredStart, nextSpan);
    } else {
        // Smooth horizontal pan (clamped to audio/timeline bounds)
        const int64_t stepMs = std::max<int64_t>(40, span / 8);
        const int64_t shift = (delta > 0) ? -stepMs : stepMs;
        clampViewWindow(m_viewStartMs + shift, span);
    }
    update();
    event->accept();
}

void PrecisionAudioZoomWidget::leaveEvent(QEvent* event) {
    if (m_hoverDivIdx >= 0) {
        m_hoverDivIdx = -1;
        setCursor(Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------- AudioSyncWorkbenchPanel ----------------

AudioSyncWorkbenchPanel::AudioSyncWorkbenchPanel(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    // ===== TOP HALF: SHARED PRECISION AUDIO FOCUS STAGE =====
    m_zoomedAudio = new PrecisionAudioZoomWidget(this);
    root->addWidget(m_zoomedAudio);

    // Quick Bounded Audition & Audio Monitoring Transport Bar
    auto* transportRow = new QHBoxLayout();
    transportRow->setSpacing(3);

    auto makeCompactBtn = [this](const QString& text, const QString& tip, bool checkable = false) {
        auto* b = new QPushButton(text, this);
        b->setProperty("compact", true);
        b->setCheckable(checkable);
        b->setToolTip(tip);
        return b;
    };

    auto* preBtn = makeCompactBtn(QStringLiteral("Pre"), QStringLiteral("Audition 500ms before line start (bounded, instant RAM PCM)"));
    auto* headBtn = makeCompactBtn(QStringLiteral("Head"), QStringLiteral("Audition first 500ms of active line"));
    auto* playBtn = makeCompactBtn(QStringLiteral("Play"), QStringLiteral("Audition active line"));
    m_loopBtn = makeCompactBtn(QStringLiteral("Loop"), QStringLiteral("Loop active line range while adjusting boundaries"), true);
    auto* tailBtn = makeCompactBtn(QStringLiteral("Tail"), QStringLiteral("Audition last 500ms of active line"));
    auto* postBtn = makeCompactBtn(QStringLiteral("Post"), QStringLiteral("Audition 500ms after line end"));

    m_speedCombo = new QComboBox(this);
    installWheelScrollGuard(m_speedCombo);
    m_speedCombo->addItem(QStringLiteral("1.0x"), 1.0);
    m_speedCombo->addItem(QStringLiteral("0.75x"), 0.75);
    m_speedCombo->addItem(QStringLiteral("0.5x"), 0.5);
    m_speedCombo->setFixedWidth(56);
    m_speedCombo->setToolTip(QStringLiteral("Playback speed for slow-motion vocal tapping & precision sync"));

    m_vocalEqBtn = makeCompactBtn(QStringLiteral("Vocal EQ"), QStringLiteral("Monitoring-only vocal band-pass filter (280Hz-3.6kHz) to cut through loud BGM"), true);
    m_specModeBtn = makeCompactBtn(QStringLiteral("Hybrid"), QStringLiteral("Cycle Audio Stage display: Hybrid Overlay / Waveform / Vocal Spectrogram"));

    m_gainSpin = new ScrubDoubleSpinBox(this);
    m_gainSpin->setRange(0.25, 4.0);
    m_gainSpin->setSingleStep(0.25);
    m_gainSpin->setDecimals(1);
    m_gainSpin->setValue(1.0);
    m_gainSpin->setSuffix(QStringLiteral("x"));
    m_gainSpin->setFixedWidth(52);
    m_gainSpin->setToolTip(QStringLiteral("Visual waveform vertical gain"));

    auto* frameBtn = makeCompactBtn(QStringLiteral("Frame"), QStringLiteral("Zoom main Sequence Timeline around active line"));

    transportRow->addWidget(preBtn);
    transportRow->addWidget(headBtn);
    transportRow->addWidget(playBtn);
    transportRow->addWidget(m_loopBtn);
    transportRow->addWidget(tailBtn);
    transportRow->addWidget(postBtn);
    transportRow->addStretch();
    transportRow->addWidget(m_speedCombo);
    transportRow->addWidget(m_vocalEqBtn);
    transportRow->addWidget(m_specModeBtn);
    transportRow->addWidget(m_gainSpin);
    transportRow->addWidget(frameBtn);
    root->addLayout(transportRow);

    // Compact live spectrogram LUT control row (zero-FFT-cost dynamic colormap/gain/floor)
    auto* specRow = new QHBoxLayout();
    specRow->setSpacing(6);

    auto* specMapLbl = new QLabel(QStringLiteral("Spec:"), this);
    specMapLbl->setObjectName(QStringLiteral("subtleLabel"));
    m_specColormapCombo = new QComboBox(this);
    installWheelScrollGuard(m_specColormapCombo);
    m_specColormapCombo->addItem(QStringLiteral("Aegisub Blue"), static_cast<int>(SpectrogramColormap::AegisubBlue));
    m_specColormapCombo->addItem(QStringLiteral("Inferno"), static_cast<int>(SpectrogramColormap::Inferno));
    m_specColormapCombo->addItem(QStringLiteral("Magma"), static_cast<int>(SpectrogramColormap::Magma));
    m_specColormapCombo->addItem(QStringLiteral("Grayscale"), static_cast<int>(SpectrogramColormap::Grayscale));
    m_specColormapCombo->setFixedWidth(104);
    m_specColormapCombo->setToolTip(QStringLiteral("Perceptually uniform spectrogram colormap (instant LUT swap, no FFT recompute)"));

    auto* gainLbl = new QLabel(QStringLiteral("Gain"), this);
    gainLbl->setObjectName(QStringLiteral("subtleLabel"));
    m_specGainSlider = new QSlider(Qt::Horizontal, this);
    m_specGainSlider->setRange(-18, 24);
    m_specGainSlider->setValue(0);
    m_specGainSlider->setFixedWidth(84);
    m_specGainSlider->setToolTip(QStringLiteral("Spectrogram brightness gain in dB (live LUT update)"));
    m_specGainValueLabel = new QLabel(QStringLiteral("0 dB"), this);
    m_specGainValueLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_specGainValueLabel->setFixedWidth(36);

    auto* floorLbl = new QLabel(QStringLiteral("Floor"), this);
    floorLbl->setObjectName(QStringLiteral("subtleLabel"));
    m_specFloorSlider = new QSlider(Qt::Horizontal, this);
    m_specFloorSlider->setRange(-90, -24);
    m_specFloorSlider->setValue(-90);
    m_specFloorSlider->setFixedWidth(84);
    m_specFloorSlider->setToolTip(QStringLiteral("Spectrogram noise floor / contrast cutoff in dB (live LUT update)"));
    m_specFloorValueLabel = new QLabel(QStringLiteral("-90 dB"), this);
    m_specFloorValueLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_specFloorValueLabel->setFixedWidth(42);

    specRow->addWidget(specMapLbl);
    specRow->addWidget(m_specColormapCombo);
    specRow->addSpacing(6);
    specRow->addWidget(gainLbl);
    specRow->addWidget(m_specGainSlider);
    specRow->addWidget(m_specGainValueLabel);
    specRow->addSpacing(6);
    specRow->addWidget(floorLbl);
    specRow->addWidget(m_specFloorSlider);
    specRow->addWidget(m_specFloorValueLabel);
    specRow->addStretch();
    root->addLayout(specRow);

    // ===== BOTTOM HALF: 2-MODE WORKBENCH TABS (ALL SCROLLABLE & COMPACT) =====
    m_tabs = new QTabWidget(this);

    // --- TAB 1: DIALOGUE SYNC ---
    auto* diagInner = new QWidget();
    auto* dLayout = new QVBoxLayout(diagInner);
    dLayout->setContentsMargins(6, 6, 6, 6);
    dLayout->setSpacing(6);

    m_diagBoundsLabel = new QLabel(QStringLiteral("Drag Green (Start) / Red (End) handles above or use 1-click sync tools."), diagInner);
    m_diagBoundsLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_diagBoundsLabel->setWordWrap(true);
    dLayout->addWidget(m_diagBoundsLabel);

    auto* kfRow = new QHBoxLayout();
    kfRow->setSpacing(4);
    auto* snapKfStartBtn = new QPushButton(QStringLiteral("Snap Start → KF"), diagInner);
    snapKfStartBtn->setProperty("compact", true);
    auto* snapKfEndBtn = new QPushButton(QStringLiteral("Snap End → KF"), diagInner);
    snapKfEndBtn->setProperty("compact", true);
    auto* leadInBtn = new QPushButton(QStringLiteral("Lead-In -80ms"), diagInner);
    leadInBtn->setProperty("compact", true);
    auto* leadOutBtn = new QPushButton(QStringLiteral("Lead-Out +120ms"), diagInner);
    leadOutBtn->setProperty("compact", true);
    kfRow->addWidget(snapKfStartBtn);
    kfRow->addWidget(snapKfEndBtn);
    kfRow->addWidget(leadInBtn);
    kfRow->addWidget(leadOutBtn);
    kfRow->addStretch();
    dLayout->addLayout(kfRow);

    auto* smartRow = new QHBoxLayout();
    smartRow->setSpacing(4);
    auto* closeGapBtn = new QPushButton(QStringLiteral("Close Gap"), diagInner);
    closeGapBtn->setProperty("compact", true);
    auto* vadSnapBtn = new QPushButton(QStringLiteral("Snap to Speech (VAD)"), diagInner);
    vadSnapBtn->setProperty("compact", true);
    vadSnapBtn->setToolTip(QStringLiteral("Auto-fit line bounds to detected vocal speech edges + default lead-in/out"));
    auto* driftBtn = new QPushButton(QStringLiteral("2-Point Drift Sync..."), diagInner);
    driftBtn->setProperty("compact", true);
    driftBtn->setToolTip(QStringLiteral("Align constant offset + linear framerate/CD-vs-MV drift across lines with 1 atomic undo"));
    auto* commitNextBtn = new QPushButton(QStringLiteral("Commit & Next"), diagInner);
    commitNextBtn->setProperty("compact", true);
    smartRow->addWidget(closeGapBtn);
    smartRow->addWidget(vadSnapBtn);
    smartRow->addWidget(driftBtn);
    smartRow->addStretch();
    smartRow->addWidget(commitNextBtn);
    dLayout->addLayout(smartRow);
    dLayout->addStretch();

    // --- TAB 2: UNIFIED TIMED UNIT SYNC (Words | Syllables) ---
    auto* unitInner = new QWidget();
    auto* uLayout = new QVBoxLayout(unitInner);
    uLayout->setContentsMargins(6, 6, 6, 6);
    uLayout->setSpacing(5);

    auto* uRow1 = new QHBoxLayout();
    uRow1->setSpacing(4);

    m_unitModeGroup = new QButtonGroup(this);
    m_unitModeGroup->setExclusive(true);
    m_wordsModeBtn = new QPushButton(QStringLiteral("Words"), unitInner);
    m_wordsModeBtn->setCheckable(true);
    m_wordsModeBtn->setProperty("compact", true);
    m_wordsModeBtn->setToolTip(QStringLiteral("Word-by-word sync mode (YouTube / Reels / Podcast captions)"));
    m_syllablesModeBtn = new QPushButton(QStringLiteral("Syllables"), unitInner);
    m_syllablesModeBtn->setCheckable(true);
    m_syllablesModeBtn->setChecked(true);
    m_syllablesModeBtn->setProperty("compact", true);
    m_syllablesModeBtn->setToolTip(QStringLiteral("Syllable / Karaoke sync mode (MV / OP-ED / Furigana)"));
    m_unitModeGroup->addButton(m_wordsModeBtn);
    m_unitModeGroup->addButton(m_syllablesModeBtn);

    m_tapModeBtn = new QPushButton(QStringLiteral("Tap Mode"), unitInner);
    m_tapModeBtn->setObjectName(QStringLiteral("karaokeToggleBtn"));
    m_tapModeBtn->setCheckable(true);
    m_tapModeBtn->setProperty("compact", true);

    m_inputModeCombo = new QComboBox(unitInner);
    installWheelScrollGuard(m_inputModeCombo);
    m_inputModeCombo->addItems({QStringLiteral("Tap"), QStringLiteral("Hold-to-Sing"), QStringLiteral("Punch-In")});
    m_inputModeCombo->setToolTip(QStringLiteral(
        "Tap: press [T] per word/syllable\n"
        "Hold-to-Sing: hold [T] during vocal, release inserts automatic silent {\\k} rest\n"
        "Punch-In: re-tap a single unit locally without erasing later taps"
    ));

    m_tagCombo = new QComboBox(unitInner);
    installWheelScrollGuard(m_tagCombo);
    m_tagCombo->addItems({QStringLiteral("\\kf Sweep"), QStringLiteral("\\k Instant"), QStringLiteral("\\ko Outline")});

    m_anchorBtn = new QPushButton(QStringLiteral("Anchor"), unitInner);
    m_anchorBtn->setCheckable(true);
    m_anchorBtn->setChecked(true);
    m_anchorBtn->setProperty("compact", true);

    m_offsetSpin = new ScrubSpinBox(unitInner);
    m_offsetSpin->setRange(-250, 100);
    m_offsetSpin->setSingleStep(10);
    m_offsetSpin->setValue(-80);
    m_offsetSpin->setSuffix(QStringLiteral(" ms"));
    m_offsetSpin->setFixedWidth(64);
    m_offsetSpin->setToolTip(QStringLiteral("Tap reaction latency compensation"));

    m_statusLabel = new QLabel(QStringLiteral("Standby"), unitInner);
    m_statusLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    uRow1->addWidget(m_wordsModeBtn);
    uRow1->addWidget(m_syllablesModeBtn);
    uRow1->addWidget(m_tapModeBtn);
    uRow1->addWidget(m_inputModeCombo);
    uRow1->addWidget(m_tagCombo);
    uRow1->addWidget(m_anchorBtn);
    uRow1->addWidget(m_offsetSpin);
    uRow1->addStretch();
    uRow1->addWidget(m_statusLabel);
    uLayout->addLayout(uRow1);

    m_unitStrip = new AudioUnitStripWidget(unitInner);
    uLayout->addWidget(m_unitStrip);

    auto* splitRow = new QHBoxLayout();
    splitRow->setSpacing(4);
    m_splitEdit = new QLineEdit(unitInner);
    m_splitEdit->setPlaceholderText(QStringLiteral("Breaks '|' or furigana '漢字|かんじ' (Enter to apply)"));
    auto* applySplitBtn = new QPushButton(QStringLiteral("Apply"), unitInner);
    applySplitBtn->setProperty("compact", true);
    auto* autoSplitBtn = new QPushButton(QStringLiteral("Auto Split"), unitInner);
    autoSplitBtn->setProperty("compact", true);
    autoSplitBtn->setToolTip(QStringLiteral("Split active line into words (Words mode) or syllables (Syllables mode)"));
    auto* batchSplitBtn = new QPushButton(QStringLiteral("Batch Selected"), unitInner);
    batchSplitBtn->setProperty("compact", true);
    batchSplitBtn->setToolTip(QStringLiteral("Prepare word/syllable splits across selected lines (skips already-timed lines)"));
    auto* onsetBtn = new QPushButton(QStringLiteral("Onset Pre-Split"), unitInner);
    onsetBtn->setProperty("compact", true);
    onsetBtn->setToolTip(QStringLiteral("Place initial unit dividers at detected vocal onsets (non-destructive, 1 undo)"));
    splitRow->addWidget(m_splitEdit, 1);
    splitRow->addWidget(applySplitBtn);
    splitRow->addWidget(autoSplitBtn);
    splitRow->addWidget(batchSplitBtn);
    splitRow->addWidget(onsetBtn);
    uLayout->addLayout(splitRow);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(4);
    auto* tapBtn = new QPushButton(QStringLiteral("Tap [T]"), unitInner);
    tapBtn->setProperty("compact", true);
    auto* undoBtn = new QPushButton(QStringLiteral("Undo"), unitInner);
    undoBtn->setProperty("compact", true);
    auto* earlyBtn = new QPushButton(QStringLiteral("-20ms"), unitInner);
    earlyBtn->setProperty("compact", true);
    auto* lateBtn = new QPushButton(QStringLiteral("+20ms"), unitInner);
    lateBtn->setProperty("compact", true);
    auto* chorusBtn = new QPushButton(QStringLiteral("Clone Chorus..."), unitInner);
    chorusBtn->setProperty("compact", true);
    chorusBtn->setToolTip(QStringLiteral("Find repeating chorus/verse lines and clone this line's \\k rhythm with preview checklist"));
    auto* kanjiBtn = new QPushButton(QStringLiteral("Kanji Timer..."), unitInner);
    kanjiBtn->setProperty("compact", true);
    auto* clearBtn = new QPushButton(QStringLiteral("Clear"), unitInner);
    clearBtn->setProperty("compact", true);
    auto* stripBtn = new QPushButton(QStringLiteral("Strip \\k"), unitInner);
    stripBtn->setProperty("compact", true);
    auto* finalizeBtn = new QPushButton(QStringLiteral("Finish [Shift+T]"), unitInner);
    finalizeBtn->setProperty("compact", true);

    actRow->addWidget(tapBtn);
    actRow->addWidget(undoBtn);
    actRow->addWidget(earlyBtn);
    actRow->addWidget(lateBtn);
    actRow->addWidget(chorusBtn);
    actRow->addWidget(kanjiBtn);
    actRow->addStretch();
    actRow->addWidget(clearBtn);
    actRow->addWidget(stripBtn);
    actRow->addWidget(finalizeBtn);
    uLayout->addLayout(actRow);

    auto* fxJumpRow = new QHBoxLayout();
    fxJumpRow->setSpacing(4);
    auto* karaTplBtn = new QPushButton(QStringLiteral("Kara-Templater"), unitInner);
    karaTplBtn->setProperty("compact", true);
    karaTplBtn->setToolTip(QStringLiteral("Run built-in Kara-Templater on timed karaoke lines"));
    auto* openLuaFxBtn = new QPushButton(QStringLiteral("Open Lua & FX Workspace →"), unitInner);
    openLuaFxBtn->setProperty("compact", true);
    openLuaFxBtn->setToolTip(QStringLiteral("Switch to the dedicated Lua & FX workspace to apply visual recipes and Lua effects"));
    fxJumpRow->addWidget(karaTplBtn);
    fxJumpRow->addStretch();
    fxJumpRow->addWidget(openLuaFxBtn);
    uLayout->addLayout(fxJumpRow);
    uLayout->addStretch();

    m_tabs->addTab(wrapInScrollArea(diagInner, m_tabs), QStringLiteral("Dialogue Sync"));
    m_tabs->addTab(wrapInScrollArea(unitInner, m_tabs), QStringLiteral("Timed Unit Sync"));
    root->addWidget(m_tabs, 1);

    // ===== SIGNAL WIRING =====
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int idx) {
        const AudioSyncMode mode = (idx == 0)
                                       ? AudioSyncMode::Dialogue
                                       : (m_wordUnitMode ? AudioSyncMode::WordSync : AudioSyncMode::SyllableKaraoke);
        if (m_zoomedAudio) {
            m_zoomedAudio->setShowSubLineDividers(mode != AudioSyncMode::Dialogue);
        }
        emit modeChanged(mode);
    });

    connect(m_wordsModeBtn, &QPushButton::clicked, this, [this]() {
        if (!m_wordUnitMode) {
            m_wordUnitMode = true;
            if (m_tabs && m_tabs->currentIndex() == 1) {
                emit modeChanged(AudioSyncMode::WordSync);
            }
        }
    });
    connect(m_syllablesModeBtn, &QPushButton::clicked, this, [this]() {
        if (m_wordUnitMode) {
            m_wordUnitMode = false;
            if (m_tabs && m_tabs->currentIndex() == 1) {
                emit modeChanged(AudioSyncMode::SyllableKaraoke);
            }
        }
    });

    connect(m_zoomedAudio, &PrecisionAudioZoomWidget::seekRequested, this, &AudioSyncWorkbenchPanel::seekRequested);
    connect(m_zoomedAudio, &PrecisionAudioZoomWidget::lineBoundsDragged, this, &AudioSyncWorkbenchPanel::lineBoundsDragged);
    connect(m_zoomedAudio, &PrecisionAudioZoomWidget::boundaryDragged, this, &AudioSyncWorkbenchPanel::boundaryDragged);
    connect(m_zoomedAudio, &PrecisionAudioZoomWidget::inlineSplitAtTimeRequested, this, &AudioSyncWorkbenchPanel::inlineSplitAtTimeRequested);
    connect(m_zoomedAudio, &PrecisionAudioZoomWidget::inlineMergeDividerRequested, this, &AudioSyncWorkbenchPanel::inlineMergeDividerRequested);
    connect(m_zoomedAudio, &PrecisionAudioZoomWidget::unitAuditionRequested, this, &AudioSyncWorkbenchPanel::unitAuditionRequested);

    connect(preBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::auditionPreRollRequested);
    connect(headBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::auditionHeadRequested);
    connect(playBtn, &QPushButton::clicked, this, [this]() { emit auditionLineRequested(m_loopBtn && m_loopBtn->isChecked()); });
    connect(tailBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::auditionTailRequested);
    connect(postBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::auditionPostRollRequested);
    connect(m_speedCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx >= 0) {
            emit playbackSpeedRequested(m_speedCombo->itemData(idx).toDouble());
        }
    });
    connect(m_vocalEqBtn, &QPushButton::toggled, this, &AudioSyncWorkbenchPanel::vocalFocusToggled);
    connect(m_specModeBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::cycleAudioDisplayMode);
    connect(m_gainSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double g) {
        if (m_zoomedAudio) m_zoomedAudio->setVerticalGain(g);
    });
    connect(m_specColormapCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0) return;
        const auto map = static_cast<SpectrogramColormap>(m_specColormapCombo->itemData(idx).toInt());
        if (m_zoomedAudio) m_zoomedAudio->setSpectrogramColormap(map);
        emit spectrogramColormapChanged(map);
    });
    connect(m_specGainSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_specGainValueLabel) {
            m_specGainValueLabel->setText(QStringLiteral("%1%2 dB").arg(val > 0 ? QStringLiteral("+") : QString()).arg(val));
        }
        const double db = static_cast<double>(val);
        if (m_zoomedAudio) m_zoomedAudio->setSpectrogramGainDb(db);
        emit spectrogramGainDbChanged(db);
    });
    connect(m_specFloorSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_specFloorValueLabel) {
            m_specFloorValueLabel->setText(QStringLiteral("%1 dB").arg(val));
        }
        const double db = static_cast<double>(val);
        if (m_zoomedAudio) m_zoomedAudio->setSpectrogramFloorDb(db);
        emit spectrogramFloorDbChanged(db);
    });
    connect(frameBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::frameLyricOnTimelineRequested);

    // Dialogue Sync wiring
    connect(snapKfStartBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::snapStartToKeyframeRequested);
    connect(snapKfEndBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::snapEndToKeyframeRequested);
    connect(leadInBtn, &QPushButton::clicked, this, [this]() { emit applyLeadInRequested(80); });
    connect(leadOutBtn, &QPushButton::clicked, this, [this]() { emit applyLeadOutRequested(120); });
    connect(closeGapBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::closeAdjacentGapRequested);
    connect(vadSnapBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::snapLineToSpeechRequested);
    connect(driftBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::linearDriftSyncRequested);
    connect(commitNextBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::commitAndNextLineRequested);

    // Unified Timed Unit Sync wiring
    connect(m_tapModeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_active = checked;
        emit tapModeToggled(checked);
    });
    connect(m_inputModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        emit inputModeChanged(static_cast<KaraokeInputMode>(std::clamp(idx, 0, 2)));
    });
    connect(m_tagCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        emit tagTypeChanged(selectedTagType());
    });
    connect(m_anchorBtn, &QPushButton::toggled, this, &AudioSyncWorkbenchPanel::anchorStartToggled);
    connect(m_unitStrip, &AudioUnitStripWidget::unitClicked, this, &AudioSyncWorkbenchPanel::syllableChipClicked);
    connect(m_unitStrip, &AudioUnitStripWidget::unitAuditionRequested, this, &AudioSyncWorkbenchPanel::unitAuditionRequested);
    connect(m_unitStrip, &AudioUnitStripWidget::unitSplitRequested, this, &AudioSyncWorkbenchPanel::unitSplitRequested);
    connect(m_unitStrip, &AudioUnitStripWidget::unitMergeWithNextRequested, this, &AudioSyncWorkbenchPanel::unitMergeWithNextRequested);
    connect(applySplitBtn, &QPushButton::clicked, this, [this]() { emit customSplitApplied(m_splitEdit->text()); });
    connect(m_splitEdit, &QLineEdit::returnPressed, this, [this]() { emit customSplitApplied(m_splitEdit->text()); });
    connect(autoSplitBtn, &QPushButton::clicked, this, [this]() {
        if (m_wordUnitMode) {
            emit autoWordSplitRequested(false);
        } else {
            emit autoSyllabifyRequested(false);
        }
    });
    connect(batchSplitBtn, &QPushButton::clicked, this, [this]() {
        if (m_wordUnitMode) {
            emit autoWordSplitRequested(true);
        } else {
            emit autoSyllabifyRequested(true);
        }
    });
    connect(onsetBtn, &QPushButton::clicked, this, [this]() { emit smartOnsetPreSplitRequested(false); });
    connect(tapBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::tapRequested);
    connect(undoBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::undoTapRequested);
    connect(earlyBtn, &QPushButton::clicked, this, [this]() { emit shiftTimingRequested(-20); });
    connect(lateBtn, &QPushButton::clicked, this, [this]() { emit shiftTimingRequested(20); });
    connect(chorusBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::chorusRhythmCloneRequested);
    connect(kanjiBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::kanjiTimerRequested);
    connect(clearBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::clearTapsRequested);
    connect(stripBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::stripTagsRequested);
    connect(finalizeBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::finalizeRequested);
    connect(karaTplBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::runKaraTemplaterRequested);
    connect(openLuaFxBtn, &QPushButton::clicked, this, &AudioSyncWorkbenchPanel::openLuaFxWorkspaceRequested);

    // Default to Timed Unit Sync (Syllables)
    m_tabs->setCurrentIndex(1);
}

void AudioSyncWorkbenchPanel::cycleAudioDisplayMode() {
    if (!m_zoomedAudio) return;
    AudioZoomDisplayMode next = AudioZoomDisplayMode::Waveform;
    QString label = QStringLiteral("Wave");
    if (m_zoomedAudio->displayMode() == AudioZoomDisplayMode::Waveform) {
        next = AudioZoomDisplayMode::Spectrogram;
        label = QStringLiteral("Spec");
    } else if (m_zoomedAudio->displayMode() == AudioZoomDisplayMode::Spectrogram) {
        next = AudioZoomDisplayMode::HybridOverlay;
        label = QStringLiteral("Hybrid");
    }
    m_zoomedAudio->setDisplayMode(next);
    if (m_specModeBtn) {
        m_specModeBtn->setText(label);
    }
}

void AudioSyncWorkbenchPanel::setActiveMode(AudioSyncMode mode) {
    const AudioSyncMode prev = activeMode();
    if (mode == AudioSyncMode::Dialogue) {
        if (m_tabs) {
            const QSignalBlocker bt(m_tabs);
            m_tabs->setCurrentIndex(0);
        }
    } else {
        m_wordUnitMode = (mode == AudioSyncMode::WordSync);
        if (m_unitModeGroup) {
            const QSignalBlocker bg(m_unitModeGroup);
            if (m_wordsModeBtn) m_wordsModeBtn->setChecked(m_wordUnitMode);
            if (m_syllablesModeBtn) m_syllablesModeBtn->setChecked(!m_wordUnitMode);
        }
        if (m_tabs) {
            const QSignalBlocker bt(m_tabs);
            m_tabs->setCurrentIndex(1);
        }
    }
    if (m_zoomedAudio) {
        m_zoomedAudio->setShowSubLineDividers(mode != AudioSyncMode::Dialogue);
    }
    if (prev != mode) {
        emit modeChanged(mode);
    }
}

AudioSyncMode AudioSyncWorkbenchPanel::activeMode() const noexcept {
    if (!m_tabs || m_tabs->currentIndex() == 0) {
        return AudioSyncMode::Dialogue;
    }
    return m_wordUnitMode ? AudioSyncMode::WordSync : AudioSyncMode::SyllableKaraoke;
}

void AudioSyncWorkbenchPanel::setTapModeActive(bool active) {
    m_active = active;
    if (m_tapModeBtn) {
        const QSignalBlocker b(m_tapModeBtn);
        m_tapModeBtn->setChecked(active);
    }
    if (!active && m_statusLabel) {
        m_statusLabel->setText(QStringLiteral("Standby"));
    }
}

void AudioSyncWorkbenchPanel::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setAudioAnalysis(std::move(data));
    }
}

void AudioSyncWorkbenchPanel::setKeyframesMs(const std::vector<int64_t>& keyframesMs) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setKeyframesMs(keyframesMs);
    }
}

void AudioSyncWorkbenchPanel::setSpeechRegions(const std::vector<core::SpeechRegion>& regions) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setSpeechRegions(regions);
    }
}

void AudioSyncWorkbenchPanel::setOnsetTimesMs(const std::vector<int64_t>& onsetsMs) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setOnsetTimesMs(onsetsMs);
    }
}

void AudioSyncWorkbenchPanel::setPlayheadMs(int64_t ms) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setPlayheadMs(ms);
    }
}

void AudioSyncWorkbenchPanel::setActiveLineInfo(
    int64_t startMs,
    int64_t endMs,
    int64_t prevEndMs,
    int64_t nextStartMs
) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setActiveLineBounds(startMs, endMs, prevEndMs, nextStartMs);
    }
    if (m_diagBoundsLabel) {
        if (endMs > startMs) {
            m_diagBoundsLabel->setText(
                QStringLiteral("Active Line: %1 → %2  (%3 ms)")
                    .arg(QString::fromStdString(core::AssTime(startMs).toString()))
                    .arg(QString::fromStdString(core::AssTime(endMs).toString()))
                    .arg(endMs - startMs)
            );
        } else {
            m_diagBoundsLabel->setText(QStringLiteral("Select a subtitle line to sync against audio."));
        }
    }
}

void AudioSyncWorkbenchPanel::updateActiveLineBoundsPreview(int64_t startMs, int64_t endMs) {
    if (m_zoomedAudio) {
        m_zoomedAudio->updateLineBoundsQuiet(startMs, endMs);
    }
    if (m_diagBoundsLabel && endMs > startMs) {
        m_diagBoundsLabel->setText(
            QStringLiteral("Active Line: %1 → %2  (%3 ms)")
                .arg(QString::fromStdString(core::AssTime(startMs).toString()))
                .arg(QString::fromStdString(core::AssTime(endMs).toString()))
                .arg(endMs - startMs)
        );
    }
}

void AudioSyncWorkbenchPanel::updateFromSession(
    const core::KaraokeTapSession& session,
    int64_t lineStartMs,
    int64_t lineEndMs
) {
    if (!session.isActive()) {
        if (m_unitStrip) m_unitStrip->clearSession();
        if (m_zoomedAudio) m_zoomedAudio->clearSession();
        if (m_splitEdit && !m_splitEdit->hasFocus()) m_splitEdit->clear();
        if (m_statusLabel) m_statusLabel->setText(m_active ? QStringLiteral("Select line") : QStringLiteral("Standby"));
        return;
    }

    if (m_unitStrip) m_unitStrip->updateFromSession(session);
    if (m_zoomedAudio) m_zoomedAudio->updateFromSession(session, lineStartMs, lineEndMs);

    if (m_splitEdit && !m_splitEdit->hasFocus()) {
        const QSignalBlocker b(m_splitEdit);
        m_splitEdit->setText(QString::fromStdString(core::formatPipeSyllables(session.syllables())));
    }

    if (m_statusLabel) {
        const size_t timed = (session.tapCount() > 0) ? (session.tapCount() - 1) : 0;
        if (session.isComplete()) {
            m_statusLabel->setText(QStringLiteral("Done (%1)").arg(session.syllableCount()));
        } else {
            m_statusLabel->setText(QStringLiteral("%1/%2 timed").arg(timed).arg(session.syllableCount()));
        }
    }
}

core::KaraokeTagType AudioSyncWorkbenchPanel::selectedTagType() const {
    if (!m_tagCombo) return core::KaraokeTagType::Kf;
    switch (m_tagCombo->currentIndex()) {
        case 1: return core::KaraokeTagType::K;
        case 2: return core::KaraokeTagType::Ko;
        default: return core::KaraokeTagType::Kf;
    }
}

void AudioSyncWorkbenchPanel::setSelectedTagType(core::KaraokeTagType type) {
    if (!m_tagCombo) return;
    const QSignalBlocker b(m_tagCombo);
    if (type == core::KaraokeTagType::K) m_tagCombo->setCurrentIndex(1);
    else if (type == core::KaraokeTagType::Ko) m_tagCombo->setCurrentIndex(2);
    else m_tagCombo->setCurrentIndex(0);
}

KaraokeInputMode AudioSyncWorkbenchPanel::inputMode() const noexcept {
    if (!m_inputModeCombo) return KaraokeInputMode::Tap;
    return static_cast<KaraokeInputMode>(std::clamp(m_inputModeCombo->currentIndex(), 0, 2));
}

void AudioSyncWorkbenchPanel::setInputMode(KaraokeInputMode mode) {
    if (m_inputModeCombo) {
        const QSignalBlocker b(m_inputModeCombo);
        m_inputModeCombo->setCurrentIndex(static_cast<int>(mode));
    }
}

bool AudioSyncWorkbenchPanel::isAnchorStartEnabled() const noexcept {
    return m_anchorBtn && m_anchorBtn->isChecked();
}

void AudioSyncWorkbenchPanel::setAnchorStartEnabled(bool enabled) {
    if (m_anchorBtn) {
        const QSignalBlocker b(m_anchorBtn);
        m_anchorBtn->setChecked(enabled);
    }
}

int AudioSyncWorkbenchPanel::latencyOffsetMs() const noexcept {
    return m_offsetSpin ? m_offsetSpin->value() : -80;
}

void AudioSyncWorkbenchPanel::setLatencyOffsetMs(int offsetMs) {
    if (m_offsetSpin) {
        const QSignalBlocker b(m_offsetSpin);
        m_offsetSpin->setValue(offsetMs);
    }
}

bool AudioSyncWorkbenchPanel::isLoopAuditionEnabled() const noexcept {
    return m_loopBtn && m_loopBtn->isChecked();
}

bool AudioSyncWorkbenchPanel::isVocalFocusEnabled() const noexcept {
    return m_vocalEqBtn && m_vocalEqBtn->isChecked();
}

void AudioSyncWorkbenchPanel::setVocalFocusEnabled(bool enabled) {
    if (m_vocalEqBtn) {
        const QSignalBlocker b(m_vocalEqBtn);
        m_vocalEqBtn->setChecked(enabled);
    }
}

} // namespace aegicut::ui

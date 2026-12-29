#include "ui/panels/KaraokeWorkbenchPanel.hpp"

#include <QColorDialog>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

namespace {

core::AssColor toAssRgb(const QColor& c) noexcept {
    core::AssColor out;
    out.r = static_cast<uint8_t>(std::clamp(c.red(), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(c.green(), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(c.blue(), 0, 255));
    out.a = 0;
    return out;
}

} // namespace

// ---------------- KaraokeSyllableStripWidget ----------------

KaraokeSyllableStripWidget::KaraokeSyllableStripWidget(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(42);
    setMouseTracking(true);
    setToolTip(QStringLiteral("Click a syllable cell to jump & re-tap from there • Scroll wheel to pan long lines"));
}

void KaraokeSyllableStripWidget::clearSession() {
    m_chips.clear();
    m_hasSession = false;
    m_isComplete = false;
    m_scrollOffsetX = 0;
    m_totalWidth = 0;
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
            chip.timingText = QStringLiteral("SING");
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

void KaraokeSyllableStripWidget::recomputeLayout(bool centerActive) const {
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

void KaraokeSyllableStripWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    p.fillRect(rect(), QColor(15, 16, 20));
    p.setPen(QColor(38, 41, 50));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    if (!m_hasSession || m_chips.empty()) {
        p.setPen(QColor(118, 124, 140));
        p.drawText(rect().adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Select a lyric line to inspect or tap syllables."));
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

    // Thin bottom scroll indicator when syllable strip overflows horizontally
    const int maxScroll = std::max(0, m_totalWidth - width());
    if (maxScroll > 0) {
        const int barW = std::max(24, (width() * width()) / std::max(1, m_totalWidth));
        const int barX = static_cast<int>(
            std::lround(static_cast<double>(m_scrollOffsetX) / static_cast<double>(maxScroll) * static_cast<double>(width() - barW))
        );
        p.fillRect(barX, height() - 3, barW, 2, QColor(90, 98, 120));
    }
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

void KaraokeSyllableStripWidget::wheelEvent(QWheelEvent* event) {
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

void KaraokeSyllableStripWidget::leaveEvent(QEvent* event) {
    if (m_hoverChipIdx >= 0) {
        m_hoverChipIdx = -1;
        setCursor(Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------- KaraokeZoomedAudioWidget ----------------

KaraokeZoomedAudioWidget::KaraokeZoomedAudioWidget(QWidget* parent)
    : QWidget(parent) {
    setMinimumHeight(96);
    setMaximumHeight(140);
    setMouseTracking(true);
    setToolTip(QStringLiteral(
        "Auto-Zoomed Lyric Audio View\n"
        "• Drag amber vertical dividers to adjust syllable timing\n"
        "• Click waveform or syllable block to seek playhead"
    ));
}

void KaraokeZoomedAudioWidget::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    m_audio = std::move(data);
    update();
}

void KaraokeZoomedAudioWidget::setPlayheadMs(int64_t ms) {
    if (m_playheadMs != ms) {
        m_playheadMs = ms;
        update();
    }
}

void KaraokeZoomedAudioWidget::clearSession() {
    m_hasSession = false;
    m_tapTimesMs.clear();
    m_syllables.clear();
    m_hoverDivIdx = -1;
    m_dragDivIdx = -1;
    update();
}

void KaraokeZoomedAudioWidget::updateFromSession(
    const core::KaraokeTapSession& session,
    int64_t lineStartMs,
    int64_t lineEndMs
) {
    m_hasSession = session.isActive();
    m_syllables = session.syllables();
    m_tapTimesMs.clear();
    m_tapTimesMs.reserve(session.tapTimes().size());
    for (const auto& t : session.tapTimes()) {
        m_tapTimesMs.push_back(t.milliseconds());
    }

    const int64_t effStart = (lineStartMs >= 0) ? lineStartMs : session.effectiveStart().milliseconds();
    const int64_t effEnd = (lineEndMs > effStart) ? lineEndMs : std::max(effStart + 1000, session.effectiveEnd().milliseconds());
    m_lineStartMs = effStart;
    m_lineEndMs = effEnd;
    m_viewStartMs = std::max<int64_t>(0, effStart - 250);
    m_viewEndMs = effEnd + 250;
    update();
}

int KaraokeZoomedAudioWidget::msToX(int64_t ms) const noexcept {
    const int64_t span = std::max<int64_t>(100, m_viewEndMs - m_viewStartMs);
    const double frac = static_cast<double>(ms - m_viewStartMs) / static_cast<double>(span);
    return static_cast<int>(std::lround(frac * static_cast<double>(std::max(1, width() - 2)))) + 1;
}

int64_t KaraokeZoomedAudioWidget::xToMs(int x) const noexcept {
    const int64_t span = std::max<int64_t>(100, m_viewEndMs - m_viewStartMs);
    const double frac = std::clamp(static_cast<double>(x - 1) / static_cast<double>(std::max(1, width() - 2)), 0.0, 1.0);
    return std::max<int64_t>(0, m_viewStartMs + static_cast<int64_t>(std::llround(frac * static_cast<double>(span))));
}

int KaraokeZoomedAudioWidget::hitTestDivider(const QPoint& pos) const noexcept {
    if (!m_hasSession || m_tapTimesMs.empty()) {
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

void KaraokeZoomedAudioWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int w = width();
    const int h = height();

    // Background
    p.fillRect(rect(), QColor(14, 15, 19));
    p.fillRect(1, 1, w - 2, kSylHeaderH, QColor(22, 24, 31));
    p.setPen(QColor(38, 41, 50));
    p.drawLine(0, kSylHeaderH, w, kSylHeaderH);

    const QRect waveRect(1, kSylHeaderH + 1, std::max(1, w - 2), std::max(1, h - kSylHeaderH - 2));

    // Active line bounds highlight inside waveform
    if (m_hasSession) {
        const int lx1 = std::clamp(msToX(m_lineStartMs), 1, w - 1);
        const int lx2 = std::clamp(msToX(m_lineEndMs), lx1, w - 1);
        p.fillRect(lx1, waveRect.top(), lx2 - lx1, waveRect.height(), QColor(20, 24, 32));
    }

    // Zoomed PCM waveform
    if (m_audio && !m_audio->peakMax.empty()) {
        const int midY = waveRect.center().y();
        const double halfH = static_cast<double>(waveRect.height() - 8) * 0.5;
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
            float mn = 0.0f, mx = 0.0f;
            for (size_t k = idx0; k < idx1; ++k) {
                mn = std::min(mn, m_audio->peakMin[k]);
                mx = std::max(mx, m_audio->peakMax[k]);
            }
            const int yTop = midY - static_cast<int>(std::lround(static_cast<double>(mx) * halfH));
            const int yBot = midY - static_cast<int>(std::lround(static_cast<double>(mn) * halfH));
            p.drawLine(x, yTop, x, std::max(yTop + 1, yBot));
        }
        p.setPen(QColor(46, 98, 84, 140));
        p.drawLine(waveRect.left(), midY, waveRect.right(), midY);
    } else {
        p.setPen(QColor(96, 102, 118));
        p.drawText(waveRect, Qt::AlignCenter, QStringLiteral("Load Video/Audio to view zoomed syllable waveform"));
    }

    // Dedicated clean syllable cells in top header + crisp draggable dividers
    if (m_hasSession && !m_tapTimesMs.empty()) {
        QFont f = p.font();
        f.setPointSizeF(8.5);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        const QFontMetrics fm(f);

        for (size_t i = 0; i < m_syllables.size() && i < m_tapTimesMs.size(); ++i) {
            const int64_t tStart = (m_dragDivIdx == static_cast<int>(i)) ? m_dragPreviewMs : m_tapTimesMs[i];
            const int64_t tEnd = (i + 1 < m_tapTimesMs.size())
                                     ? ((m_dragDivIdx == static_cast<int>(i + 1)) ? m_dragPreviewMs : m_tapTimesMs[i + 1])
                                     : m_lineEndMs;
            const int x1 = std::clamp(msToX(tStart), 1, w - 1);
            const int x2 = std::clamp(msToX(tEnd), x1 + 2, w - 1);
            const QRect cell(x1, 1, x2 - x1, kSylHeaderH - 1);

            const bool isCurrentPlay = (m_playheadMs >= tStart && m_playheadMs < tEnd);
            p.fillRect(cell, isCurrentPlay ? QColor(255, 178, 36, 75) : ((i % 2 == 0) ? QColor(28, 34, 46) : QColor(24, 29, 39)));
            if (cell.width() >= 14) {
                const QString lbl = fm.elidedText(QString::fromStdString(m_syllables[i]).trimmed(), Qt::ElideRight, cell.width() - 4);
                p.setPen(isCurrentPlay ? QColor(255, 224, 140) : QColor(222, 226, 236));
                p.drawText(cell.adjusted(2, 0, -2, 0), Qt::AlignCenter, lbl);
            }
        }

        for (size_t i = 0; i < m_tapTimesMs.size(); ++i) {
            const bool active = (m_dragDivIdx == static_cast<int>(i) || m_hoverDivIdx == static_cast<int>(i));
            const int64_t tMs = (m_dragDivIdx == static_cast<int>(i)) ? m_dragPreviewMs : m_tapTimesMs[i];
            const int x = msToX(tMs);
            if (x <= 1 || x >= w - 1) continue;
            p.setPen(QPen(active ? QColor(255, 230, 130) : QColor(255, 178, 36, 195), active ? 2 : 1));
            p.drawLine(x, 1, x, h - 2);
        }
    }

    // Playhead hairline
    if (m_playheadMs >= m_viewStartMs && m_playheadMs <= m_viewEndMs) {
        const int px = msToX(m_playheadMs);
        p.setPen(QPen(QColor(255, 178, 36), 1.5));
        p.drawLine(px, 1, px, h - 2);
    }

    p.setPen(QColor(42, 45, 56));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void KaraokeZoomedAudioWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint pos = event->position().toPoint();
    const int divIdx = hitTestDivider(pos);
    if (divIdx >= 0) {
        m_dragDivIdx = divIdx;
        m_dragPreviewMs = m_tapTimesMs[static_cast<size_t>(divIdx)];
        setCursor(Qt::SizeHorCursor);
        update();
        event->accept();
        return;
    }
    const int64_t seekMs = xToMs(pos.x());
    m_playheadMs = seekMs;
    emit seekRequested(seekMs);
    update();
    event->accept();
}

void KaraokeZoomedAudioWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    if (m_dragDivIdx >= 0) {
        m_dragPreviewMs = xToMs(pos.x());
        emit boundaryDragged(m_dragDivIdx, m_dragPreviewMs, false);
        update();
        event->accept();
        return;
    }
    const int hit = hitTestDivider(pos);
    if (hit != m_hoverDivIdx) {
        m_hoverDivIdx = hit;
        setCursor(hit >= 0 ? Qt::SizeHorCursor : Qt::PointingHandCursor);
        update();
    }
}

void KaraokeZoomedAudioWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragDivIdx >= 0 && event->button() == Qt::LeftButton) {
        const int idx = m_dragDivIdx;
        const int64_t finalMs = m_dragPreviewMs;
        m_dragDivIdx = -1;
        setCursor(Qt::ArrowCursor);
        emit boundaryDragged(idx, finalMs, true);
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void KaraokeZoomedAudioWidget::leaveEvent(QEvent* event) {
    if (m_hoverDivIdx >= 0) {
        m_hoverDivIdx = -1;
        setCursor(Qt::ArrowCursor);
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------- KaraokeWorkbenchPanel (Rebuilt 2-Tab Karaoke Studio) ----------------

KaraokeWorkbenchPanel::KaraokeWorkbenchPanel(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    m_tabs = new QTabWidget(this);

    // ===== TAB 1: SYLLABLE TIMING STUDIO =====
    auto* timingPage = new QWidget(m_tabs);
    auto* tLayout = new QVBoxLayout(timingPage);
    tLayout->setContentsMargins(6, 6, 6, 6);
    tLayout->setSpacing(5);

    auto* row1 = new QHBoxLayout();
    row1->setSpacing(4);

    m_modeToggleBtn = new QPushButton(QStringLiteral("Tap Mode"), timingPage);
    m_modeToggleBtn->setObjectName(QStringLiteral("karaokeToggleBtn"));
    m_modeToggleBtn->setCheckable(true);
    m_modeToggleBtn->setProperty("compact", true);
    m_modeToggleBtn->setToolTip(QStringLiteral("Arm live syllable tapping with [T] (Shift+T Finish, M always drops Timeline Markers, Esc disarms)"));

    m_tagCombo = new QComboBox(timingPage);
    m_tagCombo->addItems({QStringLiteral("\\kf Sweep"), QStringLiteral("\\k Instant"), QStringLiteral("\\ko Outline")});
    installWheelScrollGuard(m_tagCombo);

    m_anchorBtn = new QPushButton(QStringLiteral("Anchor"), timingPage);
    m_anchorBtn->setCheckable(true);
    m_anchorBtn->setChecked(true);
    m_anchorBtn->setProperty("compact", true);
    m_anchorBtn->setToolTip(QStringLiteral("Anchor Syllable 1 to clip start (1st tap marks transition 1 → 2)"));

    m_offsetSpin = new ScrubSpinBox(timingPage);
    m_offsetSpin->setRange(-250, 100);
    m_offsetSpin->setSingleStep(10);
    m_offsetSpin->setValue(-80);
    m_offsetSpin->setSuffix(QStringLiteral(" ms"));
    m_offsetSpin->setFixedWidth(64);
    m_offsetSpin->setToolTip(QStringLiteral("Tap reaction latency compensation (drag to scrub)"));

    m_statusLabel = new QLabel(QStringLiteral("Standby"), timingPage);
    m_statusLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_statusLabel->setFixedWidth(84);
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    row1->addWidget(m_modeToggleBtn);
    row1->addWidget(m_tagCombo);
    row1->addWidget(m_anchorBtn);
    row1->addWidget(m_offsetSpin);
    row1->addStretch();
    row1->addWidget(m_statusLabel);

    m_zoomedAudio = new KaraokeZoomedAudioWidget(timingPage);
    m_strip = new KaraokeSyllableStripWidget(timingPage);

    auto* splitRow = new QHBoxLayout();
    splitRow->setSpacing(4);
    m_splitEdit = new QLineEdit(timingPage);
    m_splitEdit->setPlaceholderText(QStringLiteral("Edit syllable breaks with '|' e.g. Fu|ke|ba |a|o (Enter to apply)"));
    auto* applySplitBtn = new QPushButton(QStringLiteral("Apply"), timingPage);
    applySplitBtn->setProperty("compact", true);
    auto* autoSplitBtn = new QPushButton(QStringLiteral("Auto"), timingPage);
    autoSplitBtn->setProperty("compact", true);
    splitRow->addWidget(m_splitEdit, 1);
    splitRow->addWidget(applySplitBtn);
    splitRow->addWidget(autoSplitBtn);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(4);
    auto* tapBtn = new QPushButton(QStringLiteral("Tap [T]"), timingPage);
    tapBtn->setProperty("compact", true);
    tapBtn->setToolTip(QStringLiteral("Stamp next syllable beat at playhead (T)"));
    auto* undoBtn = new QPushButton(QStringLiteral("Undo"), timingPage);
    undoBtn->setProperty("compact", true);
    auto* earlyBtn = new QPushButton(QStringLiteral("-20ms"), timingPage);
    earlyBtn->setProperty("compact", true);
    auto* lateBtn = new QPushButton(QStringLiteral("+20ms"), timingPage);
    lateBtn->setProperty("compact", true);
    auto* frameBtn = new QPushButton(QStringLiteral("Frame Lyric"), timingPage);
    frameBtn->setProperty("compact", true);
    frameBtn->setToolTip(QStringLiteral("Zoom main Sequence Timeline cleanly around the active lyric line so syllable dividers are easy to drag on A1"));
    auto* clearBtn = new QPushButton(QStringLiteral("Clear"), timingPage);
    clearBtn->setProperty("compact", true);
    auto* stripBtn = new QPushButton(QStringLiteral("Strip \\k"), timingPage);
    stripBtn->setProperty("compact", true);
    auto* finalizeBtn = new QPushButton(QStringLiteral("Finish [Shift+T]"), timingPage);
    finalizeBtn->setProperty("compact", true);

    actRow->addWidget(tapBtn);
    actRow->addWidget(undoBtn);
    actRow->addWidget(earlyBtn);
    actRow->addWidget(lateBtn);
    actRow->addWidget(frameBtn);
    actRow->addStretch();
    actRow->addWidget(clearBtn);
    actRow->addWidget(stripBtn);
    actRow->addWidget(finalizeBtn);

    tLayout->addLayout(row1);
    tLayout->addWidget(m_zoomedAudio, 1);
    tLayout->addWidget(m_strip);
    tLayout->addLayout(splitRow);
    tLayout->addLayout(actRow);

    // ===== TAB 2: ANIME FANSUB OP/ED EYE-CANDY FX GENERATOR =====
    auto* fxPage = new QWidget(m_tabs);
    auto* fxRoot = new QVBoxLayout(fxPage);
    fxRoot->setContentsMargins(8, 8, 8, 8);
    fxRoot->setSpacing(6);

    auto* fxForm = new QFormLayout();
    fxForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    fxForm->setHorizontalSpacing(8);
    fxForm->setVerticalSpacing(5);

    m_fxPresetCombo = new QComboBox(fxPage);
    installWheelScrollGuard(m_fxPresetCombo);
    m_fxPresetCombo->addItem(QStringLiteral("Classic Smooth Glow (2-Layer)"), static_cast<int>(core::KaraokeFxPreset::SmoothGlowSweep));
    m_fxPresetCombo->addItem(QStringLiteral("Fansub Pop & Bounce (Per-Syllable)"), static_cast<int>(core::KaraokeFxPreset::FansubPopBounce));
    m_fxPresetCombo->addItem(QStringLiteral("Float & Drift OP/ED (Per-Syllable)"), static_cast<int>(core::KaraokeFxPreset::FloatDriftOpEd));
    m_fxPresetCombo->addItem(QStringLiteral("Neon Bloom Dual-Layer"), static_cast<int>(core::KaraokeFxPreset::NeonBloomDualLayer));
    m_fxPresetCombo->addItem(QStringLiteral("Slide Cascade (Per-Syllable)"), static_cast<int>(core::KaraokeFxPreset::SlideCascade));
    m_fxPresetCombo->addItem(QStringLiteral("Clean Light Sweep (Single-Line)"), static_cast<int>(core::KaraokeFxPreset::CleanLightSweep));
    fxForm->addRow(QStringLiteral("Preset"), m_fxPresetCombo);

    m_fxPositionCombo = new QComboBox(fxPage);
    installWheelScrollGuard(m_fxPositionCombo);
    m_fxPositionCombo->addItem(QStringLiteral("Bottom Center (ED / MV)"), static_cast<int>(core::KaraokePositionSlot::BottomDefault));
    m_fxPositionCombo->addItem(QStringLiteral("Top Center (Anime OP)"), static_cast<int>(core::KaraokePositionSlot::TopOp));
    m_fxPositionCombo->addItem(QStringLiteral("Center Hero"), static_cast<int>(core::KaraokePositionSlot::CenterHero));
    fxForm->addRow(QStringLiteral("Placement"), m_fxPositionCombo);

    auto* colorRow = new QHBoxLayout();
    colorRow->setSpacing(4);
    m_fxHighlightBtn = new QPushButton(QStringLiteral("Active"), fxPage);
    m_fxHighlightBtn->setProperty("compact", true);
    m_fxBaseBtn = new QPushButton(QStringLiteral("Base"), fxPage);
    m_fxBaseBtn->setProperty("compact", true);
    m_fxGlowBtn = new QPushButton(QStringLiteral("Glow"), fxPage);
    m_fxGlowBtn->setProperty("compact", true);
    updateColorButtonStyle(m_fxHighlightBtn, m_fxHighlightColor);
    updateColorButtonStyle(m_fxBaseBtn, m_fxBaseColor);
    updateColorButtonStyle(m_fxGlowBtn, m_fxGlowColor);
    colorRow->addWidget(m_fxHighlightBtn, 1);
    colorRow->addWidget(m_fxBaseBtn, 1);
    colorRow->addWidget(m_fxGlowBtn, 1);
    fxForm->addRow(QStringLiteral("Colors"), colorRow);

    auto* glowPopRow = new QHBoxLayout();
    glowPopRow->setSpacing(4);
    m_fxBlurSpin = new ScrubDoubleSpinBox(fxPage);
    m_fxBlurSpin->setRange(0.0, 12.0);
    m_fxBlurSpin->setDecimals(1);
    m_fxBlurSpin->setValue(3.5);
    m_fxBlurSpin->setPrefix(QStringLiteral("Blur "));
    m_fxPopScaleSpin = new ScrubDoubleSpinBox(fxPage);
    m_fxPopScaleSpin->setRange(100.0, 180.0);
    m_fxPopScaleSpin->setDecimals(0);
    m_fxPopScaleSpin->setValue(122.0);
    m_fxPopScaleSpin->setPrefix(QStringLiteral("Pop "));
    m_fxPopScaleSpin->setSuffix(QStringLiteral("%"));
    glowPopRow->addWidget(m_fxBlurSpin, 1);
    glowPopRow->addWidget(m_fxPopScaleSpin, 1);
    fxForm->addRow(QStringLiteral("Intensity"), glowPopRow);

    auto* fadeRow = new QHBoxLayout();
    fadeRow->setSpacing(4);
    m_fxFadeInSpin = new ScrubSpinBox(fxPage);
    m_fxFadeInSpin->setRange(0, 1000);
    m_fxFadeInSpin->setValue(180);
    m_fxFadeInSpin->setPrefix(QStringLiteral("In "));
    m_fxFadeInSpin->setSuffix(QStringLiteral(" ms"));
    m_fxFadeOutSpin = new ScrubSpinBox(fxPage);
    m_fxFadeOutSpin->setRange(0, 1000);
    m_fxFadeOutSpin->setValue(200);
    m_fxFadeOutSpin->setPrefix(QStringLiteral("Out "));
    m_fxFadeOutSpin->setSuffix(QStringLiteral(" ms"));
    fadeRow->addWidget(m_fxFadeInSpin, 1);
    fadeRow->addWidget(m_fxFadeOutSpin, 1);
    fxForm->addRow(QStringLiteral("Fade"), fadeRow);

    fxRoot->addLayout(fxForm);

    auto* noteLbl = new QLabel(
        QStringLiteral("Non-destructive: original timed \\k lines are kept safely as Comment (karaoke) so Revert restores them cleanly."),
        fxPage
    );
    noteLbl->setObjectName(QStringLiteral("subtleLabel"));
    noteLbl->setWordWrap(true);
    fxRoot->addWidget(noteLbl);

    auto* fxBtnRow = new QHBoxLayout();
    fxBtnRow->setSpacing(4);
    auto* applyLineBtn = new QPushButton(QStringLiteral("Apply to Line"), fxPage);
    applyLineBtn->setProperty("compact", true);
    auto* applyAllBtn = new QPushButton(QStringLiteral("Apply to All \\k Lines"), fxPage);
    applyAllBtn->setProperty("compact", true);
    auto* revertFxBtn = new QPushButton(QStringLiteral("Revert FX"), fxPage);
    revertFxBtn->setProperty("compact", true);
    auto* luaFxBtn = new QPushButton(QStringLiteral("Lua FX..."), fxPage);
    luaFxBtn->setProperty("compact", true);
    luaFxBtn->setToolTip(QStringLiteral("Open LuaJIT Style & FX Script Studio (Ctrl+Shift+L)"));
    fxBtnRow->addWidget(applyLineBtn);
    fxBtnRow->addWidget(applyAllBtn);
    fxBtnRow->addStretch();
    fxBtnRow->addWidget(luaFxBtn);
    fxBtnRow->addWidget(revertFxBtn);
    fxRoot->addLayout(fxBtnRow);
    fxRoot->addStretch();

    m_tabs->addTab(timingPage, QStringLiteral("Timing"));
    m_tabs->addTab(fxPage, QStringLiteral("Fansub FX"));
    root->addWidget(m_tabs);

    // Connections
    connect(m_modeToggleBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_active = checked;
        emit tapModeToggled(checked);
    });
    connect(m_tagCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        emit tagTypeChanged(selectedTagType());
    });
    connect(m_anchorBtn, &QPushButton::toggled, this, &KaraokeWorkbenchPanel::anchorStartToggled);
    connect(m_zoomedAudio, &KaraokeZoomedAudioWidget::seekRequested, this, &KaraokeWorkbenchPanel::seekRequested);
    connect(m_zoomedAudio, &KaraokeZoomedAudioWidget::boundaryDragged, this, &KaraokeWorkbenchPanel::boundaryDragged);
    connect(m_strip, &KaraokeSyllableStripWidget::syllableClicked, this, &KaraokeWorkbenchPanel::syllableChipClicked);
    connect(applySplitBtn, &QPushButton::clicked, this, [this]() { emit customSplitApplied(m_splitEdit->text()); });
    connect(m_splitEdit, &QLineEdit::returnPressed, this, [this]() { emit customSplitApplied(m_splitEdit->text()); });
    connect(autoSplitBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::autoSyllabifyRequested);
    connect(tapBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::tapNowRequested);
    connect(undoBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::undoTapRequested);
    connect(earlyBtn, &QPushButton::clicked, this, [this]() { emit shiftTimingRequested(-20); });
    connect(lateBtn, &QPushButton::clicked, this, [this]() { emit shiftTimingRequested(20); });
    connect(frameBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::frameLyricOnTimelineRequested);
    connect(clearBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::clearTapsRequested);
    connect(stripBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::stripTagsRequested);
    connect(finalizeBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::finalizeRequested);

    connect(m_fxHighlightBtn, &QPushButton::clicked, this, [this]() { pickFxColor(0); });
    connect(m_fxBaseBtn, &QPushButton::clicked, this, [this]() { pickFxColor(1); });
    connect(m_fxGlowBtn, &QPushButton::clicked, this, [this]() { pickFxColor(2); });
    connect(applyLineBtn, &QPushButton::clicked, this, [this]() { emit applyFxToCurrentLineRequested(currentFxConfig()); });
    connect(applyAllBtn, &QPushButton::clicked, this, [this]() { emit applyFxToAllLinesRequested(currentFxConfig()); });
    connect(revertFxBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::revertFxRequested);
    connect(luaFxBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::luaScriptsRequested);
}

void KaraokeWorkbenchPanel::pickFxColor(int slot) {
    QColor* target = &m_fxHighlightColor;
    QPushButton* btn = m_fxHighlightBtn;
    QString title = QStringLiteral("Active Highlight Color");
    if (slot == 1) {
        target = &m_fxBaseColor;
        btn = m_fxBaseBtn;
        title = QStringLiteral("Base Unsung Color");
    } else if (slot == 2) {
        target = &m_fxGlowColor;
        btn = m_fxGlowBtn;
        title = QStringLiteral("Glow / Outline Color");
    }
    const QColor chosen = QColorDialog::getColor(*target, this, title);
    if (chosen.isValid()) {
        *target = chosen;
        updateColorButtonStyle(btn, chosen);
    }
}

void KaraokeWorkbenchPanel::updateColorButtonStyle(QPushButton* btn, const QColor& color) {
    if (!btn) return;
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { border-left: 10px solid %1; text-align: left; padding-left: 6px; }"
    ).arg(color.name()));
}

void KaraokeWorkbenchPanel::setTapModeActive(bool active) {
    m_active = active;
    if (m_modeToggleBtn) {
        const QSignalBlocker b(m_modeToggleBtn);
        m_modeToggleBtn->setChecked(active);
    }
    if (!active && m_statusLabel) {
        m_statusLabel->setText(QStringLiteral("Standby"));
    }
}

void KaraokeWorkbenchPanel::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setAudioAnalysis(std::move(data));
    }
}

void KaraokeWorkbenchPanel::setPlayheadMs(int64_t ms) {
    if (m_zoomedAudio) {
        m_zoomedAudio->setPlayheadMs(ms);
    }
}

void KaraokeWorkbenchPanel::updateFromSession(
    const core::KaraokeTapSession& session,
    int64_t lineStartMs,
    int64_t lineEndMs
) {
    if (!session.isActive()) {
        if (m_statusLabel) m_statusLabel->setText(QStringLiteral("No Lyrics"));
        if (m_splitEdit && !m_splitEdit->hasFocus()) {
            const QSignalBlocker b(m_splitEdit);
            m_splitEdit->clear();
        }
        if (m_strip) m_strip->clearSession();
        if (m_zoomedAudio) m_zoomedAudio->clearSession();
        return;
    }

    const auto& syls = session.syllables();
    if (m_splitEdit && !m_splitEdit->hasFocus()) {
        const QSignalBlocker b(m_splitEdit);
        m_splitEdit->setText(QString::fromStdString(core::formatPipeSyllables(syls)));
    }
    setSelectedTagType(session.tagType());

    if (m_statusLabel) {
        if (session.isComplete()) {
            m_statusLabel->setText(QStringLiteral("%1/%1 done").arg(syls.size()));
        } else {
            const size_t timedCount = (session.tapCount() > 0) ? std::min(session.tapCount() - 1, syls.size()) : 0;
            m_statusLabel->setText(QStringLiteral("%1/%2 timed").arg(timedCount).arg(syls.size()));
        }
    }
    if (m_strip) {
        m_strip->updateFromSession(session);
    }
    if (m_zoomedAudio) {
        m_zoomedAudio->updateFromSession(session, lineStartMs, lineEndMs);
    }
}

core::KaraokeFxConfig KaraokeWorkbenchPanel::currentFxConfig() const {
    core::KaraokeFxConfig cfg;
    if (m_fxPresetCombo) {
        cfg.preset = static_cast<core::KaraokeFxPreset>(m_fxPresetCombo->currentData().toInt());
    }
    if (m_fxPositionCombo) {
        cfg.positionSlot = static_cast<core::KaraokePositionSlot>(m_fxPositionCombo->currentData().toInt());
    }
    cfg.highlightColor = toAssRgb(m_fxHighlightColor);
    cfg.baseColor = toAssRgb(m_fxBaseColor);
    cfg.glowColor = toAssRgb(m_fxGlowColor);
    if (m_fxBlurSpin) cfg.glowBlur = m_fxBlurSpin->value();
    if (m_fxPopScaleSpin) cfg.popScalePct = m_fxPopScaleSpin->value();
    if (m_fxFadeInSpin) cfg.fadeInMs = m_fxFadeInSpin->value();
    if (m_fxFadeOutSpin) cfg.fadeOutMs = m_fxFadeOutSpin->value();
    return cfg;
}

core::KaraokeTagType KaraokeWorkbenchPanel::selectedTagType() const {
    if (!m_tagCombo) return core::KaraokeTagType::Kf;
    switch (m_tagCombo->currentIndex()) {
        case 1: return core::KaraokeTagType::K;
        case 2: return core::KaraokeTagType::Ko;
        default: return core::KaraokeTagType::Kf;
    }
}

void KaraokeWorkbenchPanel::setSelectedTagType(core::KaraokeTagType type) {
    if (!m_tagCombo) return;
    int idx = 0;
    if (type == core::KaraokeTagType::K) idx = 1;
    else if (type == core::KaraokeTagType::Ko) idx = 2;
    if (m_tagCombo->currentIndex() != idx) {
        const QSignalBlocker b(m_tagCombo);
        m_tagCombo->setCurrentIndex(idx);
    }
}

bool KaraokeWorkbenchPanel::isAnchorStartEnabled() const noexcept {
    return !m_anchorBtn || m_anchorBtn->isChecked();
}

void KaraokeWorkbenchPanel::setAnchorStartEnabled(bool enabled) {
    if (m_anchorBtn) {
        const QSignalBlocker b(m_anchorBtn);
        m_anchorBtn->setChecked(enabled);
    }
}

int KaraokeWorkbenchPanel::latencyOffsetMs() const noexcept {
    return m_offsetSpin ? m_offsetSpin->value() : -80;
}

void KaraokeWorkbenchPanel::setLatencyOffsetMs(int offsetMs) {
    if (m_offsetSpin) {
        const QSignalBlocker b(m_offsetSpin);
        m_offsetSpin->setValue(std::clamp(offsetMs, -250, 100));
    }
}

} // namespace aegicut::ui

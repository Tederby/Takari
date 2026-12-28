#include "ui/KaraokeWorkbenchPanel.hpp"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

namespace aegicut::ui {

// ---------------- KaraokeSyllableStripWidget ----------------

KaraokeSyllableStripWidget::KaraokeSyllableStripWidget(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(44);
    setMouseTracking(true);
    setToolTip(QStringLiteral("Click any syllable cell to jump & re-tap from that syllable"));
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
            chip.timingText = QStringLiteral("SING");
        } else if (chip.isNextTarget) {
            chip.timingText = QStringLiteral("TAP [M]");
        } else {
            chip.timingText = QStringLiteral("—");
        }
        m_chips.push_back(std::move(chip));
    }

    recomputeLayout();
    update();
}

void KaraokeSyllableStripWidget::recomputeLayout() const {
    const QFontMetrics fm(font());
    int x = 4;
    constexpr int kGap = 4;
    constexpr int kCardH = 36;
    const int y = (height() - kCardH) / 2;
    int focusCenterX = -1;

    for (auto& chip : m_chips) {
        const int textW = fm.horizontalAdvance(chip.text);
        const int subW = fm.horizontalAdvance(chip.timingText);
        const int cardW = std::max({44, textW + 16, subW + 12});
        chip.rect = QRect(x, y, cardW, kCardH);
        if (chip.isNextTarget || chip.isSinging) {
            focusCenterX = chip.rect.center().x();
        }
        x += cardW + kGap;
    }

    const int totalW = x + 4;
    const int maxScroll = std::max(0, totalW - width());
    if (focusCenterX >= 0 && maxScroll > 0) {
        m_scrollOffsetX = std::clamp(focusCenterX - width() / 2, 0, maxScroll);
    } else {
        m_scrollOffsetX = std::clamp(m_scrollOffsetX, 0, maxScroll);
    }
}

void KaraokeSyllableStripWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    p.fillRect(rect(), QColor(16, 17, 21));
    p.setPen(QColor(38, 41, 50));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    if (!m_hasSession || m_chips.empty()) {
        p.setPen(QColor(118, 124, 140));
        p.drawText(rect().adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("Enable Tap Mode and select a lyric line — press [M] on each syllable transition."));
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
        p.drawText(QRect(r.left() + 3, r.top() + 2, r.width() - 6, 18), Qt::AlignCenter, chip.text);

        p.setFont(subFont);
        p.setPen(subTxt);
        p.drawText(QRect(r.left() + 3, r.top() + 20, r.width() - 6, 14), Qt::AlignCenter, chip.timingText);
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

// ---------------- KaraokeWorkbenchPanel ----------------

KaraokeWorkbenchPanel::KaraokeWorkbenchPanel(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Row 1: Tap Mode Toggle + Tag Style + Anchor + Latency + Fixed Status
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(5);

    m_modeToggleBtn = new QPushButton(QStringLiteral("Tap Mode"), this);
    m_modeToggleBtn->setObjectName(QStringLiteral("karaokeToggleBtn"));
    m_modeToggleBtn->setCheckable(true);
    m_modeToggleBtn->setProperty("compact", true);
    m_modeToggleBtn->setToolTip(QStringLiteral("Enable Live 1-Button Tap-to-Syllable Mode (Esc to exit)"));

    m_tagCombo = new QComboBox(this);
    m_tagCombo->addItems({QStringLiteral("\\kf Sweep"), QStringLiteral("\\k Instant"), QStringLiteral("\\ko Outline")});
    m_tagCombo->setToolTip(QStringLiteral("Karaoke ASS Tag — switches \\kf / \\k / \\ko live"));

    m_anchorBtn = new QPushButton(QStringLiteral("Anchor Start"), this);
    m_anchorBtn->setCheckable(true);
    m_anchorBtn->setChecked(true);
    m_anchorBtn->setProperty("compact", true);
    m_anchorBtn->setToolTip(QStringLiteral(
        "ON: Syllable 1 starts at clip start; 1st tap marks transition 1 → 2.\n"
        "OFF: 1st tap stamps start time of Syllable 1."
    ));

    m_offsetSpin = new ScrubSpinBox(this);
    m_offsetSpin->setRange(-250, 100);
    m_offsetSpin->setSingleStep(10);
    m_offsetSpin->setValue(-80);
    m_offsetSpin->setSuffix(QStringLiteral(" ms"));
    m_offsetSpin->setFixedWidth(68);
    m_offsetSpin->setToolTip(QStringLiteral("Human tap reaction latency compensation (drag to scrub)"));

    m_statusLabel = new QLabel(QStringLiteral("Standby"), this);
    m_statusLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_statusLabel->setFixedWidth(92);
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    row1->addWidget(m_modeToggleBtn);
    row1->addWidget(m_tagCombo);
    row1->addWidget(m_anchorBtn);
    row1->addWidget(m_offsetSpin);
    row1->addStretch();
    row1->addWidget(m_statusLabel);

    // Row 2: Visual Syllable Cell Strip
    m_strip = new KaraokeSyllableStripWidget(this);

    // Row 3: Pipe Split Input + Auto-Split
    auto* row3 = new QHBoxLayout();
    row3->setSpacing(4);
    m_splitEdit = new QLineEdit(this);
    m_splitEdit->setPlaceholderText(QStringLiteral("Syllables with '|' e.g. Fu|ke|ba |a|o (Enter to apply)"));

    auto* applySplitBtn = new QPushButton(QStringLiteral("Apply"), this);
    applySplitBtn->setProperty("compact", true);
    auto* autoSplitBtn = new QPushButton(QStringLiteral("Auto"), this);
    autoSplitBtn->setProperty("compact", true);
    autoSplitBtn->setToolTip(QStringLiteral("Auto-syllabify Romaji / Kana / Indonesian"));

    row3->addWidget(m_splitEdit, 1);
    row3->addWidget(applySplitBtn);
    row3->addWidget(autoSplitBtn);

    // Row 4: Compact Transport & Timing Controls
    auto* row4 = new QHBoxLayout();
    row4->setSpacing(4);

    auto* tapBtn = new QPushButton(QStringLiteral("Tap [M]"), this);
    tapBtn->setProperty("compact", true);
    auto* undoBtn = new QPushButton(QStringLiteral("Undo [Bksp]"), this);
    undoBtn->setProperty("compact", true);
    auto* earlyBtn = new QPushButton(QStringLiteral("-20ms"), this);
    earlyBtn->setProperty("compact", true);
    auto* lateBtn = new QPushButton(QStringLiteral("+20ms"), this);
    lateBtn->setProperty("compact", true);
    auto* clearBtn = new QPushButton(QStringLiteral("Clear"), this);
    clearBtn->setProperty("compact", true);
    auto* stripBtn = new QPushButton(QStringLiteral("Strip \\k"), this);
    stripBtn->setProperty("compact", true);
    auto* finalizeBtn = new QPushButton(QStringLiteral("Finish []]"), this);
    finalizeBtn->setProperty("compact", true);

    row4->addWidget(tapBtn);
    row4->addWidget(undoBtn);
    row4->addWidget(earlyBtn);
    row4->addWidget(lateBtn);
    row4->addStretch();
    row4->addWidget(clearBtn);
    row4->addWidget(stripBtn);
    row4->addWidget(finalizeBtn);

    root->addLayout(row1);
    root->addWidget(m_strip);
    root->addLayout(row3);
    root->addLayout(row4);
    root->addStretch();

    connect(m_modeToggleBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_active = checked;
        emit tapModeToggled(checked);
    });
    connect(m_tagCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        emit tagTypeChanged(selectedTagType());
    });
    connect(m_anchorBtn, &QPushButton::toggled, this, &KaraokeWorkbenchPanel::anchorStartToggled);
    connect(m_strip, &KaraokeSyllableStripWidget::syllableClicked, this, &KaraokeWorkbenchPanel::syllableChipClicked);
    connect(applySplitBtn, &QPushButton::clicked, this, [this]() { emit customSplitApplied(m_splitEdit->text()); });
    connect(m_splitEdit, &QLineEdit::returnPressed, this, [this]() { emit customSplitApplied(m_splitEdit->text()); });
    connect(autoSplitBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::autoSyllabifyRequested);
    connect(tapBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::tapNowRequested);
    connect(undoBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::undoTapRequested);
    connect(earlyBtn, &QPushButton::clicked, this, [this]() { emit shiftTimingRequested(-20); });
    connect(lateBtn, &QPushButton::clicked, this, [this]() { emit shiftTimingRequested(20); });
    connect(clearBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::clearTapsRequested);
    connect(stripBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::stripTagsRequested);
    connect(finalizeBtn, &QPushButton::clicked, this, &KaraokeWorkbenchPanel::finalizeRequested);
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

void KaraokeWorkbenchPanel::updateFromSession(const core::KaraokeTapSession& session) {
    if (!session.isActive()) {
        if (m_statusLabel) m_statusLabel->setText(QStringLiteral("No Lyrics"));
        if (m_splitEdit && !m_splitEdit->hasFocus()) {
            const QSignalBlocker b(m_splitEdit);
            m_splitEdit->clear();
        }
        if (m_strip) m_strip->clearSession();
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
            m_statusLabel->setText(QStringLiteral("%1 / %1 done").arg(syls.size()));
        } else {
            const size_t timedCount = (session.tapCount() > 0) ? std::min(session.tapCount() - 1, syls.size()) : 0;
            m_statusLabel->setText(QStringLiteral("%1 / %2 timed").arg(timedCount).arg(syls.size()));
        }
    }
    if (m_strip) {
        m_strip->updateFromSession(session);
    }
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

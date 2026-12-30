#include "ui/panels/QcReviewPanel.hpp"

#include "core/AssTime.hpp"
#include "ui/models/UndoCommands.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QColor>
#include <QHBoxLayout>
#include <QStyle>
#include <QVBoxLayout>

namespace aegicut::ui {

bool QcAuditorPanel::isAutoFixableCategory(core::QcCategory cat) noexcept {
    switch (cat) {
        case core::QcCategory::SameLayerOverlap:
        case core::QcCategory::ShortGap:
        case core::QcCategory::TooShort:
        case core::QcCategory::TooLong:
        case core::QcCategory::InvalidTiming:
        case core::QcCategory::UndefinedStyle:
        case core::QcCategory::EmptyDialogue:
        case core::QcCategory::HighCpl:
        case core::QcCategory::TooManyLines:
        case core::QcCategory::LineWidthPxExceeded:
        case core::QcCategory::OuterWhitespace:
            return true;
        case core::QcCategory::UnclosedBrace:
        case core::QcCategory::HighCps:
        case core::QcCategory::HighWpm:
        default:
            return false;
    }
}

QcAuditorPanel::QcAuditorPanel(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Row 1: Summary badge (Errors / Warnings / Info / Avg CPS / Avg WPM) + Scan CTA
    auto* topRow1 = new QHBoxLayout();
    topRow1->setSpacing(4);

    m_summaryLabel = new QLabel(QStringLiteral("0E • 0W • 0I • 0.0 CPS • 0 WPM"), this);
    m_summaryLabel->setProperty("badge", QStringLiteral("ok"));
    m_summaryLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    auto* rescanBtn = new QPushButton(QStringLiteral("Scan"), this);
    rescanBtn->setProperty("compact", true);
    rescanBtn->setToolTip(QStringLiteral("Run an immediate full-document QC audit"));

    topRow1->addWidget(m_summaryLabel, 1);
    topRow1->addWidget(rescanBtn);
    root->addLayout(topRow1);

    // Row 2: Profile + Severity filters (50/50 split, zero clipping at 320px)
    auto* topRow2 = new QHBoxLayout();
    topRow2->setSpacing(4);

    m_profileCombo = new QComboBox(this);
    m_profileCombo->addItem(QStringLiteral("Fansub"), static_cast<int>(core::QcProfile::Fansub));
    m_profileCombo->addItem(QStringLiteral("Netflix"), static_cast<int>(core::QcProfile::Netflix));
    m_profileCombo->addItem(QStringLiteral("Broadcast"), static_cast<int>(core::QcProfile::Broadcast));
    m_profileCombo->addItem(QStringLiteral("Karaoke"), static_cast<int>(core::QcProfile::Karaoke));
    m_profileCombo->setToolTip(QStringLiteral("QC Profile (CPS, CPL, WPM, duration & gap standards)"));
    installWheelScrollGuard(m_profileCombo);

    m_severityFilter = new QComboBox(this);
    m_severityFilter->addItem(QStringLiteral("All Issues"), -1);
    m_severityFilter->addItem(QStringLiteral("Errors Only"), static_cast<int>(core::QcSeverity::Error));
    m_severityFilter->addItem(QStringLiteral("Warnings"), static_cast<int>(core::QcSeverity::Warning));
    m_severityFilter->addItem(QStringLiteral("Info"), static_cast<int>(core::QcSeverity::Info));
    m_severityFilter->setToolTip(QStringLiteral("Filter visible issues by severity level"));
    installWheelScrollGuard(m_severityFilter);

    topRow2->addWidget(m_profileCombo, 1);
    topRow2->addWidget(m_severityFilter, 1);
    root->addLayout(topRow2);

    m_issueList = new QListWidget(this);
    m_issueList->setAlternatingRowColors(true);
    m_issueList->setToolTip(QStringLiteral("Click any issue to jump the video playhead and select the offending subtitle line"));
    root->addWidget(m_issueList, 1);

    auto* fixHeader = new QLabel(QStringLiteral("FINISHING TOOLS"), this);
    fixHeader->setProperty("sectionHeader", true);
    root->addWidget(fixHeader);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(4);
    m_fixSelectedBtn = new QPushButton(QStringLiteral("Fix"), this);
    m_fixSelectedBtn->setProperty("compact", true);
    m_fixSelectedBtn->setEnabled(false);
    m_fixSelectedBtn->setToolTip(QStringLiteral("Apply 1-click auto-fix for the currently selected QC issue"));

    auto* cleanBtn = new QPushButton(QStringLiteral("Auto-Clean"), this);
    cleanBtn->setProperty("compact", true);
    cleanBtn->setToolTip(QStringLiteral("Trim outer whitespace and fix invalid durations across the entire script"));

    auto* polishBtn = new QPushButton(QStringLiteral("Polish..."), this);
    polishBtn->setProperty("compact", true);
    polishBtn->setToolTip(QStringLiteral("Open 3-Stage Timing Post-Processor (Lead-in/out, Close Gaps, Keyframe Snap)"));

    auto* shiftBtn = new QPushButton(QStringLiteral("Shift..."), this);
    shiftBtn->setProperty("compact", true);
    shiftBtn->setToolTip(QStringLiteral("Shift all or selected subtitles by ms or video frames"));

    btnRow->addWidget(m_fixSelectedBtn);
    btnRow->addWidget(cleanBtn, 1);
    btnRow->addWidget(polishBtn, 1);
    btnRow->addWidget(shiftBtn, 1);
    root->addLayout(btnRow);

    m_debounceTimer = new QTimer(this);
    m_debounceTimer->setSingleShot(true);
    m_debounceTimer->setInterval(250);
    connect(m_debounceTimer, &QTimer::timeout, this, &QcAuditorPanel::refreshAudit);

    connect(rescanBtn, &QPushButton::clicked, this, &QcAuditorPanel::refreshAudit);
    connect(m_fixSelectedBtn, &QPushButton::clicked, this, [this]() { fixSelectedIssue(); });
    connect(m_profileCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        refreshAudit();
        emit qcProfileChanged(activeProfile());
    });
    connect(m_severityFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { rebuildListView(); });
    connect(m_issueList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        const int row = item->data(Qt::UserRole).toInt();
        const int64_t ts = item->data(Qt::UserRole + 1).toLongLong();
        updateFixSelectedState();
        if (row >= 0) {
            emit issueSelected(row, ts);
        }
    });
    connect(m_issueList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem*, QListWidgetItem*) {
        updateFixSelectedState();
    });
    connect(cleanBtn, &QPushButton::clicked, this, &QcAuditorPanel::safeCleanupRequested);
    connect(polishBtn, &QPushButton::clicked, this, &QcAuditorPanel::timingPostProcessRequested);
    connect(shiftBtn, &QPushButton::clicked, this, &QcAuditorPanel::shiftTimesRequested);

    if (m_model) {
        connect(m_model, &SubtitleTableModel::documentReset, this, &QcAuditorPanel::refreshAudit);
        connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() { scheduleAuditRefresh(); });
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() { scheduleAuditRefresh(); });
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int) { scheduleAuditRefresh(); });
    }
    refreshAudit();
}

void QcAuditorPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (m_dirtyWhileHidden) {
        m_dirtyWhileHidden = false;
        refreshAudit();
    }
}

void QcAuditorPanel::scheduleAuditRefresh() {
    if (!isVisible()) {
        m_dirtyWhileHidden = true;
        return;
    }
    if (m_debounceTimer) {
        m_debounceTimer->start();
    }
}

void QcAuditorPanel::setQcProfile(core::QcProfile profile) {
    if (!m_profileCombo) {
        return;
    }
    const int idx = m_profileCombo->findData(static_cast<int>(profile));
    if (idx >= 0 && idx != m_profileCombo->currentIndex()) {
        m_profileCombo->setCurrentIndex(idx);
    }
}

core::QcProfile QcAuditorPanel::activeProfile() const noexcept {
    if (!m_profileCombo) {
        return core::QcProfile::Fansub;
    }
    return static_cast<core::QcProfile>(m_profileCombo->currentData().toInt());
}

bool QcAuditorPanel::fixIssueAt(size_t reportIndex) {
    if (!m_model || reportIndex >= m_report.issues.size()) {
        return false;
    }
    const core::QcIssue issue = m_report.issues[reportIndex];
    if (!isAutoFixableCategory(issue.category)) {
        return false;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    core::QcOptions opts;
    opts.thresholds = core::qcThresholdsForProfile(activeProfile());
    if (!core::fixSingleIssue(after, issue, opts)) {
        return false;
    }
    if (m_undoStack) {
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model,
            std::move(before),
            std::move(after),
            QStringLiteral("Fix QC: %1").arg(QString::fromStdString(issue.summary))
        ));
    } else {
        m_model->setDocument(std::move(after));
    }
    refreshAudit();
    emit issueFixed(static_cast<int>(issue.row));
    return true;
}

bool QcAuditorPanel::fixSelectedIssue() {
    if (!m_issueList) {
        return false;
    }
    QListWidgetItem* item = m_issueList->currentItem();
    if (!item) {
        return false;
    }
    const int reportIdx = item->data(Qt::UserRole + 2).toInt();
    if (reportIdx < 0) {
        return false;
    }
    return fixIssueAt(static_cast<size_t>(reportIdx));
}

void QcAuditorPanel::updateFixSelectedState() {
    if (!m_fixSelectedBtn || !m_issueList) {
        return;
    }
    QListWidgetItem* item = m_issueList->currentItem();
    if (!item) {
        m_fixSelectedBtn->setEnabled(false);
        return;
    }
    const int reportIdx = item->data(Qt::UserRole + 2).toInt();
    const bool fixable = (reportIdx >= 0 &&
                          static_cast<size_t>(reportIdx) < m_report.issues.size() &&
                          isAutoFixableCategory(m_report.issues[static_cast<size_t>(reportIdx)].category));
    m_fixSelectedBtn->setEnabled(fixable);
}

void QcAuditorPanel::refreshAudit() {
    if (m_debounceTimer && m_debounceTimer->isActive()) {
        m_debounceTimer->stop();
    }
    m_dirtyWhileHidden = false;
    if (!m_model) {
        return;
    }
    m_report = core::analyzeDocumentQc(m_model->document(), core::qcThresholdsForProfile(activeProfile()));
    m_summaryLabel->setText(
        QStringLiteral("%1E • %2W • %3I • %4 CPS • %5 WPM")
            .arg(m_report.errorCount)
            .arg(m_report.warningCount)
            .arg(m_report.infoCount)
            .arg(m_report.averageCps, 0, 'f', 1)
            .arg(m_report.averageWpm, 0, 'f', 0)
    );
    m_summaryLabel->setToolTip(
        QStringLiteral("%1 Error(s) • %2 Warning(s) • %3 Info\nAverage CPS: %4 • Peak CPS: %5\nAverage WPM: %6 • Peak WPM: %7")
            .arg(m_report.errorCount)
            .arg(m_report.warningCount)
            .arg(m_report.infoCount)
            .arg(m_report.averageCps, 0, 'f', 1)
            .arg(m_report.peakCps, 0, 'f', 1)
            .arg(m_report.averageWpm, 0, 'f', 1)
            .arg(m_report.peakWpm, 0, 'f', 1)
    );
    const QString nextBadge = (m_report.errorCount > 0)
                                  ? QStringLiteral("error")
                                  : ((m_report.warningCount > 0) ? QStringLiteral("warn") : QStringLiteral("ok"));
    if (m_summaryLabel->property("badge").toString() != nextBadge) {
        m_summaryLabel->setProperty("badge", nextBadge);
        if (m_summaryLabel->style()) {
            m_summaryLabel->style()->unpolish(m_summaryLabel);
            m_summaryLabel->style()->polish(m_summaryLabel);
        }
    }
    rebuildListView();
}

void QcAuditorPanel::rebuildListView() {
    m_issueList->clear();
    const int filterVal = m_severityFilter ? m_severityFilter->currentData().toInt() : -1;

    for (size_t i = 0; i < m_report.issues.size(); ++i) {
        const auto& issue = m_report.issues[i];
        if (filterVal >= 0 && static_cast<int>(issue.severity) != filterVal) {
            continue;
        }
        QString prefix = QStringLiteral("[INFO]");
        QColor fg(158, 172, 198);
        if (issue.severity == core::QcSeverity::Error) {
            prefix = QStringLiteral("[ERR]");
            fg = QColor(240, 118, 128);
        } else if (issue.severity == core::QcSeverity::Warning) {
            prefix = QStringLiteral("[WARN]");
            fg = QColor(255, 186, 68);
        }
        const QString ts = QString::fromStdString(core::AssTime(issue.timestampMs).toString());
        const QString lineText = QStringLiteral("%1  #%2 (%3) — %4")
                                     .arg(prefix)
                                     .arg(issue.row + 1)
                                     .arg(ts, QString::fromStdString(issue.summary));
        auto* item = new QListWidgetItem(m_issueList);
        item->setToolTip(QString::fromStdString(issue.detail));
        item->setData(Qt::UserRole, static_cast<int>(issue.row));
        item->setData(Qt::UserRole + 1, static_cast<qlonglong>(issue.timestampMs));
        item->setData(Qt::UserRole + 2, static_cast<int>(i));

        if (isAutoFixableCategory(issue.category)) {
            item->setSizeHint(QSize(0, 26));
            auto* rowWidget = new QWidget(m_issueList);
            auto* rowLayout = new QHBoxLayout(rowWidget);
            rowLayout->setContentsMargins(4, 1, 4, 1);
            rowLayout->setSpacing(4);
            auto* textLbl = new QLabel(lineText, rowWidget);
            textLbl->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(fg.name()));
            textLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            auto* fixBtn = new QPushButton(QStringLiteral("Fix"), rowWidget);
            fixBtn->setProperty("compact", true);
            fixBtn->setFixedSize(36, 20);
            fixBtn->setToolTip(QStringLiteral("1-click auto-fix this issue"));
            connect(fixBtn, &QPushButton::clicked, this, [this, i]() {
                fixIssueAt(i);
            });
            rowLayout->addWidget(textLbl, 1);
            rowLayout->addWidget(fixBtn);
            m_issueList->setItemWidget(item, rowWidget);
        } else {
            item->setText(lineText);
            item->setForeground(fg);
        }
    }

    if (m_issueList->count() == 0) {
        const QString msg = lastReport().issues.empty()
            ? QStringLiteral("No QC issues found — ready for export.")
            : QStringLiteral("No issues matching active filter (%1 hidden).")
                  .arg(static_cast<int>(lastReport().issues.size()));
        auto* okItem = new QListWidgetItem(msg, m_issueList);
        okItem->setForeground(lastReport().issues.empty() ? QColor(123, 214, 162) : QColor(154, 164, 184));
        okItem->setData(Qt::UserRole, -1);
        okItem->setData(Qt::UserRole + 2, -1);
    }
    updateFixSelectedState();
}

} // namespace aegicut::ui

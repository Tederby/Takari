#include "ui/panels/ReviewExportPanels.hpp"

#include "core/AssTime.hpp"

#include <QColor>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace aegicut::ui {

// ---------------- QcAuditorPanel ----------------

QcAuditorPanel::QcAuditorPanel(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(5);

    m_summaryLabel = new QLabel(QStringLiteral("0 Errors • 0 Warnings"), this);
    m_summaryLabel->setProperty("badge", QStringLiteral("ok"));

    m_severityFilter = new QComboBox(this);
    m_severityFilter->addItem(QStringLiteral("All Issues"), -1);
    m_severityFilter->addItem(QStringLiteral("Errors Only"), static_cast<int>(core::QcSeverity::Error));
    m_severityFilter->addItem(QStringLiteral("Warnings"), static_cast<int>(core::QcSeverity::Warning));
    m_severityFilter->setFixedWidth(104);

    auto* rescanBtn = new QPushButton(QStringLiteral("Scan"), this);
    rescanBtn->setProperty("compact", true);

    topRow->addWidget(m_summaryLabel, 1);
    topRow->addWidget(m_severityFilter);
    topRow->addWidget(rescanBtn);
    root->addLayout(topRow);

    m_issueList = new QListWidget(this);
    m_issueList->setAlternatingRowColors(true);
    m_issueList->setToolTip(QStringLiteral("Click any issue to jump the video playhead and select the offending subtitle line"));
    root->addWidget(m_issueList, 1);

    auto* fixHeader = new QLabel(QStringLiteral("FINISHING TOOLS"), this);
    fixHeader->setProperty("sectionHeader", true);
    root->addWidget(fixHeader);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(4);
    auto* cleanBtn = new QPushButton(QStringLiteral("Auto-Clean"), this);
    cleanBtn->setProperty("compact", true);
    cleanBtn->setToolTip(QStringLiteral("Trim outer whitespace and fix invalid durations across the entire script"));

    auto* polishBtn = new QPushButton(QStringLiteral("Timing Polish..."), this);
    polishBtn->setProperty("compact", true);
    polishBtn->setToolTip(QStringLiteral("Open 3-Stage Timing Post-Processor (Lead-in/out, Close Gaps, Keyframe Snap)"));

    auto* shiftBtn = new QPushButton(QStringLiteral("Shift Times..."), this);
    shiftBtn->setProperty("compact", true);
    shiftBtn->setToolTip(QStringLiteral("Shift all or selected subtitles by ms or video frames"));

    btnRow->addWidget(cleanBtn);
    btnRow->addWidget(polishBtn);
    btnRow->addWidget(shiftBtn);
    root->addLayout(btnRow);

    connect(rescanBtn, &QPushButton::clicked, this, &QcAuditorPanel::refreshAudit);
    connect(m_severityFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { rebuildListView(); });
    connect(m_issueList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        const int row = item->data(Qt::UserRole).toInt();
        const int64_t ts = item->data(Qt::UserRole + 1).toLongLong();
        if (row >= 0) {
            emit issueSelected(row, ts);
        }
    });
    connect(cleanBtn, &QPushButton::clicked, this, &QcAuditorPanel::safeCleanupRequested);
    connect(polishBtn, &QPushButton::clicked, this, &QcAuditorPanel::timingPostProcessRequested);
    connect(shiftBtn, &QPushButton::clicked, this, &QcAuditorPanel::shiftTimesRequested);

    if (m_model) {
        connect(m_model, &SubtitleTableModel::documentReset, this, &QcAuditorPanel::refreshAudit);
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int) {
            if (isVisible()) refreshAudit();
        });
    }
    refreshAudit();
}

void QcAuditorPanel::refreshAudit() {
    if (!m_model) {
        return;
    }
    m_report = core::analyzeDocumentQc(m_model->document());
    m_summaryLabel->setText(
        QStringLiteral("%1 Err • %2 Warn • %3 Avg CPS")
            .arg(m_report.errorCount)
            .arg(m_report.warningCount)
            .arg(m_report.averageCps, 0, 'f', 1)
    );
    rebuildListView();
}

void QcAuditorPanel::rebuildListView() {
    m_issueList->clear();
    const int filterVal = m_severityFilter ? m_severityFilter->currentData().toInt() : -1;

    for (const auto& issue : m_report.issues) {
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
        auto* item = new QListWidgetItem(lineText, m_issueList);
        item->setForeground(fg);
        item->setToolTip(QString::fromStdString(issue.detail));
        item->setData(Qt::UserRole, static_cast<int>(issue.row));
        item->setData(Qt::UserRole + 1, static_cast<qlonglong>(issue.timestampMs));
    }

    if (m_issueList->count() == 0) {
        auto* okItem = new QListWidgetItem(QStringLiteral("No QC issues found — ready for export."), m_issueList);
        okItem->setForeground(QColor(123, 214, 162));
        okItem->setData(Qt::UserRole, -1);
    }
}

// ---------------- ExportHubPanel ----------------

ExportHubPanel::ExportHubPanel(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    auto* hdr1 = new QLabel(QStringLiteral("SCRIPT HEALTH"), this);
    hdr1->setProperty("sectionHeader", true);
    root->addWidget(hdr1);

    m_readinessLabel = new QLabel(QStringLiteral("Ready"), this);
    m_readinessLabel->setProperty("badge", QStringLiteral("ok"));
    root->addWidget(m_readinessLabel);

    m_statsLabel = new QLabel(this);
    m_statsLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_statsLabel->setWordWrap(true);
    root->addWidget(m_statsLabel);

    auto* prepRow = new QHBoxLayout();
    prepRow->setSpacing(4);
    auto* propsBtn = new QPushButton(QStringLiteral("Resolution / Resample..."), this);
    propsBtn->setProperty("compact", true);
    auto* styleBtn = new QPushButton(QStringLiteral("Style Manager..."), this);
    styleBtn->setProperty("compact", true);
    prepRow->addWidget(propsBtn, 1);
    prepRow->addWidget(styleBtn);
    root->addLayout(prepRow);

    auto* div1 = new QFrame(this);
    div1->setObjectName(QStringLiteral("sectionDivider"));
    div1->setFrameShape(QFrame::HLine);
    root->addWidget(div1);

    auto* hdr2 = new QLabel(QStringLiteral("EXPORT DELIVERABLES"), this);
    hdr2->setProperty("sectionHeader", true);
    root->addWidget(hdr2);

    auto makeDeliverBtn = [&](const QString& title, const QString& tip) {
        auto* b = new QPushButton(title, this);
        b->setToolTip(tip);
        b->setStyleSheet(QStringLiteral("QPushButton { text-align: left; padding: 6px 10px; }"));
        root->addWidget(b);
        return b;
    };

    auto* saveAssBtn = makeDeliverBtn(
        QStringLiteral("Save Native ASS (.ass) — Lossless"),
        QStringLiteral("Save full Aegisub-compatible .ass script with all styles, karaoke, and animations")
    );
    auto* exportYttBtn = makeDeliverBtn(
        QStringLiteral("Export YouTube Stylish (.ytt / .srv3)"),
        QStringLiteral("Export YouTube timedtext v3 XML preserving style colors, outlines, alignment, and karaoke")
    );
    auto* exportSrtBtn = makeDeliverBtn(
        QStringLiteral("Export SubRip (.srt)"),
        QStringLiteral("Universal plain subtitle format for video players, editors, and platforms")
    );
    auto* exportVttBtn = makeDeliverBtn(
        QStringLiteral("Export WebVTT (.vtt)"),
        QStringLiteral("Web HTML5 / streaming subtitle format")
    );
    auto* exportTxtBtn = makeDeliverBtn(
        QStringLiteral("Export Plain Transcript (.txt)"),
        QStringLiteral("Clean dialogue lines without markup for proofreading or lyrics sharing")
    );
    auto* exportVideoBtn = makeDeliverBtn(
        QStringLiteral("Render Hardsub / Mux MKV Video (FFmpeg)..."),
        QStringLiteral("Burn styled ASS/karaoke into MP4/MKV or mux lossless softsub MKV via FFmpeg")
    );

    auto* div2 = new QFrame(this);
    div2->setObjectName(QStringLiteral("sectionDivider"));
    div2->setFrameShape(QFrame::HLine);
    root->addWidget(div2);

    auto* hdr3 = new QLabel(QStringLiteral("QUICK IMPORT"), this);
    hdr3->setProperty("sectionHeader", true);
    root->addWidget(hdr3);

    auto* impRow = new QHBoxLayout();
    impRow->setSpacing(4);
    auto* impSrtBtn = new QPushButton(QStringLiteral("Import .srt..."), this);
    impSrtBtn->setProperty("compact", true);
    auto* impTxtBtn = new QPushButton(QStringLiteral("Import .txt..."), this);
    impTxtBtn->setProperty("compact", true);
    impRow->addWidget(impSrtBtn, 1);
    impRow->addWidget(impTxtBtn, 1);
    root->addLayout(impRow);

    auto* impMkvBtn = new QPushButton(QStringLiteral("Extract Subtitle Track from MKV / MP4..."), this);
    impMkvBtn->setProperty("compact", true);
    impMkvBtn->setToolTip(QStringLiteral("Probe and extract embedded ASS/SSA/SRT/WebVTT tracks directly from MKV or MP4 files"));
    root->addWidget(impMkvBtn);

    root->addStretch();

    connect(propsBtn, &QPushButton::clicked, this, &ExportHubPanel::scriptPropertiesRequested);
    connect(styleBtn, &QPushButton::clicked, this, &ExportHubPanel::styleManagerRequested);
    connect(saveAssBtn, &QPushButton::clicked, this, &ExportHubPanel::saveAssRequested);
    connect(exportYttBtn, &QPushButton::clicked, this, &ExportHubPanel::exportYttRequested);
    connect(exportSrtBtn, &QPushButton::clicked, this, &ExportHubPanel::exportSrtRequested);
    connect(exportVttBtn, &QPushButton::clicked, this, &ExportHubPanel::exportVttRequested);
    connect(exportTxtBtn, &QPushButton::clicked, this, &ExportHubPanel::exportTxtRequested);
    connect(exportVideoBtn, &QPushButton::clicked, this, &ExportHubPanel::videoExportRequested);
    connect(impSrtBtn, &QPushButton::clicked, this, &ExportHubPanel::importSrtRequested);
    connect(impTxtBtn, &QPushButton::clicked, this, &ExportHubPanel::importTxtRequested);
    connect(impMkvBtn, &QPushButton::clicked, this, &ExportHubPanel::extractMkvSubRequested);

    if (m_model) {
        connect(m_model, &SubtitleTableModel::documentReset, this, &ExportHubPanel::refreshSummary);
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int) {
            if (isVisible()) refreshSummary();
        });
    }
    refreshSummary();
}

void ExportHubPanel::refreshSummary() {
    if (!m_model) {
        return;
    }
    const auto& doc = m_model->document();
    const auto report = core::analyzeDocumentQc(doc);
    const QString rx = QString::fromStdString(doc.scriptInfo("PlayResX").value_or("1920"));
    const QString ry = QString::fromStdString(doc.scriptInfo("PlayResY").value_or("1080"));

    if (report.errorCount > 0) {
        m_readinessLabel->setText(QStringLiteral("%1 Error(s) — Fix Before Export").arg(report.errorCount));
    } else if (report.warningCount > 0) {
        m_readinessLabel->setText(QStringLiteral("Passable (%1 Warning(s))").arg(report.warningCount));
    } else {
        m_readinessLabel->setText(QStringLiteral("QC Clean — Ready to Deliver"));
    }

    m_statsLabel->setText(
        QStringLiteral("Resolution: %1 x %2\nDialogue: %3  •  Comments: %4  •  Styles: %5\nAvg CPS: %6  •  Peak CPS: %7")
            .arg(rx, ry)
            .arg(report.dialogueLines)
            .arg(report.commentLines)
            .arg(doc.styles().size())
            .arg(report.averageCps, 0, 'f', 1)
            .arg(report.peakCps, 0, 'f', 1)
    );
}

} // namespace aegicut::ui

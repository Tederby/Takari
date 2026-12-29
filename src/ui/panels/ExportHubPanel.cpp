#include "ui/panels/ExportHubPanel.hpp"

#include "core/QcAnalyzer.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QStyle>
#include <QVBoxLayout>

namespace aegicut::ui {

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
        connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() {
            if (isVisible()) refreshSummary();
        });
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() {
            if (isVisible()) refreshSummary();
        });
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

    QString nextBadge = QStringLiteral("ok");
    if (report.errorCount > 0) {
        m_readinessLabel->setText(QStringLiteral("%1 Error(s) — Fix Before Export").arg(report.errorCount));
        nextBadge = QStringLiteral("error");
    } else if (report.warningCount > 0) {
        m_readinessLabel->setText(QStringLiteral("Passable (%1 Warning(s))").arg(report.warningCount));
        nextBadge = QStringLiteral("warn");
    } else {
        m_readinessLabel->setText(QStringLiteral("QC Clean — Ready to Deliver"));
        nextBadge = QStringLiteral("ok");
    }
    if (m_readinessLabel->property("badge").toString() != nextBadge) {
        m_readinessLabel->setProperty("badge", nextBadge);
        if (m_readinessLabel->style()) {
            m_readinessLabel->style()->unpolish(m_readinessLabel);
            m_readinessLabel->style()->polish(m_readinessLabel);
        }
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

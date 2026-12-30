#include "ui/panels/ExportHubPanel.hpp"

#include "core/QcAnalyzer.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

namespace aegicut::ui {

namespace {

QString qcProfileDisplayName(core::QcProfile profile) {
    switch (profile) {
        case core::QcProfile::Fansub:    return QStringLiteral("Fansub");
        case core::QcProfile::Netflix:   return QStringLiteral("Netflix");
        case core::QcProfile::Broadcast: return QStringLiteral("Broadcast");
        case core::QcProfile::Karaoke:   return QStringLiteral("Karaoke");
    }
    return QStringLiteral("Fansub");
}

} // namespace

ExportHubPanel::ExportHubPanel(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);

    auto* content = new QWidget(scroll);
    auto* root = new QVBoxLayout(content);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    auto* hdr1 = new QLabel(QStringLiteral("SCRIPT HEALTH"), content);
    hdr1->setProperty("sectionHeader", true);
    root->addWidget(hdr1);

    m_readinessLabel = new QLabel(QStringLiteral("Ready"), content);
    m_readinessLabel->setProperty("badge", QStringLiteral("ok"));
    root->addWidget(m_readinessLabel);

    m_statsLabel = new QLabel(content);
    m_statsLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_statsLabel->setWordWrap(true);
    root->addWidget(m_statsLabel);

    auto* prepRow = new QHBoxLayout();
    prepRow->setSpacing(4);
    auto* propsBtn = new QPushButton(QStringLiteral("Resolution / Resample..."), content);
    propsBtn->setProperty("compact", true);
    auto* styleBtn = new QPushButton(QStringLiteral("Style Manager..."), content);
    styleBtn->setProperty("compact", true);
    prepRow->addWidget(propsBtn, 1);
    prepRow->addWidget(styleBtn);
    root->addLayout(prepRow);

    auto* div1 = new QFrame(content);
    div1->setObjectName(QStringLiteral("sectionDivider"));
    div1->setFrameShape(QFrame::HLine);
    root->addWidget(div1);

    auto* hdr2 = new QLabel(QStringLiteral("EXPORT DELIVERABLES"), content);
    hdr2->setProperty("sectionHeader", true);
    root->addWidget(hdr2);

    auto makeDeliverBtn = [&](const QString& title, const QString& tip) {
        auto* b = new QPushButton(title, content);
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
    auto* extraRow = new QHBoxLayout();
    extraRow->setSpacing(4);
    auto* exportTtmlBtn = new QPushButton(QStringLiteral("TTML (.ttml)"), content);
    exportTtmlBtn->setProperty("compact", true);
    exportTtmlBtn->setToolTip(QStringLiteral("Export Broadcast / Streaming Timed Text Markup Language (.ttml / .xml)"));
    auto* exportLrcBtn = new QPushButton(QStringLiteral("Lyrics (.lrc)"), content);
    exportLrcBtn->setProperty("compact", true);
    exportLrcBtn->setToolTip(QStringLiteral("Export synchronized LRC lyrics for music players"));
    auto* exportSbvBtn = new QPushButton(QStringLiteral("YouTube (.sbv)"), content);
    exportSbvBtn->setProperty("compact", true);
    exportSbvBtn->setToolTip(QStringLiteral("Export legacy YouTube SubViewer (.sbv) captions"));
    extraRow->addWidget(exportTtmlBtn, 1);
    extraRow->addWidget(exportLrcBtn, 1);
    extraRow->addWidget(exportSbvBtn, 1);
    root->addLayout(extraRow);
    auto* exportTxtBtn = makeDeliverBtn(
        QStringLiteral("Export Plain Transcript (.txt)"),
        QStringLiteral("Clean dialogue lines without markup for proofreading or lyrics sharing")
    );
    auto* exportVideoBtn = makeDeliverBtn(
        QStringLiteral("Render Hardsub / Mux MKV Video (FFmpeg)..."),
        QStringLiteral("Burn styled ASS/karaoke into MP4/MKV or mux lossless softsub MKV via FFmpeg")
    );

    auto* div2 = new QFrame(content);
    div2->setObjectName(QStringLiteral("sectionDivider"));
    div2->setFrameShape(QFrame::HLine);
    root->addWidget(div2);

    auto* hdr3 = new QLabel(QStringLiteral("QUICK IMPORT"), content);
    hdr3->setProperty("sectionHeader", true);
    root->addWidget(hdr3);

    auto* impRow = new QHBoxLayout();
    impRow->setSpacing(4);
    auto* impSrtBtn = new QPushButton(QStringLiteral("Import .srt..."), content);
    impSrtBtn->setProperty("compact", true);
    auto* impTxtBtn = new QPushButton(QStringLiteral("Import .txt..."), content);
    impTxtBtn->setProperty("compact", true);
    impRow->addWidget(impSrtBtn, 1);
    impRow->addWidget(impTxtBtn, 1);
    root->addLayout(impRow);

    auto* impMkvBtn = new QPushButton(QStringLiteral("Extract Subtitle Track from MKV / MP4..."), content);
    impMkvBtn->setProperty("compact", true);
    impMkvBtn->setToolTip(QStringLiteral("Probe and extract embedded ASS/SSA/SRT/WebVTT tracks directly from MKV or MP4 files"));
    root->addWidget(impMkvBtn);

    root->addStretch();
    scroll->setWidget(content);

    connect(propsBtn, &QPushButton::clicked, this, &ExportHubPanel::scriptPropertiesRequested);
    connect(styleBtn, &QPushButton::clicked, this, &ExportHubPanel::styleManagerRequested);
    connect(saveAssBtn, &QPushButton::clicked, this, &ExportHubPanel::saveAssRequested);
    connect(exportYttBtn, &QPushButton::clicked, this, &ExportHubPanel::exportYttRequested);
    connect(exportSrtBtn, &QPushButton::clicked, this, &ExportHubPanel::exportSrtRequested);
    connect(exportVttBtn, &QPushButton::clicked, this, &ExportHubPanel::exportVttRequested);
    connect(exportTtmlBtn, &QPushButton::clicked, this, &ExportHubPanel::exportTtmlRequested);
    connect(exportLrcBtn, &QPushButton::clicked, this, &ExportHubPanel::exportLrcRequested);
    connect(exportSbvBtn, &QPushButton::clicked, this, &ExportHubPanel::exportSbvRequested);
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

void ExportHubPanel::setQcProfile(core::QcProfile profile) {
    if (m_qcProfile == profile) {
        return;
    }
    m_qcProfile = profile;
    refreshSummary();
}

void ExportHubPanel::refreshSummary() {
    if (!m_model) {
        return;
    }
    const auto& doc = m_model->document();
    const auto report = core::analyzeDocumentQc(doc, core::qcThresholdsForProfile(m_qcProfile));
    const QString profileName = qcProfileDisplayName(m_qcProfile);
    const auto rxOpt = doc.scriptInfo("PlayResX");
    const auto ryOpt = doc.scriptInfo("PlayResY");
    const QString resText = (rxOpt && ryOpt && !rxOpt->empty() && !ryOpt->empty())
        ? QStringLiteral("%1 x %2").arg(QString::fromStdString(*rxOpt), QString::fromStdString(*ryOpt))
        : QStringLiteral("Missing (libass default 384 x 288)");

    QString nextBadge = QStringLiteral("ok");
    if (report.errorCount > 0) {
        m_readinessLabel->setText(
            QStringLiteral("[%1] %2 Error(s) — Fix Before Export").arg(profileName).arg(report.errorCount)
        );
        nextBadge = QStringLiteral("error");
    } else if (report.warningCount > 0) {
        m_readinessLabel->setText(
            QStringLiteral("[%1] Passable (%2 Warning(s))").arg(profileName).arg(report.warningCount)
        );
        nextBadge = QStringLiteral("warn");
    } else {
        m_readinessLabel->setText(
            QStringLiteral("[%1] QC Clean — Ready to Deliver").arg(profileName)
        );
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
        QStringLiteral("QC Profile: %1  •  Resolution: %2\nDialogue: %3  •  Comments: %4  •  Styles: %5\nAvg CPS: %6  •  Peak CPS: %7")
            .arg(profileName, resText)
            .arg(report.dialogueLines)
            .arg(report.commentLines)
            .arg(doc.styles().size())
            .arg(report.averageCps, 0, 'f', 1)
            .arg(report.peakCps, 0, 'f', 1)
    );
}

} // namespace aegicut::ui

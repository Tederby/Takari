#include "ui/ProgramMonitorPanel.hpp"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace aegicut::ui {

ProgramMonitorPanel::ProgramMonitorPanel(QWidget* parent)
    : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(6, 6, 6, 6);
    rootLayout->setSpacing(6);

    // Top HUD bar
    auto* topBar = new QHBoxLayout();
    auto* titleLabel = new QLabel(QStringLiteral("Program Monitor"), this);
    titleLabel->setStyleSheet(QStringLiteral("font-weight: 600; color: #CCCCCC;"));
    m_resolutionBadge = new QLabel(QStringLiteral("1920 x 1080 | libmpv + libass (Phase 2)"), this);
    m_resolutionBadge->setStyleSheet(QStringLiteral("color: #888888; font-size: 11px;"));
    topBar->addWidget(titleLabel);
    topBar->addStretch();
    topBar->addWidget(m_resolutionBadge);
    rootLayout->addLayout(topBar);

    // Dark 16:9 viewport frame
    auto* viewportFrame = new QFrame(this);
    viewportFrame->setObjectName(QStringLiteral("programViewport"));
    viewportFrame->setMinimumHeight(200);
    viewportFrame->setStyleSheet(QStringLiteral(
        "QFrame#programViewport { background-color: #0B0B0B; border: 1px solid #2A2A2A; border-radius: 2px; }"
    ));
    auto* viewportLayout = new QVBoxLayout(viewportFrame);
    viewportLayout->setContentsMargins(16, 16, 16, 16);

    m_viewportLabel = new QLabel(QStringLiteral("No Video Loaded\nDrop MKV/MP4 or connect libmpv in Phase 2"), viewportFrame);
    m_viewportLabel->setAlignment(Qt::AlignCenter);
    m_viewportLabel->setStyleSheet(QStringLiteral("color: #555555; background: transparent;"));

    m_subtitleOverlayLabel = new QLabel(QString(), viewportFrame);
    m_subtitleOverlayLabel->setAlignment(Qt::AlignCenter);
    m_subtitleOverlayLabel->setWordWrap(true);
    m_subtitleOverlayLabel->setStyleSheet(QStringLiteral(
        "color: #FFFFFF; background-color: rgba(0, 0, 0, 140); padding: 6px 12px; font-size: 15px; font-weight: 600; border-radius: 3px;"
    ));
    m_subtitleOverlayLabel->setVisible(false);

    viewportLayout->addStretch();
    viewportLayout->addWidget(m_viewportLabel);
    viewportLayout->addStretch();
    viewportLayout->addWidget(m_subtitleOverlayLabel);
    rootLayout->addWidget(viewportFrame, 1);

    // Transport bar
    auto* transportBar = new QHBoxLayout();
    transportBar->setSpacing(6);

    m_timecodeLabel = new QLabel(QStringLiteral("0:00:00.00"), this);
    m_timecodeLabel->setStyleSheet(QStringLiteral(
        "color: #2D8CEB; font-family: monospace; font-size: 13px; font-weight: 700;"
    ));

    auto* prevBtn = new QPushButton(QStringLiteral("< Frame"), this);
    m_playButton = new QPushButton(QStringLiteral("Play"), this);
    auto* nextBtn = new QPushButton(QStringLiteral("Frame >"), this);

    auto* zoomCombo = new QComboBox(this);
    zoomCombo->addItems({QStringLiteral("Fit"), QStringLiteral("50%"), QStringLiteral("100%"), QStringLiteral("200%")});

    transportBar->addWidget(m_timecodeLabel);
    transportBar->addStretch();
    transportBar->addWidget(prevBtn);
    transportBar->addWidget(m_playButton);
    transportBar->addWidget(nextBtn);
    transportBar->addStretch();
    transportBar->addWidget(zoomCombo);

    rootLayout->addLayout(transportBar);
}

void ProgramMonitorPanel::setPreviewSubtitleText(const QString& text) {
    m_subtitleOverlayLabel->setText(text);
    m_subtitleOverlayLabel->setVisible(!text.trimmed().isEmpty());
}

void ProgramMonitorPanel::setTimecode(const QString& timecode) {
    m_timecodeLabel->setText(timecode);
}

void ProgramMonitorPanel::setResolution(int width, int height) {
    m_resolutionBadge->setText(
        QStringLiteral("%1 x %2 | libmpv + libass (Phase 2)").arg(width).arg(height)
    );
}

} // namespace aegicut::ui

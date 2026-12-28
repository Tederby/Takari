#include "ui/ProgramMonitorPanel.hpp"

#include "core/AssTime.hpp"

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

    m_speedBadge = new QLabel(QStringLiteral("1.0x"), this);
    m_speedBadge->setStyleSheet(QStringLiteral("color: #2D8CEB; font-size: 11px; font-weight: 600; padding: 1px 5px; background: #1E2A38; border-radius: 3px;"));

    m_loopBadge = new QLabel(QString(), this);
    m_loopBadge->setStyleSheet(QStringLiteral("color: #EBB955; font-size: 11px;"));
    m_loopBadge->setVisible(false);

    m_resolutionBadge = new QLabel(QStringLiteral("1920 x 1080 | libmpv + libass"), this);
    m_resolutionBadge->setStyleSheet(QStringLiteral("color: #888888; font-size: 11px;"));

    topBar->addWidget(titleLabel);
    topBar->addWidget(m_speedBadge);
    topBar->addWidget(m_loopBadge);
    topBar->addStretch();
    topBar->addWidget(m_resolutionBadge);
    rootLayout->addLayout(topBar);

    // Dark 16:9 viewport stack: page 0 = No-Media Placeholder, page 1 = libmpv OpenGL surface
    auto* viewportFrame = new QFrame(this);
    viewportFrame->setObjectName(QStringLiteral("programViewport"));
    viewportFrame->setMinimumHeight(200);
    viewportFrame->setStyleSheet(QStringLiteral(
        "QFrame#programViewport { background-color: #0B0B0B; border: 1px solid #2A2A2A; border-radius: 2px; }"
    ));
    auto* frameLayout = new QVBoxLayout(viewportFrame);
    frameLayout->setContentsMargins(0, 0, 0, 0);

    m_viewportStack = new QStackedWidget(viewportFrame);

    // Page 0: Placeholder + text preview overlay when no video is loaded
    auto* placeholderPage = new QWidget(m_viewportStack);
    auto* placeholderLayout = new QVBoxLayout(placeholderPage);
    placeholderLayout->setContentsMargins(16, 16, 16, 16);

    m_viewportLabel = new QLabel(
        QStringLiteral("No Video / Audio Loaded\nFile -> Open Video/Audio (Ctrl+Shift+O) to preview with libmpv + libass"),
        placeholderPage
    );
    m_viewportLabel->setAlignment(Qt::AlignCenter);
    m_viewportLabel->setStyleSheet(QStringLiteral("color: #666666; background: transparent;"));

    m_subtitleOverlayLabel = new QLabel(QString(), placeholderPage);
    m_subtitleOverlayLabel->setAlignment(Qt::AlignCenter);
    m_subtitleOverlayLabel->setWordWrap(true);
    m_subtitleOverlayLabel->setStyleSheet(QStringLiteral(
        "color: #FFFFFF; background-color: rgba(0, 0, 0, 150); padding: 6px 12px; font-size: 15px; font-weight: 600; border-radius: 3px;"
    ));
    m_subtitleOverlayLabel->setVisible(false);

    placeholderLayout->addStretch();
    placeholderLayout->addWidget(m_viewportLabel);
    placeholderLayout->addStretch();
    placeholderLayout->addWidget(m_subtitleOverlayLabel);

    // Page 1: Live libmpv OpenGL video + libass subtitle widget
    m_videoWidget = new media::MpvVideoWidget(m_viewportStack);

    m_viewportStack->addWidget(placeholderPage);
    m_viewportStack->addWidget(m_videoWidget);
    m_viewportStack->setCurrentIndex(0);

    frameLayout->addWidget(m_viewportStack);
    rootLayout->addWidget(viewportFrame, 1);

    // Transport bar
    auto* transportBar = new QHBoxLayout();
    transportBar->setSpacing(6);

    m_timecodeLabel = new QLabel(QStringLiteral("0:00:00.00"), this);
    m_timecodeLabel->setStyleSheet(QStringLiteral(
        "color: #2D8CEB; font-family: monospace; font-size: 13px; font-weight: 700;"
    ));

    auto* prev5Btn = new QPushButton(QStringLiteral("<< 5f"), this);
    auto* prevBtn = new QPushButton(QStringLiteral("< Frame"), this);
    m_playButton = new QPushButton(QStringLiteral("Play"), this);
    auto* nextBtn = new QPushButton(QStringLiteral("Frame >"), this);
    auto* next5Btn = new QPushButton(QStringLiteral("5f >>"), this);

    auto* zoomCombo = new QComboBox(this);
    zoomCombo->addItems({QStringLiteral("Fit"), QStringLiteral("50%"), QStringLiteral("100%"), QStringLiteral("200%")});

    transportBar->addWidget(m_timecodeLabel);
    transportBar->addStretch();
    transportBar->addWidget(prev5Btn);
    transportBar->addWidget(prevBtn);
    transportBar->addWidget(m_playButton);
    transportBar->addWidget(nextBtn);
    transportBar->addWidget(next5Btn);
    transportBar->addStretch();
    transportBar->addWidget(zoomCombo);

    rootLayout->addLayout(transportBar);

    connect(prev5Btn, &QPushButton::clicked, this, [this]() { stepFrames(-5); });
    connect(prevBtn, &QPushButton::clicked, this, [this]() { stepFrames(-1); });
    connect(m_playButton, &QPushButton::clicked, this, &ProgramMonitorPanel::togglePlayPause);
    connect(nextBtn, &QPushButton::clicked, this, [this]() { stepFrames(1); });
    connect(next5Btn, &QPushButton::clicked, this, [this]() { stepFrames(5); });

    connect(m_videoWidget, &media::MpvVideoWidget::positionChanged, this, [this](int64_t ms) {
        m_timecodeLabel->setText(QString::fromStdString(core::AssTime(ms).toString()));
        emit positionChanged(ms);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::durationChanged, this, &ProgramMonitorPanel::durationChanged);
    connect(m_videoWidget, &media::MpvVideoWidget::pausedChanged, this, [this](bool paused) {
        m_playButton->setText(paused ? QStringLiteral("Play") : QStringLiteral("Pause"));
        emit pausedChanged(paused);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::videoResolutionChanged, this, &ProgramMonitorPanel::setResolution);
    connect(m_videoWidget, &media::MpvVideoWidget::playbackSpeedChanged, this, &ProgramMonitorPanel::setPlaybackSpeedBadge);
}

void ProgramMonitorPanel::setPreviewSubtitleText(const QString& text) {
    m_subtitleOverlayLabel->setText(text);
    m_subtitleOverlayLabel->setVisible(!text.trimmed().isEmpty());
}

void ProgramMonitorPanel::setTimecode(const QString& timecode) {
    m_timecodeLabel->setText(timecode);
}

void ProgramMonitorPanel::setResolution(int width, int height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    m_resolutionBadge->setText(
        QStringLiteral("%1 x %2 | libmpv + libass").arg(width).arg(height)
    );
}

void ProgramMonitorPanel::setPlaybackSpeedBadge(double speed) {
    m_speedBadge->setText(QStringLiteral("%1x").arg(speed, 0, 'f', 1));
}

void ProgramMonitorPanel::setLoopRangeBadge(int64_t inMs, int64_t outMs) {
    if (inMs >= 0 && outMs > inMs) {
        m_loopBadge->setText(QStringLiteral("Loop %1 - %2")
                                 .arg(QString::fromStdString(core::AssTime(inMs).toString()),
                                      QString::fromStdString(core::AssTime(outMs).toString())));
        m_loopBadge->setVisible(true);
    } else {
        m_loopBadge->setVisible(false);
    }
}

bool ProgramMonitorPanel::loadMedia(const QString& filePath) {
    if (!m_videoWidget || !m_videoWidget->loadMedia(filePath)) {
        return false;
    }
    m_viewportStack->setCurrentIndex(1);
    emit mediaLoaded(filePath);
    return true;
}

void ProgramMonitorPanel::updateAssSubtitleContent(const QByteArray& assUtf8) {
    if (m_videoWidget) {
        m_videoWidget->updateAssSubtitleContent(assUtf8);
    }
}

void ProgramMonitorPanel::togglePlayPause() {
    if (m_videoWidget) {
        m_videoWidget->togglePlayPause();
    }
}

void ProgramMonitorPanel::setPaused(bool paused) {
    if (m_videoWidget) {
        m_videoWidget->setPaused(paused);
    }
}

void ProgramMonitorPanel::seekMs(int64_t ms) {
    if (m_videoWidget) {
        m_videoWidget->seekMs(ms);
    }
}

void ProgramMonitorPanel::stepFrames(int delta) {
    if (m_videoWidget) {
        m_videoWidget->stepFrames(delta);
    }
}

void ProgramMonitorPanel::setPlaybackSpeed(double speed) {
    if (m_videoWidget) {
        m_videoWidget->setPlaybackSpeed(speed);
    }
}

bool ProgramMonitorPanel::isMediaLoaded() const noexcept {
    return m_videoWidget && m_videoWidget->isMediaLoaded();
}

bool ProgramMonitorPanel::isPaused() const noexcept {
    return !m_videoWidget || m_videoWidget->isPaused();
}

int64_t ProgramMonitorPanel::positionMs() const noexcept {
    return m_videoWidget ? m_videoWidget->positionMs() : 0;
}

} // namespace aegicut::ui

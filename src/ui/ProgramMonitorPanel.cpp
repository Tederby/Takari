#include "ui/ProgramMonitorPanel.hpp"

#include "core/AssTime.hpp"

#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

namespace aegicut::ui {

namespace {

QString formatAudioTrackLabel(const media::AudioTrackInfo& track) {
    QString label = QStringLiteral("A%1").arg(track.mpvTrackId);
    if (!track.language.isEmpty()) {
        label += QStringLiteral(": %1").arg(track.language);
    }
    if (!track.title.isEmpty()) {
        label += QStringLiteral(" - %1").arg(track.title);
    }
    QStringList tech;
    if (!track.codecName.isEmpty()) {
        tech.push_back(track.codecName.toUpper());
    }
    if (track.channels > 0) {
        tech.push_back(QStringLiteral("%1ch").arg(track.channels));
    }
    if (!tech.isEmpty()) {
        label += QStringLiteral(" (%1)").arg(tech.join(QStringLiteral(" ")));
    }
    return label;
}

} // namespace

ProgramMonitorPanel::ProgramMonitorPanel(QWidget* parent)
    : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(6, 6, 6, 6);
    rootLayout->setSpacing(6);

    // Top HUD bar — quiet monospaced metadata styled via takari_dark.qss
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);
    auto* titleLabel = new QLabel(QStringLiteral("Program Monitor"), this);
    titleLabel->setObjectName(QStringLiteral("panelTitle"));

    m_speedBadge = new QLabel(QStringLiteral("1.0x"), this);
    m_speedBadge->setProperty("badge", QStringLiteral("accent"));

    m_frameBadge = new QLabel(QString(), this);
    m_frameBadge->setProperty("badge", QStringLiteral("info"));
    m_frameBadge->setVisible(false);

    m_fontsBadge = new QLabel(QString(), this);
    m_fontsBadge->setProperty("badge", QStringLiteral("ok"));
    m_fontsBadge->setVisible(false);

    m_loopBadge = new QLabel(QString(), this);
    m_loopBadge->setProperty("badge", QStringLiteral("warn"));
    m_loopBadge->setVisible(false);

    m_resolutionBadge = new QLabel(QStringLiteral("1920 x 1080 • libmpv + libass"), this);
    m_resolutionBadge->setObjectName(QStringLiteral("subtleLabel"));

    topBar->addWidget(titleLabel);
    topBar->addWidget(m_speedBadge);
    topBar->addWidget(m_frameBadge);
    topBar->addWidget(m_fontsBadge);
    topBar->addWidget(m_loopBadge);
    topBar->addStretch();
    topBar->addWidget(m_resolutionBadge);
    rootLayout->addLayout(topBar);

    // Fatal media/OpenGL error banner (hidden unless a fatal playback/init error occurs)
    m_errorBanner = new QLabel(QString(), this);
    m_errorBanner->setObjectName(QStringLiteral("mediaErrorBanner"));
    m_errorBanner->setWordWrap(true);
    m_errorBanner->setVisible(false);
    rootLayout->addWidget(m_errorBanner);

    // Dark 16:9 viewport stack: page 0 = No-Media Placeholder, page 1 = libmpv OpenGL surface
    m_viewportFrame = new QFrame(this);
    m_viewportFrame->setObjectName(QStringLiteral("programViewport"));
    m_viewportFrame->setMinimumHeight(200);
    auto* frameLayout = new QVBoxLayout(m_viewportFrame);
    frameLayout->setContentsMargins(0, 0, 0, 0);

    m_viewportStack = new QStackedWidget(m_viewportFrame);

    // Page 0: Placeholder + text preview overlay when no video is loaded
    auto* placeholderPage = new QWidget(m_viewportStack);
    auto* placeholderLayout = new QVBoxLayout(placeholderPage);
    placeholderLayout->setContentsMargins(16, 16, 16, 16);

    m_viewportLabel = new QLabel(
        QStringLiteral("No Video / Audio Loaded\nDrop media here or press Ctrl+Shift+O to open video/audio"),
        placeholderPage
    );
    m_viewportLabel->setObjectName(QStringLiteral("viewportPlaceholder"));
    m_viewportLabel->setAlignment(Qt::AlignCenter);

    m_subtitleOverlayLabel = new QLabel(QString(), placeholderPage);
    m_subtitleOverlayLabel->setObjectName(QStringLiteral("subtitleOverlayLabel"));
    m_subtitleOverlayLabel->setAlignment(Qt::AlignCenter);
    m_subtitleOverlayLabel->setWordWrap(true);
    m_subtitleOverlayLabel->setVisible(false);

    placeholderLayout->addStretch();
    placeholderLayout->addWidget(m_viewportLabel);
    placeholderLayout->addStretch();
    placeholderLayout->addWidget(m_subtitleOverlayLabel);

    // Page 1: Live libmpv OpenGL video + libass subtitle widget
    // Under headless offscreen QPA (Qt 6.4), attaching a QOpenGLWidget child taints
    // the top-level QWidgetRepaintManager with RHI compositing and segfaults in rhiFlush()
    // on expose. Keep MpvVideoWidget unparented (still live for state/API) in offscreen mode.
    const bool isOffscreen = (QGuiApplication::platformName() == QLatin1String("offscreen"));
    m_viewportStack->addWidget(placeholderPage);
    if (isOffscreen) {
        m_videoWidget = new media::MpvVideoWidget(nullptr);
        auto* offscreenVideoPage = new QWidget(m_viewportStack);
        m_viewportStack->addWidget(offscreenVideoPage);
    } else {
        m_videoWidget = new media::MpvVideoWidget(m_viewportStack);
        m_viewportStack->addWidget(m_videoWidget);
    }
    m_viewportStack->setCurrentIndex(0);

    frameLayout->addWidget(m_viewportStack);
    rootLayout->addWidget(m_viewportFrame, 1);

    // Transport bar — monochrome vector SVG icons + tabular monospace timecode
    auto* transportBar = new QHBoxLayout();
    transportBar->setSpacing(4);

    m_timecodeLabel = new QLabel(QStringLiteral("0:00:00.00"), this);
    m_timecodeLabel->setObjectName(QStringLiteral("timecodeLabel"));

    auto makeTransportBtn = [this](const QString& iconPath, const QString& fallback, const QString& tip) {
        auto* btn = new QPushButton(this);
        btn->setProperty("transport", true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        const QIcon ic(iconPath);
        if (!ic.isNull()) {
            btn->setIcon(ic);
            btn->setIconSize(QSize(15, 15));
        } else {
            btn->setText(fallback);
        }
        return btn;
    };

    auto* prev5Btn = makeTransportBtn(
        QStringLiteral(":/icons/prev-5f.svg"), QStringLiteral("<<"),
        QStringLiteral("<b>Step Back 5 Frames</b> (Shift+Left)")
    );
    auto* prevBtn = makeTransportBtn(
        QStringLiteral(":/icons/prev-frame.svg"), QStringLiteral("<"),
        QStringLiteral("<b>Step Back 1 Frame</b> (Left)")
    );
    m_playButton = makeTransportBtn(
        QStringLiteral(":/icons/play.svg"), QStringLiteral("Play"),
        QStringLiteral("<b>Play / Pause</b> (Space)")
    );
    auto* nextBtn = makeTransportBtn(
        QStringLiteral(":/icons/next-frame.svg"), QStringLiteral(">"),
        QStringLiteral("<b>Step Forward 1 Frame</b> (Right)")
    );
    auto* next5Btn = makeTransportBtn(
        QStringLiteral(":/icons/next-5f.svg"), QStringLiteral(">>"),
        QStringLiteral("<b>Step Forward 5 Frames</b> (Shift+Right)")
    );

    m_audioTrackCombo = new QComboBox(this);
    m_audioTrackCombo->setToolTip(QStringLiteral("Select Audio Track (MKV Multi-Audio)"));
    m_audioTrackCombo->setMaximumWidth(210);
    m_audioTrackCombo->setVisible(false);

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
    transportBar->addWidget(m_audioTrackCombo);
    transportBar->addWidget(zoomCombo);

    rootLayout->addLayout(transportBar);

    connect(prev5Btn, &QPushButton::clicked, this, [this]() { stepFrames(-5); });
    connect(prevBtn, &QPushButton::clicked, this, [this]() { stepFrames(-1); });
    connect(m_playButton, &QPushButton::clicked, this, &ProgramMonitorPanel::togglePlayPause);
    connect(nextBtn, &QPushButton::clicked, this, [this]() { stepFrames(1); });
    connect(next5Btn, &QPushButton::clicked, this, [this]() { stepFrames(5); });

    connect(m_audioTrackCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0) {
            return;
        }
        const int trackId = m_audioTrackCombo->itemData(idx).toInt();
        if (trackId > 0) {
            emit audioTrackSelected(trackId);
        }
    });

    connect(m_videoWidget, &media::MpvVideoWidget::positionChanged, this, [this](int64_t ms) {
        m_timecodeLabel->setText(QString::fromStdString(core::AssTime(ms).toString()));
        updateFrameBadge();
        emit positionChanged(ms);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::durationChanged, this, &ProgramMonitorPanel::durationChanged);
    connect(m_videoWidget, &media::MpvVideoWidget::pausedChanged, this, [this](bool paused) {
        const QIcon ic(paused ? QStringLiteral(":/icons/play.svg") : QStringLiteral(":/icons/pause.svg"));
        if (!ic.isNull()) {
            m_playButton->setIcon(ic);
            m_playButton->setText(QString());
        } else {
            m_playButton->setText(paused ? QStringLiteral("Play") : QStringLiteral("Pause"));
        }
        emit pausedChanged(paused);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::videoResolutionChanged, this, &ProgramMonitorPanel::setResolution);
    connect(m_videoWidget, &media::MpvVideoWidget::playbackSpeedChanged, this, &ProgramMonitorPanel::setPlaybackSpeedBadge);
    connect(m_videoWidget, &media::MpvVideoWidget::audioTracksChanged, this, &ProgramMonitorPanel::setAudioTracks);
    connect(m_videoWidget, &media::MpvVideoWidget::activeAudioTrackChanged, this, &ProgramMonitorPanel::setActiveAudioTrack);
    connect(m_videoWidget, &media::MpvVideoWidget::mediaError, this, &ProgramMonitorPanel::showMediaError);
    connect(m_videoWidget, &media::MpvVideoWidget::mediaDiagnostic, this, &ProgramMonitorPanel::showMediaDiagnostic);
    connect(m_videoWidget, &media::MpvVideoWidget::mediaErrorCleared, this, &ProgramMonitorPanel::clearMediaError);
}

ProgramMonitorPanel::~ProgramMonitorPanel() {
    if (m_videoWidget && !m_videoWidget->parent()) {
        delete m_videoWidget;
        m_videoWidget = nullptr;
    }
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

void ProgramMonitorPanel::setEmbeddedFontCount(int count) {
    if (count > 0) {
        m_fontsBadge->setText(QStringLiteral("%1 MKV Font%2").arg(count).arg(count == 1 ? QString() : QStringLiteral("s")));
        m_fontsBadge->setToolTip(QStringLiteral("Embedded MKV fonts loaded into libass renderer"));
        m_fontsBadge->setVisible(true);
    } else {
        m_fontsBadge->setVisible(false);
    }
}

void ProgramMonitorPanel::setFrameTimeIndex(core::FrameTimeIndex index) {
    if (m_videoWidget) {
        m_videoWidget->setFrameTimeIndex(std::move(index));
    }
    updateFrameBadge();
}

void ProgramMonitorPanel::setHwDecMode(media::HwDecMode mode) {
    if (m_videoWidget) {
        m_videoWidget->setHwDecMode(mode);
    }
}

void ProgramMonitorPanel::setAudioTracks(const QVector<media::AudioTrackInfo>& tracks, int activeTrackId) {
    const QSignalBlocker blocker(m_audioTrackCombo);
    m_audioTrackCombo->clear();

    int selectedComboIdx = -1;
    for (int i = 0; i < tracks.size(); ++i) {
        const auto& track = tracks[i];
        m_audioTrackCombo->addItem(formatAudioTrackLabel(track), track.mpvTrackId);
        if (track.mpvTrackId == activeTrackId) {
            selectedComboIdx = i;
        }
    }

    if (selectedComboIdx >= 0) {
        m_audioTrackCombo->setCurrentIndex(selectedComboIdx);
    } else if (m_audioTrackCombo->count() > 0) {
        m_audioTrackCombo->setCurrentIndex(0);
    }
    m_audioTrackCombo->setVisible(m_audioTrackCombo->count() > 0);
}

void ProgramMonitorPanel::setActiveAudioTrack(int mpvTrackId) {
    const QSignalBlocker blocker(m_audioTrackCombo);
    for (int i = 0; i < m_audioTrackCombo->count(); ++i) {
        if (m_audioTrackCombo->itemData(i).toInt() == mpvTrackId) {
            m_audioTrackCombo->setCurrentIndex(i);
            break;
        }
    }
}

void ProgramMonitorPanel::showMediaError(const QString& errorMessage) {
    if (errorMessage.trimmed().isEmpty()) {
        return;
    }
    m_errorBanner->setText(QStringLiteral("Media Diagnostic: %1").arg(errorMessage));
    m_errorBanner->setVisible(true);
    emit mediaError(errorMessage);
}

void ProgramMonitorPanel::showMediaDiagnostic(const QString& diagnosticMessage) {
    if (diagnosticMessage.trimmed().isEmpty()) {
        return;
    }
    m_lastDiagnostic = diagnosticMessage;
    if (m_resolutionBadge) {
        m_resolutionBadge->setToolTip(QStringLiteral("Last renderer diagnostic:\n%1").arg(diagnosticMessage));
    }
    emit mediaDiagnostic(diagnosticMessage);
}

void ProgramMonitorPanel::clearMediaError() {
    m_errorBanner->clear();
    m_errorBanner->setVisible(false);
    m_lastDiagnostic.clear();
    if (m_resolutionBadge) {
        m_resolutionBadge->setToolTip(QString());
    }
}

void ProgramMonitorPanel::updateFrameBadge() {
    if (!m_videoWidget || !m_videoWidget->isMediaLoaded()) {
        m_frameBadge->setVisible(false);
        return;
    }
    const auto& idx = m_videoWidget->frameTimeIndex();
    if (!idx.empty()) {
        const size_t cur = m_videoWidget->currentFrameIndex();
        const QString mode = idx.isVfr() ? QStringLiteral("VFR") : QStringLiteral("CFR");
        m_frameBadge->setText(
            QStringLiteral("F %1/%2 | %3").arg(cur).arg(idx.frameCount()).arg(mode)
        );
        m_frameBadge->setVisible(true);
    } else {
        m_frameBadge->setText(QStringLiteral("F %1").arg(m_videoWidget->currentFrameIndex()));
        m_frameBadge->setVisible(true);
    }
}

bool ProgramMonitorPanel::loadMedia(const QString& filePath) {
    if (!m_videoWidget) {
        return false;
    }
    clearMediaError();
    setEmbeddedFontCount(0);
    setAudioTracks({}, 0);

    // Reveal the QOpenGLWidget BEFORE calling loadMedia() so Qt initializes its
    // OpenGL context promptly instead of racing hidden behind page 0.
    m_viewportStack->setCurrentIndex(1);
    if (!m_videoWidget->loadMedia(filePath)) {
        m_viewportStack->setCurrentIndex(0);
        return false;
    }
    updateFrameBadge();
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

int64_t ProgramMonitorPanel::precisePositionMs() const {
    return m_videoWidget ? m_videoWidget->precisePositionMs() : 0;
}

} // namespace aegicut::ui

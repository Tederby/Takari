#pragma once

#include "core/FrameTimeIndex.hpp"
#include "media/MpvVideoWidget.hpp"

#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVector>
#include <QWidget>

#include <cstdint>

namespace aegicut::ui {

class ProgramMonitorPanel : public QWidget {
    Q_OBJECT

public:
    explicit ProgramMonitorPanel(QWidget* parent = nullptr);
    ~ProgramMonitorPanel() override;

    void setPreviewSubtitleText(const QString& text);
    void setTimecode(const QString& timecode);
    void setResolution(int width, int height);
    void setPlaybackSpeedBadge(double speed);
    void setLoopRangeBadge(int64_t inMs, int64_t outMs);
    void setEmbeddedFontCount(int count);

    void setFrameTimeIndex(core::FrameTimeIndex index);
    void setHwDecMode(media::HwDecMode mode);
    void setAudioTracks(const QVector<media::AudioTrackInfo>& tracks, int activeTrackId);
    void setActiveAudioTrack(int mpvTrackId);

    void showMediaError(const QString& errorMessage);
    void showMediaDiagnostic(const QString& diagnosticMessage);
    void clearMediaError();
    [[nodiscard]] const QString& lastDiagnosticMessage() const noexcept { return m_lastDiagnostic; }

    bool loadMedia(const QString& filePath);
    void updateAssSubtitleContent(const QByteArray& assUtf8);

    void togglePlayPause();
    void setPaused(bool paused);
    void seekMs(int64_t ms);
    void stepFrames(int delta);
    void setPlaybackSpeed(double speed);

    [[nodiscard]] media::MpvVideoWidget* videoWidget() const noexcept { return m_videoWidget; }
    [[nodiscard]] QLabel* errorBanner() const noexcept { return m_errorBanner; }
    [[nodiscard]] QComboBox* audioTrackCombo() const noexcept { return m_audioTrackCombo; }
    [[nodiscard]] QLabel* frameBadge() const noexcept { return m_frameBadge; }
    [[nodiscard]] QLabel* fontsBadge() const noexcept { return m_fontsBadge; }
    [[nodiscard]] QFrame* viewportFrame() const noexcept { return m_viewportFrame; }
    [[nodiscard]] bool isMediaLoaded() const noexcept;
    [[nodiscard]] bool isPaused() const noexcept;
    [[nodiscard]] int64_t positionMs() const noexcept;
    [[nodiscard]] int64_t precisePositionMs() const;

signals:
    void positionChanged(int64_t positionMs);
    void durationChanged(int64_t durationMs);
    void pausedChanged(bool paused);
    void mediaLoaded(const QString& filePath);
    void audioTrackSelected(int mpvTrackId);
    void mediaError(const QString& errorMessage);
    void mediaDiagnostic(const QString& diagnosticMessage);

private:
    void updateFrameBadge();

    QLabel* m_resolutionBadge{nullptr};
    QLabel* m_speedBadge{nullptr};
    QLabel* m_frameBadge{nullptr};
    QLabel* m_fontsBadge{nullptr};
    QLabel* m_loopBadge{nullptr};
    QLabel* m_errorBanner{nullptr};
    QFrame* m_viewportFrame{nullptr};
    QString m_lastDiagnostic;
    QStackedWidget* m_viewportStack{nullptr};
    QLabel* m_viewportLabel{nullptr};
    QLabel* m_subtitleOverlayLabel{nullptr};
    media::MpvVideoWidget* m_videoWidget{nullptr};
    QLabel* m_timecodeLabel{nullptr};
    QPushButton* m_playButton{nullptr};
    QComboBox* m_audioTrackCombo{nullptr};
};

} // namespace aegicut::ui

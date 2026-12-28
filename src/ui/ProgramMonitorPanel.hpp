#pragma once

#include "media/MpvVideoWidget.hpp"

#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QWidget>

#include <cstdint>

namespace aegicut::ui {

class ProgramMonitorPanel : public QWidget {
    Q_OBJECT

public:
    explicit ProgramMonitorPanel(QWidget* parent = nullptr);

    void setPreviewSubtitleText(const QString& text);
    void setTimecode(const QString& timecode);
    void setResolution(int width, int height);
    void setPlaybackSpeedBadge(double speed);
    void setLoopRangeBadge(int64_t inMs, int64_t outMs);

    bool loadMedia(const QString& filePath);
    void updateAssSubtitleContent(const QByteArray& assUtf8);

    void togglePlayPause();
    void setPaused(bool paused);
    void seekMs(int64_t ms);
    void stepFrames(int delta);
    void setPlaybackSpeed(double speed);

    [[nodiscard]] media::MpvVideoWidget* videoWidget() const noexcept { return m_videoWidget; }
    [[nodiscard]] bool isMediaLoaded() const noexcept;
    [[nodiscard]] bool isPaused() const noexcept;
    [[nodiscard]] int64_t positionMs() const noexcept;

signals:
    void positionChanged(int64_t positionMs);
    void durationChanged(int64_t durationMs);
    void pausedChanged(bool paused);
    void mediaLoaded(const QString& filePath);

private:
    QLabel* m_resolutionBadge{nullptr};
    QLabel* m_speedBadge{nullptr};
    QLabel* m_loopBadge{nullptr};
    QStackedWidget* m_viewportStack{nullptr};
    QLabel* m_viewportLabel{nullptr};
    QLabel* m_subtitleOverlayLabel{nullptr};
    media::MpvVideoWidget* m_videoWidget{nullptr};
    QLabel* m_timecodeLabel{nullptr};
    QPushButton* m_playButton{nullptr};
};

} // namespace aegicut::ui

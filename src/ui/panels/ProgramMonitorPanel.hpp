#pragma once

#include "core/FrameTimeIndex.hpp"
#include "media/AudioScrubEngine.hpp"
#include "media/MpvVideoWidget.hpp"
#include "ui/app/AppTool.hpp"
#include "ui/widgets/VideoOverlayWidget.hpp"

#include <QButtonGroup>
#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QStackedWidget>
#include <QVector>
#include <QWidget>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace aegicut::ui {

class KeymapRegistry;

// Premiere Pro-style independent mini scrub timeline inside Program Monitor.
// Displays full media/sequence span regardless of Sequence Timeline zoom level.
class MonitorScrubBar : public QWidget {
    Q_OBJECT

public:
    explicit MonitorScrubBar(QWidget* parent = nullptr);

    void setDurationMs(int64_t durationMs);
    void setPositionMs(int64_t positionMs);
    void setLoopRange(int64_t inMs, int64_t outMs);
    [[nodiscard]] int64_t durationMs() const noexcept { return m_durationMs; }
    [[nodiscard]] int64_t positionMs() const noexcept { return m_positionMs; }
    [[nodiscard]] bool isDragging() const noexcept { return m_dragging; }

signals:
    void seekRequested(int64_t ms);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] int64_t xToMs(int x) const noexcept;
    [[nodiscard]] int msToX(int64_t ms) const noexcept;

    int64_t m_durationMs{30000};
    int64_t m_positionMs{0};
    int64_t m_loopInMs{-1};
    int64_t m_loopOutMs{-1};
    bool m_dragging{false};
};

class ProgramMonitorPanel : public QWidget {
    Q_OBJECT

public:
    explicit ProgramMonitorPanel(QWidget* parent = nullptr);
    ~ProgramMonitorPanel() override;

    void setPreviewSubtitleText(const QString& text);
    void setTimecode(const QString& timecode);
    void setTimelineDurationMs(int64_t durationMs);
    void setResolution(int width, int height);
    void setScriptResolution(int playResX, int playResY);
    void bindVisualOverlay(SubtitleTableModel* model, QUndoStack* undoStack);
    void setVisualSelectionModel(SubtitleSelectionModel* selectionModel);
    void setVisualActiveRow(int row);
    void setVisualSelectedRows(const std::vector<int>& rows, int primaryRow);
    void setVisualToolbarVisible(bool visible);
    void setVisualToolMode(VisualToolMode mode);
    void setActiveAppTool(AppTool tool);
    [[nodiscard]] AppTool activeAppTool() const noexcept { return m_activeAppTool; }
    void updateToolTooltips(const KeymapRegistry& keymap);
    void setVisualToolRailExpanded(bool expanded);
    [[nodiscard]] bool isVisualToolRailExpanded() const noexcept { return m_visualToolRailExpanded; }
    [[nodiscard]] QWidget* visualToolRail() const noexcept { return m_visualToolRail; }
    [[nodiscard]] QPushButton* visualToolButton(AppTool tool) const noexcept;
    [[nodiscard]] QPushButton* visualToolsToggleButton() const noexcept { return m_visualToolsToggleBtn; }
    void setPlaybackSpeedBadge(double speed);
    void setLoopRangeBadge(int64_t inMs, int64_t outMs);
    void setEmbeddedFontCount(int count);
    void setGuidesVisible(bool visible);
    [[nodiscard]] bool isGuidesVisible() const noexcept { return m_guidesVisible; }
    void copyVideoCoordsAt(const QPointF& widgetPos);

    void setFrameTimeIndex(core::FrameTimeIndex index);
    void setHwDecMode(media::HwDecMode mode);
    void setAudioTracks(const QVector<media::AudioTrackInfo>& tracks, int activeTrackId);
    void setActiveAudioTrack(int mpvTrackId);

    void showMediaError(const QString& errorMessage);
    void showMediaDiagnostic(const QString& diagnosticMessage);
    void clearMediaError();
    void setPanelFocused(bool focused);
    [[nodiscard]] const QString& lastDiagnosticMessage() const noexcept { return m_lastDiagnostic; }

    bool loadMedia(const QString& filePath);
    void updateAssSubtitleContent(const QByteArray& assUtf8);

    void togglePlayPause();
    void setPaused(bool paused);
    void seekMs(int64_t ms);
    void setAudioScrubbingEnabled(bool enabled);
    [[nodiscard]] bool isAudioScrubbingEnabled() const noexcept;
    void setAudioScrubData(int sampleRate, std::shared_ptr<const std::vector<int16_t>> pcm16);
    void scrubAudioAtMs(int64_t ms, int burstMs = 70);
    void playAudioSliceMs(int64_t startMs, int64_t endMs);
    void stopAudioSlice();
    [[nodiscard]] int64_t lastAudioSliceStartMs() const noexcept { return m_lastAudioSliceStartMs; }
    [[nodiscard]] int64_t lastAudioSliceEndMs() const noexcept { return m_lastAudioSliceEndMs; }
    [[nodiscard]] int audioSlicePlayCount() const noexcept { return m_audioSlicePlayCount; }
    void setVocalFocusEnabled(bool enabled);
    [[nodiscard]] bool isVocalFocusEnabled() const noexcept;
    void stepFrames(int delta);
    void setPlaybackSpeed(double speed);
    [[nodiscard]] double playbackSpeed() const noexcept;

    void setHandPanActive(bool active);
    [[nodiscard]] bool isHandPanActive() const noexcept { return m_handPanActive; }
    void setZoomFit();
    void setZoomPercent(double percent);
    [[nodiscard]] bool isFitToViewport() const noexcept { return m_fitToViewport; }
    [[nodiscard]] double zoomPercent() const noexcept { return m_zoomPercent; }
    [[nodiscard]] double currentZoomFactor() const noexcept { return m_currentZoomFactor; }
    [[nodiscard]] double currentPanX() const noexcept { return m_panX; }
    [[nodiscard]] double currentPanY() const noexcept { return m_panY; }

    [[nodiscard]] media::MpvVideoWidget* videoWidget() const noexcept { return m_videoWidget; }
    [[nodiscard]] VideoOverlayWidget* visualOverlay() const noexcept { return m_visualOverlay; }
    [[nodiscard]] QLabel* errorBanner() const noexcept { return m_errorBanner; }
    [[nodiscard]] QComboBox* audioTrackCombo() const noexcept { return m_audioTrackCombo; }
    [[nodiscard]] QComboBox* zoomCombo() const noexcept { return m_zoomCombo; }
    [[nodiscard]] QLabel* frameBadge() const noexcept { return m_frameBadge; }
    [[nodiscard]] QLabel* mediaNameBadge() const noexcept { return m_mediaNameBadge; }
    [[nodiscard]] QLabel* fontsBadge() const noexcept { return m_fontsBadge; }
    [[nodiscard]] QFrame* viewportFrame() const noexcept { return m_viewportFrame; }
    [[nodiscard]] QLineEdit* timecodeEdit() const noexcept { return m_timecodeEdit; }
    [[nodiscard]] MonitorScrubBar* scrubBar() const noexcept { return m_scrubBar; }
    [[nodiscard]] bool isMediaLoaded() const noexcept;
    [[nodiscard]] bool isPaused() const noexcept;
    [[nodiscard]] bool isScrubbing() const noexcept { return m_scrubBar && m_scrubBar->isDragging(); }
    [[nodiscard]] int64_t positionMs() const noexcept;
    [[nodiscard]] int64_t precisePositionMs() const;

signals:
    void appToolSelected(aegicut::ui::AppTool tool);
    void positionChanged(int64_t positionMs);
    void playbackSpeedChanged(double speed);
    void userPlaybackSpeedSelected(double speed);
    void seekRequested(int64_t positionMs);
    void durationChanged(int64_t durationMs);
    void pausedChanged(bool paused);
    void mediaLoaded(const QString& filePath);
    void audioTrackSelected(int mpvTrackId);
    void mediaError(const QString& errorMessage);
    void mediaDiagnostic(const QString& diagnosticMessage);
    void openMediaRequested();
    void openSubtitleRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateFrameBadge();
    void applyCustomZoom(double log2Zoom);
    void recomputeZoomForViewport();
    void setViewportPan(double panX, double panY);
    void computeScaledVideoMetrics(double& outScaledW, double& outScaledH, double& outMaxPanX, double& outMaxPanY) const noexcept;
    [[nodiscard]] bool isViewportEventTarget(const QObject* watched) const noexcept;
    void applyViewportCursor(Qt::CursorShape cursor);

    QLabel* m_resolutionBadge{nullptr};
    QLabel* m_mediaNameBadge{nullptr};
    QToolButton* m_speedBadge{nullptr};
    QComboBox* m_zoomCombo{nullptr};
    bool m_handPanActive{false};
    bool m_panningViewport{false};
    QPointF m_panDragOriginGlobal;
    double m_panOriginX{0.0};
    double m_panOriginY{0.0};
    double m_panX{0.0};
    double m_panY{0.0};
    bool m_fitToViewport{true};
    double m_zoomPercent{100.0};
    double m_currentZoomFactor{1.0};
    double m_lastRequestedSpeed{1.0};
    int m_videoWidth{1920};
    int m_videoHeight{1080};
    QLabel* m_frameBadge{nullptr};
    QLabel* m_fontsBadge{nullptr};
    QLabel* m_loopBadge{nullptr};
    QLabel* m_errorBanner{nullptr};
    QFrame* m_viewportFrame{nullptr};
    QWidget* m_visualToolRail{nullptr};
    QButtonGroup* m_visualToolGroup{nullptr};
    std::array<QPushButton*, 6> m_visualToolButtons{};
    QPushButton* m_visualToolsToggleBtn{nullptr};
    AppTool m_activeAppTool{AppTool::Select};
    bool m_visualToolRailExpanded{false};
    QWidget* m_focusBar{nullptr};
    QString m_lastDiagnostic;
    int64_t m_lastDisplayedMs{0};
    QStackedWidget* m_viewportStack{nullptr};
    VideoOverlayWidget* m_visualOverlay{nullptr};
    QWidget* m_visualToolBar{nullptr};
    QLabel* m_visualToolHintLabel{nullptr};
    QPushButton* m_posMoveToggleBtn{nullptr};
    QPushButton* m_clipInvBtn{nullptr};
    QPushButton* m_clipClearBtn{nullptr};
    QComboBox* m_eyedropperChannelCombo{nullptr};
    QLabel* m_viewportLabel{nullptr};
    QLabel* m_subtitleOverlayLabel{nullptr};
    media::MpvVideoWidget* m_videoWidget{nullptr};
    media::AudioScrubEngine m_scrubEngine;
    int64_t m_lastAudioSliceStartMs{-1};
    int64_t m_lastAudioSliceEndMs{-1};
    int m_audioSlicePlayCount{0};
    MonitorScrubBar* m_scrubBar{nullptr};
    QLineEdit* m_timecodeEdit{nullptr};
    QPushButton* m_playButton{nullptr};
    QComboBox* m_audioTrackCombo{nullptr};
    bool m_guidesVisible{false};
    QPushButton* m_guidesBtn{nullptr};
    QWidget* m_guidesOverlay{nullptr};
};

} // namespace aegicut::ui

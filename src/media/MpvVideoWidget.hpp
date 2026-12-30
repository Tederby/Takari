#pragma once

#include "core/FrameTimeIndex.hpp"
#include "media/AudioWaveformExtractor.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QOpenGLWidget>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVector>

#include <cstddef>
#include <cstdint>
#include <memory>

struct mpv_handle;
struct mpv_render_context;

namespace aegicut::media {

enum class HwDecMode {
    AutoCopy, // Default: maximum Windows GPU + 10-bit Hi10P/HEVC compatibility
    AutoSafe, // Zero-copy hardware decode when supported
    Software  // Pure CPU decoding fallback ("no")
};

class MpvVideoWidget : public QOpenGLWidget {
    Q_OBJECT

public:
    explicit MpvVideoWidget(QWidget* parent = nullptr);
    ~MpvVideoWidget() override;

    [[nodiscard]] bool isMediaLoaded() const noexcept { return m_mediaLoaded; }
    [[nodiscard]] bool isPaused() const noexcept { return m_paused; }
    [[nodiscard]] int64_t positionMs() const noexcept { return m_positionMs; }
    [[nodiscard]] int64_t precisePositionMs() const;
    [[nodiscard]] int64_t durationMs() const noexcept { return m_durationMs; }
    [[nodiscard]] double fps() const noexcept { return m_fps; }
    [[nodiscard]] double playbackSpeed() const noexcept { return m_speed; }
    [[nodiscard]] HwDecMode hwDecMode() const noexcept { return m_hwDecMode; }
    [[nodiscard]] int activeAudioTrackId() const noexcept { return m_activeAudioTrackId; }
    [[nodiscard]] const QVector<AudioTrackInfo>& audioTracks() const noexcept { return m_audioTracks; }
    [[nodiscard]] const core::FrameTimeIndex& frameTimeIndex() const noexcept { return m_frameIndex; }
    [[nodiscard]] size_t currentFrameIndex() const noexcept;

    bool loadMedia(const QString& filePath);
    void closeMedia();

    // Syncs live ASS subtitle content to libmpv's embedded libass renderer
    void updateAssSubtitleContent(const QByteArray& assUtf8);

    void setFrameTimeIndex(core::FrameTimeIndex index);
    void setHwDecMode(HwDecMode mode);
    void setAudioTrack(int mpvTrackId);

    void setPaused(bool paused);
    void togglePlayPause();
    void seekMs(int64_t ms);
    void setAudioScrubbingEnabled(bool enabled) noexcept;
    [[nodiscard]] bool isAudioScrubbingEnabled() const noexcept { return m_audioScrubEnabled; }
    void scrubAudioAtMs(int64_t ms, int burstMs = 70);
    void playBoundedSliceMs(int64_t startMs, int64_t endMs);
    void setVocalFocusEnabled(bool enabled);
    [[nodiscard]] bool isVocalFocusEnabled() const noexcept { return m_vocalFocusEnabled; }
    void seekToFrame(size_t frameIndex);
    void stepFrames(int frameDelta);
    void setPlaybackSpeed(double speed);
    void setVideoZoom(double log2Zoom);
    void setVideoPan(double panX, double panY);
    void resetVideoPan();
    [[nodiscard]] double videoPanX() const noexcept { return m_panX; }
    [[nodiscard]] double videoPanY() const noexcept { return m_panY; }

signals:
    void mediaLoadedChanged(bool loaded, const QString& filePath);
    void positionChanged(int64_t positionMs);
    void durationChanged(int64_t durationMs);
    void pausedChanged(bool paused);
    void videoResolutionChanged(int width, int height);
    void playbackSpeedChanged(double speed);
    void hwDecModeChanged(aegicut::media::HwDecMode mode);
    void audioTracksChanged(const QVector<aegicut::media::AudioTrackInfo>& tracks, int activeTrackId);
    void activeAudioTrackChanged(int activeTrackId);
    void mediaError(const QString& errorMessage);
    void mediaDiagnostic(const QString& diagnosticMessage);
    void mediaErrorCleared();

protected:
    void initializeGL() override;
    void paintGL() override;

private:
    static void onMpvWakeup(void* ctx);
    static void onMpvRenderUpdate(void* ctx);
    static void* getProcAddress(void* ctx, const char* name);
    static void drainGlErrors();
    [[nodiscard]] static const char* hwDecOptionValue(HwDecMode mode) noexcept;

    void initMpvHandle();
    bool dispatchLoadFile(const QString& filePath);
    void handleMpvEvents();
    void refreshAudioTracksFromMpv();
    void refreshLiveSubTrackIdFromMpv();
    void requestRenderUpdate();
    void releaseGlContext();
    void applyPendingSubtitle();
    void ensureLiveAssTempDir();
    void cleanupRetiredLiveAssFiles();
    void resetLiveSubState(bool removeActiveTrack);
    void cleanupMpv();

    mpv_handle* m_mpv{nullptr};
    mpv_render_context* m_mpvGl{nullptr};
    bool m_offscreenMode{false};
    bool m_mediaLoaded{false};
    bool m_fileLoaded{false};
    bool m_paused{true};
    bool m_audioScrubEnabled{false};
    bool m_vocalFocusEnabled{false};
    bool m_scrubBurstActive{false};
    bool m_subVisible{true};
    bool m_subAddInFlight{false};
    bool m_hasPendingAssUpdate{false};
    int64_t m_liveSubTrackId{-1};
    int64_t m_activeSid{-1};
    int64_t m_positionMs{0};
    QElapsedTimer m_positionClock;
    QElapsedTimer m_scrubThrottleClock;
    QTimer* m_scrubBurstTimer{nullptr};
    int64_t m_durationMs{0};
    double m_fps{23.976};
    double m_speed{1.0};
    double m_panX{0.0};
    double m_panY{0.0};
    HwDecMode m_hwDecMode{HwDecMode::AutoCopy};
    int m_activeAudioTrackId{0};
    QVector<AudioTrackInfo> m_audioTracks;
    core::FrameTimeIndex m_frameIndex;
    QString m_currentMediaPath;
    QString m_pendingMediaPath;
    QByteArray m_pendingAssUtf8;
    std::unique_ptr<QTemporaryDir> m_liveAssTempDir;
    uint64_t m_liveAssSeq{0};
    uint64_t m_nextSubCmdUserdata{1000};
    uint64_t m_inFlightSubAddUserdata{0};
    QString m_activeLiveAssPath;
    QString m_inFlightLiveAssPath;
    QHash<uint64_t, QString> m_inFlightSubRemovePaths;
    QStringList m_retiredLiveAssPaths;
    QString m_lastSubDiagnostic;
};

} // namespace aegicut::media

Q_DECLARE_METATYPE(aegicut::media::HwDecMode)

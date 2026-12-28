#pragma once

#include <QByteArray>
#include <QOpenGLWidget>
#include <QString>
#include <QTemporaryFile>

#include <cstdint>
#include <memory>

struct mpv_handle;
struct mpv_render_context;

namespace aegicut::media {

class MpvVideoWidget : public QOpenGLWidget {
    Q_OBJECT

public:
    explicit MpvVideoWidget(QWidget* parent = nullptr);
    ~MpvVideoWidget() override;

    [[nodiscard]] bool isMediaLoaded() const noexcept { return m_mediaLoaded; }
    [[nodiscard]] bool isPaused() const noexcept { return m_paused; }
    [[nodiscard]] int64_t positionMs() const noexcept { return m_positionMs; }
    [[nodiscard]] int64_t durationMs() const noexcept { return m_durationMs; }
    [[nodiscard]] double fps() const noexcept { return m_fps; }
    [[nodiscard]] double playbackSpeed() const noexcept { return m_speed; }

    bool loadMedia(const QString& filePath);
    void closeMedia();

    // Syncs live ASS subtitle content to libmpv's embedded libass renderer
    void updateAssSubtitleContent(const QByteArray& assUtf8);

    void setPaused(bool paused);
    void togglePlayPause();
    void seekMs(int64_t ms);
    void stepFrames(int frameDelta);
    void setPlaybackSpeed(double speed);

signals:
    void mediaLoadedChanged(bool loaded, const QString& filePath);
    void positionChanged(int64_t positionMs);
    void durationChanged(int64_t durationMs);
    void pausedChanged(bool paused);
    void videoResolutionChanged(int width, int height);
    void playbackSpeedChanged(double speed);

protected:
    void initializeGL() override;
    void paintGL() override;

private:
    static void onMpvWakeup(void* ctx);
    static void onMpvRenderUpdate(void* ctx);
    static void* getProcAddress(void* ctx, const char* name);

    void initMpvHandle();
    void handleMpvEvents();
    void requestRenderUpdate();
    void releaseGlContext();
    void applyPendingSubtitle();
    void cleanupMpv();

    mpv_handle* m_mpv{nullptr};
    mpv_render_context* m_mpvGl{nullptr};
    bool m_offscreenMode{false};
    bool m_mediaLoaded{false};
    bool m_fileLoaded{false};
    bool m_paused{true};
    bool m_subTrackAdded{false};
    int64_t m_positionMs{0};
    int64_t m_durationMs{0};
    double m_fps{23.976};
    double m_speed{1.0};
    QString m_currentMediaPath;
    QByteArray m_pendingAssUtf8;
    std::unique_ptr<QTemporaryFile> m_liveAssTempFile;
};

} // namespace aegicut::media

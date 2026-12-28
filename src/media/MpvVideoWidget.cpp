#include "media/MpvVideoWidget.hpp"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <algorithm>
#include <clocale>
#include <cmath>

namespace aegicut::media {

MpvVideoWidget::MpvVideoWidget(QWidget* parent)
    : QOpenGLWidget(parent) {
    m_offscreenMode = (QGuiApplication::platformName() == QLatin1String("offscreen"));
    setMinimumSize(320, 180);
    if (!m_offscreenMode) {
        initMpvHandle();
    }
    connect(this, &QOpenGLWidget::frameSwapped, this, [this]() {
        if (m_mpvGl) {
            mpv_render_context_report_swap(m_mpvGl);
        }
    });
}

MpvVideoWidget::~MpvVideoWidget() {
    cleanupMpv();
}

void MpvVideoWidget::initMpvHandle() {
    if (m_mpv) {
        return;
    }
    // libmpv requires C numeric locale (critical on non-English Windows locales)
    std::setlocale(LC_NUMERIC, "C");

    m_mpv = mpv_create();
    if (!m_mpv) {
        return;
    }

    mpv_set_option_string(m_mpv, "terminal", "no");
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
    mpv_set_option_string(m_mpv, "keep-open", "yes");
    mpv_set_option_string(m_mpv, "pause", "yes");
    mpv_set_option_string(m_mpv, "sub-auto", "no");
    mpv_set_option_string(m_mpv, "sub-ass", "yes");
    mpv_set_option_string(m_mpv, "sub-ass-override", "no");
    mpv_set_option_string(m_mpv, "hr-seek", "yes");

    if (mpv_initialize(m_mpv) < 0) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }

    mpv_observe_property(m_mpv, 1, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 2, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 3, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 4, "width", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 5, "height", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 6, "container-fps", MPV_FORMAT_DOUBLE);

    mpv_set_wakeup_callback(m_mpv, &MpvVideoWidget::onMpvWakeup, this);
}

void MpvVideoWidget::releaseGlContext() {
    if (!m_mpvGl) {
        return;
    }
    mpv_render_context_set_update_callback(m_mpvGl, nullptr, nullptr);
    if (context() && QOpenGLContext::currentContext() != context()) {
        makeCurrent();
        mpv_render_context_free(m_mpvGl);
        doneCurrent();
    } else {
        mpv_render_context_free(m_mpvGl);
    }
    m_mpvGl = nullptr;
}

void MpvVideoWidget::cleanupMpv() {
    releaseGlContext();
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
    m_liveAssTempFile.reset();
}

void* MpvVideoWidget::getProcAddress(void* /*ctx*/, const char* name) {
    QOpenGLContext* glCtx = QOpenGLContext::currentContext();
    if (!glCtx || !name) {
        return nullptr;
    }
    return reinterpret_cast<void*>(glCtx->getProcAddress(QByteArray(name)));
}

void MpvVideoWidget::initializeGL() {
    if (m_offscreenMode || !m_mpv || m_mpvGl || !QOpenGLContext::currentContext()) {
        return;
    }

    if (auto* ctx = context()) {
        connect(ctx, &QOpenGLContext::aboutToBeDestroyed, this, &MpvVideoWidget::releaseGlContext, Qt::DirectConnection);
    }

    mpv_opengl_init_params glInitParams{};
    glInitParams.get_proc_address = &MpvVideoWidget::getProcAddress;
    glInitParams.get_proc_address_ctx = nullptr;

    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInitParams},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    if (mpv_render_context_create(&m_mpvGl, m_mpv, params) >= 0) {
        mpv_render_context_set_update_callback(m_mpvGl, &MpvVideoWidget::onMpvRenderUpdate, this);
    }
}

void MpvVideoWidget::paintGL() {
    if (m_mpvGl && m_mediaLoaded) {
        const qreal dpr = devicePixelRatioF();
        const int fboW = std::max(1, static_cast<int>(std::lround(static_cast<double>(width()) * dpr)));
        const int fboH = std::max(1, static_cast<int>(std::lround(static_cast<double>(height()) * dpr)));

        mpv_opengl_fbo fbo{};
        fbo.fbo = static_cast<int>(defaultFramebufferObject());
        fbo.w = fboW;
        fbo.h = fboH;
        fbo.internal_format = 0;
        int flipY = 1;

        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
            {MPV_RENDER_PARAM_FLIP_Y, &flipY},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        mpv_render_context_render(m_mpvGl, params);
        return;
    }

    if (auto* glCtx = QOpenGLContext::currentContext()) {
        auto* funcs = glCtx->functions();
        funcs->glClearColor(0.043f, 0.043f, 0.043f, 1.0f);
        funcs->glClear(GL_COLOR_BUFFER_BIT);
    }
}

void MpvVideoWidget::onMpvWakeup(void* ctx) {
    auto* self = static_cast<MpvVideoWidget*>(ctx);
    QMetaObject::invokeMethod(self, &MpvVideoWidget::handleMpvEvents, Qt::QueuedConnection);
}

void MpvVideoWidget::onMpvRenderUpdate(void* ctx) {
    auto* self = static_cast<MpvVideoWidget*>(ctx);
    QMetaObject::invokeMethod(self, &MpvVideoWidget::requestRenderUpdate, Qt::QueuedConnection);
}

void MpvVideoWidget::requestRenderUpdate() {
    if (m_mpvGl && !m_offscreenMode) {
        const uint64_t flags = mpv_render_context_update(m_mpvGl);
        if ((flags & MPV_RENDER_UPDATE_FRAME) != 0) {
            update();
        }
    }
}

void MpvVideoWidget::handleMpvEvents() {
    if (!m_mpv) {
        return;
    }
    int lastWidth = 0;
    int lastHeight = 0;
    bool resChanged = false;

    while (true) {
        mpv_event* ev = mpv_wait_event(m_mpv, 0.0);
        if (!ev || ev->event_id == MPV_EVENT_NONE) {
            break;
        }
        if (ev->event_id == MPV_EVENT_FILE_LOADED) {
            m_fileLoaded = true;
            m_subTrackAdded = false;
            applyPendingSubtitle();
            continue;
        }
        if (ev->event_id == MPV_EVENT_END_FILE) {
            m_fileLoaded = false;
            m_subTrackAdded = false;
            continue;
        }
        if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            const auto* prop = static_cast<const mpv_event_property*>(ev->data);
            if (!prop || !prop->data) {
                continue;
            }
            if (ev->reply_userdata == 1 && prop->format == MPV_FORMAT_DOUBLE) {
                const double sec = *static_cast<const double*>(prop->data);
                const int64_t ms = std::max<int64_t>(0, static_cast<int64_t>(std::llround(sec * 1000.0)));
                if (ms != m_positionMs) {
                    m_positionMs = ms;
                    emit positionChanged(m_positionMs);
                }
            } else if (ev->reply_userdata == 2 && prop->format == MPV_FORMAT_DOUBLE) {
                const double sec = *static_cast<const double*>(prop->data);
                const int64_t ms = std::max<int64_t>(0, static_cast<int64_t>(std::llround(sec * 1000.0)));
                if (ms != m_durationMs) {
                    m_durationMs = ms;
                    emit durationChanged(m_durationMs);
                }
            } else if (ev->reply_userdata == 3 && prop->format == MPV_FORMAT_FLAG) {
                const bool p = (*static_cast<const int*>(prop->data)) != 0;
                if (p != m_paused) {
                    m_paused = p;
                    emit pausedChanged(m_paused);
                }
            } else if (ev->reply_userdata == 4 && prop->format == MPV_FORMAT_INT64) {
                lastWidth = static_cast<int>(*static_cast<const int64_t*>(prop->data));
                resChanged = true;
            } else if (ev->reply_userdata == 5 && prop->format == MPV_FORMAT_INT64) {
                lastHeight = static_cast<int>(*static_cast<const int64_t*>(prop->data));
                resChanged = true;
            } else if (ev->reply_userdata == 6 && prop->format == MPV_FORMAT_DOUBLE) {
                const double fpsVal = *static_cast<const double*>(prop->data);
                if (fpsVal > 1.0 && fpsVal < 240.0) {
                    m_fps = fpsVal;
                }
            }
        }
    }

    if (resChanged && m_mpv) {
        int64_t w = lastWidth;
        int64_t h = lastHeight;
        if (w <= 0) {
            mpv_get_property(m_mpv, "width", MPV_FORMAT_INT64, &w);
        }
        if (h <= 0) {
            mpv_get_property(m_mpv, "height", MPV_FORMAT_INT64, &h);
        }
        if (w > 0 && h > 0) {
            emit videoResolutionChanged(static_cast<int>(w), static_cast<int>(h));
        }
    }
}

bool MpvVideoWidget::loadMedia(const QString& filePath) {
    if (filePath.isEmpty()) {
        return false;
    }
    m_currentMediaPath = filePath;
    m_fileLoaded = false;
    m_subTrackAdded = false;

    if (!m_mpv) {
        // Offscreen / headless mode fallback
        m_mediaLoaded = true;
        emit mediaLoadedChanged(true, filePath);
        return true;
    }

    const QByteArray utf8Path = filePath.toUtf8();
    const char* cmd[] = {"loadfile", utf8Path.constData(), "replace", nullptr};
    if (mpv_command_async(m_mpv, 0, cmd) < 0) {
        return false;
    }
    setPaused(true);
    m_mediaLoaded = true;
    emit mediaLoadedChanged(true, filePath);
    update();
    return true;
}

void MpvVideoWidget::closeMedia() {
    if (m_mpv) {
        const char* cmd[] = {"stop", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
    m_mediaLoaded = false;
    m_fileLoaded = false;
    m_subTrackAdded = false;
    m_currentMediaPath.clear();
    emit mediaLoadedChanged(false, QString());
    update();
}

void MpvVideoWidget::updateAssSubtitleContent(const QByteArray& assUtf8) {
    m_pendingAssUtf8 = assUtf8;
    applyPendingSubtitle();
}

void MpvVideoWidget::applyPendingSubtitle() {
    if (!m_mpv || !m_mediaLoaded || !m_fileLoaded || m_pendingAssUtf8.isEmpty()) {
        return;
    }

    if (!m_liveAssTempFile) {
        m_liveAssTempFile = std::make_unique<QTemporaryFile>(
            QDir::tempPath() + QStringLiteral("/aegicut_live_XXXXXX.ass")
        );
        m_liveAssTempFile->setAutoRemove(true);
        if (!m_liveAssTempFile->open()) {
            m_liveAssTempFile.reset();
            return;
        }
        m_liveAssTempFile->close();
    }

    QFile f(m_liveAssTempFile->fileName());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    f.write(m_pendingAssUtf8);
    f.close();

    const QByteArray subPath = m_liveAssTempFile->fileName().toUtf8();
    if (!m_subTrackAdded) {
        const char* cmd[] = {"sub-add", subPath.constData(), "select", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
        m_subTrackAdded = true;
    } else {
        const char* cmd[] = {"sub-reload", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
}

void MpvVideoWidget::setPaused(bool paused) {
    m_paused = paused;
    if (m_mpv) {
        int flag = paused ? 1 : 0;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
    }
    emit pausedChanged(m_paused);
}

void MpvVideoWidget::togglePlayPause() {
    setPaused(!m_paused);
}

void MpvVideoWidget::seekMs(int64_t ms) {
    const int64_t clamped = std::max<int64_t>(0, ms);
    m_positionMs = clamped;
    if (m_mpv && m_mediaLoaded) {
        const QByteArray secStr = QByteArray::number(static_cast<double>(clamped) / 1000.0, 'f', 3);
        const char* cmd[] = {"seek", secStr.constData(), "absolute", "exact", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
    emit positionChanged(m_positionMs);
}

void MpvVideoWidget::stepFrames(int frameDelta) {
    if (frameDelta == 0) {
        return;
    }
    setPaused(true);

    if (m_mpv && m_mediaLoaded && std::abs(frameDelta) == 1) {
        const char* cmdName = (frameDelta > 0) ? "frame-step" : "frame-back-step";
        const char* cmd[] = {cmdName, nullptr};
        mpv_command_async(m_mpv, 0, cmd);
        return;
    }

    const double frameMs = (m_fps > 1.0) ? (1000.0 / m_fps) : 41.708;
    const int64_t targetMs = std::max<int64_t>(
        0,
        m_positionMs + static_cast<int64_t>(std::llround(frameMs * static_cast<double>(frameDelta)))
    );
    seekMs(targetMs);
}

void MpvVideoWidget::setPlaybackSpeed(double speed) {
    const double clamped = std::clamp(speed, 0.25, 4.0);
    m_speed = clamped;
    if (m_mpv) {
        double val = clamped;
        mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &val);
    }
    emit playbackSpeedChanged(m_speed);
}

} // namespace aegicut::media

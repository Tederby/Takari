#include "media/MpvVideoWidget.hpp"

#include <QCoreApplication>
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
#include <cstring>

namespace aegicut::media {

MpvVideoWidget::MpvVideoWidget(QWidget* parent)
    : QOpenGLWidget(parent) {
    qRegisterMetaType<aegicut::media::HwDecMode>();
    m_offscreenMode = (QGuiApplication::platformName() == QLatin1String("offscreen"));
    setMinimumSize(320, 180);
    m_scrubBurstTimer = new QTimer(this);
    m_scrubBurstTimer->setSingleShot(true);
    connect(m_scrubBurstTimer, &QTimer::timeout, this, [this]() {
        m_scrubBurstActive = false;
        if (m_mpv && m_paused) {
            int flag = 1;
            mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
        }
    });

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

const char* MpvVideoWidget::hwDecOptionValue(HwDecMode mode) noexcept {
    switch (mode) {
        case HwDecMode::AutoCopy:
            return "auto-copy";
        case HwDecMode::AutoSafe:
            return "auto-safe";
        case HwDecMode::Software:
            return "no";
    }
    return "auto-copy";
}

size_t MpvVideoWidget::currentFrameIndex() const noexcept {
    if (!m_frameIndex.empty()) {
        return m_frameIndex.frameIndexForTimeMs(m_positionMs);
    }
    const double fpsVal = (m_fps > 1.0) ? m_fps : 23.976;
    const double f = static_cast<double>(std::max<int64_t>(0, m_positionMs)) * fpsVal / 1000.0;
    return static_cast<size_t>(std::max<int64_t>(0, static_cast<int64_t>(std::llround(f))));
}

int64_t MpvVideoWidget::precisePositionMs() const {
    if (m_mpv && m_mediaLoaded && !m_offscreenMode) {
        double liveSec = 0.0;
        if (mpv_get_property(m_mpv, "time-pos", MPV_FORMAT_DOUBLE, &liveSec) >= 0 &&
            std::isfinite(liveSec) && liveSec >= 0.0) {
            return static_cast<int64_t>(std::llround(liveSec * 1000.0));
        }
    }
    if (!m_paused && m_positionClock.isValid()) {
        const int64_t extrapolated =
            m_positionMs + static_cast<int64_t>(std::llround(static_cast<double>(m_positionClock.elapsed()) * m_speed));
        return std::max<int64_t>(0, extrapolated);
    }
    return m_positionMs;
}

void MpvVideoWidget::initMpvHandle() {
    if (m_mpv) {
        return;
    }
    // libmpv requires C numeric locale (main.cpp sets it before UI startup; avoid redundant mutation).
    const char* currentNumericLocale = std::setlocale(LC_NUMERIC, nullptr);
    if (!currentNumericLocale || std::strcmp(currentNumericLocale, "C") != 0) {
        std::setlocale(LC_NUMERIC, "C");
    }

    m_mpv = mpv_create();
    if (!m_mpv) {
        emit mediaError(QStringLiteral("libmpv failed to allocate player context."));
        return;
    }

    mpv_set_option_string(m_mpv, "terminal", "no");
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "gpu-api", "opengl");
    mpv_set_option_string(m_mpv, "hwdec", hwDecOptionValue(m_hwDecMode));
    mpv_set_option_string(m_mpv, "keep-open", "yes");
    mpv_set_option_string(m_mpv, "pause", "yes");
    mpv_set_option_string(m_mpv, "sub-auto", "no");
    mpv_set_option_string(m_mpv, "sub-ass", "yes");
    mpv_set_option_string(m_mpv, "sub-ass-override", "no");
    mpv_set_option_string(m_mpv, "sub-visibility", "yes");
    mpv_set_option_string(m_mpv, "embeddedfonts", "yes");
    mpv_set_option_string(m_mpv, "hr-seek", "yes");
    mpv_set_option_string(m_mpv, "audio-pitch-correction", "yes");
    mpv_set_option_string(m_mpv, "audio-client-name", "Takari");

    mpv_request_log_messages(m_mpv, "warn");

    const int initErr = mpv_initialize(m_mpv);
    if (initErr < 0) {
        const QString errStr = QString::fromUtf8(mpv_error_string(initErr));
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        emit mediaError(QStringLiteral("libmpv initialization failed: %1").arg(errStr));
        return;
    }

    mpv_observe_property(m_mpv, 1, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 2, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 3, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 4, "width", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 5, "height", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 6, "container-fps", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 7, "aid", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 8, "sid", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 9, "sub-visibility", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 10, "track-list", MPV_FORMAT_NONE);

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
    resetLiveSubState(false);
    cleanupRetiredLiveAssFiles();
    m_liveAssTempDir.reset();
}

void* MpvVideoWidget::getProcAddress(void* /*ctx*/, const char* name) {
    QOpenGLContext* glCtx = QOpenGLContext::currentContext();
    if (!glCtx || !name) {
        return nullptr;
    }
    return reinterpret_cast<void*>(glCtx->getProcAddress(QByteArray(name)));
}

void MpvVideoWidget::drainGlErrors() {
    auto* glCtx = QOpenGLContext::currentContext();
    if (!glCtx) {
        return;
    }
    auto* funcs = glCtx->functions();
    if (!funcs) {
        return;
    }
    // Drain any stale GL error left by Qt's QOpenGLWidget FBO/context setup so
    // libmpv_render does not misattribute it (e.g. INVALID_ENUM after creating texture).
    for (int guard = 0; guard < 16 && funcs->glGetError() != GL_NO_ERROR; ++guard) {
    }
}

void MpvVideoWidget::initializeGL() {
    if (m_offscreenMode || !m_mpv || m_mpvGl || !QOpenGLContext::currentContext()) {
        return;
    }

    if (auto* ctx = context()) {
        connect(ctx, &QOpenGLContext::aboutToBeDestroyed, this, &MpvVideoWidget::releaseGlContext, static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::UniqueConnection));
    }

    drainGlErrors();

    mpv_opengl_init_params glInitParams{};
    glInitParams.get_proc_address = &MpvVideoWidget::getProcAddress;
    glInitParams.get_proc_address_ctx = nullptr;

    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInitParams},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    const int rc = mpv_render_context_create(&m_mpvGl, m_mpv, params);
    if (rc < 0) {
        m_mpvGl = nullptr;
        m_pendingMediaPath.clear();
        if (m_mediaLoaded) {
            m_mediaLoaded = false;
            emit mediaLoadedChanged(false, QString());
        }
        emit mediaError(QStringLiteral("OpenGL video renderer failed to initialize (%1).")
                            .arg(QString::fromUtf8(mpv_error_string(rc))));
        return;
    }

    mpv_render_context_set_update_callback(m_mpvGl, &MpvVideoWidget::onMpvRenderUpdate, this);

    // Flush any media loadfile request that arrived before the OpenGL context existed
    if (!m_pendingMediaPath.isEmpty()) {
        const QString queuedPath = m_pendingMediaPath;
        m_pendingMediaPath.clear();
        dispatchLoadFile(queuedPath);
    }
}

void MpvVideoWidget::paintGL() {
    drainGlErrors();

    if (m_mpvGl && m_mediaLoaded && width() > 0 && height() > 0) {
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
        drainGlErrors();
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

void MpvVideoWidget::refreshAudioTracksFromMpv() {
    if (!m_mpv) {
        return;
    }

    mpv_node trackList{};
    if (mpv_get_property(m_mpv, "track-list", MPV_FORMAT_NODE, &trackList) < 0) {
        return;
    }

    QVector<AudioTrackInfo> tracks;
    int selectedId = 0;

    if (trackList.format == MPV_FORMAT_NODE_ARRAY && trackList.u.list) {
        const int count = trackList.u.list->num;
        for (int i = 0; i < count; ++i) {
            const mpv_node& entry = trackList.u.list->values[i];
            if (entry.format != MPV_FORMAT_NODE_MAP || !entry.u.list) {
                continue;
            }
            bool isAudio = false;
            bool isSelected = false;
            AudioTrackInfo info;
            for (int k = 0; k < entry.u.list->num; ++k) {
                const char* key = entry.u.list->keys ? entry.u.list->keys[k] : nullptr;
                const mpv_node& val = entry.u.list->values[k];
                if (!key) {
                    continue;
                }
                if (std::strcmp(key, "type") == 0 && val.format == MPV_FORMAT_STRING && val.u.string) {
                    isAudio = (std::strcmp(val.u.string, "audio") == 0);
                } else if (std::strcmp(key, "id") == 0 && val.format == MPV_FORMAT_INT64) {
                    info.mpvTrackId = static_cast<int>(val.u.int64);
                } else if (std::strcmp(key, "lang") == 0 && val.format == MPV_FORMAT_STRING && val.u.string) {
                    info.language = QString::fromUtf8(val.u.string);
                } else if (std::strcmp(key, "title") == 0 && val.format == MPV_FORMAT_STRING && val.u.string) {
                    info.title = QString::fromUtf8(val.u.string);
                } else if (std::strcmp(key, "codec") == 0 && val.format == MPV_FORMAT_STRING && val.u.string) {
                    info.codecName = QString::fromUtf8(val.u.string);
                } else if (std::strcmp(key, "demux-channel-count") == 0 && val.format == MPV_FORMAT_INT64) {
                    info.channels = static_cast<int>(val.u.int64);
                } else if (std::strcmp(key, "demux-samplerate") == 0 && val.format == MPV_FORMAT_INT64) {
                    info.sampleRate = static_cast<int>(val.u.int64);
                } else if (std::strcmp(key, "default") == 0 && val.format == MPV_FORMAT_FLAG) {
                    info.isDefault = (val.u.flag != 0);
                } else if (std::strcmp(key, "selected") == 0 && val.format == MPV_FORMAT_FLAG) {
                    isSelected = (val.u.flag != 0);
                }
            }
            if (isAudio && info.mpvTrackId > 0) {
                if (isSelected) {
                    selectedId = info.mpvTrackId;
                }
                tracks.push_back(std::move(info));
            }
        }
    }

    mpv_free_node_contents(&trackList);

    if (selectedId == 0 && !tracks.isEmpty()) {
        selectedId = tracks.front().mpvTrackId;
    }
    m_audioTracks = std::move(tracks);
    m_activeAudioTrackId = selectedId;
    emit audioTracksChanged(m_audioTracks, m_activeAudioTrackId);
}

void MpvVideoWidget::refreshLiveSubTrackIdFromMpv() {
    if (!m_mpv || m_activeLiveAssPath.isEmpty()) {
        return;
    }

    mpv_node trackList{};
    if (mpv_get_property(m_mpv, "track-list", MPV_FORMAT_NODE, &trackList) < 0) {
        return;
    }

    const QString targetNorm = QDir::cleanPath(QDir::fromNativeSeparators(m_activeLiveAssPath));
    int64_t matchedId = -1;

    if (trackList.format == MPV_FORMAT_NODE_ARRAY && trackList.u.list) {
        for (int i = 0; i < trackList.u.list->num; ++i) {
            const mpv_node& entry = trackList.u.list->values[i];
            if (entry.format != MPV_FORMAT_NODE_MAP || !entry.u.list) {
                continue;
            }
            bool isSub = false;
            bool isExternal = false;
            int64_t id = -1;
            QString extFile;
            for (int k = 0; k < entry.u.list->num; ++k) {
                const char* key = entry.u.list->keys ? entry.u.list->keys[k] : nullptr;
                const mpv_node& val = entry.u.list->values[k];
                if (!key) {
                    continue;
                }
                if (std::strcmp(key, "type") == 0 && val.format == MPV_FORMAT_STRING && val.u.string) {
                    isSub = (std::strcmp(val.u.string, "sub") == 0);
                } else if (std::strcmp(key, "external") == 0 && val.format == MPV_FORMAT_FLAG) {
                    isExternal = (val.u.flag != 0);
                } else if (std::strcmp(key, "id") == 0 && val.format == MPV_FORMAT_INT64) {
                    id = val.u.int64;
                } else if (std::strcmp(key, "external-filename") == 0 && val.format == MPV_FORMAT_STRING && val.u.string) {
                    extFile = QString::fromUtf8(val.u.string);
                }
            }
            if (isSub && isExternal && id > 0 && !extFile.isEmpty()) {
                const QString extNorm = QDir::cleanPath(QDir::fromNativeSeparators(extFile));
#ifdef _WIN32
                if (extNorm.compare(targetNorm, Qt::CaseInsensitive) == 0) {
#else
                if (extNorm == targetNorm) {
#endif
                    matchedId = id;
                    break;
                }
            }
        }
    }

    mpv_free_node_contents(&trackList);

    if (matchedId > 0) {
        m_liveSubTrackId = matchedId;
    }
}

void MpvVideoWidget::handleMpvEvents() {
    if (!m_mpv) {
        return;
    }
    int lastWidth = 0;
    int lastHeight = 0;
    bool resChanged = false;
    bool needLiveSubRedraw = false;

    while (true) {
        mpv_event* ev = mpv_wait_event(m_mpv, 0.0);
        if (!ev || ev->event_id == MPV_EVENT_NONE) {
            break;
        }
        if (ev->event_id == MPV_EVENT_FILE_LOADED) {
            m_fileLoaded = true;
            resetLiveSubState(false);
            emit mediaErrorCleared();
            refreshAudioTracksFromMpv();
            if (!m_pendingAssUtf8.isEmpty()) {
                m_hasPendingAssUpdate = true;
                applyPendingSubtitle();
            }
            continue;
        }
        if (ev->event_id == MPV_EVENT_END_FILE) {
            m_fileLoaded = false;
            resetLiveSubState(false);
            cleanupRetiredLiveAssFiles();
            if (const auto* eof = static_cast<const mpv_event_end_file*>(ev->data);
                eof && eof->reason == MPV_END_FILE_REASON_ERROR) {
                const QString errStr = QString::fromUtf8(mpv_error_string(eof->error));
                emit mediaError(QStringLiteral("Playback error: %1").arg(errStr));
            }
            continue;
        }
        if (ev->event_id == MPV_EVENT_COMMAND_REPLY) {
            const uint64_t ud = ev->reply_userdata;
            if (ud != 0 && ud == m_inFlightSubAddUserdata) {
                const QString addedPath = m_inFlightLiveAssPath;
                m_subAddInFlight = false;
                m_inFlightSubAddUserdata = 0;
                m_inFlightLiveAssPath.clear();
                if (ev->error < 0) {
                    emit mediaDiagnostic(QStringLiteral("[sub] sub-add failed: %1 (%2)")
                                             .arg(QString::fromUtf8(mpv_error_string(ev->error)), addedPath));
                    if (!addedPath.isEmpty()) {
                        if (m_activeLiveAssPath == addedPath) {
                            m_activeLiveAssPath.clear();
                            m_liveSubTrackId = -1;
                        }
                        m_retiredLiveAssPaths.push_back(addedPath);
                    }
                } else {
                    refreshLiveSubTrackIdFromMpv();
                    if (!m_subVisible) {
                        int vis = 1;
                        mpv_set_property_async(m_mpv, 0, "sub-visibility", MPV_FORMAT_FLAG, &vis);
                    }
                    needLiveSubRedraw = true;
                }
                cleanupRetiredLiveAssFiles();
                if (m_hasPendingAssUpdate) {
                    applyPendingSubtitle();
                }
            } else if (ud != 0 && m_inFlightSubRemovePaths.contains(ud)) {
                const QString retiredPath = m_inFlightSubRemovePaths.take(ud);
                if (ev->error < 0) {
                    emit mediaDiagnostic(QStringLiteral("[sub] sub-remove failed: %1 (%2)")
                                             .arg(QString::fromUtf8(mpv_error_string(ev->error)), retiredPath));
                }
                if (!retiredPath.isEmpty()) {
                    m_retiredLiveAssPaths.push_back(retiredPath);
                }
                cleanupRetiredLiveAssFiles();
            }
            continue;
        }
        if (ev->event_id == MPV_EVENT_LOG_MESSAGE) {
            if (const auto* logMsg = static_cast<const mpv_event_log_message*>(ev->data);
                logMsg && logMsg->text && logMsg->log_level > MPV_LOG_LEVEL_NONE) {
                const QString prefix = logMsg->prefix ? QString::fromUtf8(logMsg->prefix) : QStringLiteral("mpv");
                const bool isSubWarn =
                    (logMsg->log_level <= MPV_LOG_LEVEL_WARN) &&
                    (prefix == QLatin1String("sub") || prefix == QLatin1String("libass"));
                if (logMsg->log_level <= MPV_LOG_LEVEL_ERROR || isSubWarn) {
                    const QString msg = QString::fromUtf8(logMsg->text).trimmed();
                    if (!msg.isEmpty()) {
                        const QString formatted = QStringLiteral("[%1] %2").arg(prefix, msg);
                        if (logMsg->log_level <= MPV_LOG_LEVEL_FATAL) {
                            emit mediaError(formatted);
                        } else if (!isSubWarn || formatted != m_lastSubDiagnostic) {
                            if (isSubWarn) {
                                m_lastSubDiagnostic = formatted;
                            }
                            // Non-fatal driver/GL/decoder/sub warnings stay in diagnostics so they
                            // never cover a working video viewport with a red error banner.
                            emit mediaDiagnostic(formatted);
                        }
                    }
                }
            }
            continue;
        }
        if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            const auto* prop = static_cast<const mpv_event_property*>(ev->data);
            if (!prop) {
                continue;
            }
            if (ev->reply_userdata == 10) {
                refreshLiveSubTrackIdFromMpv();
                continue;
            }
            if (ev->reply_userdata == 8) {
                const int64_t newSid =
                    (prop->format == MPV_FORMAT_INT64 && prop->data)
                        ? *static_cast<const int64_t*>(prop->data)
                        : -1;
                if (newSid != m_activeSid) {
                    m_activeSid = newSid;
                    if (m_activeSid <= 0 && m_liveSubTrackId > 0 && !m_subAddInFlight) {
                        const QString diag = QStringLiteral("[sub] Active subtitle track deselected (sid=%1, live=%2)")
                                                 .arg(m_activeSid)
                                                 .arg(m_liveSubTrackId);
                        if (diag != m_lastSubDiagnostic) {
                            m_lastSubDiagnostic = diag;
                            emit mediaDiagnostic(diag);
                        }
                    }
                    needLiveSubRedraw = true;
                }
                continue;
            }
            if (!prop->data) {
                continue;
            }
            if (ev->reply_userdata == 1 && prop->format == MPV_FORMAT_DOUBLE) {
                const double sec = *static_cast<const double*>(prop->data);
                const int64_t ms = std::max<int64_t>(0, static_cast<int64_t>(std::llround(sec * 1000.0)));
                m_positionClock.restart();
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
                if (!m_scrubBurstActive && p != m_paused) {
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
            } else if (ev->reply_userdata == 7 && prop->format == MPV_FORMAT_INT64) {
                const int aid = static_cast<int>(*static_cast<const int64_t*>(prop->data));
                if (aid != m_activeAudioTrackId) {
                    m_activeAudioTrackId = aid;
                    emit activeAudioTrackChanged(m_activeAudioTrackId);
                }
            } else if (ev->reply_userdata == 9 && prop->format == MPV_FORMAT_FLAG) {
                m_subVisible = (*static_cast<const int*>(prop->data)) != 0;
                needLiveSubRedraw = true;
            }
        }
    }

    if (needLiveSubRedraw) {
        requestRenderUpdate();
        if (!m_offscreenMode) {
            update();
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

bool MpvVideoWidget::dispatchLoadFile(const QString& filePath) {
    if (!m_mpv) {
        return false;
    }
    const QByteArray utf8Path = filePath.toUtf8();
    const char* cmd[] = {"loadfile", utf8Path.constData(), "replace", nullptr};
    const int rc = mpv_command_async(m_mpv, 0, cmd);
    if (rc < 0) {
        m_mediaLoaded = false;
        emit mediaError(QStringLiteral("Failed to queue media file (%1).")
                            .arg(QString::fromUtf8(mpv_error_string(rc))));
        emit mediaLoadedChanged(false, QString());
        return false;
    }
    setPaused(true);
    m_mediaLoaded = true;
    update();
    return true;
}

bool MpvVideoWidget::loadMedia(const QString& filePath) {
    if (filePath.isEmpty()) {
        return false;
    }
    m_currentMediaPath = filePath;
    m_pendingMediaPath.clear();
    m_fileLoaded = false;
    resetLiveSubState(false);
    cleanupRetiredLiveAssFiles();
    m_frameIndex = core::FrameTimeIndex{};
    m_audioTracks.clear();
    m_activeAudioTrackId = 0;
    emit mediaErrorCleared();

    if (m_offscreenMode) {
        // Offscreen / headless mode fallback
        m_mediaLoaded = true;
        emit mediaLoadedChanged(true, filePath);
        return true;
    }

    if (!m_mpv) {
        initMpvHandle();
        if (!m_mpv) {
            return false;
        }
    }

    if (!m_mpvGl) {
        // Defer loadfile until initializeGL() creates m_mpvGl so libmpv never
        // races ahead of the QOpenGLWidget render context on first show.
        m_pendingMediaPath = filePath;
        m_mediaLoaded = true;
        emit mediaLoadedChanged(true, filePath);
        update();
        return true;
    }

    if (!dispatchLoadFile(filePath)) {
        return false;
    }
    emit mediaLoadedChanged(true, filePath);
    return true;
}

void MpvVideoWidget::closeMedia() {
    m_pendingMediaPath.clear();
    if (m_mpv) {
        const char* cmd[] = {"stop", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
    m_mediaLoaded = false;
    m_fileLoaded = false;
    resetLiveSubState(false);
    cleanupRetiredLiveAssFiles();
    m_frameIndex = core::FrameTimeIndex{};
    m_audioTracks.clear();
    m_activeAudioTrackId = 0;
    m_currentMediaPath.clear();
    emit audioTracksChanged(m_audioTracks, 0);
    emit mediaLoadedChanged(false, QString());
    update();
}

void MpvVideoWidget::setFrameTimeIndex(core::FrameTimeIndex index) {
    m_frameIndex = std::move(index);
    if (!m_frameIndex.empty() && m_frameIndex.averageFps() > 1.0) {
        m_fps = m_frameIndex.averageFps();
    }
}

void MpvVideoWidget::setHwDecMode(HwDecMode mode) {
    if (m_hwDecMode == mode) {
        return;
    }
    m_hwDecMode = mode;
    if (m_mpv) {
        mpv_set_property_string(m_mpv, "hwdec", hwDecOptionValue(m_hwDecMode));
    }
    emit hwDecModeChanged(m_hwDecMode);
}

void MpvVideoWidget::setAudioTrack(int mpvTrackId) {
    if (mpvTrackId <= 0) {
        return;
    }
    m_activeAudioTrackId = mpvTrackId;
    if (m_mpv) {
        int64_t val = mpvTrackId;
        mpv_set_property_async(m_mpv, 0, "aid", MPV_FORMAT_INT64, &val);
    }
    emit activeAudioTrackChanged(m_activeAudioTrackId);
}

void MpvVideoWidget::ensureLiveAssTempDir() {
    if (m_liveAssTempDir && m_liveAssTempDir->isValid()) {
        return;
    }
    m_liveAssTempDir = std::make_unique<QTemporaryDir>(
        QDir::tempPath() + QStringLiteral("/takari_live_XXXXXX")
    );
    if (!m_liveAssTempDir->isValid()) {
        emit mediaDiagnostic(QStringLiteral("[sub] Failed to create temporary directory for live subtitles: %1")
                                 .arg(m_liveAssTempDir->errorString()));
        m_liveAssTempDir.reset();
        return;
    }
    m_liveAssTempDir->setAutoRemove(true);
}

void MpvVideoWidget::cleanupRetiredLiveAssFiles() {
    if (m_retiredLiveAssPaths.isEmpty()) {
        return;
    }
    QStringList stillLocked;
    for (const QString& path : m_retiredLiveAssPaths) {
        if (path.isEmpty() || path == m_activeLiveAssPath || path == m_inFlightLiveAssPath) {
            continue;
        }
        if (QFile::exists(path) && !QFile::remove(path)) {
            stillLocked.push_back(path);
        }
    }
    m_retiredLiveAssPaths = std::move(stillLocked);
}

void MpvVideoWidget::resetLiveSubState(bool removeActiveTrack) {
    if (removeActiveTrack && m_mpv && m_liveSubTrackId > 0) {
        const QByteArray idStr = QByteArray::number(m_liveSubTrackId);
        const char* removeCmd[] = {"sub-remove", idStr.constData(), nullptr};
        const uint64_t rmUserdata = ++m_nextSubCmdUserdata;
        if (mpv_command_async(m_mpv, rmUserdata, removeCmd) >= 0 && !m_activeLiveAssPath.isEmpty()) {
            m_inFlightSubRemovePaths.insert(rmUserdata, m_activeLiveAssPath);
        } else if (!m_activeLiveAssPath.isEmpty()) {
            m_retiredLiveAssPaths.push_back(m_activeLiveAssPath);
        }
    } else if (!m_activeLiveAssPath.isEmpty()) {
        m_retiredLiveAssPaths.push_back(m_activeLiveAssPath);
    }

    for (auto it = m_inFlightSubRemovePaths.cbegin(); it != m_inFlightSubRemovePaths.cend(); ++it) {
        if (!it.value().isEmpty()) {
            m_retiredLiveAssPaths.push_back(it.value());
        }
    }
    m_inFlightSubRemovePaths.clear();

    if (!m_inFlightLiveAssPath.isEmpty()) {
        m_retiredLiveAssPaths.push_back(m_inFlightLiveAssPath);
    }
    m_inFlightLiveAssPath.clear();
    m_activeLiveAssPath.clear();
    m_liveSubTrackId = -1;
    m_activeSid = -1;
    m_subAddInFlight = false;
    m_inFlightSubAddUserdata = 0;
    m_hasPendingAssUpdate = false;
    m_lastSubDiagnostic.clear();
}

void MpvVideoWidget::updateAssSubtitleContent(const QByteArray& assUtf8) {
    m_pendingAssUtf8 = assUtf8;
    m_hasPendingAssUpdate = true;
    applyPendingSubtitle();
}

void MpvVideoWidget::applyPendingSubtitle() {
    if (!m_mpv || !m_mediaLoaded || !m_fileLoaded || m_pendingAssUtf8.isEmpty()) {
        return;
    }
    // Coalesce rapid updates while a sub-add command is in flight so the latest subtitle always wins.
    if (m_subAddInFlight) {
        m_hasPendingAssUpdate = true;
        return;
    }

    ensureLiveAssTempDir();
    if (!m_liveAssTempDir || !m_liveAssTempDir->isValid()) {
        return;
    }

    const qint64 pid = QCoreApplication::applicationPid();
    const uint64_t seq = ++m_liveAssSeq;
    const QString targetPath = m_liveAssTempDir->filePath(
        QStringLiteral("takari_live_%1_%2.ass").arg(pid).arg(seq)
    );

    QFile file(targetPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit mediaDiagnostic(QStringLiteral("[sub] Failed to open live subtitle file %1: %2")
                                 .arg(targetPath, file.errorString()));
        return;
    }
    const qint64 written = file.write(m_pendingAssUtf8);
    const bool flushed = file.flush();
    const auto writeErr = file.error();
    const QString writeErrStr = file.errorString();
    file.close();
    if (written != static_cast<qint64>(m_pendingAssUtf8.size()) || !flushed || writeErr != QFileDevice::NoError) {
        QFile::remove(targetPath);
        emit mediaDiagnostic(QStringLiteral("[sub] Failed to write live subtitle file %1: %2")
                                 .arg(targetPath, writeErrStr));
        return;
    }

    // Remove ONLY our explicitly tracked live subtitle track so embedded MKV subtitles are never deleted.
    if (m_liveSubTrackId > 0) {
        const QByteArray idStr = QByteArray::number(m_liveSubTrackId);
        const char* removeCmd[] = {"sub-remove", idStr.constData(), nullptr};
        const uint64_t rmUserdata = ++m_nextSubCmdUserdata;
        const int rmRc = mpv_command_async(m_mpv, rmUserdata, removeCmd);
        if (rmRc < 0) {
            emit mediaDiagnostic(QStringLiteral("[sub] Failed to queue sub-remove (id=%1): %2")
                                     .arg(m_liveSubTrackId)
                                     .arg(QString::fromUtf8(mpv_error_string(rmRc))));
            if (!m_activeLiveAssPath.isEmpty()) {
                m_retiredLiveAssPaths.push_back(m_activeLiveAssPath);
            }
        } else if (!m_activeLiveAssPath.isEmpty()) {
            m_inFlightSubRemovePaths.insert(rmUserdata, m_activeLiveAssPath);
        }
        m_liveSubTrackId = -1;
    } else if (!m_activeLiveAssPath.isEmpty()) {
        m_retiredLiveAssPaths.push_back(m_activeLiveAssPath);
    }

#ifdef _WIN32
    const QByteArray subPath = QDir::toNativeSeparators(targetPath).toUtf8();
#else
    const QByteArray subPath = targetPath.toUtf8();
#endif
    const char* addCmd[] = {"sub-add", subPath.constData(), "select", nullptr};
    const uint64_t addUserdata = ++m_nextSubCmdUserdata;
    const int addRc = mpv_command_async(m_mpv, addUserdata, addCmd);
    if (addRc < 0) {
        emit mediaDiagnostic(QStringLiteral("[sub] Failed to queue sub-add (%1): %2")
                                 .arg(targetPath, QString::fromUtf8(mpv_error_string(addRc))));
        m_retiredLiveAssPaths.push_back(targetPath);
        m_activeLiveAssPath.clear();
        cleanupRetiredLiveAssFiles();
        return;
    }

    m_hasPendingAssUpdate = false;
    m_subAddInFlight = true;
    m_inFlightSubAddUserdata = addUserdata;
    m_inFlightLiveAssPath = targetPath;
    m_activeLiveAssPath = targetPath;
}

void MpvVideoWidget::setPaused(bool paused) {
    if (m_scrubBurstTimer && m_scrubBurstTimer->isActive()) {
        m_scrubBurstTimer->stop();
    }
    m_scrubBurstActive = false;
    m_paused = paused;
    m_positionClock.restart();
    if (m_mpv) {
        int flag = paused ? 1 : 0;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
    }
    emit pausedChanged(m_paused);
}

void MpvVideoWidget::setAudioScrubbingEnabled(bool enabled) noexcept {
    m_audioScrubEnabled = enabled;
    if (!enabled && m_scrubBurstActive) {
        if (m_scrubBurstTimer) m_scrubBurstTimer->stop();
        m_scrubBurstActive = false;
        if (m_mpv && m_paused) {
            int flag = 1;
            mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
        }
    }
}

void MpvVideoWidget::scrubAudioAtMs(int64_t ms, int burstMs) {
    if (!m_audioScrubEnabled || !m_paused || !m_mediaLoaded || !m_mpv || m_offscreenMode) {
        return;
    }
    if (m_scrubThrottleClock.isValid() && m_scrubThrottleClock.elapsed() < 55) {
        return;
    }
    m_scrubThrottleClock.restart();
    const int64_t clamped = std::max<int64_t>(0, ms);
    if (std::abs(clamped - m_positionMs) > 8) {
        const QByteArray secStr = QByteArray::number(static_cast<double>(clamped) / 1000.0, 'f', 3);
        const char* cmd[] = {"seek", secStr.constData(), "absolute", "exact", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }

    m_scrubBurstActive = true;
    int playFlag = 0;
    mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &playFlag);
    if (m_scrubBurstTimer) {
        m_scrubBurstTimer->start(std::clamp(burstMs, 80, 180));
    }
}

void MpvVideoWidget::playBoundedSliceMs(int64_t startMs, int64_t endMs) {
    if (!m_mediaLoaded || endMs <= startMs) {
        return;
    }
    const int64_t clampedStart = std::max<int64_t>(0, startMs);
    const int64_t durMs = std::clamp<int64_t>(endMs - clampedStart, 40, 15000);
    seekMs(clampedStart);
    if (!m_mpv || m_offscreenMode) {
        return;
    }
    m_scrubBurstActive = true;
    m_paused = true; // Keep logical state paused so timer cleanly stops playback at slice end
    int playFlag = 0;
    mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &playFlag);
    if (m_scrubBurstTimer) {
        const double effSpeed = std::max(0.25, m_speed);
        const int scaledMs = std::clamp(
            static_cast<int>(std::lround(static_cast<double>(durMs) / effSpeed)),
            40,
            30000
        );
        m_scrubBurstTimer->start(scaledMs);
    }
}

void MpvVideoWidget::setVocalFocusEnabled(bool enabled) {
    if (m_vocalFocusEnabled == enabled) {
        return;
    }
    m_vocalFocusEnabled = enabled;
    if (m_mpv && !m_offscreenMode) {
        // Monitoring-only labeled vocal band-pass EQ (280Hz-3600Hz) without clobbering other filters
        if (enabled) {
            const char* cmd[] = {"af", "add", "@takari_vocal:lavfi=[highpass=f=280,lowpass=f=3600]", nullptr};
            mpv_command_async(m_mpv, 0, cmd);
        } else {
            const char* cmd[] = {"af", "remove", "@takari_vocal", nullptr};
            mpv_command_async(m_mpv, 0, cmd);
        }
    }
}

void MpvVideoWidget::togglePlayPause() {
    setPaused(!m_paused);
}

void MpvVideoWidget::seekMs(int64_t ms) {
    const int64_t clamped = std::max<int64_t>(0, ms);
    m_positionMs = clamped;
    m_positionClock.restart();
    if (m_mpv && m_mediaLoaded) {
        const QByteArray secStr = QByteArray::number(static_cast<double>(clamped) / 1000.0, 'f', 3);
        const char* cmd[] = {"seek", secStr.constData(), "absolute", "exact", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
    }
    emit positionChanged(m_positionMs);
}

void MpvVideoWidget::seekToFrame(size_t frameIndex) {
    if (!m_frameIndex.empty()) {
        seekMs(m_frameIndex.timeMsForFrame(frameIndex));
        return;
    }
    const double frameMs = (m_fps > 1.0) ? (1000.0 / m_fps) : 41.708;
    seekMs(static_cast<int64_t>(std::llround(frameMs * static_cast<double>(frameIndex))));
}

void MpvVideoWidget::stepFrames(int frameDelta) {
    if (frameDelta == 0) {
        return;
    }
    setPaused(true);

    // Prefer deterministic CFR/VFR FrameTimeIndex for BOTH forward (+1) and backward (-1) steps
    // so m_positionMs updates immediately and audio scrubbing always plays the NEW frame timestamp.
    if (!m_frameIndex.empty()) {
        const int64_t targetMs = m_frameIndex.stepFrameTimeMs(m_positionMs, frameDelta);
        seekMs(targetMs);
        return;
    }

    const double frameMs = (m_fps > 1.0) ? (1000.0 / m_fps) : 41.708;
    const int64_t targetMs = std::max<int64_t>(
        0,
        m_positionMs + static_cast<int64_t>(std::llround(frameMs * static_cast<double>(frameDelta)))
    );

    if (m_mpv && m_mediaLoaded && frameDelta == 1 && !m_audioScrubEnabled) {
        m_positionMs = targetMs;
        m_positionClock.restart();
        const char* cmd[] = {"frame-step", nullptr};
        mpv_command_async(m_mpv, 0, cmd);
        emit positionChanged(m_positionMs);
        return;
    }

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

void MpvVideoWidget::setVideoZoom(double log2Zoom) {
    const double clamped = std::clamp(log2Zoom, -2.0, 3.0);
    if (m_mpv) {
        double val = clamped;
        mpv_set_property_async(m_mpv, 0, "video-zoom", MPV_FORMAT_DOUBLE, &val);
    }
}

void MpvVideoWidget::setVideoPan(double panX, double panY) {
    m_panX = std::clamp(panX, -1.0, 1.0);
    m_panY = std::clamp(panY, -1.0, 1.0);
    if (m_mpv) {
        double x = m_panX;
        double y = m_panY;
        mpv_set_property_async(m_mpv, 0, "video-pan-x", MPV_FORMAT_DOUBLE, &x);
        mpv_set_property_async(m_mpv, 0, "video-pan-y", MPV_FORMAT_DOUBLE, &y);
    }
}

void MpvVideoWidget::resetVideoPan() {
    setVideoPan(0.0, 0.0);
}

} // namespace aegicut::media

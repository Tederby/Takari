#include "ui/app/MainWindow.hpp"

#include "core/AssTime.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QFileInfo>
#include <QGuiApplication>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <set>
#include <unordered_map>

namespace aegicut::ui {

namespace {

struct LiveAssSyncCacheEntry {
    std::string lastSerialized;
    bool hasValue{false};
};

std::unordered_map<const MainWindow*, LiveAssSyncCacheEntry>& liveAssSyncCache() {
    static std::unordered_map<const MainWindow*, LiveAssSyncCacheEntry> s_cache;
    return s_cache;
}

} // namespace

void MainWindow::clearLoopRange() {
    m_loopInMs = -1;
    m_loopOutMs = -1;
    m_timeline->setLoopRange(-1, -1);
    m_programMonitor->setLoopRangeBadge(-1, -1);
    statusBar()->showMessage(QStringLiteral("Loop In / Out cleared"), 1500);
}

void MainWindow::jumpToAdjacentKeyframe(int direction) {
    if (!m_programMonitor || !m_programMonitor->videoWidget()) {
        return;
    }
    const auto& idx = m_programMonitor->videoWidget()->frameTimeIndex();
    if (const auto target = idx.nearestKeyframeMs(m_playheadMs, direction)) {
        setPlayheadMs(*target);
        return;
    }
    // Fallback to subtitle edit points when no video keyframe index is loaded
    jumpToAdjacentEditPoint(direction);
}

void MainWindow::jumpToAdjacentEditPoint(int direction) {
    if (!m_model || direction == 0) {
        return;
    }
    std::vector<int64_t> points;
    const int n = m_model->rowCount();
    points.reserve(static_cast<size_t>(n) * 2 + 1);
    points.push_back(0);
    for (int i = 0; i < n; ++i) {
        if (const auto* ev = m_model->eventAt(i)) {
            points.push_back(ev->start.milliseconds());
            points.push_back(ev->end.milliseconds());
        }
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());

    if (direction > 0) {
        const auto it = std::upper_bound(points.begin(), points.end(), m_playheadMs);
        if (it != points.end()) {
            setPlayheadMs(*it);
        }
    } else {
        const auto it = std::lower_bound(points.begin(), points.end(), m_playheadMs);
        if (it != points.begin()) {
            setPlayheadMs(*std::prev(it));
        }
    }
}

void MainWindow::jumpToAdjacentMarker(int direction) {
    const auto& markers = m_timeline->markersMs();
    if (markers.empty() || direction == 0) {
        return;
    }
    if (direction > 0) {
        const auto it = std::upper_bound(markers.begin(), markers.end(), m_playheadMs);
        if (it != markers.end()) {
            setPlayheadMs(*it);
        }
    } else {
        const auto it = std::lower_bound(markers.begin(), markers.end(), m_playheadMs);
        if (it != markers.begin()) {
            setPlayheadMs(*std::prev(it));
        }
    }
}

void MainWindow::setUserPlaybackSpeed(double speed) {
    m_userPlaybackSpeed = std::clamp(speed, 0.1, 4.0);
    if (m_programMonitor) {
        m_programMonitor->setPlaybackSpeed(m_userPlaybackSpeed);
    }
}

void MainWindow::stopReverseShuttle() {
    if (m_reverseShuttleTimer && m_reverseShuttleTimer->isActive()) {
        m_reverseShuttleTimer->stop();
        if (m_programMonitor) {
            m_programMonitor->setPlaybackSpeed(m_userPlaybackSpeed);
        }
    }
}

void MainWindow::applyShuttleKey(int direction, bool slow) {
    if (direction == 0) {
        stopReverseShuttle();
        m_shuttleStep = 0;
        m_programMonitor->setPaused(true);
        m_programMonitor->setPlaybackSpeed(m_userPlaybackSpeed);
        return;
    }
    if (direction > 0) {
        stopReverseShuttle();
        if (slow) {
            m_shuttleStep = 0;
            m_programMonitor->setPlaybackSpeed(0.5);
            m_programMonitor->setPaused(false);
            return;
        }
        m_shuttleStep = std::clamp(m_shuttleStep <= 0 ? 1 : m_shuttleStep + 1, 1, 3);
        const double speeds[3] = {1.0, 1.5, 2.0};
        m_programMonitor->setPlaybackSpeed(speeds[m_shuttleStep - 1]);
        m_programMonitor->setPaused(false);
    } else {
        if (slow) {
            stopReverseShuttle();
            m_shuttleStep = 0;
            m_programMonitor->stepFrames(-1);
            return;
        }
        if (!m_programMonitor->isPaused() && m_shuttleStep > 1) {
            --m_shuttleStep;
            const double speeds[3] = {1.0, 1.5, 2.0};
            m_programMonitor->setPlaybackSpeed(speeds[m_shuttleStep - 1]);
            return;
        }
        // True Reverse Shuttle (J): ramps -1x, -2x, -4x smoothly backward
        m_programMonitor->setPaused(true);
        m_shuttleStep = std::clamp(m_shuttleStep >= 0 ? -1 : m_shuttleStep - 1, -3, -1);
        const double revSpeeds[3] = {1.0, 2.0, 4.0};
        m_reverseShuttleSpeed = revSpeeds[(-m_shuttleStep) - 1];
        m_programMonitor->setPlaybackSpeedBadge(-m_reverseShuttleSpeed);
        if (m_reverseShuttleTimer && !m_reverseShuttleTimer->isActive()) {
            m_reverseShuttleTimer->start();
        }
    }
}

void MainWindow::jumpVideoToLineBoundary(bool toEnd) {
    const int row = currentGridSourceRow();
    const auto* ev = m_model ? m_model->eventAt(row) : nullptr;
    if (!ev) {
        return;
    }
    stopReverseShuttle();
    const int64_t targetMs = toEnd ? ev->end.milliseconds() : ev->start.milliseconds();
    setPlayheadMs(targetMs);
    statusBar()->showMessage(
        QStringLiteral("Jumped to line %1 (%2)")
            .arg(toEnd ? QStringLiteral("end") : QStringLiteral("start"),
                 QString::fromStdString(core::AssTime(targetMs).toString())),
        1500
    );
}

void MainWindow::snapLineBoundaryToPlayhead(bool snapEnd) {
    const int row = currentGridSourceRow();
    const auto* orig = m_model ? m_model->eventAt(row) : nullptr;
    if (!orig) {
        return;
    }
    core::AssEvent updated = *orig;
    if (snapEnd) {
        updated.end = core::AssTime(std::max<int64_t>(orig->start.milliseconds() + 10, m_playheadMs));
    } else {
        updated.start = core::AssTime(std::min<int64_t>(m_playheadMs, std::max<int64_t>(0, orig->end.milliseconds() - 10)));
    }
    if (updated.start == orig->start && updated.end == orig->end) {
        return;
    }
    m_undoStack->push(new EditEventCommand(
        m_model,
        row,
        *orig,
        updated,
        snapEnd ? QStringLiteral("Snap End to Video Frame") : QStringLiteral("Snap Start to Video Frame"),
        EditMergeGroup::TimelineDrag
    ));
}

bool MainWindow::openMediaFile(const QString& filePath) {
    if (!m_programMonitor->loadMedia(filePath)) {
        return false;
    }
    m_currentMediaPath = filePath;
    addRecentFile(filePath);
    updateWindowTitle();
    m_audioExtractor->analyzeFile(filePath);
    liveAssSyncCache().erase(this);
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Loaded media: %1").arg(QFileInfo(filePath).fileName()), 4000);
    return true;
}

void MainWindow::setAudioScrubbingEnabled(bool enabled) {
    if (m_audioScrubbingEnabled == enabled) {
        return;
    }
    m_audioScrubbingEnabled = enabled;
    if (m_programMonitor) {
        m_programMonitor->setAudioScrubbingEnabled(enabled);
    }
    if (m_timeline) {
        m_timeline->setAudioScrubbingEnabled(enabled);
    }
    if (m_audioScrubAction) {
        const QSignalBlocker b(m_audioScrubAction);
        m_audioScrubAction->setChecked(enabled);
    }
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(QStringLiteral("playback/audioScrubbing"), enabled);
    }
    statusBar()->showMessage(
        enabled ? QStringLiteral("Audio Scrubbing: ON (audio plays while dragging playhead)")
                : QStringLiteral("Audio Scrubbing: OFF"),
        2000
    );
}

void MainWindow::setClipCollisionMode(core::ClipCollisionMode mode) {
    m_collisionMode = mode;
    if (m_timeline) {
        m_timeline->setClipCollisionMode(mode);
    }
    if (m_collisionMoveTrackAct) {
        const QSignalBlocker b(m_collisionMoveTrackAct);
        m_collisionMoveTrackAct->setChecked(mode == core::ClipCollisionMode::MoveToOtherTrack);
    }
    if (m_collisionOverwriteAct) {
        const QSignalBlocker b(m_collisionOverwriteAct);
        m_collisionOverwriteAct->setChecked(mode == core::ClipCollisionMode::OverwriteTrim);
    }
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(
            QStringLiteral("timeline/collisionMode"),
            mode == core::ClipCollisionMode::OverwriteTrim ? QStringLiteral("overwrite") : QStringLiteral("move_track")
        );
    }
    statusBar()->showMessage(
        mode == core::ClipCollisionMode::OverwriteTrim
            ? QStringLiteral("Clip Collision: Overwrite & Trim colliding subtitles")
            : QStringLiteral("Clip Collision: Move colliding clip to another track"),
        2500
    );
}

void MainWindow::setPlayheadMs(int64_t ms) {
    m_playheadMs = std::max<int64_t>(0, ms);
    m_timeline->setPlayheadMs(m_playheadMs);
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setPlayheadMs(m_playheadMs);
    }
    if (m_effectControls) {
        m_effectControls->setPlayheadMs(m_playheadMs);
    }
    m_programMonitor->seekMs(m_playheadMs);
    m_programMonitor->setTimecode(QString::fromStdString(core::AssTime(m_playheadMs).toString()));
    syncSelectionToPlayhead();
}

void MainWindow::scheduleLiveAssSync() {
    if (m_programMonitor && m_programMonitor->isMediaLoaded() && m_assSyncTimer) {
        m_assSyncTimer->start();
    }
}

void MainWindow::syncLiveAssToPlayer() {
    if (!m_programMonitor || !m_programMonitor->isMediaLoaded()) {
        return;
    }
    // Non-destructive Lua Live Preview overrides rendered ASS without mutating m_model or QUndoStack
    const core::AssDocument& sourceDoc =
        (m_luaPreviewDoc.has_value() && !m_luaPreviewBypass)
            ? *m_luaPreviewDoc
            : m_model->document();

    // Respect hidden track toggles (Eyeball) in live preview without copying or mutating the document
    const auto& hidden = (m_timeline && m_timeline->canvas())
                             ? m_timeline->canvas()->hiddenLayers()
                             : std::set<int>{};
    std::string serialized;
    if (hidden.empty()) {
        serialized = sourceDoc.serialize();
    } else {
        serialized = sourceDoc.serializeSkippingEvents([&hidden](const core::AssEvent& ev) {
            return ev.type == core::AssEventType::Dialogue && hidden.contains(ev.layer);
        });
    }

    auto& cache = liveAssSyncCache()[this];
    const bool isDragging =
        m_timeline && m_timeline->canvas() && m_timeline->canvas()->isDraggingClipsOrMarquee();
    if (isDragging && cache.hasValue && cache.lastSerialized == serialized) {
        return;
    }
    if (cache.hasValue && cache.lastSerialized == serialized) {
        return;
    }

    cache.lastSerialized = serialized;
    cache.hasValue = true;
    m_programMonitor->updateAssSubtitleContent(QByteArray(serialized.data(), static_cast<qsizetype>(serialized.size())));
}

void MainWindow::syncScriptResolutionToOverlay() {
    if (!m_model || !m_programMonitor) {
        return;
    }
    int rx = 1920;
    int ry = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int parsed = std::atoi(sx->c_str());
        if (parsed > 0) rx = parsed;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int parsed = std::atoi(sy->c_str());
        if (parsed > 0) ry = parsed;
    }
    m_programMonitor->setScriptResolution(rx, ry);
    if (!m_programMonitor->isMediaLoaded()) {
        m_programMonitor->setResolution(rx, ry);
    }
}

} // namespace aegicut::ui

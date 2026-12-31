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
    int64_t targetMs = toEnd ? ev->end.milliseconds() : ev->start.milliseconds();
    if (m_programMonitor && m_programMonitor->videoWidget()) {
        const auto& frameIdx = m_programMonitor->videoWidget()->frameTimeIndex();
        if (!frameIdx.empty()) {
            targetMs = toEnd
                           ? std::max(ev->start.milliseconds(), frameIdx.lastFrameTimeBeforeMs(ev->end.milliseconds()))
                           : frameIdx.firstFrameTimeAtOrAfterMs(ev->start.milliseconds());
        }
    }
    setPlayheadMs(targetMs);
    statusBar()->showMessage(
        QStringLiteral("Jumped to line %1 (%2)")
            .arg(toEnd ? QStringLiteral("end") : QStringLiteral("start"),
                 QString::fromStdString(core::AssTime(targetMs).toString())),
        1500
    );
}

std::vector<int64_t> MainWindow::effectiveKeyframesMs() const {
    if (!m_keyframeTimesMs.empty()) {
        return m_keyframeTimesMs;
    }
    if (m_programMonitor && m_programMonitor->videoWidget()) {
        return m_programMonitor->videoWidget()->frameTimeIndex().keyframeTimesMs();
    }
    return {};
}

void MainWindow::snapLineBoundaryToPlayhead(bool snapEnd) {
    if (guardTranslationLock(QStringLiteral("timing snap"))) {
        return;
    }
    if (!m_model || !m_undoStack) {
        return;
    }
    std::vector<int> rows = selectedRows();
    if (rows.empty()) {
        const int active = currentGridSourceRow();
        if (active >= 0) {
            rows.push_back(active);
        }
    }
    if (rows.empty()) {
        return;
    }

    const core::AssTime target(m_playheadMs);
    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(rows.size());
    for (const int row : rows) {
        const auto* orig = m_model->eventAt(row);
        if (!orig) {
            continue;
        }
        core::AssEvent updated = *orig;
        // Aegisub snap_subs_video semantics: supports untimed (0..0) lines and crossing boundaries cleanly.
        if (snapEnd) {
            updated.end = target;
            if (updated.start > updated.end) {
                updated.start = updated.end;
            }
        } else {
            updated.start = target;
            if (updated.end < updated.start) {
                updated.end = updated.start;
            }
        }
        if (updated.start != orig->start || updated.end != orig->end) {
            changes.push_back(BatchEditEventsCommand::RowChange{row, *orig, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    const QString desc = snapEnd ? QStringLiteral("Snap End to Video Frame")
                                 : QStringLiteral("Snap Start to Video Frame");
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model,
            ch.row,
            std::move(ch.before),
            std::move(ch.after),
            desc,
            EditMergeGroup::TimelineDrag
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model,
            std::move(changes),
            desc,
            EditMergeGroup::TimelineDrag
        ));
    }
}

void MainWindow::snapSelectedToScene() {
    if (guardTranslationLock(QStringLiteral("scene snap"))) {
        return;
    }
    if (!m_model || !m_undoStack) {
        return;
    }
    std::vector<int64_t> kfs = effectiveKeyframesMs();
    if (kfs.empty()) {
        statusBar()->showMessage(QStringLiteral("No video keyframes available to snap to scene"), 2000);
        return;
    }
    std::sort(kfs.begin(), kfs.end());
    kfs.erase(std::unique(kfs.begin(), kfs.end()), kfs.end());

    int64_t totalEndMs = kfs.back() + m_defaultLineDurationMs;
    if (m_programMonitor && m_programMonitor->videoWidget()) {
        const auto& frames = m_programMonitor->videoWidget()->frameTimeIndex().frameTimesMs();
        if (!frames.empty() && frames.back() > kfs.back()) {
            totalEndMs = frames.back();
        }
    }
    if (m_timeline && m_timeline->canvas()) {
        const int64_t tlEnd = static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0));
        if (tlEnd > kfs.back() && totalEndMs <= kfs.back()) {
            totalEndMs = tlEnd;
        }
    }

    int64_t startMs = 0;
    int64_t endMs = kfs.front();
    if (m_playheadMs < kfs.front()) {
        startMs = 0;
        endMs = kfs.front();
    } else if (m_playheadMs >= kfs.back()) {
        startMs = kfs.back();
        endMs = std::max(startMs, totalEndMs);
    } else {
        const auto it = std::lower_bound(kfs.begin(), kfs.end(), m_playheadMs);
        if (*it == m_playheadMs) {
            startMs = *it;
            endMs = (it + 1 != kfs.end()) ? *(it + 1) : std::max(startMs, totalEndMs);
        } else {
            startMs = *(it - 1);
            endMs = *it;
        }
    }

    std::vector<int> rows = selectedRows();
    if (rows.empty()) {
        const int active = currentGridSourceRow();
        if (active >= 0) {
            rows.push_back(active);
        }
    }
    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(rows.size());
    for (const int row : rows) {
        const auto* orig = m_model->eventAt(row);
        if (!orig) {
            continue;
        }
        core::AssEvent updated = *orig;
        updated.start = core::AssTime(startMs);
        updated.end = core::AssTime(std::max(startMs, endMs));
        if (updated.start != orig->start || updated.end != orig->end) {
            changes.push_back(BatchEditEventsCommand::RowChange{row, *orig, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after), QStringLiteral("Snap to Scene")
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes), QStringLiteral("Snap to Scene")
        ));
    }
}

void MainWindow::makeTimingContinuous(bool changeStart) {
    if (guardTranslationLock(QStringLiteral("continuous timing"))) {
        return;
    }
    if (!m_model || !m_undoStack) {
        return;
    }
    std::vector<int> rows = selectedRows();
    if (rows.empty()) {
        const int active = currentGridSourceRow();
        if (active >= 0) {
            rows.push_back(active);
        }
    }
    if (rows.empty()) {
        return;
    }
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());

    // Aegisub validate_adjoinable: single selection or contiguous multi-row selection
    for (size_t i = 1; i < rows.size(); ++i) {
        if (rows[i] != rows[i - 1] + 1) {
            statusBar()->showMessage(QStringLiteral("Make times continuous requires a contiguous selection"), 2000);
            return;
        }
    }

    const int n = m_model->rowCount();
    std::vector<BatchEditEventsCommand::RowChange> changes;
    if (rows.size() == 1) {
        const int r = rows.front();
        const auto* cur = m_model->eventAt(r);
        if (!cur) {
            return;
        }
        if (changeStart) {
            const auto* prev = (r > 0) ? m_model->eventAt(r - 1) : nullptr;
            if (!prev) {
                return;
            }
            core::AssEvent updated = *cur;
            updated.start = prev->end;
            if (updated.end < updated.start) {
                updated.end = updated.start;
            }
            if (updated.start != cur->start || updated.end != cur->end) {
                changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
            }
        } else {
            const auto* next = (r + 1 < n) ? m_model->eventAt(r + 1) : nullptr;
            if (!next) {
                return;
            }
            core::AssEvent updated = *cur;
            updated.end = next->start;
            if (updated.start > updated.end) {
                updated.start = updated.end;
            }
            if (updated.start != cur->start || updated.end != cur->end) {
                changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
            }
        }
    } else {
        for (size_t i = 1; i < rows.size(); ++i) {
            const int prevRow = rows[i - 1];
            const int curRow = rows[i];
            const auto* prev = m_model->eventAt(prevRow);
            const auto* cur = m_model->eventAt(curRow);
            if (!prev || !cur) {
                continue;
            }
            if (changeStart) {
                core::AssEvent updated = *cur;
                updated.start = prev->end;
                if (updated.end < updated.start) {
                    updated.end = updated.start;
                }
                if (updated.start != cur->start || updated.end != cur->end) {
                    changes.push_back(BatchEditEventsCommand::RowChange{curRow, *cur, std::move(updated)});
                }
            } else {
                core::AssEvent updated = *prev;
                updated.end = cur->start;
                if (updated.start > updated.end) {
                    updated.start = updated.end;
                }
                if (updated.start != prev->start || updated.end != prev->end) {
                    changes.push_back(BatchEditEventsCommand::RowChange{prevRow, *prev, std::move(updated)});
                }
            }
        }
    }

    if (changes.empty()) {
        return;
    }
    const QString desc = changeStart ? QStringLiteral("Make Times Continuous (Change Start)")
                                     : QStringLiteral("Make Times Continuous (Change End)");
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after), desc
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes), desc
        ));
    }
}

bool MainWindow::openMediaFile(const QString& filePath) {
    if (!m_programMonitor->loadMedia(filePath)) {
        return false;
    }
    m_currentMediaPath = filePath;
    m_missingMediaPath.clear();
    m_pendingVideoMediaLink = makeProjectMediaLink(filePath, m_currentFilePath);
    if (!m_loadingProject && m_documentMode == DocumentMode::Project) {
        m_projectMetadataDirty = true;
    }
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

int64_t MainWindow::resolvePreviewSeekMs(int64_t playheadMs) const {
    const int64_t clamped = std::max<int64_t>(0, playheadMs);
    if (!m_programMonitor || !m_programMonitor->videoWidget() || !m_model) {
        return clamped;
    }
    const auto& frameIdx = m_programMonitor->videoWidget()->frameTimeIndex();
    if (frameIdx.empty()) {
        return clamped;
    }
    const size_t fIdx = frameIdx.frameIndexForTimeMs(clamped);
    const int64_t framePts = frameIdx.timeMsForFrame(fIdx);
    if (framePts >= clamped) {
        return clamped;
    }
    const auto* canvas = m_timeline ? m_timeline->canvas() : nullptr;
    const int n = m_model->rowCount();
    for (int i = 0; i < n; ++i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev || ev->type != core::AssEventType::Dialogue) {
            continue;
        }
        if (canvas && canvas->isLayerHidden(ev->layer)) {
            continue;
        }
        const int64_t startMs = ev->start.milliseconds();
        const int64_t endMs = ev->end.milliseconds();
        if (startMs > framePts && startMs <= clamped && clamped < endMs) {
            return frameIdx.firstFrameTimeAtOrAfterMs(clamped);
        }
    }
    return clamped;
}

void MainWindow::setPlayheadMs(int64_t ms) {
    m_manualScrubClock.restart();
    m_playheadMs = std::max<int64_t>(0, ms);
    m_timeline->setPlayheadMs(m_playheadMs);
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setPlayheadMs(m_playheadMs);
    }
    if (m_effectControls) {
        m_effectControls->setPlayheadMs(m_playheadMs);
    }
    m_programMonitor->seekMs(resolvePreviewSeekMs(m_playheadMs));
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

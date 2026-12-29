#include "ui/app/MainWindow.hpp"

#include "core/AssTime.hpp"
#include "core/TimelineOps.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QStatusBar>

#include <algorithm>
#include <set>

namespace aegicut::ui {

void MainWindow::addTimelineMarker() {
    m_timeline->addMarkerAt(m_playheadMs);
    statusBar()->showMessage(
        QStringLiteral("Marker added at %1").arg(QString::fromStdString(core::AssTime(m_playheadMs).toString())),
        1500
    );
}

void MainWindow::tapKaraokeSyllable() {
    if (!m_timeline->isKaraokeTapMode()) {
        // Arm Karaoke Tap Mode seamlessly when pressing [T] in Karaoke workspace or on a selected lyric
        setKaraokeTapMode(true);
    }
    if (!m_karaokeSession.isActive()) {
        startKaraokeAutoSyllabify(false);
    }
    if (!m_karaokeSession.isActive()) {
        return;
    }
    m_karaokeSession.setTagType(m_timeline->selectedKaraokeTagType());

    // High-precision playhead timestamp + human latency compensation during live playback
    const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                              ? m_programMonitor->precisePositionMs()
                              : m_playheadMs;
    const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                      ? static_cast<int64_t>(m_timeline->karaokeLatencyOffsetMs())
                                      : 0;
    const int64_t tapMs = std::max<int64_t>(0, rawMs + latencyOffset);

    if (m_karaokeSession.tap(core::AssTime(tapMs))) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        const bool completed = m_karaokeSession.isComplete();
        syncKaraokeSessionToModel(QStringLiteral("Karaoke Beat Tap"), completed);
        if (completed) {
            advanceKaraokeToNextLine();
        }
    }
}

void MainWindow::addMarkerOrTapKaraoke() {
    if (m_timeline->isKaraokeTapMode()) {
        tapKaraokeSyllable();
        return;
    }
    addTimelineMarker();
}

void MainWindow::splitSelectedAtMarkers() {
    const int row = resolveTargetRowForPlayhead(false);
    if (row < 0 || m_timeline->markersMs().empty()) {
        return;
    }
    std::vector<core::AssTime> markerTimes;
    markerTimes.reserve(m_timeline->markersMs().size());
    for (const int64_t ms : m_timeline->markersMs()) {
        markerTimes.emplace_back(ms);
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::splitEventAtMarkers(after, static_cast<size_t>(row), markerTimes, true);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Split Clip at Markers")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::setKaraokeTapMode(bool enabled) {
    m_timeline->setKaraokeTapMode(enabled);
    if (enabled) {
        if (m_karaokeDock && !m_karaokeDock->isVisible()) {
            m_karaokeDock->show();
            m_karaokeDock->raise();
        }
        startKaraokeAutoSyllabify(false);
    } else {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
        m_timeline->updateKaraokeHud(m_karaokeSession);
    }
}

void MainWindow::loadKaraokeRow(int row, bool forceAutoSplit) {
    const auto* ev = m_model->eventAt(row);
    if (!ev) {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
        m_timeline->updateKaraokeHud(m_karaokeSession);
        return;
    }

    m_karaokeTargetRow = row;

    // If not forcing a fresh auto-split and the line already has timed \k syllables,
    // load them so the user can immediately shift or drag syllable dividers on A1.
    if (!forceAutoSplit) {
        const auto existing = core::parseKaraokeSyllables(ev->text);
        bool hasRealTimings = existing.size() >= 2;
        if (hasRealTimings) {
            int totalCs = 0;
            for (const auto& s : existing) {
                totalCs += s.durationCs;
            }
            hasRealTimings = (totalCs > 0);
        }
        if (hasRealTimings) {
            m_karaokeSession.loadTimedSyllables(ev->text, existing, ev->start, ev->end);
            m_timeline->updateKaraokeHud(m_karaokeSession);
            return;
        }
    }

    const std::string plain = ev->visibleText();
    const auto syllables = core::autoSyllabify(plain);
    if (syllables.empty()) {
        m_karaokeSession.reset();
        m_timeline->updateKaraokeHud(m_karaokeSession);
        statusBar()->showMessage(QStringLiteral("Active line has no visible text to syllabify."), 3000);
        return;
    }

    const bool anchorStart =
        m_timeline->isKaraokeAnchorStartEnabled() && (ev->end.milliseconds() > ev->start.milliseconds());
    m_karaokeSession.start(ev->text, syllables, ev->start, ev->end, m_timeline->selectedKaraokeTagType(), anchorStart);
    m_timeline->updateKaraokeHud(m_karaokeSession);
    statusBar()->showMessage(
        QStringLiteral("Karaoke Tap Ready (Row %1): %2 syllables. Press Space to play & tap [T] per syllable (Shift+T Finish, M Marker).")
            .arg(row + 1)
            .arg(syllables.size()),
        4000
    );
}

void MainWindow::startKaraokeAutoSyllabify(bool forceAutoSplit) {
    int row = resolveTargetRowForPlayhead(false);
    if (row < 0 && m_model->rowCount() > 0) {
        row = 0;
        selectRow(0);
    }
    if (row < 0) {
        return;
    }
    if (currentGridSourceRow() != row) {
        selectRow(row);
    }
    loadKaraokeRow(row, forceAutoSplit);
}

void MainWindow::applyKaraokeCustomSplit(const QString& delimitedText) {
    if (m_karaokeTargetRow < 0) {
        startKaraokeAutoSyllabify(false);
    }
    const auto* ev = m_model->eventAt(m_karaokeTargetRow);
    if (!ev) {
        return;
    }
    const auto customSyls = core::parsePipeSyllables(delimitedText.toStdString());
    if (customSyls.empty()) {
        return;
    }
    const bool anchorStart =
        m_timeline->isKaraokeAnchorStartEnabled() && (ev->end.milliseconds() > ev->start.milliseconds());
    m_karaokeSession.start(ev->text, customSyls, ev->start, ev->end, m_timeline->selectedKaraokeTagType(), anchorStart);
    m_timeline->updateKaraokeHud(m_karaokeSession);
    if (m_timeline && m_timeline->canvas()) {
        m_timeline->canvas()->setFocus(Qt::OtherFocusReason);
    }
    statusBar()->showMessage(QStringLiteral("Applied custom split (%1 syllables)").arg(customSyls.size()), 2500);
}

void MainWindow::changeKaraokeTagType(core::KaraokeTagType tagType) {
    if (m_karaokeSession.isActive() && m_karaokeTargetRow >= 0) {
        m_karaokeSession.setTagType(tagType);
        m_timeline->updateKaraokeHud(m_karaokeSession);
        // Immediately rewrite active lyric's \k / \kf / \ko tags live!
        const auto* cur = m_model->eventAt(m_karaokeTargetRow);
        if (cur && (!core::parseKaraokeSyllables(cur->text).empty() || m_karaokeSession.tapCount() > 1)) {
            syncKaraokeSessionToModel(QStringLiteral("Change Karaoke Animation Style"), m_karaokeSession.isComplete());
        }
        statusBar()->showMessage(
            QStringLiteral("Karaoke animation updated to \\%1")
                .arg(QString::fromUtf8(core::karaokeTagName(tagType).data(), static_cast<qsizetype>(core::karaokeTagName(tagType).size()))),
            1800
        );
    }
}

void MainWindow::clearKaraokeTaps() {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    const auto* cur = m_model->eventAt(m_karaokeTargetRow);
    m_karaokeSession.clearTaps();
    m_timeline->updateKaraokeHud(m_karaokeSession);
    if (cur) {
        core::AssEvent updated = *cur;
        updated.text = core::stripKaraokeTags(cur->text);
        if (updated.text != cur->text) {
            m_undoStack->push(new EditEventCommand(
                m_model,
                m_karaokeTargetRow,
                *cur,
                updated,
                QStringLiteral("Clear Karaoke Taps")
            ));
        }
    }
    statusBar()->showMessage(QStringLiteral("Cleared all karaoke taps on current line — ready to re-tap"), 2000);
}

void MainWindow::stripKaraokeFromSelected() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool anyChanged = false;
    for (const int r : rows) {
        if (r < 0 || static_cast<size_t>(r) >= after.eventCount()) {
            continue;
        }
        core::AssEvent updated = after.eventAt(static_cast<size_t>(r));
        const std::string stripped = core::stripKaraokeTags(updated.text);
        if (stripped != updated.text) {
            updated.text = stripped;
            after.setEvent(static_cast<size_t>(r), std::move(updated));
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        statusBar()->showMessage(QStringLiteral("Selected subtitle(s) have no karaoke tags to remove"), 2000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Remove Karaoke Tags")
    ));
    if (m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeTargetRow >= 0) {
        loadKaraokeRow(m_karaokeTargetRow, true);
    }
    statusBar()->showMessage(QStringLiteral("Removed karaoke tags from selected line(s)"), 2000);
}

void MainWindow::handleKaraokeChipClicked(int syllableIndex) {
    if (!m_karaokeSession.isActive() || syllableIndex < 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(syllableIndex);
    int64_t jumpMs = m_karaokeSession.effectiveStart().milliseconds();
    if (idx < m_karaokeSession.tapTimes().size()) {
        jumpMs = m_karaokeSession.tapTimes()[idx].milliseconds();
    }
    if (m_karaokeSession.rewindToSyllable(idx)) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Rewind Karaoke Syllable"), false);
    }
    setPlayheadMs(jumpMs);
}

void MainWindow::syncKaraokeSessionToModel(const QString& undoDescription, bool updateEndTime) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    const auto* cur = m_model->eventAt(m_karaokeTargetRow);
    if (!cur) {
        return;
    }
    core::AssEvent updated = *cur;
    updated.start = m_karaokeSession.effectiveStart();
    if (updateEndTime) {
        updated.end = m_karaokeSession.effectiveEnd();
    }
    updated.text = m_karaokeSession.buildAssText();
    if (updated.start == cur->start && updated.end == cur->end && updated.text == cur->text) {
        return;
    }
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_karaokeTargetRow,
        *cur,
        updated,
        undoDescription,
        EditMergeGroup::KaraokeTap
    ));
}

void MainWindow::advanceKaraokeToNextLine() {
    if (!m_timeline->isKaraokeTapMode() || m_karaokeTargetRow < 0) {
        return;
    }
    const int nextRow = m_karaokeTargetRow + 1;
    if (nextRow < m_model->rowCount()) {
        selectRow(nextRow);
        loadKaraokeRow(nextRow, false);
        statusBar()->showMessage(QStringLiteral("Karaoke auto-advanced to line %1").arg(nextRow + 1), 2000);
    }
}

void MainWindow::shiftKaraokeTiming(int deltaMs) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    if (m_karaokeSession.shiftBoundariesMs(deltaMs)) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Shift Karaoke Timing"), false);
        statusBar()->showMessage(QStringLiteral("Shifted karaoke boundaries by %1%2 ms")
                                     .arg(deltaMs > 0 ? QStringLiteral("+") : QString())
                                     .arg(deltaMs),
                                 1500);
    }
}

void MainWindow::handleKaraokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0 || tapIndex < 0) {
        return;
    }
    if (m_karaokeSession.setBoundaryTime(static_cast<size_t>(tapIndex), core::AssTime(newMs))) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        if (finalCommit) {
            syncKaraokeSessionToModel(QStringLiteral("Adjust Karaoke Syllable Boundary"), m_karaokeSession.isComplete());
        }
    }
}

void MainWindow::undoKaraokeTap() {
    if (!m_karaokeSession.isActive()) {
        return;
    }
    const auto prevTap = m_karaokeSession.lastTapTime();
    if (!m_karaokeSession.undoTap()) {
        return;
    }
    m_timeline->updateKaraokeHud(m_karaokeSession);
    syncKaraokeSessionToModel(QStringLiteral("Undo Karaoke Tap"), false);

    // Rewind playhead slightly before the undone boundary when media is loaded so user can re-tap smoothly
    if (prevTap.has_value() && m_programMonitor && m_programMonitor->isMediaLoaded()) {
        const int64_t lineStartMs = m_karaokeSession.effectiveStart().milliseconds();
        const int64_t rewindMs = std::max(lineStartMs, prevTap->milliseconds() - 300);
        setPlayheadMs(rewindMs);
    }
}

void MainWindow::finalizeKaraokeTap() {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    m_karaokeSession.setTagType(m_timeline->selectedKaraokeTagType());
    const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                              ? m_programMonitor->precisePositionMs()
                              : m_playheadMs;
    const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                      ? static_cast<int64_t>(m_timeline->karaokeLatencyOffsetMs())
                                      : 0;
    const int64_t endMs = std::max<int64_t>(0, rawMs + latencyOffset);
    if (!m_karaokeSession.finalize(core::AssTime(endMs))) {
        return;
    }
    m_timeline->updateKaraokeHud(m_karaokeSession);
    syncKaraokeSessionToModel(QStringLiteral("Finalize Karaoke Timing"), true);
    advanceKaraokeToNextLine();
}

void MainWindow::applyKaraokeFx(bool allKaraokeLines, const core::KaraokeFxConfig& config) {
    std::vector<size_t> targets;
    if (!allKaraokeLines) {
        const auto sel = selectedRows();
        for (const int r : sel) {
            if (r >= 0) targets.push_back(static_cast<size_t>(r));
        }
        if (targets.empty()) {
            statusBar()->showMessage(QStringLiteral("Select a timed karaoke (\\k/\\kf) line first"), 2500);
            return;
        }
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::generateKaraokeFx(after, targets, config);
    if (!res.changed) {
        statusBar()->showMessage(QStringLiteral("No timed \\k/\\kf karaoke lines found to apply FX"), 3000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after),
        QStringLiteral("Generate Karaoke Fansub FX (%1 lines)").arg(res.fxLinesGenerated)
    ));
    statusBar()->showMessage(
        QStringLiteral("Generated %1 eye-candy FX layer line(s) from %2 karaoke line(s) (original \\k preserved as Comment)")
            .arg(res.fxLinesGenerated)
            .arg(res.sourceLinesProcessed),
        4500
    );
}

void MainWindow::revertKaraokeFx() {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t reverted = core::revertKaraokeFx(after);
    if (reverted == 0) {
        statusBar()->showMessage(QStringLiteral("No generated Takari karaoke FX lines to revert"), 2500);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after), QStringLiteral("Revert Karaoke FX")
    ));
    statusBar()->showMessage(QStringLiteral("Reverted generated karaoke FX and restored original timed \\k lines"), 3500);
}

} // namespace aegicut::ui

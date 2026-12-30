#include "ui/app/MainWindow.hpp"

#include "core/AssTime.hpp"
#include "core/AudioSyncAnalyzer.hpp"
#include "core/TimelineOps.hpp"
#include "core/TimingProcessor.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>
#include <vector>

namespace aegicut::ui {

namespace {

// Returns the starting byte offset of each UTF-8 codepoint in `utf8`.
std::vector<size_t> utf8CodepointOffsets(std::string_view utf8) {
    std::vector<size_t> offsets;
    offsets.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        offsets.push_back(i);
        const unsigned char lead = static_cast<unsigned char>(utf8[i]);
        size_t len = 1;
        if ((lead & 0x80u) == 0x00u) {
            len = 1;
        } else if ((lead & 0xE0u) == 0xC0u) {
            len = 2;
        } else if ((lead & 0xF0u) == 0xE0u) {
            len = 3;
        } else if ((lead & 0xF8u) == 0xF0u) {
            len = 4;
        }
        size_t adv = 1;
        while (adv < len && (i + adv) < utf8.size() &&
               (static_cast<unsigned char>(utf8[i + adv]) & 0xC0u) == 0x80u) {
            ++adv;
        }
        i += adv;
    }
    return offsets;
}

// Returns the byte offset at the UTF-8 codepoint midpoint (count / 2), or 0 if < 2 codepoints.
size_t utf8CodepointMidpointByteOffset(std::string_view utf8) {
    const auto offsets = utf8CodepointOffsets(utf8);
    if (offsets.size() < 2) {
        return 0;
    }
    return offsets[offsets.size() / 2];
}

void syncKaraokeHudWidgets(
    TimelinePanel* timeline,
    AudioSyncWorkbenchPanel* workbench,
    const core::KaraokeTapSession& session
) {
    if (timeline) {
        timeline->updateKaraokeHud(session);
    }
    if (workbench) {
        workbench->updateFromSession(session);
    }
}

core::KaraokeTagType currentKaraokeTagType(const AudioSyncWorkbenchPanel* workbench) {
    return workbench ? workbench->selectedTagType() : core::KaraokeTagType::Kf;
}

bool currentKaraokeAnchorStart(const AudioSyncWorkbenchPanel* workbench) noexcept {
    return !workbench || workbench->isAnchorStartEnabled();
}

int currentKaraokeLatencyOffsetMs(const AudioSyncWorkbenchPanel* workbench) noexcept {
    return workbench ? workbench->latencyOffsetMs() : -80;
}

} // namespace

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
    m_karaokeSession.setTagType(currentKaraokeTagType(m_audioSyncWorkbench));

    // High-precision playhead timestamp + human latency compensation during live playback
    const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                              ? m_programMonitor->precisePositionMs()
                              : m_playheadMs;
    const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                      ? static_cast<int64_t>(currentKaraokeLatencyOffsetMs(m_audioSyncWorkbench))
                                      : 0;
    const int64_t tapMs = std::max<int64_t>(0, rawMs + latencyOffset);

    // Punch-In Re-Tap mode: update only the targeted syllable boundary without erasing subsequent taps
    const bool isPunchIn = m_audioSyncWorkbench && m_audioSyncWorkbench->inputMode() == KaraokeInputMode::PunchIn;
    if (isPunchIn && m_punchInTargetIndex >= 0 &&
        static_cast<size_t>(m_punchInTargetIndex) < m_karaokeSession.syllableCount()) {
        if (m_karaokeSession.punchInTap(static_cast<size_t>(m_punchInTargetIndex), core::AssTime(tapMs))) {
            ++m_punchInTargetIndex;
            syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
            syncKaraokeSessionToModel(QStringLiteral("Punch-In Karaoke Tap"), m_karaokeSession.isComplete());
            return;
        }
    }

    if (m_karaokeSession.tap(core::AssTime(tapMs))) {
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        const bool completed = m_karaokeSession.isComplete();
        syncKaraokeSessionToModel(QStringLiteral("Karaoke Beat Tap"), completed);
        if (completed) {
            advanceKaraokeToNextLine();
        }
    }
}

void MainWindow::handleKaraokeHoldRelease() {
    if (!m_karaokeSession.isActive() || !m_timeline || !m_timeline->isKaraokeTapMode()) {
        return;
    }
    if (m_karaokeSession.isComplete()) {
        return;
    }
    const size_t minTaps = m_karaokeSession.isStartAnchored() ? 1u : 0u;
    if (m_karaokeSession.tapCount() <= minTaps) {
        return;
    }

    const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                              ? m_programMonitor->precisePositionMs()
                              : m_playheadMs;
    const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                      ? static_cast<int64_t>(currentKaraokeLatencyOffsetMs(m_audioSyncWorkbench))
                                      : 0;
    const int64_t relMs = std::max<int64_t>(0, rawMs + latencyOffset);

    // Releasing [T] while holding the final syllable commits the line end and advances cleanly.
    if (m_karaokeSession.tapCount() == m_karaokeSession.syllableCount()) {
        const auto lastTap = m_karaokeSession.lastTapTime();
        if (!lastTap.has_value() || relMs <= lastTap->milliseconds() + 10) {
            statusBar()->showMessage(
                QStringLiteral("Hold release too short (<=10ms) — hold [T] longer or press Shift+T to finish"),
                1800
            );
            return;
        }
        if (m_karaokeSession.finalize(core::AssTime(relMs))) {
            if (m_audioSyncWorkbench && m_audioSyncWorkbench->zoomedAudio()) {
                m_audioSyncWorkbench->zoomedAudio()->clearPendingHoldRelease();
            }
            syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
            syncKaraokeSessionToModel(QStringLiteral("Karaoke Hold Release (Finalize)"), true);
            advanceKaraokeToNextLine();
        }
        return;
    }

    if (!m_karaokeSession.holdReleaseTap(core::AssTime(relMs), 120)) {
        statusBar()->showMessage(QStringLiteral("Hold release ignored (<=10ms after tap)"), 1500);
        return;
    }

    syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
    if (m_audioSyncWorkbench && m_audioSyncWorkbench->zoomedAudio()) {
        m_audioSyncWorkbench->zoomedAudio()->setPendingHoldReleaseMs(relMs);
    }
    statusBar()->showMessage(
        QStringLiteral("Hold released at %1 — rest >=120ms before next [T] inserts silent gap")
            .arg(QString::fromStdString(core::AssTime(relMs).toString())),
        2000
    );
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
    if (m_timeline) {
        m_timeline->setKaraokeTapMode(enabled);
    }
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setTapModeActive(enabled);
    }
    if (enabled) {
        if (m_karaokeDock && !m_karaokeDock->isVisible()) {
            m_karaokeDock->show();
            m_karaokeDock->raise();
        }
        startKaraokeAutoSyllabify(false);
    } else {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
    }
}

void MainWindow::loadKaraokeRow(int row, bool forceAutoSplit) {
    const auto* ev = m_model->eventAt(row);
    if (!ev) {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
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
            syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
            return;
        }
    }

    const std::string plain = ev->visibleText();
    const bool useWordMode = m_audioSyncWorkbench && m_audioSyncWorkbench->activeMode() == AudioSyncMode::WordSync;
    const auto syllables = useWordMode ? core::autoWordSplit(plain) : core::autoSyllabify(plain);
    if (syllables.empty()) {
        m_karaokeSession.reset();
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        statusBar()->showMessage(QStringLiteral("Active line has no visible text to split."), 3000);
        return;
    }

    m_punchInTargetIndex = -1;
    const bool anchorStart =
        currentKaraokeAnchorStart(m_audioSyncWorkbench) && (ev->end.milliseconds() > ev->start.milliseconds());
    m_karaokeSession.start(ev->text, syllables, ev->start, ev->end, currentKaraokeTagType(m_audioSyncWorkbench), anchorStart);
    syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
    refreshAudioSyncActiveLine();
    statusBar()->showMessage(
        QStringLiteral("Audio & Sync Ready (Row %1): %2 %3. Press Space to play & tap [T] (Shift+T Finish).")
            .arg(row + 1)
            .arg(syllables.size())
            .arg(useWordMode ? QStringLiteral("words") : QStringLiteral("syllables")),
        4000
    );
}

void MainWindow::refreshAudioSyncActiveLine() {
    if (!m_audioSyncWorkbench || !m_model) {
        return;
    }
    const int row = currentGridSourceRow();
    const auto* ev = m_model->eventAt(row);
    if (!ev) {
        m_audioSyncWorkbench->setActiveLineInfo(0, 0, -1, -1);
        return;
    }
    int64_t prevEnd = -1;
    int64_t nextStart = -1;
    if (const auto* prev = m_model->eventAt(row - 1)) {
        prevEnd = prev->end.milliseconds();
    }
    if (const auto* next = m_model->eventAt(row + 1)) {
        nextStart = next->start.milliseconds();
    }
    m_audioSyncWorkbench->setActiveLineInfo(ev->start.milliseconds(), ev->end.milliseconds(), prevEnd, nextStart);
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
        currentKaraokeAnchorStart(m_audioSyncWorkbench) && (ev->end.milliseconds() > ev->start.milliseconds());
    m_karaokeSession.start(ev->text, customSyls, ev->start, ev->end, currentKaraokeTagType(m_audioSyncWorkbench), anchorStart);
    syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
    if (m_timeline && m_timeline->canvas()) {
        m_timeline->canvas()->setFocus(Qt::OtherFocusReason);
    }
    statusBar()->showMessage(QStringLiteral("Applied custom split (%1 syllables)").arg(customSyls.size()), 2500);
}

void MainWindow::changeKaraokeTagType(core::KaraokeTagType tagType) {
    if (m_audioSyncWorkbench && m_audioSyncWorkbench->selectedTagType() != tagType) {
        m_audioSyncWorkbench->setSelectedTagType(tagType);
    }
    if (m_karaokeSession.isActive() && m_karaokeTargetRow >= 0) {
        m_karaokeSession.setTagType(tagType);
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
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
    syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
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
    const bool isPunchIn = m_audioSyncWorkbench && m_audioSyncWorkbench->inputMode() == KaraokeInputMode::PunchIn;
    if (isPunchIn) {
        // Non-destructive Punch-In: arm target index WITHOUT erasing later syllable taps!
        m_punchInTargetIndex = syllableIndex;
        setPlayheadMs(jumpMs);
        statusBar()->showMessage(
            QStringLiteral("Punch-In armed at unit #%1 — tap [T] to adjust locally without clearing later timing").arg(syllableIndex + 1),
            2500
        );
        return;
    }
    if (m_karaokeSession.rewindToSyllable(idx)) {
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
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
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Shift Karaoke Timing"), false);
        statusBar()->showMessage(QStringLiteral("Shifted karaoke boundaries by %1%2 ms")
                                     .arg(deltaMs > 0 ? QStringLiteral("+") : QString())
                                     .arg(deltaMs),
                                 1500);
    }
}

void MainWindow::handleKaraokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit) {
    handleKaraokeBoundaryDraggedExt(tapIndex, newMs, false, finalCommit);
}

void MainWindow::handleKaraokeBoundaryDraggedExt(int tapIndex, int64_t newMs, bool rippleShift, bool finalCommit) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0 || tapIndex < 0) {
        return;
    }
    const bool moved = rippleShift
        ? m_karaokeSession.rippleShiftBoundary(static_cast<size_t>(tapIndex), core::AssTime(newMs))
        : m_karaokeSession.setBoundaryTime(static_cast<size_t>(tapIndex), core::AssTime(newMs));
    if (moved) {
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        if (finalCommit) {
            syncKaraokeSessionToModel(
                rippleShift ? QStringLiteral("Ripple-Shift Karaoke Dividers")
                            : QStringLiteral("Adjust Karaoke Syllable Boundary"),
                m_karaokeSession.isComplete()
            );
        }
    }
}

void MainWindow::handleAudioLineBoundsDragged(int64_t newStartMs, int64_t newEndMs, bool finalCommit) {
    const int row = currentGridSourceRow();
    const auto* orig = m_model ? m_model->eventAt(row) : nullptr;
    if (!orig || newEndMs <= newStartMs) {
        return;
    }
    if (!finalCommit) {
        if (m_audioSyncWorkbench) {
            m_audioSyncWorkbench->updateActiveLineBoundsPreview(newStartMs, newEndMs);
        }
        return;
    }
    core::AssEvent updated = *orig;
    updated.start = core::AssTime(std::max<int64_t>(0, newStartMs));
    updated.end = core::AssTime(std::max<int64_t>(updated.start.milliseconds() + 20, newEndMs));
    if (updated.start == orig->start && updated.end == orig->end) {
        return;
    }
    m_undoStack->push(new EditEventCommand(
        m_model, row, *orig, updated, QStringLiteral("Audio Sync Line Bounds"), EditMergeGroup::TimelineDrag
    ));
    refreshAudioSyncActiveLine();
    if (m_karaokeTargetRow == row) {
        loadKaraokeRow(row, false);
    }
}

void MainWindow::handleInlineSplitAtTime(int64_t timeMs) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    const auto& taps = m_karaokeSession.tapTimes();
    const auto& syls = m_karaokeSession.syllables();
    for (size_t i = 0; i < syls.size() && i < taps.size(); ++i) {
        const int64_t t0 = taps[i].milliseconds();
        const int64_t t1 = (i + 1 < taps.size()) ? taps[i + 1].milliseconds() : m_karaokeSession.effectiveEnd().milliseconds();
        if (timeMs >= t0 && timeMs < t1) {
            if (utf8CodepointMidpointByteOffset(syls[i]) == 0) {
                statusBar()->showMessage(QStringLiteral("Unit #%1 has fewer than 2 characters to split").arg(i + 1), 1800);
                return;
            }
            handleUnitSplitAtIndex(static_cast<int>(i));
            return;
        }
    }
}

void MainWindow::handleInlineMergeDivider(int tapIndex) {
    if (tapIndex <= 0) {
        return;
    }
    handleUnitMergeWithNext(tapIndex - 1);
}

void MainWindow::handleUnitSplitAtIndex(int unitIndex) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0 || unitIndex < 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(unitIndex);
    if (idx >= m_karaokeSession.syllableCount()) {
        return;
    }
    const std::string& tok = m_karaokeSession.syllables()[idx];
    const size_t mid = utf8CodepointMidpointByteOffset(tok);
    if (mid == 0 || mid >= tok.size()) {
        statusBar()->showMessage(QStringLiteral("Unit #%1 has fewer than 2 characters to split").arg(unitIndex + 1), 1800);
        return;
    }
    if (m_karaokeSession.splitSyllableAt(idx, mid)) {
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Split Karaoke Unit"), m_karaokeSession.isComplete());
        statusBar()->showMessage(QStringLiteral("Split unit #%1 cleanly").arg(unitIndex + 1), 1800);
    }
}

void MainWindow::handleUnitMergeWithNext(int unitIndex) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0 || unitIndex < 0) {
        return;
    }
    if (m_karaokeSession.mergeSyllableWithNext(static_cast<size_t>(unitIndex))) {
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Merge Karaoke Units"), m_karaokeSession.isComplete());
        statusBar()->showMessage(QStringLiteral("Merged unit #%1 with next").arg(unitIndex + 1), 1800);
    }
}

void MainWindow::auditionAudioUnit(int unitIndex) {
    if (!m_karaokeSession.isActive() || !m_programMonitor || unitIndex < 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(unitIndex);
    const auto& taps = m_karaokeSession.tapTimes();
    if (idx >= taps.size()) {
        return;
    }
    const int64_t t0 = taps[idx].milliseconds();
    const int64_t t1 = (idx + 1 < taps.size()) ? taps[idx + 1].milliseconds() : m_karaokeSession.effectiveEnd().milliseconds();
    if (t1 > t0) {
        m_programMonitor->playAudioSliceMs(t0, t1);
    }
}

void MainWindow::auditionActiveLineSlice(int sliceKind, bool loop) {
    const int row = currentGridSourceRow();
    const auto* ev = m_model ? m_model->eventAt(row) : nullptr;
    if (!ev || !m_programMonitor) {
        return;
    }
    stopReverseShuttle();
    const int64_t s = ev->start.milliseconds();
    const int64_t e = ev->end.milliseconds();

    if (sliceKind == 2 && loop && e > s) {
        m_loopInMs = s;
        m_loopOutMs = e;
        m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
        m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
        setPlayheadMs(s);
        m_programMonitor->setPaused(false);
        return;
    }

    int64_t a = s;
    int64_t b = e;
    switch (sliceKind) {
        case 0: // Pre-roll: 500ms before Start -> stops cleanly at Start
            a = std::max<int64_t>(0, s - 500);
            b = s;
            break;
        case 1: // Head: first 500ms of line
            a = s;
            b = std::min(e, s + 500);
            break;
        case 2: // Active line
            a = s;
            b = e;
            break;
        case 3: // Tail: last 500ms of line
            a = std::max(s, e - 500);
            b = e;
            break;
        case 4: // Post-roll: 500ms after End -> stops cleanly at End+500ms
            a = e;
            b = e + 500;
            break;
        default:
            break;
    }
    if (b > a) {
        m_programMonitor->playAudioSliceMs(a, b);
    }
}

void MainWindow::startWordSyncSplit(bool batchSelected) {
    if (!m_model || !m_undoStack) {
        return;
    }
    if (!batchSelected) {
        const int row = currentGridSourceRow();
        const auto* ev = m_model->eventAt(row);
        if (!ev) return;
        const auto words = core::autoWordSplit(ev->visibleText());
        if (words.empty()) return;
        m_karaokeTargetRow = row;
        m_punchInTargetIndex = -1;
        const bool anchorStart = currentKaraokeAnchorStart(m_audioSyncWorkbench) && (ev->end > ev->start);
        m_karaokeSession.start(ev->text, words, ev->start, ev->end, currentKaraokeTagType(m_audioSyncWorkbench), anchorStart);
        syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
        statusBar()->showMessage(QStringLiteral("Word Sync ready: %1 words").arg(words.size()), 2500);
        return;
    }

    // Batch Word Split (non-destructive: skips lines that already have \k timing, 1 atomic undo)
    const auto rows = selectedRows();
    if (rows.empty()) return;
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t updatedCount = 0;
    const auto tagType = currentKaraokeTagType(m_audioSyncWorkbench);

    for (const int r : rows) {
        if (r < 0 || static_cast<size_t>(r) >= after.eventCount()) continue;
        core::AssEvent ev = after.eventAt(static_cast<size_t>(r));
        if (ev.type == core::AssEventType::Comment || core::eventHasKaraokeTags(ev.text)) continue;
        const auto words = core::autoWordSplit(ev.visibleText());
        if (words.size() < 2) continue;
        const int64_t durMs = std::max<int64_t>(static_cast<int64_t>(words.size()) * 10, ev.end.milliseconds() - ev.start.milliseconds());
        std::vector<core::KaraokeSyllable> syls;
        syls.reserve(words.size());
        const int totalCs = static_cast<int>((durMs + 5) / 10);
        int usedCs = 0;
        for (size_t i = 0; i < words.size(); ++i) {
            const int cs = (i + 1 == words.size()) ? std::max(1, totalCs - usedCs) : std::max(1, totalCs / static_cast<int>(words.size()));
            usedCs += cs;
            syls.push_back(core::KaraokeSyllable{words[i], cs, tagType});
        }
        ev.text = core::buildKaraokeAssText(ev.text, syls);
        ev.dirty = true;
        after.setEvent(static_cast<size_t>(r), std::move(ev));
        ++updatedCount;
    }
    if (updatedCount == 0) {
        statusBar()->showMessage(QStringLiteral("No untimed multi-word lines selected for batch split"), 2500);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after),
        QStringLiteral("Batch Word Split (%1 lines)").arg(updatedCount)
    ));
    loadKaraokeRow(currentGridSourceRow(), false);
    statusBar()->showMessage(QStringLiteral("Batch word-split %1 line(s) (1 atomic undo)").arg(updatedCount), 3000);
}

void MainWindow::applySmartOnsetPreSplit(bool batchSelected) {
    if (!m_model || !m_undoStack) {
        return;
    }
    core::AudioFeatureView featView;
    if (m_audioAnalysis) {
        featView.durationMs = m_audioAnalysis->durationMs;
        featView.peaksPerSecond = m_audioAnalysis->peaksPerSecond;
        featView.peakMax = m_audioAnalysis->peakMax;
        featView.spectrogramBins = m_audioAnalysis->spectrogramBins;
        featView.spectrogramColsPerSecond = m_audioAnalysis->spectrogramColumnsPerSecond;
        featView.spectrogramData = m_audioAnalysis->spectrogramData;
    }

    const auto rows = batchSelected ? selectedRows() : std::vector<int>{currentGridSourceRow()};
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t count = 0;
    const auto tagType = currentKaraokeTagType(m_audioSyncWorkbench);
    const bool wordMode = m_audioSyncWorkbench && m_audioSyncWorkbench->activeMode() == AudioSyncMode::WordSync;

    for (const int r : rows) {
        if (r < 0 || static_cast<size_t>(r) >= after.eventCount()) continue;
        core::AssEvent ev = after.eventAt(static_cast<size_t>(r));
        if (ev.type == core::AssEventType::Comment) continue;
        if (batchSelected && core::eventHasKaraokeTags(ev.text)) continue; // Protect timed lines in batch mode

        const auto units = wordMode ? core::autoWordSplit(ev.visibleText()) : core::autoSyllabify(ev.visibleText());
        if (units.empty()) continue;

        const auto bounds = core::suggestSyllableBoundaries(
            featView, ev.start.milliseconds(), ev.end.milliseconds(), units.size()
        );
        if (bounds.size() != units.size() + 1) continue;

        std::vector<core::KaraokeSyllable> syls;
        syls.reserve(units.size());
        for (size_t i = 0; i < units.size(); ++i) {
            const int cs = static_cast<int>(std::max<int64_t>(1, (bounds[i + 1] - bounds[i] + 5) / 10));
            syls.push_back(core::KaraokeSyllable{units[i], cs, tagType});
        }
        ev.text = core::buildKaraokeAssText(ev.text, syls);
        ev.dirty = true;
        after.setEvent(static_cast<size_t>(r), std::move(ev));
        ++count;
    }
    if (count == 0) {
        statusBar()->showMessage(QStringLiteral("No eligible lines for Smart Onset Pre-Split"), 2500);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after),
        QStringLiteral("Smart Onset Pre-Split (%1 line%2)").arg(count).arg(count == 1 ? QString() : QStringLiteral("s"))
    ));
    loadKaraokeRow(currentGridSourceRow(), false);
    statusBar()->showMessage(QStringLiteral("Placed onset-assisted dividers on %1 line(s) (Ctrl+Z to undo)").arg(count), 3500);
}

void MainWindow::snapActiveLineToKeyframe(bool snapEnd) {
    const int row = currentGridSourceRow();
    const auto* orig = m_model ? m_model->eventAt(row) : nullptr;
    if (!orig || m_keyframeTimesMs.empty()) {
        statusBar()->showMessage(QStringLiteral("No video keyframes available to snap"), 2000);
        return;
    }
    const int64_t refMs = snapEnd ? orig->end.milliseconds() : orig->start.milliseconds();
    int64_t bestKf = -1;
    int64_t bestDist = 450;
    for (const int64_t kf : m_keyframeTimesMs) {
        const int64_t d = std::abs(kf - refMs);
        if (d < bestDist) {
            bestDist = d;
            bestKf = kf;
        }
    }
    if (bestKf < 0) {
        statusBar()->showMessage(QStringLiteral("No video keyframe within ±450ms"), 2000);
        return;
    }
    core::AssEvent updated = *orig;
    if (snapEnd) {
        updated.end = core::AssTime(std::max<int64_t>(orig->start.milliseconds() + 20, bestKf));
    } else {
        updated.start = core::AssTime(std::min<int64_t>(bestKf, std::max<int64_t>(0, orig->end.milliseconds() - 20)));
    }
    if (updated.start == orig->start && updated.end == orig->end) return;
    m_undoStack->push(new EditEventCommand(
        m_model, row, *orig, updated,
        snapEnd ? QStringLiteral("Snap End to Keyframe") : QStringLiteral("Snap Start to Keyframe")
    ));
    refreshAudioSyncActiveLine();
}

void MainWindow::applyQuickLeadInOut(bool isLeadOut, int deltaMs) {
    const int row = currentGridSourceRow();
    const auto* orig = m_model ? m_model->eventAt(row) : nullptr;
    if (!orig) return;
    core::AssEvent updated = *orig;
    if (isLeadOut) {
        updated.end = core::AssTime(orig->end.milliseconds() + std::max(0, deltaMs));
    } else {
        updated.start = core::AssTime(std::max<int64_t>(0, orig->start.milliseconds() - std::max(0, deltaMs)));
    }
    if (updated.start == orig->start && updated.end == orig->end) return;
    m_undoStack->push(new EditEventCommand(
        m_model, row, *orig, updated,
        isLeadOut ? QStringLiteral("Apply Lead-Out") : QStringLiteral("Apply Lead-In")
    ));
    refreshAudioSyncActiveLine();
}

void MainWindow::closeActiveAdjacentGap() {
    const int row = currentGridSourceRow();
    const auto* cur = m_model ? m_model->eventAt(row) : nullptr;
    const auto* next = m_model ? m_model->eventAt(row + 1) : nullptr;
    if (!cur || !next || next->start <= cur->end) {
        statusBar()->showMessage(QStringLiteral("No positive gap to next line"), 2000);
        return;
    }
    const int64_t gap = next->start.milliseconds() - cur->end.milliseconds();
    if (gap > 1500) {
        statusBar()->showMessage(QStringLiteral("Gap (%1ms) exceeds 1500ms safety limit").arg(gap), 2500);
        return;
    }
    core::AssEvent updated = *cur;
    updated.end = next->start;
    m_undoStack->push(new EditEventCommand(m_model, row, *cur, updated, QStringLiteral("Close Gap to Next Line")));
    refreshAudioSyncActiveLine();
}

void MainWindow::snapActiveLineToSpeech() {
    const int row = currentGridSourceRow();
    const auto* orig = m_model ? m_model->eventAt(row) : nullptr;
    if (!orig || m_speechRegions.empty()) {
        statusBar()->showMessage(QStringLiteral("Load audio/video first to detect speech regions (VAD)"), 2500);
        return;
    }
    const auto snap = core::snapLineToSpeech(m_speechRegions, orig->start.milliseconds(), orig->end.milliseconds(), 80, 120);
    if (!snap.changed) {
        statusBar()->showMessage(QStringLiteral("Line already aligned to detected speech region"), 2000);
        return;
    }
    core::AssEvent updated = *orig;
    updated.start = core::AssTime(snap.startMs);
    updated.end = core::AssTime(snap.endMs);
    m_undoStack->push(new EditEventCommand(m_model, row, *orig, updated, QStringLiteral("Snap Line to Speech (VAD)")));
    refreshAudioSyncActiveLine();
}

void MainWindow::openLinearDriftSyncDialog() {
    if (!m_model || m_model->rowCount() == 0) return;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("2-Point Linear Drift Sync (Non-Destructive)"));
    dlg.setMinimumWidth(420);
    auto* lay = new QVBoxLayout(&dlg);
    auto* info = new QLabel(
        QStringLiteral("Align constant offset + linear drift (e.g. CD FLAC vs MV, TV vs Blu-ray) in 1 atomic undo.\n"
                       "Enter two known reference timestamps (Anchor 1 near start, Anchor 2 near end):"),
        &dlg
    );
    info->setWordWrap(true);
    lay->addWidget(info);

    const auto* firstEv = m_model->eventAt(0);
    const auto* lastEv = m_model->eventAt(m_model->rowCount() - 1);
    auto* form = new QFormLayout();
    auto* orig1Edit = new QLineEdit(QString::fromStdString(firstEv ? firstEv->start.toString() : "0:00:00.00"), &dlg);
    auto* tgt1Edit = new QLineEdit(orig1Edit->text(), &dlg);
    auto* orig2Edit = new QLineEdit(QString::fromStdString(lastEv ? lastEv->start.toString() : "0:01:00.00"), &dlg);
    auto* tgt2Edit = new QLineEdit(orig2Edit->text(), &dlg);
    auto* selOnlyCheck = new QCheckBox(QStringLiteral("Apply to selected rows only (unchecked = all Dialogue lines)"), &dlg);
    form->addRow(QStringLiteral("Anchor 1 Original:"), orig1Edit);
    form->addRow(QStringLiteral("Anchor 1 Target:"), tgt1Edit);
    form->addRow(QStringLiteral("Anchor 2 Original:"), orig2Edit);
    form->addRow(QStringLiteral("Anchor 2 Target:"), tgt2Edit);
    form->addRow(QString(), selOnlyCheck);
    lay->addLayout(form);

    auto* previewLbl = new QLabel(&dlg);
    previewLbl->setObjectName(QStringLiteral("subtleLabel"));
    lay->addWidget(previewLbl);

    auto updatePreview = [&]() {
        const auto o1 = core::AssTime::parseFlexible(orig1Edit->text().toStdString());
        const auto t1 = core::AssTime::parseFlexible(tgt1Edit->text().toStdString());
        const auto o2 = core::AssTime::parseFlexible(orig2Edit->text().toStdString());
        const auto t2 = core::AssTime::parseFlexible(tgt2Edit->text().toStdString());
        if (!o1 || !t1 || !o2 || !t2) {
            previewLbl->setText(QStringLiteral("Enter valid ASS timestamps (e.g. 0:00:12.50)"));
            return;
        }
        const auto p = core::computeLinearDriftSync(o1->milliseconds(), t1->milliseconds(), o2->milliseconds(), t2->milliseconds());
        if (!p.valid) {
            previewLbl->setText(QStringLiteral("Anchors invalid or inverted."));
            return;
        }
        previewLbl->setText(QStringLiteral("Scale: %1x  •  Offset: %2 ms")
                                .arg(p.scale, 0, 'f', 5)
                                .arg(p.offsetMs, 0, 'f', 1));
    };
    connect(orig1Edit, &QLineEdit::textChanged, &dlg, updatePreview);
    connect(tgt1Edit, &QLineEdit::textChanged, &dlg, updatePreview);
    connect(orig2Edit, &QLineEdit::textChanged, &dlg, updatePreview);
    connect(tgt2Edit, &QLineEdit::textChanged, &dlg, updatePreview);
    updatePreview();

    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) return;

    const auto o1 = core::AssTime::parseFlexible(orig1Edit->text().toStdString());
    const auto t1 = core::AssTime::parseFlexible(tgt1Edit->text().toStdString());
    const auto o2 = core::AssTime::parseFlexible(orig2Edit->text().toStdString());
    const auto t2 = core::AssTime::parseFlexible(tgt2Edit->text().toStdString());
    if (!o1 || !t1 || !o2 || !t2) return;
    const auto params = core::computeLinearDriftSync(o1->milliseconds(), t1->milliseconds(), o2->milliseconds(), t2->milliseconds());
    if (!params.valid) return;

    std::vector<size_t> targets;
    if (selOnlyCheck->isChecked()) {
        for (const int r : selectedRows()) {
            if (r >= 0) targets.push_back(static_cast<size_t>(r));
        }
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t nMod = core::applyLinearDriftSync(after, params, targets, true);
    if (nMod == 0) return;

    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after),
        QStringLiteral("2-Point Linear Drift Sync (%1 lines)").arg(nMod)
    ));
    refreshAudioSyncActiveLine();
    statusBar()->showMessage(QStringLiteral("Applied 2-Point Linear Drift Sync to %1 line(s)").arg(nMod), 3500);
}

void MainWindow::openChorusCloneDialog() {
    const int srcRow = currentGridSourceRow();
    const auto* srcEv = m_model ? m_model->eventAt(srcRow) : nullptr;
    if (!srcEv || !core::eventHasKaraokeTags(srcEv->text)) {
        statusBar()->showMessage(QStringLiteral("Select a timed \\k/\\kf chorus line first to clone its rhythm"), 3000);
        return;
    }

    core::AudioFeatureView featView;
    const core::AudioFeatureView* audioPtr = nullptr;
    if (m_audioAnalysis) {
        featView.durationMs = m_audioAnalysis->durationMs;
        featView.peaksPerSecond = m_audioAnalysis->peaksPerSecond;
        featView.peakMax = m_audioAnalysis->peakMax;
        featView.spectrogramBins = m_audioAnalysis->spectrogramBins;
        featView.spectrogramColsPerSecond = m_audioAnalysis->spectrogramColumnsPerSecond;
        featView.spectrogramData = m_audioAnalysis->spectrogramData;
        audioPtr = &featView;
    }

    const auto matches = core::findMatchingChorusLines(m_model->document(), static_cast<size_t>(srcRow), audioPtr, 0.70);
    if (matches.empty()) {
        statusBar()->showMessage(QStringLiteral("No repeating chorus/verse lines found matching this lyric"), 3000);
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Clone Chorus Rhythm (Non-Destructive Preview)"));
    dlg.setMinimumSize(480, 300);
    auto* lay = new QVBoxLayout(&dlg);
    auto* lbl = new QLabel(
        QStringLiteral("Source Row #%1: \"%2\"\nSelect target lines to receive this line's \\k rhythm (already-timed lines are unchecked by default):")
            .arg(srcRow + 1)
            .arg(QString::fromStdString(srcEv->visibleText())),
        &dlg
    );
    lbl->setWordWrap(true);
    lay->addWidget(lbl);

    auto* list = new QListWidget(&dlg);
    for (const auto& m : matches) {
        const auto* ev = m_model->eventAt(static_cast<int>(m.targetRow));
        if (!ev) continue;
        const QString itemText = QStringLiteral("Row #%1 [%2]  (Match %3%, shift %4%5ms)%6 — %7")
                                     .arg(m.targetRow + 1)
                                     .arg(QString::fromStdString(ev->start.toString()))
                                     .arg(static_cast<int>(std::lround(m.combinedScore * 100.0)))
                                     .arg(m.suggestedShiftMs >= 0 ? QStringLiteral("+") : QString())
                                     .arg(m.suggestedShiftMs)
                                     .arg(m.alreadyTimed ? QStringLiteral(" [TIMED]") : QString())
                                     .arg(QString::fromStdString(ev->visibleText()));
        auto* it = new QListWidgetItem(itemText, list);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(m.alreadyTimed ? Qt::Unchecked : Qt::Checked);
        it->setData(Qt::UserRole, static_cast<int>(m.targetRow));
        it->setData(Qt::UserRole + 1, static_cast<qlonglong>(m.suggestedShiftMs));
    }
    lay->addWidget(list, 1);

    auto* applyAudioShiftCheck = new QCheckBox(QStringLiteral("Also apply suggested audio cross-correlation shift (ms)"), &dlg);
    applyAudioShiftCheck->setChecked(audioPtr != nullptr);
    auto* scaleDurCheck = new QCheckBox(QStringLiteral("Scale rhythm proportionally to target line's existing duration"), &dlg);
    lay->addWidget(applyAudioShiftCheck);
    lay->addWidget(scaleDurCheck);

    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) return;

    const auto pattern = core::extractKaraokeRhythm(*srcEv);
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t clonedCount = 0;

    for (int i = 0; i < list->count(); ++i) {
        const auto* it = list->item(i);
        if (!it || it->checkState() != Qt::Checked) continue;
        const size_t targetRow = static_cast<size_t>(it->data(Qt::UserRole).toInt());
        if (targetRow >= after.eventCount()) continue;
        core::AssEvent ev = after.eventAt(targetRow);
        if (applyAudioShiftCheck->isChecked()) {
            const int64_t shiftMs = static_cast<int64_t>(it->data(Qt::UserRole + 1).toLongLong());
            if (shiftMs != 0) {
                ev.start = core::AssTime(std::max<int64_t>(0, ev.start.milliseconds() + shiftMs));
                ev.end = core::AssTime(std::max<int64_t>(ev.start.milliseconds() + 20, ev.end.milliseconds() + shiftMs));
            }
        }
        ev = core::applyKaraokeRhythm(ev, pattern, scaleDurCheck->isChecked());
        after.setEvent(targetRow, std::move(ev));
        ++clonedCount;
    }

    if (clonedCount == 0) return;
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after),
        QStringLiteral("Clone Chorus Rhythm (%1 lines)").arg(clonedCount)
    ));
    statusBar()->showMessage(QStringLiteral("Cloned karaoke rhythm to %1 matching chorus line(s) (1 atomic undo)").arg(clonedCount), 4000);
}

void MainWindow::openKanjiTimerDialog() {
    const int srcRow = currentGridSourceRow();
    const auto* srcEv = m_model ? m_model->eventAt(srcRow) : nullptr;
    if (!srcEv || !core::eventHasKaraokeTags(srcEv->text)) {
        statusBar()->showMessage(QStringLiteral("Select a timed Kana/Romaji \\k line first to map onto Kanji"), 3000);
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Kanji / Furigana Timer"));
    dlg.setMinimumWidth(440);
    auto* lay = new QVBoxLayout(&dlg);
    auto* info = new QLabel(
        QStringLiteral("Map timed syllables from Row #%1 onto Kanji groups separated by '|' (e.g. 漢|字|の|風).\n"
                       "Produces Aegisub karaskel-compatible `kanji|furi` ruby tokens conserving exact total duration:")
            .arg(srcRow + 1),
        &dlg
    );
    info->setWordWrap(true);
    lay->addWidget(info);

    auto* kanjiEdit = new QLineEdit(&dlg);
    kanjiEdit->setPlaceholderText(QStringLiteral("Enter Kanji groups separated by '|' e.g. 漢字|の|風"));
    if (const auto* nextEv = m_model->eventAt(srcRow + 1)) {
        const auto autoGroups = core::autoSyllabify(nextEv->visibleText());
        kanjiEdit->setText(QString::fromStdString(core::formatPipeSyllables(autoGroups)));
    }
    auto* rubyCheck = new QCheckBox(QStringLiteral("Attach Furigana markup (`kanji|furi`) for karaskel.lua"), &dlg);
    rubyCheck->setChecked(true);
    auto* insertNewCheck = new QCheckBox(QStringLiteral("Insert as new Kanji line below (non-destructive, keeps source Kana line)"), &dlg);
    insertNewCheck->setChecked(true);

    lay->addWidget(kanjiEdit);
    lay->addWidget(rubyCheck);
    lay->addWidget(insertNewCheck);

    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) return;

    const auto groups = core::parsePipeSyllables(kanjiEdit->text().toStdString());
    if (groups.empty()) return;
    const auto timedKana = core::parseKaraokeSyllables(srcEv->text);
    const auto mapped = core::mapKanjiSyllables(timedKana, groups, {}, rubyCheck->isChecked());
    if (mapped.empty()) return;

    core::AssEvent kanjiEv = *srcEv;
    kanjiEv.text = core::buildKaraokeAssText(srcEv->text, mapped);
    kanjiEv.dirty = true;

    if (insertNewCheck->isChecked()) {
        m_undoStack->push(new InsertEventCommand(
            m_model, srcRow + 1, kanjiEv, QStringLiteral("Kanji Timer: Insert Timed Kanji Line")
        ));
        selectRow(srcRow + 1);
    } else {
        m_undoStack->push(new EditEventCommand(
            m_model, srcRow, *srcEv, kanjiEv, QStringLiteral("Kanji Timer: Map Line")
        ));
    }
    statusBar()->showMessage(QStringLiteral("Mapped %1 timed syllables onto %2 Kanji group(s)")
                                 .arg(timedKana.size()).arg(mapped.size()), 3500);
}

void MainWindow::undoKaraokeTap() {
    if (!m_karaokeSession.isActive()) {
        return;
    }
    const auto prevTap = m_karaokeSession.lastTapTime();
    if (!m_karaokeSession.undoTap()) {
        return;
    }
    syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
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
    m_karaokeSession.setTagType(currentKaraokeTagType(m_audioSyncWorkbench));
    const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                              ? m_programMonitor->precisePositionMs()
                              : m_playheadMs;
    const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                      ? static_cast<int64_t>(currentKaraokeLatencyOffsetMs(m_audioSyncWorkbench))
                                      : 0;
    const int64_t endMs = std::max<int64_t>(0, rawMs + latencyOffset);
    if (!m_karaokeSession.finalize(core::AssTime(endMs))) {
        return;
    }
    syncKaraokeHudWidgets(m_timeline, m_audioSyncWorkbench, m_karaokeSession);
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

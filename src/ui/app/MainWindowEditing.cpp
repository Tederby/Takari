#include "ui/app/MainWindow.hpp"

#include "core/AssTime.hpp"
#include "core/TimelineOps.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace aegicut::ui {

namespace {

// Floor raw millisecond playhead positions to ASS centiseconds so serialized .ass boundaries
// never round UP past the displayed video frame's PTS after Ctrl+K / Q / W cuts.
[[nodiscard]] int64_t floorToAssCentiseconds(int64_t ms) noexcept {
    return std::max<int64_t>(0, (ms / 10) * 10);
}

} // namespace

void MainWindow::rippleDeleteSelectedLines() {
    if (guardTranslationLock(QStringLiteral("ripple delete"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    std::vector<size_t> indices;
    indices.reserve(rows.size());
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<size_t>(r));
        }
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::rippleDeleteEvents(after, indices);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Ripple Delete %1 Subtitle Line%2")
            .arg(rows.size())
            .arg(rows.size() == 1 ? QString() : QStringLiteral("s"))
    ));
    if (m_model->rowCount() > 0) {
        selectRow(static_cast<int>(res.activeRow));
    } else {
        deselectAllLines();
    }
}

int MainWindow::resolveTargetRowForPlayhead(bool requireSpanningForSplit) const {
    const int selected = currentGridSourceRow();
    if (selected >= 0 && selected < m_model->rowCount()) {
        if (!requireSpanningForSplit) {
            return selected;
        }
        if (const auto* ev = m_model->eventAt(selected);
            ev && ev->start.milliseconds() < m_playheadMs && m_playheadMs < ev->end.milliseconds()) {
            return selected;
        }
    }
    // Fallback: find clip strictly spanning playhead
    const int n = m_model->rowCount();
    for (int i = 0; i < n; ++i) {
        if (const auto* ev = m_model->eventAt(i)) {
            if (requireSpanningForSplit) {
                if (ev->start.milliseconds() < m_playheadMs && m_playheadMs < ev->end.milliseconds()) {
                    return i;
                }
            } else if (ev->start.milliseconds() <= m_playheadMs && m_playheadMs <= ev->end.milliseconds()) {
                return i;
            }
        }
    }
    return selected >= 0 && selected < n ? selected : -1;
}

void MainWindow::handleRazorSplit(int row, int64_t ms) {
    if (guardTranslationLock(QStringLiteral("clip split"))) {
        return;
    }
    if (row < 0 || row >= m_model->rowCount()) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::splitEventAtTime(after, static_cast<size_t>(row), core::AssTime(ms), true);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Split Subtitle Clip")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::liveSplitAtPlayhead() {
    if (guardTranslationLock(QStringLiteral("split at playhead"))) {
        return;
    }
    if (!m_model) {
        return;
    }
    const int64_t splitMs = floorToAssCentiseconds(m_playheadMs);

    // Premiere Pro track-targeting Ctrl+K:
    // - When a single track is pinned (e.g., Follow L1), strictly slice only that pinned layer.
    // - Otherwise, strictly slice all Targeted ([T]) & Unlocked layers.
    // - Never silently fall back to slicing an unrelated/untargeted track.
    if (m_timeline && m_timeline->canvas()) {
        const auto* canvas = m_timeline->canvas();
        const int pinnedLayer = canvas->followTargetLayer();
        core::AssDocument before = m_model->document();
        core::AssDocument after = before;
        bool changed = false;
        size_t lastActive = 0;
        for (size_t i = after.eventCount(); i-- > 0;) {
            const auto& ev = after.eventAt(i);
            if (canvas->isLayerLocked(ev.layer)) {
                continue;
            }
            if (pinnedLayer >= 0) {
                if (ev.layer != pinnedLayer) {
                    continue;
                }
            } else if (!canvas->isLayerTargeted(ev.layer)) {
                continue;
            }
            const auto res = core::splitEventAtTime(after, i, core::AssTime(splitMs), true);
            if (res.changed) {
                changed = true;
                lastActive = res.activeRow;
            }
        }
        if (changed) {
            m_undoStack->push(new DocumentSnapshotCommand(
                m_model,
                std::move(before),
                std::move(after),
                pinnedLayer >= 0
                    ? QStringLiteral("Split at Playhead (Layer L%1)").arg(pinnedLayer)
                    : QStringLiteral("Split at Playhead (Targeted Tracks)")
            ));
            selectRow(static_cast<int>(lastActive));
        }
        return;
    }

    const int row = resolveTargetRowForPlayhead(true);
    if (row < 0) {
        return;
    }
    handleRazorSplit(row, splitMs);
}

void MainWindow::liveSplitAllTracksAtPlayhead() {
    liveSplitAllTracksAtTime(m_playheadMs);
}

void MainWindow::liveSplitAllTracksAtTime(int64_t ms) {
    if (guardTranslationLock(QStringLiteral("split all tracks"))) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool changed = false;
    size_t lastActive = 0;

    // Respect locked tracks in TimelineCanvasWidget
    for (size_t i = after.eventCount(); i-- > 0;) {
        const auto& ev = after.eventAt(i);
        if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(ev.layer)) {
            continue;
        }
        const auto res = core::splitEventAtTime(after, i, core::AssTime(ms), true);
        if (res.changed) {
            changed = true;
            lastActive = res.activeRow;
        }
    }
    if (!changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Add Edit to All Tracks")));
    selectRow(static_cast<int>(lastActive));
}

void MainWindow::liveTrimStartAtPlayhead() {
    if (guardTranslationLock(QStringLiteral("trim start"))) {
        return;
    }
    const int row = resolveTargetRowForPlayhead(false);
    if (row < 0) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::trimStartToTime(after, static_cast<size_t>(row), core::AssTime(floorToAssCentiseconds(m_playheadMs)), true);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Trim Start & Cut Previous Overlap")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::liveTrimEndAtPlayhead() {
    if (guardTranslationLock(QStringLiteral("trim end"))) {
        return;
    }
    const int row = resolveTargetRowForPlayhead(false);
    if (row < 0) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::trimEndToTime(after, static_cast<size_t>(row), core::AssTime(floorToAssCentiseconds(m_playheadMs)));
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Trim End (Discard Right Tail)")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::nudgeSelectedLines(int frameDelta) {
    if (guardTranslationLock(QStringLiteral("timing nudge"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty() || frameDelta == 0) {
        return;
    }
    const double fps = (m_programMonitor && m_programMonitor->videoWidget() &&
                        m_programMonitor->videoWidget()->fps() > 1.0)
                           ? m_programMonitor->videoWidget()->fps()
                           : 23.976;
    const int64_t deltaMs = static_cast<int64_t>(std::llround((1000.0 / fps) * static_cast<double>(frameDelta)));
    if (deltaMs == 0) {
        return;
    }

    if (rows.size() == 1) {
        const int r = rows.front();
        const auto* orig = m_model->eventAt(r);
        if (!orig) {
            return;
        }
        core::AssDocument temp = m_model->document();
        const auto res = core::nudgeEventByMs(temp, static_cast<size_t>(r), deltaMs);
        if (!res.changed) {
            return;
        }
        m_undoStack->push(new EditEventCommand(
            m_model,
            r,
            *orig,
            temp.eventAt(static_cast<size_t>(r)),
            QStringLiteral("Nudge Subtitle Clip"),
            EditMergeGroup::TimelineDrag
        ));
        return;
    }

    const auto& doc = m_model->document();
    int64_t earliestStart = std::numeric_limits<int64_t>::max();
    for (const int r : rows) {
        if (r >= 0 && static_cast<size_t>(r) < doc.eventCount()) {
            earliestStart = std::min(earliestStart, doc.eventAt(static_cast<size_t>(r)).start.milliseconds());
        }
    }
    const int64_t groupDeltaMs = (earliestStart < std::numeric_limits<int64_t>::max())
                                     ? std::max(deltaMs, -earliestStart)
                                     : deltaMs;
    if (groupDeltaMs == 0) {
        return;
    }
    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(rows.size());
    for (const int r : rows) {
        const auto* orig = m_model->eventAt(r);
        if (!orig) continue;
        if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(orig->layer)) continue;
        const int64_t dur = std::max<int64_t>(0, orig->durationMs());
        const int64_t newStart = std::max<int64_t>(0, orig->start.milliseconds() + groupDeltaMs);
        core::AssEvent updated = *orig;
        updated.start = core::AssTime(newStart);
        updated.end = core::AssTime(newStart + dur);
        if (updated.start != orig->start || updated.end != orig->end) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *orig, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    m_undoStack->push(new BatchEditEventsCommand(
        m_model,
        std::move(changes),
        QStringLiteral("Nudge %1 Subtitle Clips").arg(rows.size()),
        EditMergeGroup::TimelineDrag
    ));
}

void MainWindow::changeSelectedLayer(int deltaLayer) {
    if (guardTranslationLock(QStringLiteral("layer change"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty() || deltaLayer == 0) {
        return;
    }
    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(rows.size());
    for (const int r : rows) {
        const auto* orig = m_model->eventAt(r);
        if (!orig) continue;
        if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(orig->layer)) continue;
        const int nextLayer = std::max(0, orig->layer + deltaLayer);
        if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(nextLayer)) continue;
        if (nextLayer == orig->layer) continue;
        core::AssEvent updated = *orig;
        updated.layer = nextLayer;
        changes.push_back(BatchEditEventsCommand::RowChange{r, *orig, std::move(updated)});
    }
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            QStringLiteral("Change Subtitle Layer")
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model,
            std::move(changes),
            QStringLiteral("Change Layer for %1 Clips").arg(rows.size())
        ));
    }
}

void MainWindow::deleteTrackLayer(int assLayer) {
    if (guardTranslationLock(QStringLiteral("delete track layer"))) {
        return;
    }
    if (!m_model || assLayer < 0) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t removedCount = 0;
    for (size_t i = after.eventCount(); i-- > 0;) {
        if (after.eventAt(i).layer == assLayer) {
            after.removeEvent(i);
            ++removedCount;
        }
    }
    if (m_timeline && m_timeline->canvas()) {
        m_timeline->canvas()->removeExplicitLayer(assLayer);
    }
    if (removedCount > 0) {
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model,
            std::move(before),
            std::move(after),
            QStringLiteral("Delete Track Layer %1 (%2 clips)").arg(assLayer).arg(removedCount)
        ));
        reconcileSelectionAfterModelChange();
        statusBar()->showMessage(QStringLiteral("Deleted Track Layer %1 (%2 clips removed)").arg(assLayer).arg(removedCount), 2500);
    } else {
        statusBar()->showMessage(QStringLiteral("Removed empty Track Layer %1").arg(assLayer), 2000);
    }
}

void MainWindow::deleteMarkerAtPlayhead() {
    if (!m_timeline) {
        return;
    }
    if (m_timeline->deleteSelectedMarker() || m_timeline->deleteMarkerNear(m_playheadMs, 350)) {
        statusBar()->showMessage(QStringLiteral("Deleted marker"), 1500);
    } else {
        statusBar()->showMessage(QStringLiteral("No marker selected or near playhead"), 1500);
    }
}

void MainWindow::toggleSelectedComment() {
    if (guardTranslationLock(QStringLiteral("comment toggle"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    if (rows.size() == 1) {
        const int r = rows.front();
        const auto* cur = m_model->eventAt(r);
        if (!cur) {
            return;
        }
        core::AssEvent updated = *cur;
        updated.type = (cur->type == core::AssEventType::Comment)
                           ? core::AssEventType::Dialogue
                           : core::AssEventType::Comment;
        m_undoStack->push(new EditEventCommand(
            m_model,
            r,
            *cur,
            updated,
            QStringLiteral("Toggle Comment / Enable Clip")
        ));
        return;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(rows.size());
    for (const int r : rows) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(cur->layer)) continue;
        core::AssEvent updated = *cur;
        updated.type = (updated.type == core::AssEventType::Comment)
                           ? core::AssEventType::Dialogue
                           : core::AssEventType::Comment;
        changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
    }
    if (changes.empty()) {
        return;
    }
    m_undoStack->push(new BatchEditEventsCommand(
        m_model,
        std::move(changes),
        QStringLiteral("Toggle %1 Clips Comment/Dialogue").arg(rows.size())
    ));
}

void MainWindow::duplicateSelectedLines() {
    if (guardTranslationLock(QStringLiteral("duplicate line"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t insertBase = static_cast<size_t>(rows.back()) + 1;
    std::set<int> newSelection;
    for (size_t i = 0; i < rows.size(); ++i) {
        core::AssEvent copy = before.eventAt(static_cast<size_t>(rows[i]));
        copy.stableId = 0; // Assign fresh identity so duplicate does not alias original's reference
        const size_t dst = insertBase + i;
        after.insertEvent(dst, std::move(copy));
        newSelection.insert(static_cast<int>(dst));
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Duplicate %1 Subtitle Line%2").arg(rows.size()).arg(rows.size() == 1 ? QString() : QStringLiteral("s"))
    ));
    selectRows(newSelection, *newSelection.begin());
}

void MainWindow::joinSelectedLines(const QString& separator) {
    if (guardTranslationLock(QStringLiteral("join lines"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.size() < 2) {
        statusBar()->showMessage(QStringLiteral("Select at least 2 subtitle lines to join"), 2000);
        return;
    }
    std::vector<size_t> indices;
    indices.reserve(rows.size());
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<size_t>(r));
        }
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::joinEvents(after, indices, separator.toStdString());
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Join %1 Subtitle Lines").arg(rows.size())
    ));
    selectRow(static_cast<int>(res.activeRow));
    statusBar()->showMessage(QStringLiteral("Joined %1 lines").arg(rows.size()), 2000);
}

void MainWindow::sortScriptByStartTime() {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const int prevRow = currentGridSourceRow();
    std::optional<core::AssEvent> prevEvent;
    int prevDuplicateOrdinal = 0;
    auto sameEvent = [](const core::AssEvent& a, const core::AssEvent& b) {
        return a.type == b.type && a.layer == b.layer && a.start == b.start && a.end == b.end &&
               a.style == b.style && a.actor == b.actor && a.marginL == b.marginL &&
               a.marginR == b.marginR && a.marginV == b.marginV && a.effect == b.effect &&
               a.text == b.text;
    };
    if (prevRow >= 0 && static_cast<size_t>(prevRow) < before.eventCount()) {
        prevEvent = before.eventAt(static_cast<size_t>(prevRow));
        for (int i = 0; i < prevRow; ++i) {
            if (sameEvent(before.eventAt(static_cast<size_t>(i)), *prevEvent)) {
                ++prevDuplicateOrdinal;
            }
        }
    }

    const auto res = core::sortEventsByStart(after);
    if (!res.changed) {
        statusBar()->showMessage(QStringLiteral("Subtitle script is already sorted by start time"), 2000);
        return;
    }

    int targetRow = 0;
    if (prevEvent.has_value()) {
        int seen = 0;
        for (size_t i = 0; i < after.eventCount(); ++i) {
            if (sameEvent(after.eventAt(i), *prevEvent)) {
                if (seen == prevDuplicateOrdinal) {
                    targetRow = static_cast<int>(i);
                    break;
                }
                ++seen;
            }
        }
    }

    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Sort Script by Start Time")
    ));
    selectRow(targetRow);
    statusBar()->showMessage(QStringLiteral("Sorted %1 lines chronologically").arg(m_model->rowCount()), 2000);
}

void MainWindow::assignStyleToSelected(const QString& styleName) {
    if (guardTranslationLock(QStringLiteral("style assignment"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty() || styleName.trimmed().isEmpty()) {
        return;
    }
    const std::string target = styleName.trimmed().toStdString();
    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(rows.size());
    for (const int r : rows) {
        const auto* orig = m_model->eventAt(r);
        if (!orig || orig->style == target) continue;
        core::AssEvent updated = *orig;
        updated.style = target;
        changes.push_back(BatchEditEventsCommand::RowChange{r, *orig, std::move(updated)});
    }
    if (changes.empty()) {
        return;
    }
    m_undoStack->push(new BatchEditEventsCommand(
        m_model,
        std::move(changes),
        QStringLiteral("Assign Style \"%1\"").arg(styleName)
    ));
    statusBar()->showMessage(QStringLiteral("Assigned style \"%1\" to %2 line(s)").arg(styleName).arg(rows.size()), 2000);
}

void MainWindow::copySelectedPlainText() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    QStringList lines;
    for (const int r : rows) {
        if (const auto* ev = m_model->eventAt(r)) {
            lines.push_back(QString::fromStdString(ev->visibleText()).replace(QStringLiteral("\\N"), QStringLiteral("\n")));
        }
    }
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(lines.join(QLatin1Char('\n')));
        statusBar()->showMessage(QStringLiteral("Copied %1 subtitle line(s) to clipboard").arg(lines.size()), 1800);
    }
}

void MainWindow::focusGridFilter() {
    if (m_gridDock) {
        m_gridDock->show();
        m_gridDock->raise();
    }
    if (m_gridPanel) {
        m_gridPanel->focusSearchBox();
    }
}

void MainWindow::insertLineAtPlayhead() {
    if (guardTranslationLock(QStringLiteral("line insertion"))) {
        return;
    }
    const int current = currentGridSourceRow();
    core::AssEvent ev;
    ev.start = core::AssTime(m_playheadMs);
    ev.end = ev.start + m_defaultLineDurationMs;
    if (const auto* cur = m_model->eventAt(current)) {
        ev.style = cur->style;
        ev.layer = cur->layer;
    }

    // Pick lowest targeted & unlocked layer if current layer is locked
    if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(ev.layer)) {
        const auto& layers = m_timeline->canvas()->laneLayout().layers;
        for (const int l : layers) {
            if (!m_timeline->canvas()->isLayerLocked(l) && m_timeline->canvas()->isLayerTargeted(l)) {
                ev.layer = l;
                break;
            }
        }
    }

    // Insert chronologically by start time so Grid and Timeline stay ordered
    int insertAt = m_model->rowCount();
    for (int i = 0; i < m_model->rowCount(); ++i) {
        if (const auto* existing = m_model->eventAt(i); existing && existing->start > ev.start) {
            insertAt = i;
            break;
        }
    }

    m_undoStack->push(new InsertEventCommand(
        m_model,
        insertAt,
        ev,
        QStringLiteral("Insert Subtitle at Playhead")
    ));
    selectRow(insertAt);
    if (m_timeline) {
        m_timeline->ensureTimeVisible(ev.start.milliseconds());
    }
    if (m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(false);
    }
}

void MainWindow::insertLineForLoopRange() {
    if (guardTranslationLock(QStringLiteral("line insertion"))) {
        return;
    }
    if (m_loopInMs < 0 || m_loopOutMs <= m_loopInMs) {
        statusBar()->showMessage(QStringLiteral("Set Loop In (I) and Loop Out (O) first"), 2500);
        return;
    }
    const int current = currentGridSourceRow();
    core::AssEvent ev;
    ev.start = core::AssTime(m_loopInMs);
    ev.end = core::AssTime(m_loopOutMs);
    if (const auto* cur = m_model->eventAt(current)) {
        ev.style = cur->style;
        ev.layer = cur->layer;
    }
    int insertAt = m_model->rowCount();
    for (int i = 0; i < m_model->rowCount(); ++i) {
        if (const auto* existing = m_model->eventAt(i); existing && existing->start > ev.start) {
            insertAt = i;
            break;
        }
    }
    m_undoStack->push(new InsertEventCommand(
        m_model,
        insertAt,
        ev,
        QStringLiteral("Insert Subtitle for Loop Range")
    ));
    selectRow(insertAt);
}

void MainWindow::insertLineAfterSelected() {
    if (guardTranslationLock(QStringLiteral("line insertion"))) {
        return;
    }
    const int current = currentGridSourceRow();
    const int insertAt = (current >= 0) ? (current + 1) : m_model->rowCount();

    core::AssEvent ev;
    if (const auto* prev = m_model->eventAt(current)) {
        ev.start = prev->end;
        ev.end = prev->end + m_defaultLineDurationMs;
        ev.style = prev->style;
        ev.layer = prev->layer;
    } else {
        ev.start = core::AssTime(0);
        ev.end = core::AssTime(m_defaultLineDurationMs);
    }

    if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(ev.layer)) {
        const auto& layers = m_timeline->canvas()->laneLayout().layers;
        for (const int l : layers) {
            if (!m_timeline->canvas()->isLayerLocked(l) && m_timeline->canvas()->isLayerTargeted(l)) {
                ev.layer = l;
                break;
            }
        }
    }

    m_undoStack->push(new InsertEventCommand(m_model, insertAt, ev));
    selectRow(insertAt);
}

void MainWindow::deleteSelectedLine() {
    if (guardTranslationLock(QStringLiteral("delete line"))) {
        return;
    }
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }

    if (rows.size() == 1) {
        const int current = rows.front();
        m_undoStack->push(new RemoveEventCommand(m_model, current));
        if (m_model->rowCount() > 0) {
            selectRow(std::min(current, m_model->rowCount() - 1));
        } else {
            deselectAllLines();
        }
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
        const size_t idx = static_cast<size_t>(*it);
        if (idx < after.eventCount()) {
            after.removeEvent(idx);
        }
    }
    const int firstDeleted = rows.front();
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Delete %1 Subtitle Lines").arg(rows.size())
    ));
    if (m_model->rowCount() > 0) {
        selectRow(std::min(firstDeleted, m_model->rowCount() - 1));
    } else {
        deselectAllLines();
    }
}

} // namespace aegicut::ui

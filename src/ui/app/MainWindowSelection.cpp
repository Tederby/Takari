#include "ui/app/MainWindow.hpp"

#include <QItemSelection>
#include <QItemSelectionModel>
#include <QSignalBlocker>
#include <QStatusBar>

#include <algorithm>
#include <limits>
#include <set>

namespace aegicut::ui {

int MainWindow::currentGridSourceRow() const {
    return m_gridPanel ? m_gridPanel->currentSourceRow() : -1;
}

void MainWindow::selectRow(int row) {
    if (row < 0 || row >= m_model->rowCount()) {
        deselectAllLines();
        return;
    }
    selectRows({row}, row);
}

void MainWindow::selectRows(const std::set<int>& rows, int primaryRow) {
    const int n = m_model->rowCount();
    std::set<int> valid;
    for (const int r : rows) {
        if (r >= 0 && r < n) {
            valid.insert(r);
        }
    }
    int resolvedPrimary = (primaryRow >= 0 && primaryRow < n) ? primaryRow : -1;
    if (resolvedPrimary >= 0) {
        valid.insert(resolvedPrimary);
    } else if (!valid.empty()) {
        resolvedPrimary = *valid.begin();
    }

    m_syncingSelection = true;
    m_explicitlyDeselected = valid.empty();
    m_lastSelectedRows = valid;
    if (resolvedPrimary >= 0) {
        m_lastActiveRow = resolvedPrimary;
    }
    if (m_gridPanel) {
        m_gridPanel->selectSourceRows(valid, resolvedPrimary);
    }
    m_timeline->setSelectedRows(valid, resolvedPrimary);
    m_syncingSelection = false;

    onActiveRowChanged(resolvedPrimary);
}

void MainWindow::selectAllLines() {
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    std::set<int> all;
    for (int i = 0; i < n; ++i) {
        all.insert(i);
    }
    const int cur = currentGridSourceRow();
    selectRows(all, (cur >= 0 && cur < n) ? cur : 0);
    statusBar()->showMessage(QStringLiteral("Selected all %1 subtitle clips").arg(n), 1500);
}

void MainWindow::deselectAllLines() {
    m_syncingSelection = true;
    m_explicitlyDeselected = true;
    m_lastSelectedRows.clear();
    if (m_gridPanel) {
        m_gridPanel->clearSelection();
    }
    if (m_timeline) {
        m_timeline->setSelectedRows({}, -1);
    }
    m_syncingSelection = false;
    onActiveRowChanged(-1);
}

std::vector<int> MainWindow::selectedRows() const {
    return m_gridPanel ? m_gridPanel->selectedSourceRows() : std::vector<int>{};
}

void MainWindow::selectNextSubtitle(bool keepTextFocus) {
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    const int cur = currentGridSourceRow();
    const int next = (cur < 0) ? 0 : std::min(cur + 1, n - 1);
    if (next == cur && cur == n - 1) {
        statusBar()->showMessage(QStringLiteral("At last subtitle line (Ctrl+I to insert new)"), 1500);
        return;
    }
    selectRow(next);
    if (const auto* ev = m_model->eventAt(next)) {
        m_timeline->ensureTimeVisible(ev->start.milliseconds());
        if (m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::selectPreviousSubtitle(bool keepTextFocus) {
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    const int cur = currentGridSourceRow();
    const int prev = (cur < 0) ? 0 : std::max(0, cur - 1);
    if (prev == cur && cur == 0) {
        statusBar()->showMessage(QStringLiteral("At first subtitle line"), 1500);
        return;
    }
    selectRow(prev);
    if (const auto* ev = m_model->eventAt(prev)) {
        m_timeline->ensureTimeVisible(ev->start.milliseconds());
        if (m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::selectClipAtPlayhead() {
    const int row = findSubtitleAtTimeMs(m_playheadMs);
    if (row >= 0) {
        selectRow(row);
    } else {
        statusBar()->showMessage(QStringLiteral("No subtitle clip at playhead"), 1500);
    }
}

void MainWindow::setSelectionFollowsPlayhead(bool enabled) {
    if (m_selectionFollowsPlayhead == enabled) {
        return;
    }
    m_selectionFollowsPlayhead = enabled;
    if (m_followPlayheadAction) {
        const QSignalBlocker b(m_followPlayheadAction);
        m_followPlayheadAction->setChecked(enabled);
    }
    if (m_timeline) {
        m_timeline->setSelectionFollowsPlayhead(enabled);
    }
    if (enabled) {
        m_lastFollowMatchedRow = -2;
        syncSelectionToPlayhead();
        statusBar()->showMessage(QStringLiteral("Selection Follows Playhead: ON"), 2000);
    } else {
        m_lastFollowMatchedRow = -2;
        statusBar()->showMessage(QStringLiteral("Selection Follows Playhead: OFF"), 2000);
    }
}

int MainWindow::findSubtitleAtTimeMs(int64_t ms) const {
    if (!m_model) {
        return -1;
    }
    const int n = m_model->rowCount();
    const int pinnedLayer = m_timeline ? m_timeline->followTargetLayer() : -1;
    const auto* canvas = m_timeline ? m_timeline->canvas() : nullptr;

    // When a specific track header is pinned for Follow, strictly match clips on that layer.
    // Otherwise (consistent default): pick the lowest non-hidden ASS layer with an active Dialogue
    // clip under playhead (falling back to Comment on lowest layer if no Dialogue exists).
    int bestDialogue = -1;
    int bestDialogueLayer = std::numeric_limits<int>::max();
    int bestComment = -1;
    int bestCommentLayer = std::numeric_limits<int>::max();

    for (int i = 0; i < n; ++i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev) {
            continue;
        }
        if (pinnedLayer >= 0) {
            if (ev->layer != pinnedLayer) {
                continue;
            }
        } else if (canvas && canvas->isLayerHidden(ev->layer)) {
            continue;
        }
        const int64_t s = ev->start.milliseconds();
        const int64_t e = ev->end.milliseconds();
        const bool inClip = (s == e) ? (ms == s) : (s <= ms && ms < e);
        if (!inClip) {
            continue;
        }
        if (ev->type == core::AssEventType::Dialogue) {
            if (ev->layer < bestDialogueLayer) {
                bestDialogueLayer = ev->layer;
                bestDialogue = i;
            }
        } else if (ev->layer < bestCommentLayer) {
            bestCommentLayer = ev->layer;
            bestComment = i;
        }
    }
    return (bestDialogue >= 0) ? bestDialogue : bestComment;
}

void MainWindow::syncSelectionToPlayhead() {
    if (!m_selectionFollowsPlayhead || isTextInputFocused() ||
        (m_timeline && (m_timeline->isDraggingClipsOrMarquee() || m_timeline->isKaraokeTapMode()))) {
        return;
    }

    const int match = findSubtitleAtTimeMs(m_playheadMs);
    // Boundary-crossing rule: only auto-select when the playhead genuinely enters a different clip
    // or gap. If the user manually clicks another subtitle while playback stays inside the same clip,
    // Follow NEVER fights or yanks selection back!
    if (match == m_lastFollowMatchedRow) {
        return;
    }
    m_lastFollowMatchedRow = match;

    const int cur = currentGridSourceRow();
    if (match >= 0 && match != cur) {
        m_updatingFromPlayhead = true;
        selectRow(match);
        m_updatingFromPlayhead = false;
    } else if (match < 0 && cur >= 0) {
        m_updatingFromPlayhead = true;
        deselectAllLines();
        m_updatingFromPlayhead = false;
    }
}

void MainWindow::reconcileSelectionAfterModelChange() {
    const int n = m_model->rowCount();
    if (n <= 0) {
        deselectAllLines();
        return;
    }
    if (m_effectControls) {
        m_effectControls->refreshStyleOptions();
    }
    if (m_rawAssEditor) {
        m_rawAssEditor->refreshStyleOptions();
    }

    // Preserve persistent multi-selection across model resets (e.g. DocumentSnapshotCommand / Undo / Redo)
    const auto liveSel = selectedRows();
    if (!liveSel.empty()) {
        int cur = currentGridSourceRow();
        if (cur < 0 || cur >= n) {
            cur = liveSel.front();
        }
        m_lastActiveRow = cur;
        m_lastSelectedRows.clear();
        for (const int r : liveSel) {
            if (r >= 0 && r < n) m_lastSelectedRows.insert(r);
        }
        onGridSelectionChanged();
        onActiveRowChanged(cur);
        return;
    }

    if (!m_explicitlyDeselected && !m_lastSelectedRows.empty()) {
        std::set<int> restored;
        for (const int r : m_lastSelectedRows) {
            if (r >= 0 && r < n) {
                restored.insert(r);
            }
        }
        if (!restored.empty()) {
            const int primary = restored.contains(m_lastActiveRow) ? m_lastActiveRow : *restored.begin();
            selectRows(restored, primary);
            return;
        }
    }

    if (!m_explicitlyDeselected) {
        selectRow(std::clamp(m_lastActiveRow, 0, n - 1));
    }
}

void MainWindow::onGridSelectionChanged() {
    if (!m_gridPanel) {
        return;
    }
    const auto rowsVec = selectedRows();
    std::set<int> rowSet(rowsVec.begin(), rowsVec.end());
    m_lastSelectedRows = rowSet;
    m_explicitlyDeselected = rowSet.empty();
    int primary = currentGridSourceRow();
    if (primary < 0 || !rowSet.contains(primary)) {
        primary = rowSet.empty() ? -1 : *rowSet.begin();
    }
    if (primary >= 0) {
        m_lastActiveRow = primary;
    }
    if (m_timeline) {
        m_timeline->setSelectedRows(rowSet, primary);
    }
    if (m_effectControls) {
        m_effectControls->setSelectedRows(rowsVec, primary);
    }
    if (m_programMonitor) {
        m_programMonitor->setVisualSelectedRows(rowsVec, primary);
    }
}

void MainWindow::onActiveRowChanged(int row) {
    const auto sel = selectedRows();
    if (m_effectControls) {
        m_effectControls->setSelectedRows(sel, row);
    }
    if (m_rawAssEditor) {
        m_rawAssEditor->setActiveRow(row);
    }
    if (m_programMonitor) {
        m_programMonitor->setVisualSelectedRows(sel, row);
    }

    if (m_workspace == WorkspacePreset::AudioSync || (m_timeline && m_timeline->isKaraokeTapMode())) {
        refreshAudioSyncActiveLine();
        if (row >= 0 && row != m_karaokeTargetRow) {
            loadKaraokeRow(row, false);
        }
    }

    updateLuaTargetSummary();
    if ((m_workspace == WorkspacePreset::Lua && m_luaStudioPanel && m_luaStudioPanel->isLivePreviewEnabled()) ||
        (m_workspace == WorkspacePreset::AudioSync && m_audioSyncWorkbench && m_audioSyncWorkbench->isQuickFxLivePreviewEnabled())) {
        scheduleLuaLivePreview();
    }

    if (!m_programMonitor || !m_model) {
        return;
    }

    if (const auto* ev = m_model->eventAt(row)) {
        m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
        if (!m_programMonitor->isMediaLoaded() && !m_updatingFromPlayhead) {
            m_playheadMs = ev->start.milliseconds();
            if (m_timeline) {
                m_timeline->setPlayheadMs(m_playheadMs);
            }
            m_programMonitor->setTimecode(QString::fromStdString(ev->start.toString()));
        }
    } else {
        m_programMonitor->setPreviewSubtitleText(QString());
        if (!m_programMonitor->isMediaLoaded() && !m_updatingFromPlayhead) {
            m_programMonitor->setTimecode(QStringLiteral("0:00:00.00"));
        }
    }
}

} // namespace aegicut::ui

#include "ui/app/MainWindow.hpp"

#include "ui/models/UndoCommands.hpp"

#include <QGuiApplication>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>

#include <algorithm>
#include <limits>
#include <set>

namespace aegicut::ui {

int MainWindow::currentGridSourceRow() const {
    return m_selectionModel ? m_selectionModel->activeRow() : -1;
}

void MainWindow::selectRow(int row) {
    if (!m_selectionModel) {
        return;
    }
    m_selectionModel->selectRow(row);
}

void MainWindow::selectRows(const std::set<int>& rows, int primaryRow) {
    if (!m_selectionModel) {
        return;
    }
    m_selectionModel->setSelection(rows, primaryRow);
}

void MainWindow::selectAllLines() {
    if (!m_selectionModel || !m_model) {
        return;
    }
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    m_selectionModel->selectAll();
    statusBar()->showMessage(QStringLiteral("Selected all %1 subtitle clips").arg(n), 1500);
}

void MainWindow::deselectAllLines() {
    if (m_selectionModel) {
        m_selectionModel->clearSelection();
    }
}

std::vector<int> MainWindow::selectedRows() const {
    return m_selectionModel ? m_selectionModel->selectedRowsVector() : std::vector<int>{};
}

void MainWindow::setDefaultLineDurationMs(int64_t durationMs) {
    const int64_t clamped = std::clamp<int64_t>(durationMs, 100, 3'600'000);
    if (m_defaultLineDurationMs == clamped) {
        return;
    }
    m_defaultLineDurationMs = clamped;
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(QStringLiteral("timing/defaultDurationMs"), static_cast<qlonglong>(m_defaultLineDurationMs));
    }
}

void MainWindow::setAutoPlayNextOnCommit(bool enabled) {
    if (m_autoPlayNextOnCommit == enabled) {
        return;
    }
    m_autoPlayNextOnCommit = enabled;
    if (m_autoPlayNextOnCommitAct) {
        const QSignalBlocker b(m_autoPlayNextOnCommitAct);
        m_autoPlayNextOnCommitAct->setChecked(enabled);
    }
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(QStringLiteral("timing/autoPlayNextOnCommit"), m_autoPlayNextOnCommit);
    }
}

bool MainWindow::isTranslationMode() const noexcept {
    return m_model && m_model->isTranslatorMode();
}

bool MainWindow::guardTranslationLock(const QString& actionLabel) {
    if (isTranslationMode()) {
        statusBar()->showMessage(
            QStringLiteral("Translation Mode active: %1 is locked (only Text can change)").arg(actionLabel),
            2500
        );
        return true;
    }
    return false;
}

bool MainWindow::isTranslationEligibleRow(int row) const noexcept {
    if (!m_model) {
        return false;
    }
    const auto* ev = m_model->eventAt(row);
    if (!ev) {
        return false;
    }
    if (!m_translationSkipCommentsAndEmpty) {
        return true;
    }
    if (ev->type == core::AssEventType::Comment) {
        return false;
    }
    auto isBlankText = [](const std::string& visible) noexcept {
        for (const char ch : visible) {
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                return false;
            }
        }
        return true;
    };
    if (!isBlankText(ev->visibleText())) {
        return true;
    }
    if (const auto rawRef = m_model->rawReferenceTextForRow(row)) {
        const std::string refVisible = core::AssRichText::parse(*rawRef).plainText();
        return !isBlankText(refVisible);
    }
    return false;
}

void MainWindow::setTranslationMode(bool enabled) {
    if (!m_model) {
        return;
    }
    if (enabled && !m_model->hasReferenceEntries() && m_model->rowCount() > 0) {
        m_model->snapshotCurrentAsReference();
        if (m_documentMode == DocumentMode::Project) {
            m_projectMetadataDirty = true;
            updateWindowTitle();
        }
    }
    m_model->setTranslatorMode(enabled);
    if (m_translationModeAct) {
        const QSignalBlocker b(m_translationModeAct);
        m_translationModeAct->setChecked(enabled);
    }
    if (m_gridPanel && m_gridPanel->translatorModeButton()) {
        const QSignalBlocker b(m_gridPanel->translatorModeButton());
        m_gridPanel->translatorModeButton()->setChecked(enabled);
    }
    if (enabled) {
        const int n = m_model->rowCount();
        int cur = currentGridSourceRow();
        if (cur < 0 || cur >= n || !isTranslationEligibleRow(cur)) {
            int firstEligible = -1;
            const int startIdx = std::clamp(cur, 0, std::max(0, n - 1));
            for (int i = startIdx; i < n; ++i) {
                if (isTranslationEligibleRow(i)) {
                    firstEligible = i;
                    break;
                }
            }
            if (firstEligible < 0) {
                for (int i = 0; i < startIdx; ++i) {
                    if (isTranslationEligibleRow(i)) {
                        firstEligible = i;
                        break;
                    }
                }
            }
            if (firstEligible >= 0) {
                selectRow(firstEligible);
            }
        }
        if (m_rawAssEditor) {
            m_rawAssEditor->focusTextEditor(true);
        }
        statusBar()->showMessage(
            m_documentMode == DocumentMode::Project
                ? QStringLiteral("Translation Mode: ON (originals persisted in .takari referenceTracks; timing & style locked)")
                : QStringLiteral("Translation Mode: ON (Direct ASS — originals snapshotted read-only in memory; timing & style locked)"),
            3500
        );
    } else {
        statusBar()->showMessage(QStringLiteral("Translation Mode: OFF"), 2000);
    }
}

void MainWindow::setTranslationSkipCommentsAndEmpty(bool skip) {
    if (m_translationSkipCommentsAndEmpty == skip) {
        return;
    }
    m_translationSkipCommentsAndEmpty = skip;
    if (m_translationSkipCommentsAct) {
        const QSignalBlocker b(m_translationSkipCommentsAct);
        m_translationSkipCommentsAct->setChecked(skip);
    }
    if (m_rawAssEditor) {
        m_rawAssEditor->setSkipCommentsAndEmpty(skip);
    }
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(QStringLiteral("translation/skipCommentsAndEmpty"), m_translationSkipCommentsAndEmpty);
    }
}

void MainWindow::commitTranslationAndAdvance(bool keepTextFocus) {
    if (!m_model) {
        return;
    }
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }

    const int cur = currentGridSourceRow();
    int targetRow = -1;
    for (int i = (cur < 0 ? 0 : cur + 1); i < n; ++i) {
        if (isTranslationEligibleRow(i)) {
            targetRow = i;
            break;
        }
    }

    if (targetRow < 0) {
        statusBar()->showMessage(QStringLiteral("Reached last translatable subtitle line"), 2000);
        if (keepTextFocus && m_rawAssEditor) {
            m_rawAssEditor->focusTextEditor(false);
        }
        return;
    }

    selectRow(targetRow);
    if (const auto* ev = m_model->eventAt(targetRow)) {
        if (m_timeline) {
            m_timeline->ensureTimeVisible(ev->start.milliseconds());
        }
        if (m_programMonitor && m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::selectNextTranslationLine(bool keepTextFocus) {
    commitTranslationAndAdvance(keepTextFocus);
}

void MainWindow::selectPreviousTranslationLine(bool keepTextFocus) {
    if (!m_model) {
        return;
    }
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }

    const int cur = currentGridSourceRow();
    int targetRow = -1;
    const int startIdx = (cur < 0) ? (n - 1) : (cur - 1);
    for (int i = startIdx; i >= 0; --i) {
        if (isTranslationEligibleRow(i)) {
            targetRow = i;
            break;
        }
    }

    if (targetRow < 0) {
        statusBar()->showMessage(QStringLiteral("At first translatable subtitle line"), 1500);
        return;
    }

    selectRow(targetRow);
    if (const auto* ev = m_model->eventAt(targetRow)) {
        if (m_timeline) {
            m_timeline->ensureTimeVisible(ev->start.milliseconds());
        }
        if (m_programMonitor && m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::insertOriginalReferenceText() {
    if (!m_model || !m_rawAssEditor) {
        return;
    }
    const int row = currentGridSourceRow();
    const GridTagDisplayMode mode =
        (m_rawAssEditor->editorMode() == SubtitleEditorMode::RawAss)
            ? GridTagDisplayMode::Raw
            : GridTagDisplayMode::Clean;
    const auto refText = m_model->referenceTextForRow(row, mode);
    if (!refText.has_value()) {
        statusBar()->showMessage(QStringLiteral("No original reference text available for this line"), 2000);
        return;
    }
    QString textToInsert = *refText;
    if (mode == GridTagDisplayMode::Clean) {
        textToInsert.replace(QStringLiteral("\\N"), QStringLiteral("\n"));
    }
    if (QPlainTextEdit* editor = m_rawAssEditor->activeTextEdit()) {
        if (!editor->isReadOnly()) {
            editor->setPlainText(textToInsert);
            m_rawAssEditor->focusTextEditor(false);
        }
    }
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

void MainWindow::selectNextOrCreateSubtitle(bool keepTextFocus) {
    if (isTranslationMode()) {
        commitTranslationAndAdvance(keepTextFocus);
        return;
    }
    if (!m_model || !m_undoStack) {
        return;
    }
    const int n = m_model->rowCount();
    if (n <= 0) {
        insertLineAtPlayhead();
        return;
    }

    const int cur = currentGridSourceRow();
    int targetRow = 0;
    if (cur < 0) {
        targetRow = 0;
    } else if (cur < n - 1) {
        targetRow = cur + 1;
    } else {
        // Aegisub grid/line/next/create semantics:
        // Start = previous End, End = previous End + Timing/Default Duration (default 3000 ms), same Style.
        core::AssEvent newline;
        if (const auto* prev = m_model->eventAt(cur)) {
            newline.start = prev->end;
            newline.end = prev->end + m_defaultLineDurationMs;
            newline.style = prev->style;
            newline.layer = prev->layer;
        } else {
            newline.start = core::AssTime(0);
            newline.end = core::AssTime(m_defaultLineDurationMs);
        }
        const int insertAt = cur + 1;
        m_undoStack->push(new InsertEventCommand(
            m_model,
            insertAt,
            newline,
            QStringLiteral("Line Insertion")
        ));
        targetRow = insertAt;
    }

    selectRow(targetRow);
    if (const auto* ev = m_model->eventAt(targetRow)) {
        if (m_timeline) {
            m_timeline->ensureTimeVisible(ev->start.milliseconds());
        }
        if (m_programMonitor && m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::commitTimingAndAdvance(bool keepTextFocus) {
    if (guardTranslationLock(QStringLiteral("timing commit"))) {
        return;
    }
    if (!m_model || !m_undoStack) {
        return;
    }
    const int n = m_model->rowCount();
    if (n <= 0) {
        insertLineAtPlayhead();
        return;
    }

    const int cur = currentGridSourceRow();
    int targetRow = 0;
    if (cur < 0) {
        targetRow = 0;
    } else if (cur < n - 1) {
        targetRow = cur + 1;
        const auto* prev = m_model->eventAt(cur);
        const auto* next = m_model->eventAt(targetRow);
        // Aegisub AudioTimingControllerDialogue::Next() condition:
        // If next line exists with End == 0 (untimed), initialize start = prev.end, end = prev.end + defaultDuration.
        if (prev && next && next->end.milliseconds() == 0) {
            core::AssEvent updated = *next;
            updated.start = prev->end;
            updated.end = prev->end + m_defaultLineDurationMs;
            m_undoStack->push(new EditEventCommand(
                m_model,
                targetRow,
                *next,
                updated,
                QStringLiteral("Initialize Line Timing")
            ));
        }
    } else {
        // Last line: G2 grid/line/next/create semantics
        core::AssEvent newline;
        if (const auto* prev = m_model->eventAt(cur)) {
            newline.start = prev->end;
            newline.end = prev->end + m_defaultLineDurationMs;
            newline.style = prev->style;
            newline.layer = prev->layer;
        } else {
            newline.start = core::AssTime(0);
            newline.end = core::AssTime(m_defaultLineDurationMs);
        }
        const int insertAt = cur + 1;
        m_undoStack->push(new InsertEventCommand(
            m_model,
            insertAt,
            newline,
            QStringLiteral("Line Insertion")
        ));
        targetRow = insertAt;
    }

    selectRow(targetRow);
    if (const auto* ev = m_model->eventAt(targetRow)) {
        if (m_timeline) {
            m_timeline->ensureTimeVisible(ev->start.milliseconds());
        }
        if (m_autoPlayNextOnCommit) {
            auditionActiveLineSlice(2, false);
        } else if (m_programMonitor && m_programMonitor->isPaused()) {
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
    if (m_effectControls) {
        m_effectControls->refreshStyleOptions();
    }
    if (m_rawAssEditor) {
        m_rawAssEditor->refreshStyleOptions();
    }
    if (m_selectionModel) {
        m_selectionModel->reconcileAfterModelChange();
    }
}

void MainWindow::onActiveRowChanged(int row) {
    if (m_workspace == WorkspacePreset::AudioSync || (m_timeline && m_timeline->isKaraokeTapMode())) {
        refreshAudioSyncActiveLine();
        if (row >= 0 && row != m_karaokeTargetRow) {
            loadKaraokeRow(row, false);
        }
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

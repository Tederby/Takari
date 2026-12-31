#include "ui/app/MainWindow.hpp"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTextEdit>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

bool MainWindow::isTextInputWidget(const QWidget* widget) {
    if (!widget) {
        return false;
    }
    if (const auto* cb = qobject_cast<const QComboBox*>(widget); cb && cb->isEditable()) {
        return true;
    }
    return qobject_cast<const QPlainTextEdit*>(widget) != nullptr ||
           qobject_cast<const QTextEdit*>(widget) != nullptr ||
           qobject_cast<const QLineEdit*>(widget) != nullptr ||
           qobject_cast<const QAbstractSpinBox*>(widget) != nullptr;
}

bool MainWindow::isTextInputFocused() const {
    QWidget* fw = QApplication::focusWidget();
    if (!fw) {
        fw = focusWidget();
    }
    return isTextInputWidget(fw);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    auto* targetWidget = qobject_cast<QWidget*>(watched);
    if (!targetWidget) {
        return QMainWindow::eventFilter(watched, event);
    }

    // Never hijack keystrokes inside active QComboBox/QMenu popups or modal/modeless QDialogs,
    // while still supporting non-text shortcuts inside Takari's own floating QDockWidgets (Option A).
    if (QApplication::activePopupWidget() != nullptr || QApplication::activeModalWidget() != nullptr) {
        return QMainWindow::eventFilter(watched, event);
    }
    QWidget* targetWin = targetWidget->window();
    if (qobject_cast<QDialog*>(targetWin) != nullptr) {
        return QMainWindow::eventFilter(watched, event);
    }
    const auto* floatingDock = qobject_cast<QDockWidget*>(targetWin);
    const bool isManagedWindow = (targetWin == this) || (floatingDock != nullptr && floatingDock->parentWidget() == this);
    if (!isManagedWindow) {
        return QMainWindow::eventFilter(watched, event);
    }

    const bool textInputActive = isTextInputFocused() || isTextInputWidget(targetWidget);

    // Track Alt consumption on Wheel / Mouse (e.g. Alt+Wheel zoom, Alt+Drag) so releasing Alt
    // does not hand focus to QMenuBar on Windows, while a bare Alt tap still opens the menu bar.
    if (event->type() == QEvent::Wheel) {
        const auto* we = static_cast<const QWheelEvent*>(event);
        if ((we->modifiers() & Qt::AltModifier) != 0) {
            m_altConsumedByShortcutOrWheel = true;
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::MouseButtonPress) {
        const auto* me = static_cast<const QMouseEvent*>(event);
        if ((me->modifiers() & Qt::AltModifier) != 0) {
            m_altConsumedByShortcutOrWheel = true;
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::WindowDeactivate) {
        m_keyKHeld = false;
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::KeyRelease) {
        const auto* ke = static_cast<const QKeyEvent*>(event);
        if (ke->key() == Qt::Key_K && !ke->isAutoRepeat()) {
            m_keyKHeld = false;
        }
        if (ke->key() == Qt::Key_T && !ke->isAutoRepeat() && !textInputActive &&
            m_audioSyncWorkbench && m_audioSyncWorkbench->inputMode() == KaraokeInputMode::HoldToSing) {
            handleKaraokeHoldRelease();
        }
        if (ke->key() == Qt::Key_Alt && m_altConsumedByShortcutOrWheel) {
            m_altConsumedByShortcutOrWheel = false;
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    // Intercept ShortcutOverride:
    //  1) Text-focus shortcut guard: prevent menu editing shortcuts (Ctrl+D/I/K/J/H/Left/Right/etc.)
    //     from hijacking typing inside text widgets, while keeping Undo/Redo/Save/CommandPalette active.
    //  2) Ctrl+Z during active Karaoke Tap Mode BEFORE undoAct fires.
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* ke = static_cast<const QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = ke->modifiers();
        const bool hasCtrl = (mods & Qt::ControlModifier) != 0;
        const bool hasAlt = (mods & Qt::AltModifier) != 0;
        const bool hasShift = (mods & Qt::ShiftModifier) != 0;

        if (textInputActive) {
            const int key = ke->key();
            // Always allow Undo/Redo/Save/CommandPalette to proceed normally
            const bool isAllowedGlobal =
                (key == Qt::Key_F1) ||
                (hasCtrl && hasShift && !hasAlt && key == Qt::Key_P) ||
                (hasCtrl && !hasAlt && !hasShift && (key == Qt::Key_Z || key == Qt::Key_Y || key == Qt::Key_S)) ||
                (hasCtrl && hasShift && !hasAlt && (key == Qt::Key_Z || key == Qt::Key_S));
            if (!isAllowedGlobal && hasCtrl) {
                switch (key) {
                    case Qt::Key_D:
                    case Qt::Key_I:
                    case Qt::Key_K:
                    case Qt::Key_J:
                    case Qt::Key_H:
                    case Qt::Key_Left:
                    case Qt::Key_Right:
                        event->accept();
                        return true;
                    case Qt::Key_A:
                    case Qt::Key_T:
                    case Qt::Key_M:
                        if (hasShift || hasAlt) {
                            event->accept();
                            return true;
                        }
                        break;
                    default:
                        break;
                }
            }
        }

        if (!textInputActive &&
            hasCtrl &&
            !hasAlt && !hasShift &&
            ke->key() == Qt::Key_Z &&
            m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
            const size_t minTaps = m_karaokeSession.isStartAnchored() ? 1u : 0u;
            if (m_karaokeSession.tapCount() > minTaps) {
                event->accept();
                return true;
            }
        }
        return QMainWindow::eventFilter(watched, event);
    }

    if (event->type() != QEvent::KeyPress) {
        return QMainWindow::eventFilter(watched, event);
    }

    auto* ke = static_cast<QKeyEvent*>(event);
    if (ke->key() == Qt::Key_Alt && !ke->isAutoRepeat()) {
        m_altConsumedByShortcutOrWheel = false;
        return QMainWindow::eventFilter(watched, event);
    }
    if (ke->key() == Qt::Key_K && !textInputActive) {
        if (!ke->isAutoRepeat()) {
            m_keyKHeld = true;
        } else {
            // Swallow OS auto-repeat on held K so K+L / K+J slow shuttle is never interrupted!
            return true;
        }
    }
    if (ke->isAutoRepeat() && !textInputActive &&
        (ke->key() == Qt::Key_Space || ke->key() == Qt::Key_J || ke->key() == Qt::Key_L)) {
        return true;
    }

    const Qt::KeyboardModifiers mods = ke->modifiers();
    const bool hasCtrl = (mods & Qt::ControlModifier) != 0;
    const bool hasAlt = (mods & Qt::AltModifier) != 0;
    const bool hasShift = (mods & Qt::ShiftModifier) != 0;

    // 1. Esc: exit any text input immediately back to Timeline shortcut mode, or cancel timeline drag
    if (ke->key() == Qt::Key_Escape && !hasCtrl && !hasAlt) {
        if (textInputActive) {
            if (QWidget* fw = QApplication::focusWidget()) {
                fw->clearFocus();
            }
            targetWidget->clearFocus();
            if (m_timeline && m_timeline->canvas()) {
                m_timeline->canvas()->setFocus(Qt::OtherFocusReason);
            }
            statusBar()->showMessage(QStringLiteral("Exited text input — Timeline shortcuts active"), 1500);
            return true;
        }
        if (m_timeline && m_timeline->isDragging()) {
            m_timeline->cancelActiveDrag();
            return true;
        }
        if (m_timeline && m_timeline->isKaraokeTapMode()) {
            setKaraokeTapMode(false);
            statusBar()->showMessage(QStringLiteral("Exited Karaoke Tap Mode"), 1500);
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    // 2. Tab / Shift+Tab: jump directly to Next / Previous subtitle
    if ((ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) && !hasCtrl && !hasAlt) {
        const bool isBacktab = (ke->key() == Qt::Key_Backtab) || hasShift;
        QWidget* activeFocus = QApplication::focusWidget();
        const bool inMainTextEdit = m_rawAssEditor && (
            activeFocus == m_rawAssEditor->textEdit() || targetWidget == m_rawAssEditor->textEdit() ||
            activeFocus == m_rawAssEditor->cleanTextEdit() || targetWidget == m_rawAssEditor->cleanTextEdit()
        );
        if (inMainTextEdit) {
            dispatchCommand(isBacktab ? "grid/line/prev/typing" : "grid/line/next/typing");
            return true;
        }
        if (!textInputActive) {
            dispatchCommand(isBacktab ? "grid/line/prev" : "grid/line/next");
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    // 2b. Inside main Subtitle text editor (Text or Raw ASS):
    //     - In Translation Mode (G5): Enter runs tool/translation_assistant/commit and keeps editor focus
    //     - Otherwise (G2 Transcribe Loop): Enter runs grid/line/next/create and keeps focus in the editor
    //     - Shift+Enter inserts \N without advancing (Aegisub subs_edit_ctrl.cpp parity)
    if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) && !hasCtrl && !hasAlt) {
        QWidget* activeFocus = QApplication::focusWidget();
        if (!activeFocus) {
            activeFocus = focusWidget();
        }
        const bool inMainTextEdit = m_rawAssEditor && (
            m_rawAssEditor->isMainTextEditor(activeFocus) ||
            m_rawAssEditor->isMainTextEditor(targetWidget)
        );
        if (inMainTextEdit && !m_rawAssEditor->hasActiveTextPreedit()) {
            if (hasShift) {
                m_rawAssEditor->insertLineBreak();
            } else {
                dispatchCommand(isTranslationMode() ? "tool/translation_assistant/commit" : "grid/line/next/create");
                QWidget* postFocus = QApplication::focusWidget();
                if (!postFocus) {
                    postFocus = focusWidget();
                }
                if (m_rawAssEditor && !m_rawAssEditor->isMainTextEditor(postFocus)) {
                    m_rawAssEditor->focusTextEditor(true);
                }
            }
            return true;
        }
    }

    // 3. Inside main Subtitle text editor (Text or Raw ASS), route Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y directly to QUndoStack
    {
        QWidget* activeFocus = QApplication::focusWidget();
        if (m_rawAssEditor && (
                activeFocus == m_rawAssEditor->textEdit() || targetWidget == m_rawAssEditor->textEdit() ||
                activeFocus == m_rawAssEditor->cleanTextEdit() || targetWidget == m_rawAssEditor->cleanTextEdit()
            ) && hasCtrl && !hasAlt) {
            if (!hasShift && ke->key() == Qt::Key_Z) {
                dispatchCommand("edit/undo");
                return true;
            }
            if ((hasShift && ke->key() == Qt::Key_Z) || (!hasShift && ke->key() == Qt::Key_Y)) {
                dispatchCommand("edit/redo");
                return true;
            }
        }
    }

    // 4a. Ctrl+Z while in active Karaoke Tap Mode undoes the last syllable tap first
    if (!textInputActive && hasCtrl && !hasAlt && !hasShift && ke->key() == Qt::Key_Z &&
        m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
        const size_t minTaps = m_karaokeSession.isStartAnchored() ? 1u : 0u;
        if (m_karaokeSession.tapCount() > minTaps) {
            undoKaraokeTap();
            return true;
        }
    }

    // 4b. Backspace / Enter / F2 non-text special handlers
    if (!textInputActive && !hasCtrl && !hasAlt && !hasShift) {
        if (ke->key() == Qt::Key_Backspace) {
            if (m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
                undoKaraokeTap();
                return true;
            }
            if (m_timeline && m_timeline->deleteSelectedMarker()) {
                statusBar()->showMessage(QStringLiteral("Deleted selected marker"), 1500);
                return true;
            }
            dispatchCommand("edit/line/delete");
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter || ke->key() == Qt::Key_F2) {
            if (m_rawAssEditor && m_rawAssEditor->isEnabled()) {
                m_rawAssEditor->focusTextEditor(false);
                return true;
            }
        }
    }

    // 4c. Visual Typesetting keyboard position nudge (Ctrl+Shift+Arrows = 5px, Ctrl+Up/Down = 1px) when overlay tool active
    if (!textInputActive && hasCtrl && !hasAlt &&
        m_programMonitor && m_programMonitor->visualOverlay() &&
        m_programMonitor->visualOverlay()->toolMode() != VisualToolMode::Off) {
        const double step = hasShift ? 5.0 : 1.0;
        if (hasShift && ke->key() == Qt::Key_Left) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(-step, 0.0);
            return true;
        }
        if (hasShift && ke->key() == Qt::Key_Right) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(step, 0.0);
            return true;
        }
        if (ke->key() == Qt::Key_Up) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(0.0, -step);
            return true;
        }
        if (ke->key() == Qt::Key_Down) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(0.0, step);
            return true;
        }
    }

    // 4d. Alt+Shift+0..9 workspace preset hotkeys (1..5 mapped directly, 6..9/0 safe-mapped)
    if (hasAlt && hasShift && !hasCtrl && !textInputActive) {
        std::optional<WorkspacePreset> targetPreset;
        switch (ke->key()) {
            case Qt::Key_1: targetPreset = WorkspacePreset::Subtitling;  break;
            case Qt::Key_2: targetPreset = WorkspacePreset::Typesetting; break;
            case Qt::Key_3: targetPreset = WorkspacePreset::AudioSync;   break;
            case Qt::Key_4: targetPreset = WorkspacePreset::Lua;         break;
            case Qt::Key_5: targetPreset = WorkspacePreset::Review;      break;
            case Qt::Key_6:
            case Qt::Key_7:
            case Qt::Key_8:
            case Qt::Key_9:
            case Qt::Key_0:
                targetPreset = WorkspacePreset::Subtitling;
                break;
            default:
                break;
        }
        if (targetPreset.has_value()) {
            m_altConsumedByShortcutOrWheel = true;
            setWorkspacePreset(*targetPreset, true);
            statusBar()->showMessage(
                QStringLiteral("Workspace: %1").arg(workspacePresetName(*targetPreset)),
                1800
            );
            return true;
        }
    }

    // 5. Data-driven KeymapRegistry dispatch (Premiere Default vs Aegisub Classic + typing-safe Ctrl+Space/Enter/1..4)
    if (const auto action = m_keymap.resolve(ke, textInputActive, QApplication::focusWidget() == m_subtitleGrid, m_keyKHeld)) {
        if (hasAlt) {
            m_altConsumedByShortcutOrWheel = true;
        }
        executeShortcutAction(*action);
        return true;
    }

    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::executeShortcutAction(ShortcutAction action) {
    switch (action) {
        case ShortcutAction::PlayPause:
        case ShortcutAction::PlayPauseWhileTyping:
            dispatchCommand("video/play/toggle");
            break;
        case ShortcutAction::CommitAndNextWhileTyping:
            dispatchCommand(isTranslationMode() ? "tool/translation_assistant/commit" : "grid/line/next/create");
            if (m_rawAssEditor) {
                m_rawAssEditor->focusTextEditor(true);
            }
            break;
        case ShortcutAction::ShuttleReverse:
            applyShuttleKey(-1, false);
            break;
        case ShortcutAction::ShuttleStop:
            applyShuttleKey(0, false);
            break;
        case ShortcutAction::ShuttleForward:
            applyShuttleKey(1, false);
            break;
        case ShortcutAction::ShuttleSlowReverse:
            applyShuttleKey(-1, true);
            break;
        case ShortcutAction::ShuttleSlowForward:
            applyShuttleKey(1, true);
            break;
        case ShortcutAction::StepBack1:
            stopReverseShuttle();
            m_programMonitor->stepFrames(-1);
            break;
        case ShortcutAction::StepForward1:
            stopReverseShuttle();
            m_programMonitor->stepFrames(1);
            break;
        case ShortcutAction::StepBack5:
            stopReverseShuttle();
            m_programMonitor->stepFrames(-5);
            break;
        case ShortcutAction::StepForward5:
            stopReverseShuttle();
            m_programMonitor->stepFrames(5);
            break;
        case ShortcutAction::PrevEditPoint:
            jumpToAdjacentEditPoint(-1);
            break;
        case ShortcutAction::NextEditPoint:
            jumpToAdjacentEditPoint(1);
            break;
        case ShortcutAction::GoToStart:
            stopReverseShuttle();
            setPlayheadMs(0);
            break;
        case ShortcutAction::GoToEnd:
            stopReverseShuttle();
            setPlayheadMs(static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0)));
            break;
        case ShortcutAction::ToolSelect:
            setActiveTool(AppTool::Select);
            break;
        case ShortcutAction::ToolTrackSelect:
            setActiveTool(AppTool::TrackSelectForward);
            break;
        case ShortcutAction::ToolTrackSelectBackward:
            setActiveTool(AppTool::TrackSelectBackward);
            break;
        case ShortcutAction::ToolRippleEdit:
            setActiveTool(AppTool::RippleEdit);
            break;
        case ShortcutAction::ToolRollingEdit:
            setActiveTool(AppTool::RollingEdit);
            break;
        case ShortcutAction::ToolRazor:
            setActiveTool(AppTool::Razor);
            break;
        case ShortcutAction::ToolSlide:
            setActiveTool(AppTool::Slide);
            break;
        case ShortcutAction::ToolVisualPosition:
            setActiveTool(AppTool::VisualPosition);
            break;
        case ShortcutAction::ToolVisualScale:
            setActiveTool(AppTool::VisualScale);
            break;
        case ShortcutAction::ToolVisualRotateOrigin:
            setActiveTool(AppTool::VisualRotateOrigin);
            break;
        case ShortcutAction::ToolVisualRectClip:
            setActiveTool(AppTool::VisualRectClip);
            break;
        case ShortcutAction::ToolVisualEyedropper:
            setActiveTool(AppTool::VisualEyedropper);
            break;
        case ShortcutAction::ToolHand:
            setActiveTool(AppTool::Hand);
            break;
        case ShortcutAction::ToolZoom:
            setActiveTool(AppTool::Zoom);
            break;
        case ShortcutAction::ToggleSnap:
            m_timeline->toggleSnapping();
            break;
        case ShortcutAction::ToggleAudioScrubbing:
            setAudioScrubbingEnabled(!m_audioScrubbingEnabled);
            break;
        case ShortcutAction::SelectClipAtPlayhead:
            dispatchCommand("grid/select/at_playhead");
            break;
        case ShortcutAction::AddMarker:
            addTimelineMarker();
            break;
        case ShortcutAction::KaraokeTap:
            tapKaraokeSyllable();
            break;
        case ShortcutAction::KaraokeFinalize:
            finalizeKaraokeTap();
            break;
        case ShortcutAction::NextMarker:
            jumpToAdjacentMarker(1);
            break;
        case ShortcutAction::TrimStart:
            dispatchCommand("time/trim/start");
            break;
        case ShortcutAction::TrimEnd:
            dispatchCommand("time/trim/end");
            break;
        case ShortcutAction::ToggleComment:
            dispatchCommand("edit/line/comment/toggle");
            break;
        case ShortcutAction::DeleteSelected:
            if (m_timeline && m_timeline->deleteSelectedMarker()) {
                statusBar()->showMessage(QStringLiteral("Deleted selected marker"), 1500);
            } else {
                dispatchCommand("edit/line/delete");
            }
            break;
        case ShortcutAction::RippleDelete:
            rippleDeleteSelectedLines();
            break;
        case ShortcutAction::SelectAll:
            dispatchCommand("grid/select/all");
            break;
        case ShortcutAction::NudgeLeft1:
            dispatchCommand("time/nudge/left_1");
            break;
        case ShortcutAction::NudgeRight1:
            dispatchCommand("time/nudge/right_1");
            break;
        case ShortcutAction::NudgeLeft5:
            dispatchCommand("time/nudge/left_5");
            break;
        case ShortcutAction::NudgeRight5:
            dispatchCommand("time/nudge/right_5");
            break;
        case ShortcutAction::LayerUp:
            changeSelectedLayer(1);
            break;
        case ShortcutAction::LayerDown:
            changeSelectedLayer(-1);
            break;
        case ShortcutAction::SetLoopIn:
            m_loopInMs = m_playheadMs;
            m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
            m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
            break;
        case ShortcutAction::SetLoopOut:
            m_loopOutMs = m_playheadMs;
            m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
            m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
            break;
        case ShortcutAction::JumpLoopIn:
            if (m_loopInMs >= 0) setPlayheadMs(m_loopInMs);
            break;
        case ShortcutAction::JumpLoopOut:
            if (m_loopOutMs >= 0) setPlayheadMs(m_loopOutMs);
            break;
        case ShortcutAction::ClearLoop:
            clearLoopRange();
            break;
        case ShortcutAction::ZoomIn:
            m_timeline->zoomIn();
            break;
        case ShortcutAction::ZoomOut:
            m_timeline->zoomOut();
            break;
        case ShortcutAction::ZoomFit:
            m_timeline->zoomToFit();
            break;
        case ShortcutAction::HoverMaximizePanel:
            toggleMaximizePanelUnderCursor();
            break;
        case ShortcutAction::VideoJumpStart:
            dispatchCommand("video/jump/start");
            break;
        case ShortcutAction::VideoJumpEnd:
            dispatchCommand("video/jump/end");
            break;
        case ShortcutAction::SnapStartToVideo:
            dispatchCommand("time/snap/start_video");
            break;
        case ShortcutAction::SnapEndToVideo:
            dispatchCommand("time/snap/end_video");
            break;
        case ShortcutAction::SnapToScene:
            dispatchCommand("time/snap/scene");
            break;
        case ShortcutAction::SnapStartToKeyframe:
            dispatchCommand("time/snap/start_keyframe");
            break;
        case ShortcutAction::SnapEndToKeyframe:
            dispatchCommand("time/snap/end_keyframe");
            break;
        case ShortcutAction::MakeContinuousStart:
            dispatchCommand("time/continuous/start");
            break;
        case ShortcutAction::MakeContinuousEnd:
            dispatchCommand("time/continuous/end");
            break;
        case ShortcutAction::PlayActiveLine:
            dispatchCommand("audio/play/line");
            break;
        case ShortcutAction::PlaySelectionBegin:
            dispatchCommand("audio/play/selection/begin");
            break;
        case ShortcutAction::PlaySelectionEnd:
            dispatchCommand("audio/play/selection/end");
            break;
        case ShortcutAction::AegisubPlaySelection:
            dispatchCommand("audio/play/selection");
            break;
        case ShortcutAction::AegisubPlayBeforeStart:
            dispatchCommand("audio/play/selection/before");
            break;
        case ShortcutAction::AegisubPlayAfterEnd:
            dispatchCommand("audio/play/selection/after");
            break;
        case ShortcutAction::AegisubCommitAndNext:
            dispatchCommand("audio/commit");
            break;
    }
}

void MainWindow::setKeymapProfile(KeymapProfile profile) {
    m_keymap.setProfile(profile);
    m_keymap.saveToSettings();
    if (m_premiereProfileAction) {
        const QSignalBlocker b(m_premiereProfileAction);
        m_premiereProfileAction->setChecked(profile == KeymapProfile::PremiereDefault);
    }
    if (m_aegisubProfileAction) {
        const QSignalBlocker b(m_aegisubProfileAction);
        m_aegisubProfileAction->setChecked(profile == KeymapProfile::AegisubClassic);
    }
    if (m_keymapProfileChip) {
        m_keymapProfileChip->setText(
            profile == KeymapProfile::AegisubClassic
                ? QStringLiteral("Keymap: AegisubClassic")
                : QStringLiteral("Keymap: PremiereNLE")
        );
        m_keymapProfileChip->setToolTip(
            QStringLiteral("Active profile: %1 — click to switch profile")
                .arg(m_keymap.profileDisplayName())
        );
    }
    updateMenuShortcutHints();
    updateToolTooltips();
    statusBar()->showMessage(QStringLiteral("Keymap Profile: %1").arg(m_keymap.profileDisplayName()), 2500);
}

} // namespace aegicut::ui

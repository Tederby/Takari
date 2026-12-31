#include "ui/app/KeymapRegistry.hpp"

#include <QGuiApplication>
#include <QSettings>

namespace aegicut::ui {

KeymapRegistry::KeymapRegistry() {
    rebuildBindings();
}

void KeymapRegistry::setProfile(KeymapProfile profile) {
    if (m_profile == profile) {
        return;
    }
    m_profile = profile;
    rebuildBindings();
}

QString KeymapRegistry::profileDisplayName() const {
    return (m_profile == KeymapProfile::AegisubClassic)
               ? QStringLiteral("Aegisub Classic")
               : QStringLiteral("Premiere Pro (Default)");
}

void KeymapRegistry::loadFromSettings() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        rebuildBindings();
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    const QString saved = settings.value(QStringLiteral("keymap/profile"), QStringLiteral("premiere")).toString();
    m_profile = (saved == QLatin1String("aegisub"))
                    ? KeymapProfile::AegisubClassic
                    : KeymapProfile::PremiereDefault;
    rebuildBindings();
}

void KeymapRegistry::saveToSettings() const {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    settings.setValue(
        QStringLiteral("keymap/profile"),
        m_profile == KeymapProfile::AegisubClassic ? QStringLiteral("aegisub") : QStringLiteral("premiere")
    );
}

void KeymapRegistry::rebuildBindings() {
    m_hints.clear();
    m_hints[static_cast<int>(ShortcutAction::PlayPause)] = QStringLiteral("Space");
    m_hints[static_cast<int>(ShortcutAction::PlayPauseWhileTyping)] = QStringLiteral("Ctrl+Space");
    m_hints[static_cast<int>(ShortcutAction::CommitAndNextWhileTyping)] = QStringLiteral("Ctrl+Enter");
    m_hints[static_cast<int>(ShortcutAction::HoverMaximizePanel)] = QStringLiteral("`");
    m_hints[static_cast<int>(ShortcutAction::VideoJumpStart)] = QStringLiteral("Ctrl+1");
    m_hints[static_cast<int>(ShortcutAction::VideoJumpEnd)] = QStringLiteral("Ctrl+2");
    m_hints[static_cast<int>(ShortcutAction::SnapStartToVideo)] = QStringLiteral("Ctrl+3");
    m_hints[static_cast<int>(ShortcutAction::SnapEndToVideo)] = QStringLiteral("Ctrl+4");
    m_hints[static_cast<int>(ShortcutAction::SnapToScene)] = QStringLiteral("Ctrl+5");
    m_hints[static_cast<int>(ShortcutAction::SnapStartToKeyframe)] = QStringLiteral("Ctrl+6");
    m_hints[static_cast<int>(ShortcutAction::SnapEndToKeyframe)] = QStringLiteral("Ctrl+7");
    m_hints[static_cast<int>(ShortcutAction::MakeContinuousStart)] = QStringLiteral("Ctrl+8");
    m_hints[static_cast<int>(ShortcutAction::MakeContinuousEnd)] = QStringLiteral("Ctrl+9");
    m_hints[static_cast<int>(ShortcutAction::PlaySelectionBegin)] = QStringLiteral("F4");
    m_hints[static_cast<int>(ShortcutAction::PlayActiveLine)] = QStringLiteral("F5");
    m_hints[static_cast<int>(ShortcutAction::PlaySelectionEnd)] = QStringLiteral("F6");
    m_hints[static_cast<int>(ShortcutAction::RippleDelete)] = QStringLiteral("Shift+Del");
    m_hints[static_cast<int>(ShortcutAction::ToolSelect)] = QStringLiteral("V");
    m_hints[static_cast<int>(ShortcutAction::ToolTrackSelect)] = QStringLiteral("A");
    m_hints[static_cast<int>(ShortcutAction::ToolTrackSelectBackward)] = QStringLiteral("Shift+A");
    m_hints[static_cast<int>(ShortcutAction::ToolRippleEdit)] = QStringLiteral("B");
    m_hints[static_cast<int>(ShortcutAction::ToolRollingEdit)] = QStringLiteral("N");
    m_hints[static_cast<int>(ShortcutAction::ToolRazor)] = QStringLiteral("C");
    m_hints[static_cast<int>(ShortcutAction::ToolSlide)] = QStringLiteral("U");
    m_hints[static_cast<int>(ShortcutAction::ToolVisualPosition)] = QStringLiteral("P");
    m_hints[static_cast<int>(ShortcutAction::ToolVisualScale)] = QStringLiteral("Y");
    m_hints[static_cast<int>(ShortcutAction::ToolVisualRotateOrigin)] = QStringLiteral("R");
    m_hints[static_cast<int>(ShortcutAction::ToolVisualRectClip)] = QStringLiteral("Shift+C");
    m_hints[static_cast<int>(ShortcutAction::ToolVisualEyedropper)] = QStringLiteral("E");
    m_hints[static_cast<int>(ShortcutAction::ToolHand)] = QStringLiteral("H");
    m_hints[static_cast<int>(ShortcutAction::ToolZoom)] = QStringLiteral("Z");
    m_hints[static_cast<int>(ShortcutAction::ToggleAudioScrubbing)] = QStringLiteral("Shift+S");
    m_hints[static_cast<int>(ShortcutAction::AddMarker)] = QStringLiteral("M");
    m_hints[static_cast<int>(ShortcutAction::NextMarker)] = QStringLiteral("Shift+M");
    m_hints[static_cast<int>(ShortcutAction::KaraokeTap)] = QStringLiteral("T");
    m_hints[static_cast<int>(ShortcutAction::KaraokeFinalize)] = QStringLiteral("Shift+T");
    m_hints[static_cast<int>(ShortcutAction::ToggleComment)] = QStringLiteral("Shift+E");
    m_hints[static_cast<int>(ShortcutAction::ZoomIn)] = QStringLiteral("=");
    m_hints[static_cast<int>(ShortcutAction::ZoomOut)] = QStringLiteral("-");
    m_hints[static_cast<int>(ShortcutAction::ZoomFit)] = QStringLiteral("\\");
    m_hints[static_cast<int>(ShortcutAction::SetLoopIn)] = QStringLiteral("I");
    m_hints[static_cast<int>(ShortcutAction::SetLoopOut)] = QStringLiteral("O");
    m_hints[static_cast<int>(ShortcutAction::ClearLoop)] = QStringLiteral("Alt+X");

    if (m_profile == KeymapProfile::AegisubClassic) {
        m_hints[static_cast<int>(ShortcutAction::TrimStart)] = QStringLiteral("[");
        m_hints[static_cast<int>(ShortcutAction::TrimEnd)] = QStringLiteral("]");
        m_hints[static_cast<int>(ShortcutAction::ToggleSnap)] = QStringLiteral("Alt+S / Shift+N");
        m_hints[static_cast<int>(ShortcutAction::AegisubPlaySelection)] = QStringLiteral("S / F8");
        m_hints[static_cast<int>(ShortcutAction::AegisubPlayBeforeStart)] = QStringLiteral("Q / F3");
        m_hints[static_cast<int>(ShortcutAction::AegisubPlayAfterEnd)] = QStringLiteral("W / F7");
        m_hints[static_cast<int>(ShortcutAction::AegisubCommitAndNext)] = QStringLiteral("G / Ctrl+G");
    } else {
        m_hints[static_cast<int>(ShortcutAction::TrimStart)] = QStringLiteral("Q / [");
        m_hints[static_cast<int>(ShortcutAction::TrimEnd)] = QStringLiteral("W / ]");
        m_hints[static_cast<int>(ShortcutAction::ToggleSnap)] = QStringLiteral("S");
        m_hints[static_cast<int>(ShortcutAction::AegisubPlayBeforeStart)] = QStringLiteral("F3");
        m_hints[static_cast<int>(ShortcutAction::AegisubPlayAfterEnd)] = QStringLiteral("F7");
        m_hints[static_cast<int>(ShortcutAction::AegisubPlaySelection)] = QStringLiteral("F8");
        m_hints[static_cast<int>(ShortcutAction::AegisubCommitAndNext)] = QStringLiteral("G / Ctrl+G");
    }
}

QString KeymapRegistry::shortcutHint(ShortcutAction action) const {
    const auto it = m_hints.find(static_cast<int>(action));
    return (it != m_hints.end()) ? it->second : QString();
}

std::optional<ShortcutAction> KeymapRegistry::resolve(
    const QKeyEvent* event,
    bool textInputFocused,
    bool gridFocused,
    bool keyKHeld
) const {
    if (!event) {
        return std::nullopt;
    }

    const int key = event->key();
    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool hasCtrl = (mods & Qt::ControlModifier) != 0;
    const bool hasAlt = (mods & Qt::AltModifier) != 0;
    const bool hasShift = (mods & Qt::ShiftModifier) != 0;

    // 1. Typing-safe global shortcuts that work EVEN while typing in text boxes
    //    (G3 1-key F3..F8 re-listen without modifiers so Alt+F4 is never intercepted)
    if (!hasCtrl && !hasAlt && !hasShift) {
        switch (key) {
            case Qt::Key_F3:
                return ShortcutAction::AegisubPlayBeforeStart;
            case Qt::Key_F4:
                return ShortcutAction::PlaySelectionBegin;
            case Qt::Key_F5:
                return ShortcutAction::PlayActiveLine;
            case Qt::Key_F6:
                return ShortcutAction::PlaySelectionEnd;
            case Qt::Key_F7:
                return ShortcutAction::AegisubPlayAfterEnd;
            case Qt::Key_F8:
                return ShortcutAction::AegisubPlaySelection;
            default:
                break;
        }
    }
    if (hasCtrl && !hasAlt && !hasShift) {
        switch (key) {
            case Qt::Key_Space:
                return ShortcutAction::PlayPauseWhileTyping;
            case Qt::Key_Return:
            case Qt::Key_Enter:
                return ShortcutAction::CommitAndNextWhileTyping;
            case Qt::Key_G:
                return ShortcutAction::AegisubCommitAndNext;
            case Qt::Key_1:
                return ShortcutAction::VideoJumpStart;
            case Qt::Key_2:
                return ShortcutAction::VideoJumpEnd;
            case Qt::Key_3:
                return ShortcutAction::SnapStartToVideo;
            case Qt::Key_4:
                return ShortcutAction::SnapEndToVideo;
            case Qt::Key_5:
                return ShortcutAction::SnapToScene;
            case Qt::Key_6:
                return ShortcutAction::SnapStartToKeyframe;
            case Qt::Key_7:
                return ShortcutAction::SnapEndToKeyframe;
            case Qt::Key_8:
                return ShortcutAction::MakeContinuousStart;
            case Qt::Key_9:
                return ShortcutAction::MakeContinuousEnd;
            default:
                break;
        }
    }

    // Strict Text Focus Guard: never hijack unmodified keys while typing dialogue
    if (textInputFocused) {
        return std::nullopt;
    }

    // 2. Ctrl-only non-text shortcuts
    if (hasCtrl && !hasAlt && !hasShift) {
        if (key == Qt::Key_A) {
            return ShortcutAction::SelectAll;
        }
        return std::nullopt;
    }

    // 3. Alt-modified Premiere Pro shortcuts (without Ctrl)
    if (hasAlt && !hasCtrl) {
        if (key == Qt::Key_Left) {
            return hasShift ? ShortcutAction::NudgeLeft5 : ShortcutAction::NudgeLeft1;
        }
        if (key == Qt::Key_Right) {
            return hasShift ? ShortcutAction::NudgeRight5 : ShortcutAction::NudgeRight1;
        }
        if (!hasShift && key == Qt::Key_Up) {
            return ShortcutAction::LayerUp;
        }
        if (!hasShift && key == Qt::Key_Down) {
            return ShortcutAction::LayerDown;
        }
        if (!hasShift && key == Qt::Key_X) {
            return ShortcutAction::ClearLoop;
        }
        if (!hasShift && key == Qt::Key_S && m_profile == KeymapProfile::AegisubClassic) {
            return ShortcutAction::ToggleSnap;
        }
        return std::nullopt;
    }

    // Support Windows AltGr (Ctrl+Alt) keys like [, ], \, ` on non-US keyboards
    const bool isAltGr = hasCtrl && hasAlt &&
                         (key == Qt::Key_BracketLeft || key == Qt::Key_BracketRight ||
                          key == Qt::Key_Backslash || key == Qt::Key_QuoteLeft || key == Qt::Key_AsciiTilde);
    if (hasCtrl && !isAltGr) {
        return std::nullopt;
    }

    // 4. Shift-modified shortcuts (without Ctrl/Alt)
    if (hasShift) {
        switch (key) {
            case Qt::Key_A:
                return ShortcutAction::ToolTrackSelectBackward;
            case Qt::Key_C:
                return ShortcutAction::ToolVisualRectClip;
            case Qt::Key_Left:
                return ShortcutAction::StepBack5;
            case Qt::Key_Right:
                return ShortcutAction::StepForward5;
            case Qt::Key_M:
                return ShortcutAction::NextMarker;
            case Qt::Key_T:
                return ShortcutAction::KaraokeFinalize;
            case Qt::Key_S:
                return ShortcutAction::ToggleAudioScrubbing;
            case Qt::Key_N:
                if (m_profile == KeymapProfile::AegisubClassic) {
                    return ShortcutAction::ToggleSnap;
                }
                break;
            case Qt::Key_E:
                return ShortcutAction::ToggleComment;
            case Qt::Key_Delete:
                return ShortcutAction::RippleDelete;
            case Qt::Key_L:
                return ShortcutAction::ShuttleSlowForward;
            case Qt::Key_J:
                return ShortcutAction::ShuttleSlowReverse;
            case Qt::Key_I:
                return ShortcutAction::JumpLoopIn;
            case Qt::Key_O:
                return ShortcutAction::JumpLoopOut;
            case Qt::Key_Plus:
            case Qt::Key_Equal:
                return ShortcutAction::ZoomIn;
            case Qt::Key_AsciiTilde:
                return ShortcutAction::HoverMaximizePanel;
            default:
                break;
        }
        return std::nullopt;
    }

    // 5. Premiere K+L / K+J slow shuttle chord
    if (keyKHeld) {
        if (key == Qt::Key_L) {
            return ShortcutAction::ShuttleSlowForward;
        }
        if (key == Qt::Key_J) {
            return ShortcutAction::ShuttleSlowReverse;
        }
    }

    // 6. Profile-specific single-key collision resolution (S, Q, W)
    if (m_profile == KeymapProfile::AegisubClassic) {
        switch (key) {
            case Qt::Key_S:
                return ShortcutAction::AegisubPlaySelection;
            case Qt::Key_Q:
                return ShortcutAction::AegisubPlayBeforeStart;
            case Qt::Key_W:
                return ShortcutAction::AegisubPlayAfterEnd;
            default:
                break;
        }
    } else {
        switch (key) {
            case Qt::Key_S:
                return ShortcutAction::ToggleSnap;
            case Qt::Key_Q:
                return ShortcutAction::TrimStart;
            case Qt::Key_W:
                return ShortcutAction::TrimEnd;
            default:
                break;
        }
    }

    // 7. Shared single-key NLE shortcuts
    switch (key) {
        case Qt::Key_G:
            return ShortcutAction::AegisubCommitAndNext;
        case Qt::Key_Space:
            return ShortcutAction::PlayPause;
        case Qt::Key_J:
            return ShortcutAction::ShuttleReverse;
        case Qt::Key_K:
            return ShortcutAction::ShuttleStop;
        case Qt::Key_L:
            return ShortcutAction::ShuttleForward;
        case Qt::Key_Left:
            return ShortcutAction::StepBack1;
        case Qt::Key_Right:
            return ShortcutAction::StepForward1;
        case Qt::Key_Up:
            if (!gridFocused) {
                return ShortcutAction::PrevEditPoint;
            }
            break;
        case Qt::Key_Down:
            if (!gridFocused) {
                return ShortcutAction::NextEditPoint;
            }
            break;
        case Qt::Key_Home:
            return ShortcutAction::GoToStart;
        case Qt::Key_End:
            return ShortcutAction::GoToEnd;
        case Qt::Key_V:
            return ShortcutAction::ToolSelect;
        case Qt::Key_A:
            return ShortcutAction::ToolTrackSelect;
        case Qt::Key_B:
            return ShortcutAction::ToolRippleEdit;
        case Qt::Key_N:
            return ShortcutAction::ToolRollingEdit;
        case Qt::Key_C:
            return ShortcutAction::ToolRazor;
        case Qt::Key_U:
            return ShortcutAction::ToolSlide;
        case Qt::Key_P:
            return ShortcutAction::ToolVisualPosition;
        case Qt::Key_Y:
            return ShortcutAction::ToolVisualScale;
        case Qt::Key_R:
            return ShortcutAction::ToolVisualRotateOrigin;
        case Qt::Key_E:
            return ShortcutAction::ToolVisualEyedropper;
        case Qt::Key_H:
            return ShortcutAction::ToolHand;
        case Qt::Key_Z:
            return ShortcutAction::ToolZoom;
        case Qt::Key_D:
            return ShortcutAction::SelectClipAtPlayhead;
        case Qt::Key_M:
            return ShortcutAction::AddMarker;
        case Qt::Key_T:
            return ShortcutAction::KaraokeTap;
        case Qt::Key_BracketLeft:
            return ShortcutAction::TrimStart;
        case Qt::Key_BracketRight:
            return ShortcutAction::TrimEnd;
        case Qt::Key_Delete:
        case Qt::Key_Semicolon:
            return ShortcutAction::DeleteSelected;
        case Qt::Key_Apostrophe:
            return ShortcutAction::RippleDelete;
        case Qt::Key_I:
            return ShortcutAction::SetLoopIn;
        case Qt::Key_O:
            return ShortcutAction::SetLoopOut;
        case Qt::Key_Equal:
        case Qt::Key_Plus:
            return ShortcutAction::ZoomIn;
        case Qt::Key_Minus:
            return ShortcutAction::ZoomOut;
        case Qt::Key_Backslash:
            return ShortcutAction::ZoomFit;
        case Qt::Key_QuoteLeft:
        case Qt::Key_AsciiTilde:
            return ShortcutAction::HoverMaximizePanel;
        default:
            break;
    }

    return std::nullopt;
}

} // namespace aegicut::ui

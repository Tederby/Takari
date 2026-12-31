#pragma once

#include <QKeyEvent>
#include <QKeySequence>
#include <QString>

#include <optional>
#include <unordered_map>

namespace aegicut::ui {

enum class KeymapProfile {
    PremiereDefault,
    AegisubClassic
};

enum class ShortcutAction {
    PlayPause,
    PlayPauseWhileTyping,
    CommitAndNextWhileTyping,
    ShuttleReverse,
    ShuttleStop,
    ShuttleForward,
    ShuttleSlowReverse,
    ShuttleSlowForward,
    StepBack1,
    StepForward1,
    StepBack5,
    StepForward5,
    PrevEditPoint,
    NextEditPoint,
    GoToStart,
    GoToEnd,
    ToolSelect,
    ToolTrackSelect,
    ToolTrackSelectBackward,
    ToolRippleEdit,
    ToolRollingEdit,
    ToolRazor,
    ToolSlide,
    ToolVisualPosition,
    ToolVisualScale,
    ToolVisualRotateOrigin,
    ToolVisualRectClip,
    ToolVisualEyedropper,
    ToolHand,
    ToolZoom,
    ToggleSnap,
    ToggleAudioScrubbing,
    SelectClipAtPlayhead,
    AddMarker,
    KaraokeTap,
    KaraokeFinalize,
    NextMarker,
    TrimStart,
    TrimEnd,
    ToggleComment,
    DeleteSelected,
    RippleDelete,
    SelectAll,
    NudgeLeft1,
    NudgeRight1,
    NudgeLeft5,
    NudgeRight5,
    LayerUp,
    LayerDown,
    SetLoopIn,
    SetLoopOut,
    JumpLoopIn,
    JumpLoopOut,
    ClearLoop,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    HoverMaximizePanel,
    VideoJumpStart,
    VideoJumpEnd,
    SnapStartToVideo,
    SnapEndToVideo,
    SnapToScene,
    SnapStartToKeyframe,
    SnapEndToKeyframe,
    MakeContinuousStart,
    MakeContinuousEnd,
    PlayActiveLine,
    PlaySelectionBegin,
    PlaySelectionEnd,
    AegisubPlaySelection,
    AegisubPlayBeforeStart,
    AegisubPlayAfterEnd,
    AegisubCommitAndNext
};

class KeymapRegistry {
public:
    KeymapRegistry();

    void setProfile(KeymapProfile profile);
    [[nodiscard]] KeymapProfile profile() const noexcept { return m_profile; }
    [[nodiscard]] QString profileDisplayName() const;

    void loadFromSettings();
    void saveToSettings() const;

    // Resolves a QKeyEvent into a semantic ShortcutAction according to active profile and focus context.
    [[nodiscard]] std::optional<ShortcutAction> resolve(
        const QKeyEvent* event,
        bool textInputFocused,
        bool gridFocused,
        bool keyKHeld
    ) const;

    [[nodiscard]] QString shortcutHint(ShortcutAction action) const;

private:
    void rebuildBindings();

    KeymapProfile m_profile{KeymapProfile::PremiereDefault};
    std::unordered_map<int, QString> m_hints;
};

} // namespace aegicut::ui

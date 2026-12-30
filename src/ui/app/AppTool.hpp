#pragma once

#include <array>
#include <span>

namespace aegicut::ui {

enum class AppTool {
    // Core / Shared Selection
    Select = 0,          // V
    TrackSelectForward,  // A
    TrackSelectBackward, // Shift+A

    // Timeline Edit Tools
    RippleEdit,          // B
    RollingEdit,         // N
    Razor,               // C
    Slide,               // U

    // Preview Visual Typesetting Tools
    VisualPosition,      // P
    VisualScale,         // Y
    VisualRotateOrigin,  // R
    VisualRectClip,      // Shift+C
    VisualEyedropper,    // E

    // Shared Viewport Navigation
    Hand,                // H
    Zoom                 // Z
};

enum class AppToolGroup {
    Selection = 0,
    TimelineEdit,
    VisualTypesetting,
    Navigation
};

struct AppToolMeta {
    AppTool tool;
    AppToolGroup group;
    const char* id;
    const char* label;
    const char* tooltip;
    const char* iconResource;
    const char* defaultShortcut;
    bool appliesToTimeline;
    bool appliesToPreview;
};

[[nodiscard]] inline std::span<const AppToolMeta> allAppToolMeta() noexcept {
    static constexpr std::array<AppToolMeta, 14> kTools{{
        {AppTool::Select, AppToolGroup::Selection, "select", "Selection",
         "Selection Tool (V) — Move & trim clips on Timeline", ":/icons/tool-select.svg", "V", true, true},
        {AppTool::TrackSelectForward, AppToolGroup::Selection, "track_select_fwd", "Track Select Forward",
         "Track Select Forward (A) — Select clip and all clips after it", ":/icons/tool-track-select.svg", "A", true, false},
        {AppTool::TrackSelectBackward, AppToolGroup::Selection, "track_select_back", "Track Select Backward",
         "Track Select Backward (Shift+A) — Select clip and all clips before it", ":/icons/tool-track-select-back.svg", "Shift+A", true, false},

        {AppTool::RippleEdit, AppToolGroup::TimelineEdit, "ripple", "Ripple Edit",
         "Ripple Edit Tool (B) — Trim edge and shift adjacent clips", ":/icons/tool-ripple.svg", "B", true, false},
        {AppTool::RollingEdit, AppToolGroup::TimelineEdit, "rolling", "Rolling Edit",
         "Rolling Edit Tool (N) — Adjust shared boundary between adjacent clips", ":/icons/tool-rolling.svg", "N", true, false},
        {AppTool::Razor, AppToolGroup::TimelineEdit, "razor", "Razor",
         "Razor Tool (C) — Split clips at click position (Shift = all tracks)", ":/icons/tool-razor.svg", "C", true, false},
        {AppTool::Slide, AppToolGroup::TimelineEdit, "slide", "Slide",
         "Slide Tool (U) — Slide clip while compensating adjacent gaps", ":/icons/tool-slide.svg", "U", true, false},

        {AppTool::VisualPosition, AppToolGroup::VisualTypesetting, "visual_pos", "Position / Move",
         "Visual Position / Move Tool (P) — Drag \\pos or \\move on Preview", ":/icons/tool-pos.svg", "P", false, true},
        {AppTool::VisualScale, AppToolGroup::VisualTypesetting, "visual_scale", "Scale",
         "Visual Scale Tool (Y) — Drag \\fscx / \\fscy handles on Preview", ":/icons/tool-scale.svg", "Y", false, true},
        {AppTool::VisualRotateOrigin, AppToolGroup::VisualTypesetting, "visual_rot", "Rotate / Origin",
         "Visual Rotate / Origin Tool (R) — Drag \\frz ring or \\org pivot on Preview", ":/icons/tool-rotate.svg", "R", false, true},
        {AppTool::VisualRectClip, AppToolGroup::VisualTypesetting, "visual_clip", "Rect Clip",
         "Visual Rect Clip Tool (Shift+C) — Drag 4-corner \\clip / \\iclip mask", ":/icons/tool-clip.svg", "Shift+C", false, true},
        {AppTool::VisualEyedropper, AppToolGroup::VisualTypesetting, "visual_eyedropper", "Eyedropper",
         "Eyedropper Tool (E) — Sample Preview RGB pixel into \\1c / \\3c / \\4c", ":/icons/tool-eyedropper.svg", "E", false, true},

        {AppTool::Hand, AppToolGroup::Navigation, "hand", "Hand Pan",
         "Hand Tool (H) — Pan Timeline and zoomed Preview viewport", ":/icons/tool-hand.svg", "H", true, true},
        {AppTool::Zoom, AppToolGroup::Navigation, "zoom", "Zoom",
         "Zoom Tool (Z) — Click/drag to zoom Timeline (Alt+Click zooms out)", ":/icons/tool-zoom.svg", "Z", true, false},
    }};
    return kTools;
}

[[nodiscard]] inline const AppToolMeta& appToolMeta(AppTool tool) noexcept {
    const auto all = allAppToolMeta();
    const size_t idx = static_cast<size_t>(tool);
    return (idx < all.size()) ? all[idx] : all[0];
}

[[nodiscard]] inline bool isVisualAppTool(AppTool tool) noexcept {
    return tool == AppTool::VisualPosition ||
           tool == AppTool::VisualScale ||
           tool == AppTool::VisualRotateOrigin ||
           tool == AppTool::VisualRectClip ||
           tool == AppTool::VisualEyedropper;
}

} // namespace aegicut::ui

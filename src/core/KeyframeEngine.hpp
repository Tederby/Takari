#pragma once

#include "core/AssEvent.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

enum class KeyframeProperty {
    ScaleUniform = 0, // \fscx & \fscy together (%)
    ScaleX,           // \fscx (%)
    ScaleY,           // \fscy (%)
    RotationZ,        // \frz (deg)
    RotationX,        // \frx (deg)
    RotationY,        // \fry (deg)
    Opacity,          // \alpha (0..100% opacity mapped to &HFF&..&H00&)
    FontSize,         // \fs (px)
    Border,           // \bord (px)
    Shadow,           // \shad (px)
    Blur,             // \blur (px)
    PosX,             // \pos / \move X (PlayRes px)
    PosY              // \pos / \move Y (PlayRes px)
};

enum class KeyframeEasing {
    Linear = 0,  // accel = 1.0
    EaseIn,      // slow start -> fast finish (accel = 2.2)
    EaseOut,     // fast start -> slow finish (accel = 0.45)
    EaseInOut,   // smooth S-curve (compiled into 2 exact \t half-segments)
    Hold,        // step/hold until next keyframe timestamp
    Overshoot,   // elastic overshoot settle (compiled into piecewise \t curve)
    CustomAccel  // user-specified ASS \t accel exponent (0.1 .. 10.0)
};

struct KeyframePoint {
    int64_t timeMs{0}; // Relative to event start (ms, >= 0)
    double value{0.0};
    KeyframeEasing easing{KeyframeEasing::Linear}; // Interpolation outgoing to the NEXT keyframe
    double accel{1.0};                             // Used when easing == CustomAccel (clamped 0.1..10.0)
};

struct KeyframeTrack {
    KeyframeProperty property{KeyframeProperty::ScaleUniform};
    std::vector<KeyframePoint> points;
};

struct KeyframeCompileDiagnostics {
    bool positionApproximated{false};
    bool positionDesyncedAxes{false};
    size_t positionSegmentCount{0};
    std::string warningMessage;
};

[[nodiscard]] std::string_view keyframePropertyId(KeyframeProperty prop) noexcept;
[[nodiscard]] std::string_view keyframePropertyDisplayName(KeyframeProperty prop) noexcept;
[[nodiscard]] std::optional<KeyframeProperty> keyframePropertyFromId(std::string_view id) noexcept;

[[nodiscard]] std::string_view keyframeEasingId(KeyframeEasing easing) noexcept;
[[nodiscard]] std::string_view keyframeEasingDisplayName(KeyframeEasing easing) noexcept;
[[nodiscard]] std::optional<KeyframeEasing> keyframeEasingFromId(std::string_view id) noexcept;

// Evaluates normalized interpolation curve for t in [0, 1].
// Note: Overshoot may exceed 1.0 briefly before settling to 1.0 at t = 1.0.
[[nodiscard]] double evaluateEasing(KeyframeEasing easing, double t, double customAccel = 1.0) noexcept;

// Evaluates a sorted keyframe track at relative `timeMs` (ms from event start).
[[nodiscard]] double evaluateKeyframeTrack(const KeyframeTrack& track, int64_t timeMs) noexcept;

// Normalizes a track (sorts points by timeMs, clamps >= 0, deduplicates identical timestamps).
void normalizeKeyframeTrack(KeyframeTrack& track);

// Reports whether `tracks` can be represented losslessly on a single ASS event or whether
// multi-segment / eased Position keyframes require piecewise baking (`bakePiecewisePositionEvents`).
[[nodiscard]] KeyframeCompileDiagnostics inspectKeyframeTrackAssCompatibility(
    const std::vector<KeyframeTrack>& tracks
);

// Compiles `tracks` into standard ASS leading override tags + \t(...) / \move(...) animations on `event`,
// preserving existing unrelated tags (including unrelated user/Lua \t(...) transforms) and karaoke \k tags,
// and stores compact lossless `{takari:kf:...}` comment metadata so exact curves round-trip cleanly.
[[nodiscard]] bool applyKeyframeTracksToEvent(
    AssEvent& event,
    const std::vector<KeyframeTrack>& tracks,
    int playResX = 1920,
    int playResY = 1080
);

// Bakes multi-keyframe or eased PosX/PosY tracks into contiguous piecewise ASS events with exact
// per-segment \move(...) / \pos(...) and time-shifted scalar animations so libass renders every
// intermediate position keyframe accurately without dropping points.
[[nodiscard]] std::vector<AssEvent> bakePiecewisePositionEvents(
    const AssEvent& sourceEvent,
    const std::vector<KeyframeTrack>& tracks,
    int playResX = 1920,
    int playResY = 1080
);

// Extracts editable keyframe tracks from `event` (prefers lossless `takari:kf:` metadata when present;
// otherwise imports raw \t(t1,t2,[accel,]...) and \move(...) tags into editable tracks).
[[nodiscard]] std::vector<KeyframeTrack> extractKeyframeTracksFromEvent(const AssEvent& event);

// Removes only keyframe-owned \t(...) transforms and `takari:kf:` metadata while preserving
// unrelated user/Lua \t(...) transforms (e.g. \1c, \3c, \clip), static tags, and karaoke \k tags.
[[nodiscard]] bool clearKeyframesFromEvent(AssEvent& event);

// Removes a single property's keyframe track and owned transforms while preserving all other tracks
// and unrelated user/Lua \t(...) transforms.
[[nodiscard]] bool clearPropertyKeyframeTrack(
    AssEvent& event,
    KeyframeProperty property,
    int playResX = 1920,
    int playResY = 1080
);

} // namespace aegicut::core

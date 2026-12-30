#pragma once

#include "core/AssColor.hpp"
#include "core/AssDocument.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

// Non-destructive Anime Fansub OP/ED Karaoke FX Presets
enum class KaraokeFxPreset {
    SmoothGlowSweep = 0, // Soft outer glow layer + smooth \kf sweep + gentle fade
    FansubPopBounce,     // Per-syllable \pos layout + active syllable scale/glow pop bounce
    FloatDriftOpEd,      // Staggered syllable \move entrance + active highlight + soft drift out
    NeonBloomDualLayer,  // Pulsing blurred neon aura underlay + razor-sharp foreground text
    SlideCascade,        // Staggered horizontal slide-in + blur-to-sharp + karaoke sweep
    CleanLightSweep      // Single-line lightweight \kf + \fad + subtle \blur (YouTube/mobile safe)
};

enum class KaraokePositionSlot {
    BottomDefault = 0, // Bottom center (ED / MV default)
    TopOp,             // Top center (Anime OP Romaji)
    CenterHero         // Center hero lyric
};

struct KaraokeFxConfig {
    KaraokeFxPreset preset{KaraokeFxPreset::SmoothGlowSweep};
    KaraokePositionSlot positionSlot{KaraokePositionSlot::BottomDefault};
    AssColor baseColor{240, 244, 255, 0};      // Unsung lyric color
    AssColor highlightColor{255, 194, 72, 0};  // Active / sung highlight color
    AssColor glowColor{72, 168, 255, 0};       // Glow / outline bloom color
    double glowBlur{3.5};
    double popScalePct{122.0};
    int fadeInMs{180};
    int fadeOutMs{200};
    int leadInMs{220};
    int leadOutMs{180};
};

struct KaraokeFxResult {
    bool changed{false};
    size_t sourceLinesProcessed{0};
    size_t fxLinesGenerated{0};
};

// Marker placed in AssEvent::effect on generated FX lines so re-applying or reverting is 100% non-destructive
inline constexpr std::string_view kTakariFxEffectTag = "takari-fx";
inline constexpr std::string_view kTakariKaraSourceEffectTag = "karaoke";

[[nodiscard]] bool eventHasKaraokeTags(std::string_view rawAssText) noexcept;

// Pure C++20 text advance callback (keeps src/core free of Qt and libass headers).
// Returns syllable width in PlayRes pixels, or <= 0 to fall back to the built-in estimator.
using TextMetricsCallback = std::function<double(std::string_view text, const AssStyle& style)>;

// Generates eye-candy multi-layer ASS FX lines for specified timed karaoke row(s) (or all karaoke rows if empty).
// Original timed lines are preserved safely as Comment lines with Effect="karaoke" so Revert restores them verbatim.
[[nodiscard]] KaraokeFxResult generateKaraokeFx(
    AssDocument& doc,
    const std::vector<size_t>& sourceRows,
    const KaraokeFxConfig& config,
    const TextMetricsCallback& textMetrics = {}
);

// Removes all `Effect == "takari-fx"` generated lines and restores Comment `Effect == "karaoke"` lines back to Dialogue.
[[nodiscard]] size_t revertKaraokeFx(AssDocument& doc);

// General-purpose Eye-Candy Sign / Title Animation Presets (for Typesetting / Effect Controls!)
enum class SignAnimationPreset {
    None = 0,
    SmoothFade,     // \fad(220,220)\blur0.8
    PopIn,          // Scale 70% -> 106% -> 100% pop with fade
    SlideUpFade,    // \move upward 24px into final \pos + \fad
    BlurReveal,     // \blur8 -> \blur0.6 focus pull + fade
    GlowPulse,      // Rhythmic \bord + \blur glow pulse
    ZoomBreath      // Slow cinematic scale 96% -> 104% drift + fade
};

// Applies a sign/title animation preset cleanly to `event` (respecting existing \pos, PlayRes, and duration).
[[nodiscard]] bool applySignAnimationPreset(
    AssEvent& event,
    SignAnimationPreset preset,
    int playResX = 1920,
    int playResY = 1080
);

} // namespace aegicut::core

#pragma once

#include "core/AssDocument.hpp"
#include "core/KaraokeEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace aegicut::core {

// Standard HTK Mel scale conversions (pure C++20, zero media/Qt deps).
[[nodiscard]] inline double hzToMel(double hz) noexcept {
    return 2595.0 * std::log10(1.0 + std::max(0.0, hz) / 700.0);
}

[[nodiscard]] inline double melToHz(double mel) noexcept {
    return 700.0 * (std::pow(10.0, std::max(0.0, mel) / 2595.0) - 1.0);
}

// Center frequency (Hz) for spectrogram bin `bin` in [0, numBins - 1] on a uniform Mel scale.
[[nodiscard]] inline double spectrogramBinCenterHz(
    int bin,
    int numBins,
    double minHz = 80.0,
    double maxHz = 8000.0
) noexcept {
    if (numBins <= 1) {
        return minHz;
    }
    const double hiHz = std::max(minHz, maxHz);
    const double melMin = hzToMel(minHz);
    const double melMax = hzToMel(hiHz);
    const double frac = std::clamp(static_cast<double>(bin) / static_cast<double>(numBins - 1), 0.0, 1.0);
    return std::clamp(melToHz(melMin + frac * (melMax - melMin)), minHz, hiHz);
}

// Normalized vertical position [0.0 = minHz (bottom) .. 1.0 = maxHz (top)] on a uniform Mel scale.
[[nodiscard]] inline double hzToSpectrogramNormY(
    double hz,
    double minHz = 80.0,
    double maxHz = 8000.0
) noexcept {
    const double melMin = hzToMel(minHz);
    const double melMax = hzToMel(std::max(minHz, maxHz));
    const double denom = melMax - melMin;
    if (denom <= 1e-9) {
        return 0.0;
    }
    return std::clamp((hzToMel(hz) - melMin) / denom, 0.0, 1.0);
}

// Non-owning view over audio waveform peaks and compact FFT spectrogram (pure C++20, zero media/Qt deps).
struct AudioFeatureView {
    int64_t durationMs{0};
    int peaksPerSecond{200};
    std::span<const float> peakMax;
    int spectrogramBins{128};
    int spectrogramColsPerSecond{100};
    std::span<const uint8_t> spectrogramData; // column-major: col * spectrogramBins + bin
    std::span<const float> vocalBandEnergy;   // optional: 1 value per col (~300Hz-3500Hz linear FFT energy [0..1])
    int sampleRateHz{16000};                  // FFT analysis sample rate (Nyquist = sampleRateHz / 2)

    [[nodiscard]] bool hasPeaks() const noexcept {
        return peaksPerSecond > 0 && !peakMax.empty();
    }
    [[nodiscard]] bool hasSpectrogram() const noexcept {
        return spectrogramBins > 0 && spectrogramColsPerSecond > 0 &&
               spectrogramData.size() >= static_cast<size_t>(spectrogramBins);
    }
    [[nodiscard]] bool hasVocalBandEnergy() const noexcept {
        return spectrogramColsPerSecond > 0 && !vocalBandEnergy.empty();
    }
};

struct SpeechRegion {
    int64_t startMs{0};
    int64_t endMs{0};
    double meanEnergy{0.0};
};

struct SpeechSnapResult {
    bool changed{false};
    int64_t startMs{0};
    int64_t endMs{0};
};

struct KaraokeRhythmPattern {
    std::vector<int> durationsCs;
    std::string normalizedText;
    size_t syllableCount{0};
    KaraokeTagType tagType{KaraokeTagType::Kf};
};

struct ChorusMatchCandidate {
    size_t targetRow{0};
    double textSimilarity{0.0};
    double audioSimilarity{0.0};
    double combinedScore{0.0};
    int64_t suggestedShiftMs{0};
    bool alreadyTimed{false};
};

struct LinearDriftParams {
    bool valid{false};
    double scale{1.0};
    double offsetMs{0.0};
};

// Computes normalized audio RMS/peak amplitude [0..1] around `timeMs`.
[[nodiscard]] double sampleAudioRms(const AudioFeatureView& view, int64_t timeMs, int64_t windowMs = 40) noexcept;

// Computes normalized audio peak amplitude [0..1] around `timeMs`.
[[nodiscard]] double sampleAudioPeak(const AudioFeatureView& view, int64_t timeMs, int64_t windowMs = 40) noexcept;

// Computes normalized spectrogram band energy [0..1] at `timeMs` ("bass", "mid", "high", or "vocal").
[[nodiscard]] double sampleAudioBandEnergy(
    const AudioFeatureView& view,
    int64_t timeMs,
    std::string_view bandName
) noexcept;

// Computes normalized spectrogram band energy [0..1] at `timeMs` across frequency range [loHz, hiHz].
[[nodiscard]] double sampleAudioBandEnergyHz(
    const AudioFeatureView& view,
    int64_t timeMs,
    double loHz,
    double hiHz
) noexcept;

// Estimates track BPM (typically in [60..180], or 0.0 when insufficient onset data is available).
[[nodiscard]] double estimateAudioBpm(
    const AudioFeatureView& view,
    std::span<const int64_t> precomputedOnsets = {},
    int64_t startMs = 0,
    int64_t endMs = 0
);

// Detects vocal-band (300Hz-3.4kHz) onset timestamps inside [startMs, endMs] using half-wave spectral flux.
[[nodiscard]] std::vector<int64_t> detectVocalOnsets(
    const AudioFeatureView& view,
    int64_t startMs,
    int64_t endMs,
    double sensitivity = 0.5,
    int64_t minSpacingMs = 70
);

// Suggests `syllableCount + 1` monotonic boundary timestamps spanning [lineStartMs, lineEndMs],
// snapping interior transitions to strong vocal onsets when present and falling back proportionally.
[[nodiscard]] std::vector<int64_t> suggestSyllableBoundaries(
    const AudioFeatureView& view,
    int64_t lineStartMs,
    int64_t lineEndMs,
    size_t syllableCount
);

// Adaptive Voice Activity Detection (VAD) over vocal-band spectrogram / peaks.
[[nodiscard]] std::vector<SpeechRegion> detectSpeechRegions(
    const AudioFeatureView& view,
    double sensitivity = 0.5,
    int64_t minSpeechMs = 120,
    int64_t mergeGapMs = 180
);

// Snaps a subtitle line's [lineStartMs, lineEndMs] to the overlapping or nearest detected speech region.
[[nodiscard]] SpeechSnapResult snapLineToSpeech(
    const std::vector<SpeechRegion>& regions,
    int64_t lineStartMs,
    int64_t lineEndMs,
    int64_t leadInMs = 80,
    int64_t leadOutMs = 120,
    int64_t maxSearchMs = 1200
);

// Normalizes lyric text for chorus/verse comparison (strips tags, punctuation, case, extra spaces).
[[nodiscard]] std::string normalizeLyricForMatch(std::string_view rawAssText);

// Normalized Levenshtein similarity [0.0 .. 1.0].
[[nodiscard]] double normalizedTextSimilarity(std::string_view a, std::string_view b);

// Extracts a reusable relative karaoke rhythm pattern from a timed `\k`/`\kf`/`\ko` event.
[[nodiscard]] KaraokeRhythmPattern extractKaraokeRhythm(const AssEvent& event);

// Applies a karaoke rhythm pattern onto `targetEvent` non-destructively (preserves target text & overrides).
// If `scaleToTargetDuration` is true, scales syllable durations proportionally to fit target's line duration.
[[nodiscard]] AssEvent applyKaraokeRhythm(
    const AssEvent& targetEvent,
    const KaraokeRhythmPattern& pattern,
    bool scaleToTargetDuration = false
);

// Finds candidate lines matching `sourceRow`'s lyric text (and optionally audio envelope cross-correlation).
[[nodiscard]] std::vector<ChorusMatchCandidate> findMatchingChorusLines(
    const AssDocument& doc,
    size_t sourceRow,
    const AudioFeatureView* audio = nullptr,
    double minTextSimilarity = 0.72
);

// 2-Point Linear Drift Sync: computes t' = t * scale + offsetMs from two anchor pairs.
[[nodiscard]] LinearDriftParams computeLinearDriftSync(
    int64_t origAnchor1Ms,
    int64_t targetAnchor1Ms,
    int64_t origAnchor2Ms,
    int64_t targetAnchor2Ms
) noexcept;

// Applies linear drift transformation to `targetRows` (empty = all events), scaling `\k` tags if needed.
[[nodiscard]] size_t applyLinearDriftSync(
    AssDocument& doc,
    const LinearDriftParams& params,
    const std::vector<size_t>& targetRows = {},
    bool skipComments = true
);

} // namespace aegicut::core

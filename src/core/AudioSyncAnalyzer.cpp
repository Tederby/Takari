#include "core/AudioSyncAnalyzer.hpp"

#include "core/LocaleSafeText.hpp"
#include "core/OverrideTag.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace aegicut::core {

namespace {

size_t spectrogramColumnCount(const AudioFeatureView& view) noexcept {
    if (!view.hasSpectrogram()) {
        return 0;
    }
    return view.spectrogramData.size() / static_cast<size_t>(view.spectrogramBins);
}

// Compute vocal-band (approx 300Hz-3500Hz) mean magnitude [0..1] for one spectrogram column.
// Prefers dedicated decoupled `vocalBandEnergy` computed directly from linear FFT bins;
// falls back cleanly to linear spectrogram bins 4%..44% when absent.
double vocalColumnEnergy(const AudioFeatureView& view, size_t col) noexcept {
    if (col < view.vocalBandEnergy.size()) {
        return std::clamp(static_cast<double>(view.vocalBandEnergy[col]), 0.0, 1.0);
    }
    const size_t bins = static_cast<size_t>(view.spectrogramBins);
    const size_t b0 = std::min(bins - 1, std::max<size_t>(1, (bins * 4u) / 100u));
    const size_t b1 = std::min(bins, std::max(b0 + 1, (bins * 44u) / 100u));
    const size_t base = col * bins;
    double sum = 0.0;
    for (size_t b = b0; b < b1; ++b) {
        sum += static_cast<double>(view.spectrogramData[base + b]) / 255.0;
    }
    return sum / static_cast<double>(b1 - b0);
}

// Sample normalized envelope [0..1] at a fixed hop (20ms) over [startMs, endMs] for cross-correlation.
std::vector<double> extractEnvelopeWindow(
    const AudioFeatureView& view,
    int64_t startMs,
    int64_t endMs,
    int64_t stepMs = 20
) {
    if (endMs <= startMs || stepMs <= 0) {
        return {};
    }
    const size_t count = static_cast<size_t>(std::min<int64_t>(2000, (endMs - startMs) / stepMs + 1));
    std::vector<double> env;
    env.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const int64_t t = startMs + static_cast<int64_t>(i) * stepMs;
        if (view.hasVocalBandEnergy() || view.hasSpectrogram()) {
            env.push_back(sampleAudioBandEnergy(view, t, "vocal"));
        } else if (view.hasPeaks()) {
            env.push_back(sampleAudioRms(view, t, stepMs));
        } else {
            env.push_back(0.0);
        }
    }
    return env;
}

double pearsonCorrelation(const std::vector<double>& a, const std::vector<double>& b, int lag) noexcept {
    const int nA = static_cast<int>(a.size());
    const int nB = static_cast<int>(b.size());
    int count = 0;
    double sumA = 0.0;
    double sumB = 0.0;
    for (int i = 0; i < nA; ++i) {
        const int j = i + lag;
        if (j >= 0 && j < nB) {
            sumA += a[static_cast<size_t>(i)];
            sumB += b[static_cast<size_t>(j)];
            ++count;
        }
    }
    if (count < 4) {
        return 0.0;
    }
    const double meanA = sumA / static_cast<double>(count);
    const double meanB = sumB / static_cast<double>(count);
    double num = 0.0;
    double denA = 0.0;
    double denB = 0.0;
    for (int i = 0; i < nA; ++i) {
        const int j = i + lag;
        if (j >= 0 && j < nB) {
            const double da = a[static_cast<size_t>(i)] - meanA;
            const double db = b[static_cast<size_t>(j)] - meanB;
            num += da * db;
            denA += da * da;
            denB += db * db;
        }
    }
    const double denom = std::sqrt(denA * denB);
    if (denom <= 1e-9 || !std::isfinite(denom)) {
        return 0.0;
    }
    return std::clamp(num / denom, -1.0, 1.0);
}

bool eventHasRealKaraokeTiming(const AssEvent& ev) {
    const auto syls = parseKaraokeSyllables(ev.text);
    if (syls.size() < 2) {
        return false;
    }
    int totalCs = 0;
    for (const auto& s : syls) {
        totalCs += s.durationCs;
    }
    return totalCs > 0;
}

} // namespace

double sampleAudioRms(const AudioFeatureView& view, int64_t timeMs, int64_t windowMs) noexcept {
    if (!view.hasPeaks() || timeMs < 0) {
        return 0.0;
    }
    const int64_t halfWin = std::max<int64_t>(5, windowMs / 2);
    const int64_t t0 = std::max<int64_t>(0, timeMs - halfWin);
    const int64_t t1 = timeMs + halfWin;
    const size_t i0 = static_cast<size_t>((t0 * static_cast<int64_t>(view.peaksPerSecond)) / 1000);
    const size_t i1 = std::min(
        view.peakMax.size(),
        std::max(i0 + 1, static_cast<size_t>((t1 * static_cast<int64_t>(view.peaksPerSecond)) / 1000) + 1)
    );
    if (i0 >= view.peakMax.size()) {
        return 0.0;
    }
    double sumSq = 0.0;
    size_t n = 0;
    for (size_t i = i0; i < i1; ++i) {
        const double v = static_cast<double>(std::clamp(view.peakMax[i], 0.0f, 1.0f));
        sumSq += v * v;
        ++n;
    }
    return (n > 0) ? std::clamp(std::sqrt(sumSq / static_cast<double>(n)), 0.0, 1.0) : 0.0;
}

double sampleAudioPeak(const AudioFeatureView& view, int64_t timeMs, int64_t windowMs) noexcept {
    if (!view.hasPeaks() || timeMs < 0) {
        return 0.0;
    }
    const int64_t halfWin = std::max<int64_t>(0, windowMs / 2);
    const int64_t t0 = std::max<int64_t>(0, timeMs - halfWin);
    const int64_t t1 = timeMs + halfWin;
    const size_t i0 = static_cast<size_t>((t0 * static_cast<int64_t>(view.peaksPerSecond)) / 1000);
    const size_t i1 = std::min(
        view.peakMax.size(),
        std::max(i0 + 1, static_cast<size_t>((t1 * static_cast<int64_t>(view.peaksPerSecond)) / 1000) + 1)
    );
    if (i0 >= view.peakMax.size()) {
        return 0.0;
    }
    double maxVal = 0.0;
    for (size_t i = i0; i < i1; ++i) {
        const double v = static_cast<double>(std::clamp(view.peakMax[i], 0.0f, 1.0f));
        if (v > maxVal) {
            maxVal = v;
        }
    }
    return std::clamp(maxVal, 0.0, 1.0);
}

double sampleAudioBandEnergy(
    const AudioFeatureView& view,
    int64_t timeMs,
    std::string_view bandName
) noexcept {
    if (bandName == "vocal" && view.hasVocalBandEnergy() && timeMs >= 0) {
        const size_t col = std::min(
            view.vocalBandEnergy.size() - 1,
            static_cast<size_t>((timeMs * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000)
        );
        return std::clamp(static_cast<double>(view.vocalBandEnergy[col]), 0.0, 1.0);
    }
    if (!view.hasSpectrogram() || timeMs < 0) {
        return sampleAudioRms(view, timeMs, 40);
    }
    const size_t numCols = spectrogramColumnCount(view);
    if (numCols == 0) {
        return 0.0;
    }
    const size_t col = std::min(
        numCols - 1,
        static_cast<size_t>((timeMs * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000)
    );
    const size_t bins = static_cast<size_t>(view.spectrogramBins);
    size_t b0 = 0;
    size_t b1 = bins;

    if (bandName == "bass" || bandName == "low") {
        b0 = 0;
        b1 = std::max<size_t>(1, (bins * 12u) / 100u);
    } else if (bandName == "mid") {
        b0 = (bins * 12u) / 100u;
        b1 = std::max(b0 + 1, (bins * 48u) / 100u);
    } else if (bandName == "high" || bandName == "treble") {
        b0 = (bins * 48u) / 100u;
        b1 = bins;
    } else if (bandName == "vocal") {
        b0 = std::max<size_t>(1, (bins * 4u) / 100u);
        b1 = std::max(b0 + 1, (bins * 44u) / 100u);
    }
    b0 = std::min(b0, bins - 1);
    b1 = std::clamp(b1, b0 + 1, bins);

    const size_t base = col * bins;
    double sum = 0.0;
    for (size_t b = b0; b < b1; ++b) {
        sum += static_cast<double>(view.spectrogramData[base + b]) / 255.0;
    }
    return std::clamp(sum / static_cast<double>(b1 - b0), 0.0, 1.0);
}

double sampleAudioBandEnergyHz(
    const AudioFeatureView& view,
    int64_t timeMs,
    double loHz,
    double hiHz
) noexcept {
    if (!view.hasSpectrogram() || timeMs < 0) {
        return sampleAudioRms(view, timeMs, 40);
    }
    const size_t numCols = spectrogramColumnCount(view);
    if (numCols == 0) {
        return 0.0;
    }
    const size_t col = std::min(
        numCols - 1,
        static_cast<size_t>((timeMs * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000)
    );
    const size_t bins = static_cast<size_t>(view.spectrogramBins);
    const double nyquistHz = static_cast<double>(view.sampleRateHz > 0 ? view.sampleRateHz : 16000) * 0.5;
    double lo = std::isfinite(loHz) ? loHz : 0.0;
    double hi = std::isfinite(hiHz) ? hiHz : nyquistHz;
    if (lo > hi) {
        std::swap(lo, hi);
    }
    lo = std::clamp(lo, 0.0, nyquistHz);
    hi = std::clamp(hi, lo, nyquistHz);

    const double binsD = static_cast<double>(bins);
    size_t b0 = static_cast<size_t>(std::floor((lo / nyquistHz) * binsD));
    size_t b1 = static_cast<size_t>(std::ceil((hi / nyquistHz) * binsD));
    b0 = std::min(b0, bins - 1);
    b1 = std::clamp(b1, b0 + 1, bins);

    const size_t base = col * bins;
    double sum = 0.0;
    for (size_t b = b0; b < b1; ++b) {
        sum += static_cast<double>(view.spectrogramData[base + b]) / 255.0;
    }
    return std::clamp(sum / static_cast<double>(b1 - b0), 0.0, 1.0);
}

double estimateAudioBpm(
    const AudioFeatureView& view,
    std::span<const int64_t> precomputedOnsets,
    int64_t startMs,
    int64_t endMs
) {
    const int64_t effStart = std::max<int64_t>(0, startMs);
    const int64_t effEnd = (endMs > effStart) ? endMs : view.durationMs;

    std::vector<int64_t> onsets;
    if (!precomputedOnsets.empty()) {
        onsets.reserve(precomputedOnsets.size());
        for (const int64_t t : precomputedOnsets) {
            if (t >= effStart && (effEnd <= effStart || t <= effEnd)) {
                onsets.push_back(t);
            }
        }
    } else if (effEnd > effStart && (view.hasVocalBandEnergy() || view.hasSpectrogram() || view.hasPeaks())) {
        onsets = detectVocalOnsets(view, effStart, effEnd, 0.55, 80);
    }

    if (onsets.size() < 2) {
        return 0.0;
    }

    // Inter-onset interval (IOI) histogram folded into musical octave [60, 180] BPM
    constexpr int kMinBpm = 60;
    constexpr int kMaxBpm = 180;
    constexpr size_t kNumBins = static_cast<size_t>(kMaxBpm) - static_cast<size_t>(kMinBpm) + 1u;
    std::array<double, kNumBins> hist{};

    struct SampledTempo {
        double bpm{0.0};
        double weight{0.0};
    };
    std::vector<SampledTempo> samples;
    samples.reserve(onsets.size() * 4);

    for (size_t i = 0; i < onsets.size(); ++i) {
        const size_t maxJ = std::min(onsets.size(), i + 5);
        for (size_t j = i + 1; j < maxJ; ++j) {
            const int64_t dtMs = onsets[j] - onsets[i];
            if (dtMs < 180 || dtMs > 2000) {
                continue;
            }
            double bpm = 60000.0 / static_cast<double>(dtMs);
            while (bpm < static_cast<double>(kMinBpm)) bpm *= 2.0;
            while (bpm > static_cast<double>(kMaxBpm)) bpm *= 0.5;
            if (bpm < static_cast<double>(kMinBpm) || bpm > static_cast<double>(kMaxBpm)) {
                continue;
            }
            const double w = 1.0 / static_cast<double>(j - i);
            samples.push_back(SampledTempo{bpm, w});

            const int center = static_cast<int>(std::lround(bpm)) - kMinBpm;
            for (int d = -2; d <= 2; ++d) {
                const int idx = center + d;
                if (idx >= 0 && static_cast<size_t>(idx) < kNumBins) {
                    const double kernel = (d == 0) ? 1.0 : ((std::abs(d) == 1) ? 0.6 : 0.25);
                    hist[static_cast<size_t>(idx)] += w * kernel;
                }
            }
        }
    }

    if (samples.empty()) {
        return 0.0;
    }

    size_t bestIdx = 0;
    double bestScore = -1.0;
    for (size_t i = 0; i < kNumBins; ++i) {
        if (hist[i] > bestScore) {
            bestScore = hist[i];
            bestIdx = i;
        }
    }
    if (bestScore <= 0.0) {
        return 0.0;
    }

    const double peakBpm = static_cast<double>(kMinBpm + static_cast<int>(bestIdx));
    double num = 0.0;
    double den = 0.0;
    for (const auto& s : samples) {
        if (std::abs(s.bpm - peakBpm) <= 3.0) {
            num += s.bpm * s.weight;
            den += s.weight;
        }
    }
    const double refined = (den > 0.0) ? (num / den) : peakBpm;
    return std::round(refined * 10.0) / 10.0;
}

std::vector<int64_t> detectVocalOnsets(
    const AudioFeatureView& view,
    int64_t startMs,
    int64_t endMs,
    double sensitivity,
    int64_t minSpacingMs
) {
    std::vector<int64_t> onsets;
    if (endMs <= startMs) {
        return onsets;
    }
    const double clampedSens = std::clamp(std::isfinite(sensitivity) ? sensitivity : 0.5, 0.05, 0.98);
    const int64_t spacing = std::max<int64_t>(20, minSpacingMs);

    // Build onset flux series + matching timestamps
    std::vector<double> flux;
    std::vector<int64_t> times;

    if (view.hasVocalBandEnergy()) {
        const size_t numCols = view.vocalBandEnergy.size();
        const size_t c0 = std::min(
            numCols,
            static_cast<size_t>((std::max<int64_t>(0, startMs) * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000)
        );
        const size_t c1 = std::min(
            numCols,
            static_cast<size_t>((endMs * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000) + 1
        );
        if (c1 <= c0 + 2) {
            return onsets;
        }
        flux.reserve(c1 - c0);
        times.reserve(c1 - c0);

        for (size_t c = c0; c < c1; ++c) {
            double f = 0.0;
            if (c > 0) {
                const double cur = std::clamp(static_cast<double>(view.vocalBandEnergy[c]), 0.0, 1.0);
                const double prev = std::clamp(static_cast<double>(view.vocalBandEnergy[c - 1]), 0.0, 1.0);
                f = std::max(0.0, cur - prev);
            }
            flux.push_back(f);
            const int64_t tMs = (static_cast<int64_t>(c) * 1000) / static_cast<int64_t>(view.spectrogramColsPerSecond);
            times.push_back(tMs);
        }
    } else if (view.hasSpectrogram()) {
        const size_t numCols = spectrogramColumnCount(view);
        const size_t bins = static_cast<size_t>(view.spectrogramBins);
        const size_t b0 = std::min(bins - 1, std::max<size_t>(1, (bins * 4u) / 100u));
        const size_t b1 = std::min(bins, std::max(b0 + 1, (bins * 44u) / 100u));

        const size_t c0 = std::min(
            numCols,
            static_cast<size_t>((std::max<int64_t>(0, startMs) * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000)
        );
        const size_t c1 = std::min(
            numCols,
            static_cast<size_t>((endMs * static_cast<int64_t>(view.spectrogramColsPerSecond)) / 1000) + 1
        );
        if (c1 <= c0 + 2) {
            return onsets;
        }
        flux.reserve(c1 - c0);
        times.reserve(c1 - c0);

        for (size_t c = c0; c < c1; ++c) {
            double f = 0.0;
            if (c > 0) {
                const size_t curBase = c * bins;
                const size_t prevBase = (c - 1) * bins;
                for (size_t b = b0; b < b1; ++b) {
                    const double diff = (static_cast<double>(view.spectrogramData[curBase + b]) -
                                         static_cast<double>(view.spectrogramData[prevBase + b])) / 255.0;
                    if (diff > 0.0) {
                        f += diff;
                    }
                }
                f /= static_cast<double>(b1 - b0);
            }
            flux.push_back(f);
            const int64_t tMs = (static_cast<int64_t>(c) * 1000) / static_cast<int64_t>(view.spectrogramColsPerSecond);
            times.push_back(tMs);
        }
    } else if (view.hasPeaks()) {
        const size_t p0 = std::min(
            view.peakMax.size(),
            static_cast<size_t>((std::max<int64_t>(0, startMs) * static_cast<int64_t>(view.peaksPerSecond)) / 1000)
        );
        const size_t p1 = std::min(
            view.peakMax.size(),
            static_cast<size_t>((endMs * static_cast<int64_t>(view.peaksPerSecond)) / 1000) + 1
        );
        if (p1 <= p0 + 2) {
            return onsets;
        }
        flux.reserve(p1 - p0);
        times.reserve(p1 - p0);
        for (size_t p = p0; p < p1; ++p) {
            const double cur = static_cast<double>(std::clamp(view.peakMax[p], 0.0f, 1.0f));
            const double prev = (p > 0) ? static_cast<double>(std::clamp(view.peakMax[p - 1], 0.0f, 1.0f)) : cur;
            flux.push_back(std::max(0.0, cur - prev));
            const int64_t tMs = (static_cast<int64_t>(p) * 1000) / static_cast<int64_t>(view.peaksPerSecond);
            times.push_back(tMs);
        }
    } else {
        return onsets;
    }

    if (flux.size() < 3) {
        return onsets;
    }

    // Adaptive threshold = local mean + k * stdDev (higher sensitivity => lower multiplier k)
    const double mean = std::accumulate(flux.begin(), flux.end(), 0.0) / static_cast<double>(flux.size());
    double varSum = 0.0;
    for (const double v : flux) {
        const double d = v - mean;
        varSum += d * d;
    }
    const double stdDev = std::sqrt(varSum / static_cast<double>(flux.size()));
    const double k = 2.2 - clampedSens * 1.7; // sens=0.5 -> k=1.35, sens=0.9 -> k=0.67
    const double threshold = std::max(0.015, mean + k * stdDev);

    int64_t lastOnsetMs = startMs - spacing * 2;
    for (size_t i = 1; i + 1 < flux.size(); ++i) {
        if (flux[i] >= threshold && flux[i] >= flux[i - 1] && flux[i] >= flux[i + 1]) {
            const int64_t t = times[i];
            if (t >= startMs && t <= endMs && (t - lastOnsetMs) >= spacing) {
                onsets.push_back(t);
                lastOnsetMs = t;
            }
        }
    }
    return onsets;
}

std::vector<int64_t> suggestSyllableBoundaries(
    const AudioFeatureView& view,
    int64_t lineStartMs,
    int64_t lineEndMs,
    size_t syllableCount
) {
    std::vector<int64_t> bounds;
    if (syllableCount == 0) {
        return bounds;
    }
    const int64_t safeStart = std::max<int64_t>(0, lineStartMs);
    const int64_t minEnd = safeStart + static_cast<int64_t>(syllableCount) * 10;
    const int64_t safeEnd = std::max(minEnd, lineEndMs);

    bounds.resize(syllableCount + 1);
    bounds.front() = safeStart;
    bounds.back() = safeEnd;

    if (syllableCount == 1) {
        return bounds;
    }

    const int64_t spanMs = safeEnd - safeStart;
    const int64_t avgSylMs = spanMs / static_cast<int64_t>(syllableCount);

    // Baseline proportional boundaries
    for (size_t i = 1; i < syllableCount; ++i) {
        bounds[i] = safeStart + (spanMs * static_cast<int64_t>(i)) / static_cast<int64_t>(syllableCount);
    }

    // Refine interior boundaries toward nearest vocal onset within ±45% of average syllable span
    const auto onsets = detectVocalOnsets(view, safeStart + 20, safeEnd - 20, 0.62, std::max<int64_t>(40, avgSylMs / 2));
    if (!onsets.empty()) {
        const int64_t maxPull = std::max<int64_t>(30, (avgSylMs * 45) / 100);
        std::vector<bool> used(onsets.size(), false);

        for (size_t i = 1; i < syllableCount; ++i) {
            const int64_t ideal = bounds[i];
            const int64_t minAllowed = bounds[i - 1] + 10;
            const int64_t maxAllowed = safeEnd - static_cast<int64_t>(syllableCount - i) * 10;

            size_t bestIdx = onsets.size();
            int64_t bestDist = maxPull + 1;
            for (size_t k = 0; k < onsets.size(); ++k) {
                if (used[k]) continue;
                const int64_t cand = onsets[k];
                if (cand < minAllowed || cand > maxAllowed) continue;
                const int64_t dist = std::abs(cand - ideal);
                if (dist < bestDist) {
                    bestDist = dist;
                    bestIdx = k;
                }
            }
            if (bestIdx < onsets.size()) {
                bounds[i] = onsets[bestIdx];
                used[bestIdx] = true;
            } else {
                bounds[i] = std::clamp(ideal, minAllowed, maxAllowed);
            }
        }
    }

    // Final strict monotonicity guard (>= 10ms per syllable)
    for (size_t i = 1; i < syllableCount; ++i) {
        const int64_t minAllowed = bounds[i - 1] + 10;
        const int64_t maxAllowed = safeEnd - static_cast<int64_t>(syllableCount - i) * 10;
        bounds[i] = std::clamp(bounds[i], minAllowed, maxAllowed);
    }

    return bounds;
}

std::vector<SpeechRegion> detectSpeechRegions(
    const AudioFeatureView& view,
    double sensitivity,
    int64_t minSpeechMs,
    int64_t mergeGapMs
) {
    std::vector<SpeechRegion> regions;
    const double clampedSens = std::clamp(std::isfinite(sensitivity) ? sensitivity : 0.5, 0.05, 0.95);

    std::vector<double> energy;
    int64_t hopMs = 20;

    if (view.hasVocalBandEnergy()) {
        const size_t numCols = view.vocalBandEnergy.size();
        hopMs = std::max<int64_t>(1, 1000 / std::max(1, view.spectrogramColsPerSecond));
        energy.resize(numCols);
        for (size_t c = 0; c < numCols; ++c) {
            energy[c] = vocalColumnEnergy(view, c);
        }
    } else if (view.hasSpectrogram()) {
        const size_t numCols = spectrogramColumnCount(view);
        hopMs = std::max<int64_t>(1, 1000 / std::max(1, view.spectrogramColsPerSecond));
        energy.resize(numCols);
        for (size_t c = 0; c < numCols; ++c) {
            energy[c] = vocalColumnEnergy(view, c);
        }
    } else if (view.hasPeaks()) {
        const size_t stride = static_cast<size_t>(std::max(1, view.peaksPerSecond / 50)); // ~20ms buckets
        hopMs = std::max<int64_t>(1, (static_cast<int64_t>(stride) * 1000) / std::max(1, view.peaksPerSecond));
        const size_t numBuckets = view.peakMax.size() / stride;
        energy.resize(numBuckets);
        for (size_t b = 0; b < numBuckets; ++b) {
            double peak = 0.0;
            for (size_t k = 0; k < stride; ++k) {
                peak = std::max(peak, static_cast<double>(std::clamp(view.peakMax[b * stride + k], 0.0f, 1.0f)));
            }
            energy[b] = peak;
        }
    } else {
        return regions;
    }

    if (energy.empty()) {
        return regions;
    }

    // Estimate noise floor (15th percentile) and signal ceiling (90th percentile)
    std::vector<double> sorted = energy;
    std::sort(sorted.begin(), sorted.end());
    const double floorVal = sorted[(sorted.size() * 15u) / 100u];
    const double ceilVal = sorted[(sorted.size() * 90u) / 100u];
    const double dynRange = std::max(0.04, ceilVal - floorVal);

    // Higher sensitivity => lower activation threshold
    const double enterFrac = 0.42 - clampedSens * 0.28; // sens=0.5 -> 0.28
    const double enterThr = floorVal + dynRange * enterFrac;
    const double exitThr = floorVal + dynRange * (enterFrac * 0.65);

    bool inSpeech = false;
    size_t segStart = 0;
    double segSum = 0.0;
    size_t segCount = 0;

    auto pushRawSegment = [&](size_t sIdx, size_t eIdx, double meanE) {
        const int64_t sMs = static_cast<int64_t>(sIdx) * hopMs;
        const int64_t eMs = static_cast<int64_t>(eIdx) * hopMs;
        if (eMs <= sMs) return;
        if (!regions.empty() && (sMs - regions.back().endMs) <= mergeGapMs) {
            const double prevDur = static_cast<double>(regions.back().endMs - regions.back().startMs);
            const double curDur = static_cast<double>(eMs - sMs);
            regions.back().meanEnergy =
                (regions.back().meanEnergy * prevDur + meanE * curDur) / std::max(1.0, prevDur + curDur);
            regions.back().endMs = eMs;
        } else {
            regions.push_back(SpeechRegion{sMs, eMs, meanE});
        }
    };

    for (size_t i = 0; i < energy.size(); ++i) {
        if (!inSpeech) {
            if (energy[i] >= enterThr) {
                inSpeech = true;
                segStart = i;
                segSum = energy[i];
                segCount = 1;
            }
        } else {
            if (energy[i] < exitThr) {
                pushRawSegment(segStart, i, segSum / static_cast<double>(std::max<size_t>(1, segCount)));
                inSpeech = false;
                segSum = 0.0;
                segCount = 0;
            } else {
                segSum += energy[i];
                ++segCount;
            }
        }
    }
    if (inSpeech) {
        pushRawSegment(segStart, energy.size(), segSum / static_cast<double>(std::max<size_t>(1, segCount)));
    }

    // Filter out tiny blips shorter than minSpeechMs
    regions.erase(
        std::remove_if(regions.begin(), regions.end(), [&](const SpeechRegion& r) {
            return (r.endMs - r.startMs) < minSpeechMs;
        }),
        regions.end()
    );
    return regions;
}

SpeechSnapResult snapLineToSpeech(
    const std::vector<SpeechRegion>& regions,
    int64_t lineStartMs,
    int64_t lineEndMs,
    int64_t leadInMs,
    int64_t leadOutMs,
    int64_t maxSearchMs
) {
    SpeechSnapResult res;
    res.startMs = lineStartMs;
    res.endMs = lineEndMs;
    if (regions.empty() || lineEndMs <= lineStartMs) {
        return res;
    }

    // Find all speech regions overlapping [lineStartMs - 150, lineEndMs + 150], or nearest region within maxSearchMs
    int64_t unionStart = -1;
    int64_t unionEnd = -1;

    for (const auto& r : regions) {
        if (r.endMs >= lineStartMs - 150 && r.startMs <= lineEndMs + 150) {
            if (unionStart < 0 || r.startMs < unionStart) unionStart = r.startMs;
            if (unionEnd < 0 || r.endMs > unionEnd) unionEnd = r.endMs;
        }
    }

    if (unionStart < 0) {
        const int64_t mid = (lineStartMs + lineEndMs) / 2;
        int64_t bestDist = maxSearchMs + 1;
        for (const auto& r : regions) {
            const int64_t dist = (mid < r.startMs) ? (r.startMs - mid) : ((mid > r.endMs) ? (mid - r.endMs) : 0);
            if (dist < bestDist) {
                bestDist = dist;
                unionStart = r.startMs;
                unionEnd = r.endMs;
            }
        }
    }

    if (unionStart < 0 || unionEnd <= unionStart) {
        return res;
    }

    const int64_t newStart = std::max<int64_t>(0, unionStart - std::max<int64_t>(0, leadInMs));
    const int64_t newEnd = std::max(newStart + 50, unionEnd + std::max<int64_t>(0, leadOutMs));
    if (newStart != lineStartMs || newEnd != lineEndMs) {
        res.changed = true;
        res.startMs = newStart;
        res.endMs = newEnd;
    }
    return res;
}

std::string normalizeLyricForMatch(std::string_view rawAssText) {
    const std::string plain = stripFuriganaMarkup(AssRichText::parse(rawAssText).plainText());
    std::string out;
    out.reserve(plain.size());
    bool lastWasSpace = true;

    for (size_t i = 0; i < plain.size(); ++i) {
        // Skip ASS line break escapes (\N, \n, \h)
        if (plain[i] == '\\' && i + 1 < plain.size() &&
            (plain[i + 1] == 'N' || plain[i + 1] == 'n' || plain[i + 1] == 'h')) {
            if (!lastWasSpace) {
                out.push_back(' ');
                lastWasSpace = true;
            }
            ++i;
            continue;
        }
        const unsigned char c = static_cast<unsigned char>(plain[i]);
        if (c < 0x80u) {
            const bool isAlnum = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
            const bool isSpace = (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f');
            if (isAlnum) {
                out.push_back(toLowerAsciiChar(c));
                lastWasSpace = false;
            } else if (isSpace) {
                if (!lastWasSpace) {
                    out.push_back(' ');
                    lastWasSpace = true;
                }
            }
            // ASCII punctuation ignored for fuzzy chorus match
        } else {
            out.push_back(plain[i]);
            lastWasSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

double normalizedTextSimilarity(std::string_view a, std::string_view b) {
    if (a.empty() && b.empty()) return 1.0;
    if (a.empty() || b.empty()) return 0.0;
    if (a == b) return 1.0;

    auto decodeUtf8 = [](std::string_view sv) -> std::vector<uint32_t> {
        std::vector<uint32_t> cps;
        cps.reserve(sv.size());
        size_t i = 0;
        while (i < sv.size()) {
            const unsigned char c = static_cast<unsigned char>(sv[i]);
            uint32_t cp = c;
            size_t len = 1;
            if ((c & 0x80u) == 0u) {
                len = 1;
            } else if ((c & 0xE0u) == 0xC0u && i + 1 < sv.size()) {
                cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(sv[i + 1]) & 0x3Fu);
                len = 2;
            } else if ((c & 0xF0u) == 0xE0u && i + 2 < sv.size()) {
                cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(sv[i + 1]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(sv[i + 2]) & 0x3Fu);
                len = 3;
            } else if ((c & 0xF8u) == 0xF0u && i + 3 < sv.size()) {
                cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(sv[i + 1]) & 0x3Fu) << 12) |
                     ((static_cast<unsigned char>(sv[i + 2]) & 0x3Fu) << 6) |
                     (static_cast<unsigned char>(sv[i + 3]) & 0x3Fu);
                len = 4;
            }
            cps.push_back(cp);
            i += len;
        }
        return cps;
    };

    const std::vector<uint32_t> cpA = decodeUtf8(a);
    const std::vector<uint32_t> cpB = decodeUtf8(b);
    const size_t n = cpA.size();
    const size_t m = cpB.size();
    std::vector<size_t> prev(m + 1);
    std::vector<size_t> curr(m + 1);
    std::iota(prev.begin(), prev.end(), size_t{0});

    for (size_t i = 1; i <= n; ++i) {
        curr[0] = i;
        for (size_t j = 1; j <= m; ++j) {
            const size_t cost = (cpA[i - 1] == cpB[j - 1]) ? 0u : 1u;
            curr[j] = std::min({prev[j] + 1u, curr[j - 1] + 1u, prev[j - 1] + cost});
        }
        std::swap(prev, curr);
    }
    const size_t maxLen = std::max(n, m);
    return maxLen == 0 ? 1.0 : std::clamp(1.0 - static_cast<double>(prev[m]) / static_cast<double>(maxLen), 0.0, 1.0);
}

KaraokeRhythmPattern extractKaraokeRhythm(const AssEvent& event) {
    KaraokeRhythmPattern pat;
    pat.normalizedText = normalizeLyricForMatch(event.text);
    const auto syls = parseKaraokeSyllables(event.text);
    if (syls.empty()) {
        return pat;
    }
    pat.tagType = syls.front().tagType;
    pat.durationsCs.reserve(syls.size());
    for (const auto& s : syls) {
        pat.durationsCs.push_back(std::max(0, s.durationCs));
    }
    pat.syllableCount = syls.size();
    return pat;
}

AssEvent applyKaraokeRhythm(
    const AssEvent& targetEvent,
    const KaraokeRhythmPattern& pattern,
    bool scaleToTargetDuration
) {
    AssEvent out = targetEvent;
    if (pattern.durationsCs.empty()) {
        return out;
    }

    // Use target's existing syllables if already split, else auto-syllabify plain text
    std::vector<std::string> targetSylTexts;
    const auto existing = parseKaraokeSyllables(targetEvent.text);
    if (existing.size() == pattern.durationsCs.size()) {
        for (const auto& s : existing) targetSylTexts.push_back(s.text);
    } else {
        targetSylTexts = autoSyllabify(targetEvent.visibleText());
    }
    if (targetSylTexts.empty()) {
        return out;
    }

    // Resample/map pattern durations to match target syllable count cleanly
    std::vector<int> mappedDurs(targetSylTexts.size(), 1);
    const int srcTotalCs = std::max(1, std::accumulate(pattern.durationsCs.begin(), pattern.durationsCs.end(), 0));
    const int targetTotalCs = scaleToTargetDuration
        ? static_cast<int>(std::max<int64_t>(
              static_cast<int64_t>(targetSylTexts.size()),
              (std::max<int64_t>(10, targetEvent.end.milliseconds() - targetEvent.start.milliseconds()) + 5) / 10
          ))
        : srcTotalCs;

    if (targetSylTexts.size() == pattern.durationsCs.size()) {
        const double factor = static_cast<double>(targetTotalCs) / static_cast<double>(srcTotalCs);
        int sumCs = 0;
        for (size_t i = 0; i < mappedDurs.size(); ++i) {
            const int d = (pattern.durationsCs[i] == 0)
                ? 0
                : std::max(1, static_cast<int>(std::lround(static_cast<double>(pattern.durationsCs[i]) * factor)));
            mappedDurs[i] = d;
            sumCs += d;
        }
        const int diff = targetTotalCs - sumCs;
        if (diff != 0 && !mappedDurs.empty() && mappedDurs.back() + diff >= 1) {
            mappedDurs.back() += diff;
        }
    } else {
        // Cumulative-curve resampling when syllable count differs slightly
        std::vector<double> srcCum(pattern.durationsCs.size() + 1, 0.0);
        for (size_t i = 0; i < pattern.durationsCs.size(); ++i) {
            srcCum[i + 1] = srcCum[i] + static_cast<double>(pattern.durationsCs[i]) / static_cast<double>(srcTotalCs);
        }
        int prevCs = 0;
        for (size_t i = 0; i < mappedDurs.size(); ++i) {
            const double frac = static_cast<double>(i + 1) / static_cast<double>(mappedDurs.size());
            const double scaledIdx = frac * static_cast<double>(pattern.durationsCs.size());
            const size_t lo = std::min(pattern.durationsCs.size(), static_cast<size_t>(std::floor(scaledIdx)));
            const size_t hi = std::min(pattern.durationsCs.size(), lo + 1);
            const double alpha = scaledIdx - static_cast<double>(lo);
            const double cumFrac = srcCum[lo] + (srcCum[hi] - srcCum[lo]) * alpha;
            const int remainingAfter = static_cast<int>(mappedDurs.size() - 1 - i);
            const int maxNextCs = std::max(prevCs + 1, targetTotalCs - remainingAfter);
            const int rawNextCs = static_cast<int>(std::lround(cumFrac * static_cast<double>(targetTotalCs)));
            const int nextCs = (i + 1 == mappedDurs.size())
                ? std::max(prevCs + 1, targetTotalCs)
                : std::clamp(rawNextCs, prevCs + 1, maxNextCs);
            mappedDurs[i] = std::max(1, nextCs - prevCs);
            prevCs = nextCs;
        }
    }

    std::vector<KaraokeSyllable> built;
    built.reserve(targetSylTexts.size());
    for (size_t i = 0; i < targetSylTexts.size(); ++i) {
        built.push_back(KaraokeSyllable{targetSylTexts[i], mappedDurs[i], pattern.tagType});
    }

    out.text = buildKaraokeAssText(targetEvent.text, built);
    if (!scaleToTargetDuration) {
        const int64_t newTotalMs = static_cast<int64_t>(std::accumulate(mappedDurs.begin(), mappedDurs.end(), 0)) * 10;
        if (newTotalMs > 0) {
            out.end = AssTime(out.start.milliseconds() + newTotalMs);
        }
    }
    out.dirty = true;
    return out;
}

std::vector<ChorusMatchCandidate> findMatchingChorusLines(
    const AssDocument& doc,
    size_t sourceRow,
    const AudioFeatureView* audio,
    double minTextSimilarity
) {
    std::vector<ChorusMatchCandidate> out;
    if (sourceRow >= doc.eventCount()) {
        return out;
    }
    const auto& srcEv = doc.eventAt(sourceRow);
    const std::string srcNorm = normalizeLyricForMatch(srcEv.text);
    if (srcNorm.empty()) {
        return out;
    }

    constexpr int64_t kEnvStepMs = 20;
    constexpr int64_t kMaxLagMs = 500;
    const int maxLagSteps = static_cast<int>(kMaxLagMs / kEnvStepMs);
    std::vector<double> srcEnv;
    if (audio && (audio->hasVocalBandEnergy() || audio->hasSpectrogram() || audio->hasPeaks())) {
        srcEnv = extractEnvelopeWindow(*audio, srcEv.start.milliseconds(), srcEv.end.milliseconds(), kEnvStepMs);
    }

    for (size_t i = 0; i < doc.eventCount(); ++i) {
        if (i == sourceRow) continue;
        const auto& candEv = doc.eventAt(i);
        if (candEv.type == AssEventType::Comment) continue;

        const std::string candNorm = normalizeLyricForMatch(candEv.text);
        if (candNorm.empty()) continue;

        const double txtSim = normalizedTextSimilarity(srcNorm, candNorm);
        if (txtSim < minTextSimilarity) continue;

        ChorusMatchCandidate c;
        c.targetRow = i;
        c.textSimilarity = txtSim;
        c.alreadyTimed = eventHasRealKaraokeTiming(candEv);

        if (!srcEnv.empty() && audio) {
            const int64_t padStart = std::max<int64_t>(0, candEv.start.milliseconds() - kMaxLagMs);
            const int64_t padEnd = candEv.end.milliseconds() + kMaxLagMs;
            const auto candEnv = extractEnvelopeWindow(*audio, padStart, padEnd, kEnvStepMs);
            const int baseOffsetSteps = static_cast<int>((candEv.start.milliseconds() - padStart) / kEnvStepMs);

            double bestCorr = -1.0;
            int bestDeltaSteps = 0;
            for (int d = -maxLagSteps; d <= maxLagSteps; ++d) {
                const double r = pearsonCorrelation(srcEnv, candEnv, baseOffsetSteps + d);
                if (r > bestCorr) {
                    bestCorr = r;
                    bestDeltaSteps = d;
                }
            }
            c.audioSimilarity = std::clamp((bestCorr + 1.0) * 0.5, 0.0, 1.0);
            c.suggestedShiftMs = static_cast<int64_t>(bestDeltaSteps) * kEnvStepMs;
            c.combinedScore = txtSim * 0.65 + c.audioSimilarity * 0.35;
        } else {
            c.audioSimilarity = 0.0;
            c.suggestedShiftMs = 0;
            c.combinedScore = txtSim;
        }
        out.push_back(c);
    }

    std::sort(out.begin(), out.end(), [](const ChorusMatchCandidate& a, const ChorusMatchCandidate& b) {
        return a.combinedScore > b.combinedScore;
    });
    return out;
}

LinearDriftParams computeLinearDriftSync(
    int64_t origAnchor1Ms,
    int64_t targetAnchor1Ms,
    int64_t origAnchor2Ms,
    int64_t targetAnchor2Ms
) noexcept {
    LinearDriftParams p;
    const int64_t origSpan = origAnchor2Ms - origAnchor1Ms;
    const int64_t targetSpan = targetAnchor2Ms - targetAnchor1Ms;
    if (origSpan == 0 || targetSpan <= 0 || (origSpan < 0 && targetSpan > 0)) {
        // Fallback: constant offset based on anchor 1 if anchors are identical
        if (origAnchor1Ms == origAnchor2Ms) {
            p.valid = true;
            p.scale = 1.0;
            p.offsetMs = static_cast<double>(targetAnchor1Ms - origAnchor1Ms);
        }
        return p;
    }
    const double scale = static_cast<double>(targetSpan) / static_cast<double>(origSpan);
    if (!std::isfinite(scale) || scale <= 0.1 || scale > 10.0) {
        return p;
    }
    p.valid = true;
    p.scale = scale;
    p.offsetMs = static_cast<double>(targetAnchor1Ms) - static_cast<double>(origAnchor1Ms) * scale;
    return p;
}

size_t applyLinearDriftSync(
    AssDocument& doc,
    const LinearDriftParams& params,
    const std::vector<size_t>& targetRows,
    bool skipComments
) {
    if (!params.valid) {
        return 0;
    }
    std::vector<size_t> rows = targetRows;
    if (rows.empty()) {
        rows.resize(doc.eventCount());
        std::iota(rows.begin(), rows.end(), size_t{0});
    }

    const bool rescaleKaraoke = std::abs(params.scale - 1.0) > 0.002;
    size_t modified = 0;

    for (const size_t r : rows) {
        if (r >= doc.eventCount()) continue;
        AssEvent ev = doc.eventAt(r);
        if (skipComments && ev.type == AssEventType::Comment) continue;

        const int64_t newStart = std::max<int64_t>(
            0,
            static_cast<int64_t>(std::llround(static_cast<double>(ev.start.milliseconds()) * params.scale + params.offsetMs))
        );
        const int64_t newEnd = std::max<int64_t>(
            newStart + 10,
            static_cast<int64_t>(std::llround(static_cast<double>(ev.end.milliseconds()) * params.scale + params.offsetMs))
        );

        bool changed = (newStart != ev.start.milliseconds() || newEnd != ev.end.milliseconds());
        ev.start = AssTime(newStart);
        ev.end = AssTime(newEnd);

        if (rescaleKaraoke && eventHasRealKaraokeTiming(ev)) {
            auto syls = parseKaraokeSyllables(ev.text);
            const int targetCs = static_cast<int>(std::max<int64_t>(
                static_cast<int64_t>(syls.size()),
                (newEnd - newStart + 5) / 10
            ));
            int sumCs = 0;
            for (auto& s : syls) {
                s.durationCs = (s.durationCs == 0)
                    ? 0
                    : std::max(1, static_cast<int>(std::lround(static_cast<double>(s.durationCs) * params.scale)));
                sumCs += s.durationCs;
            }
            const int diff = targetCs - sumCs;
            if (diff != 0 && !syls.empty() && syls.back().durationCs + diff >= 1) {
                syls.back().durationCs += diff;
            }
            const std::string nextText = buildKaraokeAssText(ev.text, syls);
            if (nextText != ev.text) {
                ev.text = nextText;
                changed = true;
            }
        }

        if (changed) {
            ev.dirty = true;
            doc.setEvent(r, std::move(ev));
            ++modified;
        }
    }
    return modified;
}

} // namespace aegicut::core

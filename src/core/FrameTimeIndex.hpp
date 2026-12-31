#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace aegicut::core {

// Sorted display-order video frame timestamp table supporting both CFR and VFR anime/film.
class FrameTimeIndex {
public:
    FrameTimeIndex() = default;
    explicit FrameTimeIndex(
        std::vector<int64_t> frameTimesMs,
        std::vector<int64_t> keyframeTimesMs = {}
    );

    [[nodiscard]] bool empty() const noexcept { return m_frameTimesMs.empty(); }
    [[nodiscard]] size_t frameCount() const noexcept { return m_frameTimesMs.size(); }
    [[nodiscard]] bool isVfr() const noexcept { return m_isVfr; }
    [[nodiscard]] double averageFps() const noexcept { return m_averageFps; }

    [[nodiscard]] const std::vector<int64_t>& frameTimesMs() const noexcept { return m_frameTimesMs; }
    [[nodiscard]] const std::vector<int64_t>& keyframeTimesMs() const noexcept { return m_keyframeTimesMs; }

    // Returns 0-based frame index active at timestamp `ms` (using [t_i, t_{i+1}) intervals).
    [[nodiscard]] size_t frameIndexForTimeMs(int64_t ms) const noexcept;

    // Returns presentation timestamp in milliseconds for `frameIndex` (clamped to valid range).
    [[nodiscard]] int64_t timeMsForFrame(size_t frameIndex) const noexcept;

    // Returns the first video frame timestamp >= `ms` (Aegisub START-frame semantics), or last frame if past end.
    [[nodiscard]] int64_t firstFrameTimeAtOrAfterMs(int64_t ms) const noexcept;

    // Returns the last video frame timestamp < `ms` (Aegisub END-frame semantics), or first frame if before start.
    [[nodiscard]] int64_t lastFrameTimeBeforeMs(int64_t ms) const noexcept;

    // Steps `frameDelta` frames from `currentMs` using exact CFR/VFR timestamps.
    [[nodiscard]] int64_t stepFrameTimeMs(int64_t currentMs, int frameDelta) const noexcept;

    // Finds adjacent or nearest keyframe timestamp (direction <0: prev, 0: nearest, >0: next).
    [[nodiscard]] std::optional<int64_t> nearestKeyframeMs(int64_t currentMs, int direction) const noexcept;

private:
    std::vector<int64_t> m_frameTimesMs;
    std::vector<int64_t> m_keyframeTimesMs;
    bool m_isVfr{false};
    double m_averageFps{0.0};
};

} // namespace aegicut::core

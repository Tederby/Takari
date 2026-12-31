#include "core/FrameTimeIndex.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace aegicut::core {

namespace {

void sanitizeTimestamps(std::vector<int64_t>& ts) {
    ts.erase(
        std::remove_if(ts.begin(), ts.end(), [](int64_t v) { return v < 0; }),
        ts.end()
    );
    std::sort(ts.begin(), ts.end());
    ts.erase(std::unique(ts.begin(), ts.end()), ts.end());
}

} // namespace

FrameTimeIndex::FrameTimeIndex(
    std::vector<int64_t> frameTimesMs,
    std::vector<int64_t> keyframeTimesMs
)
    : m_frameTimesMs(std::move(frameTimesMs)),
      m_keyframeTimesMs(std::move(keyframeTimesMs)) {
    sanitizeTimestamps(m_frameTimesMs);
    sanitizeTimestamps(m_keyframeTimesMs);

    if (m_frameTimesMs.size() >= 2) {
        const int64_t spanMs = m_frameTimesMs.back() - m_frameTimesMs.front();
        if (spanMs > 0) {
            m_averageFps = static_cast<double>(m_frameTimesMs.size() - 1) * 1000.0 /
                           static_cast<double>(spanMs);
        }
    }

    if (m_frameTimesMs.size() >= 4) {
        std::vector<int64_t> deltas;
        deltas.reserve(m_frameTimesMs.size() - 1);
        for (size_t i = 1; i < m_frameTimesMs.size(); ++i) {
            const int64_t dt = m_frameTimesMs[i] - m_frameTimesMs[i - 1];
            if (dt > 0) {
                deltas.push_back(dt);
            }
        }
        if (deltas.size() >= 3) {
            std::vector<int64_t> sortedDeltas = deltas;
            const size_t mid = sortedDeltas.size() / 2;
            std::nth_element(
                sortedDeltas.begin(),
                sortedDeltas.begin() + static_cast<std::ptrdiff_t>(mid),
                sortedDeltas.end()
            );
            const int64_t medianDt = sortedDeltas[mid];

            // Allow +/-2ms rounding jitter for 23.976/29.97fps MKV 1ms timebase;
            // >=2 frames deviating beyond 2ms indicates VFR (e.g. mixed 24p/30p anime).
            size_t deviatingCount = 0;
            for (const int64_t dt : deltas) {
                if (std::llabs(dt - medianDt) > 2) {
                    ++deviatingCount;
                }
            }
            m_isVfr = (deviatingCount >= 2);
        }
    }
}

size_t FrameTimeIndex::frameIndexForTimeMs(int64_t ms) const noexcept {
    if (m_frameTimesMs.empty() || ms <= m_frameTimesMs.front()) {
        return 0;
    }
    if (ms >= m_frameTimesMs.back()) {
        return m_frameTimesMs.size() - 1;
    }
    const auto it = std::upper_bound(m_frameTimesMs.begin(), m_frameTimesMs.end(), ms);
    if (it == m_frameTimesMs.begin()) {
        return 0;
    }
    return static_cast<size_t>(std::distance(m_frameTimesMs.begin(), it) - 1);
}

int64_t FrameTimeIndex::timeMsForFrame(size_t frameIndex) const noexcept {
    if (m_frameTimesMs.empty()) {
        return 0;
    }
    const size_t clamped = std::min(frameIndex, m_frameTimesMs.size() - 1);
    return m_frameTimesMs[clamped];
}

int64_t FrameTimeIndex::firstFrameTimeAtOrAfterMs(int64_t ms) const noexcept {
    if (m_frameTimesMs.empty()) {
        return std::max<int64_t>(0, ms);
    }
    const auto it = std::lower_bound(m_frameTimesMs.begin(), m_frameTimesMs.end(), ms);
    if (it == m_frameTimesMs.end()) {
        return m_frameTimesMs.back();
    }
    return *it;
}

int64_t FrameTimeIndex::lastFrameTimeBeforeMs(int64_t ms) const noexcept {
    if (m_frameTimesMs.empty()) {
        return std::max<int64_t>(0, ms);
    }
    const auto it = std::lower_bound(m_frameTimesMs.begin(), m_frameTimesMs.end(), ms);
    if (it == m_frameTimesMs.begin()) {
        return m_frameTimesMs.front();
    }
    return *std::prev(it);
}

int64_t FrameTimeIndex::stepFrameTimeMs(int64_t currentMs, int frameDelta) const noexcept {
    if (m_frameTimesMs.empty()) {
        return std::max<int64_t>(0, currentMs);
    }
    const int64_t curIdx = static_cast<int64_t>(frameIndexForTimeMs(currentMs));
    const int64_t maxIdx = static_cast<int64_t>(m_frameTimesMs.size() - 1);
    const int64_t targetIdx = std::clamp<int64_t>(curIdx + static_cast<int64_t>(frameDelta), 0, maxIdx);
    return m_frameTimesMs[static_cast<size_t>(targetIdx)];
}

std::optional<int64_t> FrameTimeIndex::nearestKeyframeMs(int64_t currentMs, int direction) const noexcept {
    if (m_keyframeTimesMs.empty()) {
        return std::nullopt;
    }
    if (direction > 0) {
        const auto it = std::upper_bound(m_keyframeTimesMs.begin(), m_keyframeTimesMs.end(), currentMs);
        if (it == m_keyframeTimesMs.end()) {
            return std::nullopt;
        }
        return *it;
    }
    if (direction < 0) {
        const auto it = std::lower_bound(m_keyframeTimesMs.begin(), m_keyframeTimesMs.end(), currentMs);
        if (it == m_keyframeTimesMs.begin()) {
            return std::nullopt;
        }
        return *std::prev(it);
    }

    const auto it = std::lower_bound(m_keyframeTimesMs.begin(), m_keyframeTimesMs.end(), currentMs);
    if (it == m_keyframeTimesMs.begin()) {
        return *it;
    }
    if (it == m_keyframeTimesMs.end()) {
        return *std::prev(it);
    }
    const int64_t after = *it;
    const int64_t before = *std::prev(it);
    return (after - currentMs < currentMs - before) ? after : before;
}

} // namespace aegicut::core

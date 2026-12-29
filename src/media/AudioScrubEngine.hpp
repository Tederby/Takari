#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace aegicut::media {

// Low-latency PCM audio grain scrubber backed by decoded mono int16 PCM.
// Uses native Win32 waveOut (winmm) on Windows so scrubbing works instantaneously
// in both directions (mouse drag, Left/Right frame step) without conflicting with libmpv seeks.
class AudioScrubEngine {
public:
    AudioScrubEngine();
    ~AudioScrubEngine();

    AudioScrubEngine(const AudioScrubEngine&) = delete;
    AudioScrubEngine& operator=(const AudioScrubEngine&) = delete;

    void setOffscreenMode(bool offscreen) noexcept;
    void setPcmBuffer(int sampleRate, std::shared_ptr<const std::vector<int16_t>> pcm16);
    void clearPcmBuffer();

    [[nodiscard]] bool hasPcmBuffer() const noexcept;
    [[nodiscard]] bool hasNativeAudioOutput() const noexcept;

    // Plays a short cosine-windowed grain starting at `timeMs`.
    // Returns true if a grain was queued to native audio hardware (or throttled safely while active).
    bool playGrainAtMs(int64_t timeMs, int grainDurationMs = 70);
    void stop();

    // Pure helper (testable on all platforms without audio hardware):
    // Extracts a Hann-tapered mono int16 grain at `timeMs` with zero click/pop edges.
    [[nodiscard]] static std::vector<int16_t> extractWindowedGrain(
        const std::vector<int16_t>& pcm16,
        int sampleRate,
        int64_t timeMs,
        int grainDurationMs
    );

private:
    struct PlatformState;

    int m_sampleRate{16000};
    std::shared_ptr<const std::vector<int16_t>> m_pcm16;
    bool m_offscreenMode{false};
    int64_t m_lastPlayedTimeMs{-1};
    std::chrono::steady_clock::time_point m_lastPlayAt{};
    bool m_hasPlayedOnce{false};
    std::unique_ptr<PlatformState> m_platform;
};

} // namespace aegicut::media

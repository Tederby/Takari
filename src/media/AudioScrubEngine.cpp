#include "media/AudioScrubEngine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace aegicut::media {

namespace {
constexpr double kPi = 3.14159265358979323846;
} // namespace

struct AudioScrubEngine::PlatformState {
#ifdef _WIN32
    static constexpr size_t kSlotCount = 4;

    struct Slot {
        WAVEHDR header{};
        std::vector<int16_t> buffer;
        bool prepared{false};
    };

    HWAVEOUT handle{nullptr};
    int openedSampleRate{0};
    size_t nextSlot{0};
    std::array<Slot, kSlotCount> slots{};

    bool ensureOpen(int sampleRate) {
        const int sr = std::clamp(sampleRate, 8000, 96000);
        if (handle && openedSampleRate == sr) {
            return true;
        }
        close();

        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 1;
        fmt.nSamplesPerSec = static_cast<DWORD>(sr);
        fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = static_cast<WORD>(fmt.nChannels * (fmt.wBitsPerSample / 8));
        fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * static_cast<DWORD>(fmt.nBlockAlign);
        fmt.cbSize = 0;

        const MMRESULT rc = waveOutOpen(&handle, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL);
        if (rc != MMSYSERR_NOERROR) {
            handle = nullptr;
            openedSampleRate = 0;
            return false;
        }
        openedSampleRate = sr;
        nextSlot = 0;
        return true;
    }

    void reclaimCompleted() {
        if (!handle) {
            return;
        }
        for (auto& slot : slots) {
            if (slot.prepared && (slot.header.dwFlags & WHDR_DONE) != 0) {
                waveOutUnprepareHeader(handle, &slot.header, static_cast<UINT>(sizeof(WAVEHDR)));
                slot.prepared = false;
            }
        }
    }

    void resetPlayback() {
        if (!handle) {
            return;
        }
        waveOutReset(handle);
        for (auto& slot : slots) {
            if (slot.prepared) {
                waveOutUnprepareHeader(handle, &slot.header, static_cast<UINT>(sizeof(WAVEHDR)));
                slot.prepared = false;
            }
        }
        nextSlot = 0;
    }

    void close() {
        if (!handle) {
            return;
        }
        resetPlayback();
        waveOutClose(handle);
        handle = nullptr;
        openedSampleRate = 0;
    }

    bool submitGrain(int sampleRate, std::vector<int16_t> grain) {
        if (grain.empty() || !ensureOpen(sampleRate)) {
            return false;
        }
        reclaimCompleted();

        // Pick a free slot; if all 4 slots are still queued, flush stale audio so scrub stays responsive
        size_t chosen = kSlotCount;
        for (size_t attempt = 0; attempt < kSlotCount; ++attempt) {
            const size_t idx = (nextSlot + attempt) % kSlotCount;
            if (!slots[idx].prepared) {
                chosen = idx;
                break;
            }
        }
        if (chosen == kSlotCount) {
            resetPlayback();
            chosen = 0;
        }

        auto& slot = slots[chosen];
        slot.buffer = std::move(grain);
        std::memset(&slot.header, 0, sizeof(WAVEHDR));
        slot.header.lpData = reinterpret_cast<LPSTR>(slot.buffer.data());
        slot.header.dwBufferLength = static_cast<DWORD>(slot.buffer.size() * sizeof(int16_t));

        if (waveOutPrepareHeader(handle, &slot.header, static_cast<UINT>(sizeof(WAVEHDR))) != MMSYSERR_NOERROR) {
            slot.prepared = false;
            return false;
        }
        slot.prepared = true;

        if (waveOutWrite(handle, &slot.header, static_cast<UINT>(sizeof(WAVEHDR))) != MMSYSERR_NOERROR) {
            waveOutUnprepareHeader(handle, &slot.header, static_cast<UINT>(sizeof(WAVEHDR)));
            slot.prepared = false;
            return false;
        }

        nextSlot = (chosen + 1) % kSlotCount;
        return true;
    }

    ~PlatformState() {
        close();
    }
#else
    void resetPlayback() {}
    void close() {}
#endif
};

AudioScrubEngine::AudioScrubEngine()
    : m_platform(std::make_unique<PlatformState>()) {}

AudioScrubEngine::~AudioScrubEngine() {
    stop();
    if (m_platform) {
        m_platform->close();
    }
}

void AudioScrubEngine::setOffscreenMode(bool offscreen) noexcept {
    m_offscreenMode = offscreen;
    if (offscreen) {
        stop();
    }
}

void AudioScrubEngine::setPcmBuffer(int sampleRate, std::shared_ptr<const std::vector<int16_t>> pcm16) {
    stop();
    m_sampleRate = (sampleRate > 0) ? sampleRate : 16000;
    m_pcm16 = std::move(pcm16);
    m_hasPlayedOnce = false;
    m_lastPlayedTimeMs = -1;
}

void AudioScrubEngine::clearPcmBuffer() {
    stop();
    m_pcm16.reset();
    m_hasPlayedOnce = false;
    m_lastPlayedTimeMs = -1;
}

bool AudioScrubEngine::hasPcmBuffer() const noexcept {
    return m_pcm16 && !m_pcm16->empty() && m_sampleRate > 0;
}

bool AudioScrubEngine::hasNativeAudioOutput() const noexcept {
#ifdef _WIN32
    return !m_offscreenMode;
#else
    return false;
#endif
}

std::vector<int16_t> AudioScrubEngine::extractWindowedGrain(
    const std::vector<int16_t>& pcm16,
    int sampleRate,
    int64_t timeMs,
    int grainDurationMs
) {
    if (pcm16.empty() || sampleRate <= 0) {
        return {};
    }
    const int clampedDurMs = std::clamp(grainDurationMs, 25, 220);
    const size_t wantedSamples = static_cast<size_t>(
        std::max<int64_t>(64, (static_cast<int64_t>(sampleRate) * static_cast<int64_t>(clampedDurMs)) / 1000)
    );
    const int64_t rawStart = (std::max<int64_t>(0, timeMs) * static_cast<int64_t>(sampleRate)) / 1000;
    if (rawStart >= static_cast<int64_t>(pcm16.size())) {
        return {};
    }
    const size_t startIdx = static_cast<size_t>(rawStart);
    const size_t count = std::min(wantedSamples, pcm16.size() - startIdx);
    if (count < 16) {
        return {};
    }

    std::vector<int16_t> out(count);
    const size_t fadeIn = std::max<size_t>(1, (count * 15u) / 100u);
    const size_t fadeOut = std::max<size_t>(1, (count * 22u) / 100u);

    for (size_t i = 0; i < count; ++i) {
        double env = 1.0;
        if (i < fadeIn) {
            const double t = static_cast<double>(i) / static_cast<double>(fadeIn);
            env = 0.5 - 0.5 * std::cos(kPi * t);
        } else if (i + fadeOut >= count) {
            const double rem = static_cast<double>(count - 1 - i) / static_cast<double>(fadeOut);
            env = 0.5 - 0.5 * std::cos(kPi * std::clamp(rem, 0.0, 1.0));
        }
        const double scaled = static_cast<double>(pcm16[startIdx + i]) * env;
        out[i] = static_cast<int16_t>(std::clamp(std::lround(scaled), -32768L, 32767L));
    }
    return out;
}

std::vector<int16_t> AudioScrubEngine::extractWindowedSlice(
    const std::vector<int16_t>& pcm16,
    int sampleRate,
    int64_t startMs,
    int64_t endMs
) {
    if (pcm16.empty() || sampleRate <= 0 || endMs <= startMs) {
        return {};
    }
    const int64_t safeStartMs = std::max<int64_t>(0, startMs);
    const int64_t clampedDurMs = std::clamp<int64_t>(endMs - safeStartMs, 20, 15000);
    const int64_t rawStart = (safeStartMs * static_cast<int64_t>(sampleRate)) / 1000;
    if (rawStart >= static_cast<int64_t>(pcm16.size())) {
        return {};
    }
    const size_t startIdx = static_cast<size_t>(rawStart);
    const size_t wanted = static_cast<size_t>(
        std::max<int64_t>(64, (static_cast<int64_t>(sampleRate) * clampedDurMs) / 1000)
    );
    const size_t count = std::min(wanted, pcm16.size() - startIdx);
    if (count < 16) {
        return {};
    }

    std::vector<int16_t> out(count);
    const size_t fadeSamples = std::min<size_t>(
        count / 4u,
        static_cast<size_t>(std::max(1, (sampleRate * 10) / 1000)) // 10ms click-free fade
    );

    for (size_t i = 0; i < count; ++i) {
        double env = 1.0;
        if (fadeSamples > 0 && i < fadeSamples) {
            const double t = static_cast<double>(i) / static_cast<double>(fadeSamples);
            env = 0.5 - 0.5 * std::cos(kPi * t);
        } else if (fadeSamples > 0 && i + fadeSamples >= count) {
            const double rem = static_cast<double>(count - 1 - i) / static_cast<double>(fadeSamples);
            env = 0.5 - 0.5 * std::cos(kPi * std::clamp(rem, 0.0, 1.0));
        }
        const double scaled = static_cast<double>(pcm16[startIdx + i]) * env;
        out[i] = static_cast<int16_t>(std::clamp(std::lround(scaled), -32768L, 32767L));
    }
    return out;
}

bool AudioScrubEngine::playSliceMs(int64_t startMs, int64_t endMs) {
    if (m_offscreenMode || !hasPcmBuffer() || !hasNativeAudioOutput() || endMs <= startMs) {
        return false;
    }
    auto slice = extractWindowedSlice(*m_pcm16, m_sampleRate, startMs, endMs);
    if (slice.empty()) {
        return false;
    }
#ifdef _WIN32
    if (m_platform) {
        m_platform->resetPlayback();
        return m_platform->submitGrain(m_sampleRate, std::move(slice));
    }
    return false;
#else
    (void)slice;
    return false;
#endif
}

bool AudioScrubEngine::playGrainAtMs(int64_t timeMs, int grainDurationMs) {
    if (m_offscreenMode || !hasPcmBuffer() || !hasNativeAudioOutput()) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (m_hasPlayedOnce) {
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastPlayAt).count();
        const int64_t timeJumpMs = std::abs(timeMs - m_lastPlayedTimeMs);
        // Smooth grain cadence during fast mouse drag while keeping frame-stepping instant
        if (elapsedMs < 24 || (elapsedMs < 42 && timeJumpMs < 20)) {
            return true;
        }
    }

    auto grain = extractWindowedGrain(*m_pcm16, m_sampleRate, timeMs, grainDurationMs);
    if (grain.empty()) {
        return true;
    }

#ifdef _WIN32
    if (m_platform && m_platform->submitGrain(m_sampleRate, std::move(grain))) {
        m_lastPlayedTimeMs = timeMs;
        m_lastPlayAt = now;
        m_hasPlayedOnce = true;
        return true;
    }
    return false;
#else
    (void)grain;
    return false;
#endif
}

void AudioScrubEngine::stop() {
    if (m_platform) {
        m_platform->resetPlayback();
    }
}

} // namespace aegicut::media

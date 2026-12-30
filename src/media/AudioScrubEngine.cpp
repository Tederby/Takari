#include "media/AudioScrubEngine.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace aegicut::media {

namespace {
constexpr double kPi = 3.14159265358979323846;

#if !defined(_WIN32) && (defined(__unix__) || defined(__APPLE__))
template <typename FnPtr>
bool loadSymbol(void* lib, const char* name, FnPtr& out) noexcept {
    if (!lib) {
        out = nullptr;
        return false;
    }
    void* sym = dlsym(lib, name);
    if (!sym) {
        out = nullptr;
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
}

// Minimal ABI definitions for libpulse-simple.so.0 (runtime dlopen, zero hard link dep).
struct PaSampleSpec {
    int format;
    uint32_t rate;
    uint8_t channels;
};
constexpr int kPaStreamPlayback = 1;
constexpr int kPaSampleS16Le = 3;

// Minimal ABI definitions for libasound.so.2 (runtime dlopen fallback).
constexpr int kSndPcmStreamPlayback = 0;
constexpr int kSndPcmFormatS16Le = 2;
constexpr int kSndPcmAccessRwInterleaved = 3;
#endif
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
#elif defined(__unix__) || defined(__APPLE__)
    enum class Backend {
        None,
        PulseSimple,
        Alsa
    };

    struct QueuedJob {
        int sampleRate{16000};
        std::vector<int16_t> samples;
        uint64_t generation{0};
    };

    using PaSimpleNewFn = void* (*)(
        const char* server,
        const char* name,
        int dir,
        const char* dev,
        const char* streamName,
        const PaSampleSpec* ss,
        const void* map,
        const void* attr,
        int* error
    );
    using PaSimpleWriteFn = int (*)(void* s, const void* data, size_t bytes, int* error);
    using PaSimpleFlushFn = int (*)(void* s, int* error);
    using PaSimpleFreeFn = void (*)(void* s);

    using SndPcmOpenFn = int (*)(void** pcm, const char* name, int stream, int mode);
    using SndPcmSetParamsFn = int (*)(
        void* pcm,
        int format,
        int access,
        unsigned int channels,
        unsigned int rate,
        int softResample,
        unsigned int latency
    );
    using SndPcmWriteiFn = long (*)(void* pcm, const void* buffer, unsigned long size);
    using SndPcmRecoverFn = int (*)(void* pcm, int err, int silent);
    using SndPcmDropFn = int (*)(void* pcm);
    using SndPcmPrepareFn = int (*)(void* pcm);
    using SndPcmCloseFn = int (*)(void* pcm);

    void* pulseLib{nullptr};
    PaSimpleNewFn paNew{nullptr};
    PaSimpleWriteFn paWrite{nullptr};
    PaSimpleFlushFn paFlush{nullptr};
    PaSimpleFreeFn paFree{nullptr};
    void* paHandle{nullptr};

    void* alsaLib{nullptr};
    SndPcmOpenFn sndOpen{nullptr};
    SndPcmSetParamsFn sndSetParams{nullptr};
    SndPcmWriteiFn sndWritei{nullptr};
    SndPcmRecoverFn sndRecover{nullptr};
    SndPcmDropFn sndDrop{nullptr};
    SndPcmPrepareFn sndPrepare{nullptr};
    SndPcmCloseFn sndClose{nullptr};
    void* alsaHandle{nullptr};

    Backend backend{Backend::None};
    int openedSampleRate{0};
    bool probeAttempted{false};
    std::atomic<bool> audioAvailable{false};

    std::mutex mutex;
    std::condition_variable cv;
    std::deque<QueuedJob> queue;
    std::thread worker;
    bool stopping{false};
    uint64_t generation{0};

    void loadLibrariesOnce() {
        if (probeAttempted) {
            return;
        }
        probeAttempted = true;

#if defined(__APPLE__)
        const char* pulseSoname = "libpulse-simple.dylib";
#else
        const char* pulseSoname = "libpulse-simple.so.0";
#endif
        pulseLib = dlopen(pulseSoname, RTLD_LAZY | RTLD_LOCAL);
        if (pulseLib &&
            (!loadSymbol(pulseLib, "pa_simple_new", paNew) ||
             !loadSymbol(pulseLib, "pa_simple_write", paWrite) ||
             !loadSymbol(pulseLib, "pa_simple_flush", paFlush) ||
             !loadSymbol(pulseLib, "pa_simple_free", paFree))) {
            dlclose(pulseLib);
            pulseLib = nullptr;
            paNew = nullptr;
            paWrite = nullptr;
            paFlush = nullptr;
            paFree = nullptr;
        }

#if !defined(__APPLE__)
        alsaLib = dlopen("libasound.so.2", RTLD_LAZY | RTLD_LOCAL);
        if (alsaLib &&
            (!loadSymbol(alsaLib, "snd_pcm_open", sndOpen) ||
             !loadSymbol(alsaLib, "snd_pcm_set_params", sndSetParams) ||
             !loadSymbol(alsaLib, "snd_pcm_writei", sndWritei) ||
             !loadSymbol(alsaLib, "snd_pcm_recover", sndRecover) ||
             !loadSymbol(alsaLib, "snd_pcm_drop", sndDrop) ||
             !loadSymbol(alsaLib, "snd_pcm_prepare", sndPrepare) ||
             !loadSymbol(alsaLib, "snd_pcm_close", sndClose))) {
            dlclose(alsaLib);
            alsaLib = nullptr;
            sndOpen = nullptr;
            sndSetParams = nullptr;
            sndWritei = nullptr;
            sndRecover = nullptr;
            sndDrop = nullptr;
            sndPrepare = nullptr;
            sndClose = nullptr;
        }
#endif
        audioAvailable.store(pulseLib != nullptr || alsaLib != nullptr, std::memory_order_relaxed);
    }

    void closeDeviceLocked() {
        if (backend == Backend::PulseSimple && paHandle && paFree) {
            paFree(paHandle);
            paHandle = nullptr;
        } else if (backend == Backend::Alsa && alsaHandle && sndClose) {
            sndClose(alsaHandle);
            alsaHandle = nullptr;
        }
        backend = Backend::None;
        openedSampleRate = 0;
    }

    bool ensureOpenLocked(int sampleRate) {
        const int sr = std::clamp(sampleRate, 8000, 96000);
        if (backend != Backend::None && openedSampleRate == sr) {
            return true;
        }
        closeDeviceLocked();
        loadLibrariesOnce();

        if (pulseLib && paNew) {
            PaSampleSpec ss{};
            ss.format = kPaSampleS16Le;
            ss.rate = static_cast<uint32_t>(sr);
            ss.channels = 1;
            int err = 0;
            void* handle = paNew(
                nullptr,
                "Takari",
                kPaStreamPlayback,
                nullptr,
                "AudioScrub",
                &ss,
                nullptr,
                nullptr,
                &err
            );
            if (handle) {
                paHandle = handle;
                backend = Backend::PulseSimple;
                openedSampleRate = sr;
                audioAvailable.store(true, std::memory_order_relaxed);
                return true;
            }
        }

        if (alsaLib && sndOpen && sndSetParams) {
            void* handle = nullptr;
            if (sndOpen(&handle, "default", kSndPcmStreamPlayback, 0) >= 0 && handle) {
                const int rc = sndSetParams(
                    handle,
                    kSndPcmFormatS16Le,
                    kSndPcmAccessRwInterleaved,
                    1u,
                    static_cast<unsigned int>(sr),
                    1,
                    50000u
                );
                if (rc >= 0) {
                    alsaHandle = handle;
                    backend = Backend::Alsa;
                    openedSampleRate = sr;
                    audioAvailable.store(true, std::memory_order_relaxed);
                    return true;
                }
                if (sndClose) {
                    sndClose(handle);
                }
            }
        }

        audioAvailable.store(false, std::memory_order_relaxed);
        return false;
    }

    void workerLoop() {
        for (;;) {
            QueuedJob job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stopping || !queue.empty(); });
                if (stopping) {
                    closeDeviceLocked();
                    return;
                }
                job = std::move(queue.front());
                queue.pop_front();
                if (job.generation != generation) {
                    continue;
                }
                if (!ensureOpenLocked(job.sampleRate)) {
                    queue.clear();
                    continue;
                }
            }

            if (job.samples.empty()) {
                continue;
            }

            std::lock_guard<std::mutex> ioLock(mutex);
            if (stopping || job.generation != generation) {
                continue;
            }
            if (backend == Backend::PulseSimple && paHandle && paWrite) {
                int err = 0;
                const size_t bytes = job.samples.size() * sizeof(int16_t);
                (void)paWrite(paHandle, job.samples.data(), bytes, &err);
            } else if (backend == Backend::Alsa && alsaHandle && sndWritei) {
                size_t offset = 0;
                while (offset < job.samples.size() && !stopping && job.generation == generation) {
                    const unsigned long remaining = static_cast<unsigned long>(job.samples.size() - offset);
                    long written = sndWritei(alsaHandle, job.samples.data() + offset, remaining);
                    if (written < 0) {
                        if (sndRecover) {
                            written = static_cast<long>(sndRecover(alsaHandle, static_cast<int>(written), 1));
                        }
                        if (written < 0) {
                            break;
                        }
                    } else {
                        offset += static_cast<size_t>(written);
                    }
                }
            }
        }
    }

    void ensureWorkerStarted() {
        if (!worker.joinable()) {
            stopping = false;
            worker = std::thread([this]() { workerLoop(); });
        }
    }

    bool canAttemptOutput() {
        loadLibrariesOnce();
        return audioAvailable.load(std::memory_order_relaxed);
    }

    bool submitGrain(int sampleRate, std::vector<int16_t> grain, bool flushPending) {
        if (grain.empty() || !canAttemptOutput()) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex);
        ensureWorkerStarted();
        if (flushPending || queue.size() >= 4u) {
            ++generation;
            queue.clear();
        }
        queue.push_back(QueuedJob{sampleRate, std::move(grain), generation});
        cv.notify_one();
        return true;
    }

    void resetPlayback() {
        std::lock_guard<std::mutex> lock(mutex);
        ++generation;
        queue.clear();
        if (backend == Backend::PulseSimple && paHandle && paFlush) {
            int err = 0;
            (void)paFlush(paHandle, &err);
        } else if (backend == Backend::Alsa && alsaHandle && sndDrop) {
            (void)sndDrop(alsaHandle);
            if (sndPrepare) {
                (void)sndPrepare(alsaHandle);
            }
        }
    }

    void close() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            ++generation;
            queue.clear();
        }
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            closeDeviceLocked();
        }
        if (pulseLib) {
            dlclose(pulseLib);
            pulseLib = nullptr;
        }
        if (alsaLib) {
            dlclose(alsaLib);
            alsaLib = nullptr;
        }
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
#elif defined(__unix__) || defined(__APPLE__)
    return !m_offscreenMode && m_platform && m_platform->canAttemptOutput();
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
#elif defined(__unix__) || defined(__APPLE__)
    if (m_platform) {
        return m_platform->submitGrain(m_sampleRate, std::move(slice), true);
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
#elif defined(__unix__) || defined(__APPLE__)
    if (m_platform && m_platform->submitGrain(m_sampleRate, std::move(grain), false)) {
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

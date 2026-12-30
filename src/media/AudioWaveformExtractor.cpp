#include "media/AudioWaveformExtractor.hpp"

#include "core/AudioSyncAnalyzer.hpp"

#include <QFile>
#include <QMetaObject>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <numbers>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace aegicut::media {

namespace {

constexpr int kTargetSampleRate = 16000;
constexpr int kPeaksPerSecond = 200;
constexpr int kFftSize = 1024;
constexpr int kWindowSize = 512;
constexpr int kSpecBins = 128;
constexpr int kSpecColsPerSecond = 100; // 10ms hop
constexpr float kPreEmphasisCoeff = 0.97f;
constexpr float kSpecMinHz = 80.0f;
constexpr float kSpecMaxHz = 8000.0f;
constexpr float kSpecFloorDb = -90.0f;
constexpr double kVocalLoHz = 300.0;
constexpr double kVocalHiHz = 3500.0;
constexpr size_t kMaxIndexedVideoFrames = 2'000'000;

bool isFontAttachment(const QString& filename, const QString& mimeType) {
    const QString lowerMime = mimeType.toLower();
    if (lowerMime.contains(QStringLiteral("font")) ||
        lowerMime.contains(QStringLiteral("truetype")) ||
        lowerMime.contains(QStringLiteral("opentype")) ||
        lowerMime.contains(QStringLiteral("ttf")) ||
        lowerMime.contains(QStringLiteral("otf")) ||
        lowerMime.contains(QStringLiteral("woff"))) {
        return true;
    }
    const QString lowerName = filename.toLower();
    return lowerName.endsWith(QStringLiteral(".ttf")) ||
           lowerName.endsWith(QStringLiteral(".otf")) ||
           lowerName.endsWith(QStringLiteral(".ttc")) ||
           lowerName.endsWith(QStringLiteral(".woff")) ||
           lowerName.endsWith(QStringLiteral(".woff2"));
}

QString readMetadataTag(const AVDictionary* dict, const char* key) {
    if (!dict || !key) {
        return {};
    }
    if (const AVDictionaryEntry* entry = av_dict_get(dict, key, nullptr, 0);
        entry && entry->value) {
        return QString::fromUtf8(entry->value);
    }
    return {};
}

void radix2Fft(std::vector<std::complex<float>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1u;
        for (; j & bit; bit >>= 1u) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }

    for (size_t len = 2; len <= n; len <<= 1u) {
        const float ang = -2.0f * std::numbers::pi_v<float> / static_cast<float>(len);
        const std::complex<float> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t j = 0; j < len / 2; ++j) {
                const auto u = a[i + j];
                const auto v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

struct MelBandFilter {
    size_t binStart{0};
    std::vector<float> weights;
    size_t fallbackLo{0};
    size_t fallbackHi{0};
    float fallbackFrac{0.0f};
};

std::vector<MelBandFilter> buildMelFilterbank(
    int numBands,
    int fftSize,
    int sampleRate,
    double minHz,
    double maxHz
) {
    std::vector<MelBandFilter> filters(static_cast<size_t>(numBands));
    const size_t maxBin = static_cast<size_t>(fftSize / 2);
    const double melMin = core::hzToMel(minHz);
    const double melMax = core::hzToMel(maxHz);
    const double hzPerBin = static_cast<double>(sampleRate) / static_cast<double>(fftSize);

    for (int b = 0; b < numBands; ++b) {
        const double fLeftMel = melMin + (static_cast<double>(b) / static_cast<double>(numBands + 1)) * (melMax - melMin);
        const double fCenterMel = melMin + (static_cast<double>(b + 1) / static_cast<double>(numBands + 1)) * (melMax - melMin);
        const double fRightMel = melMin + (static_cast<double>(b + 2) / static_cast<double>(numBands + 1)) * (melMax - melMin);

        const double leftHz = core::melToHz(fLeftMel);
        const double centerHz = core::melToHz(fCenterMel);
        const double rightHz = core::melToHz(fRightMel);

        const size_t kStart = std::min(maxBin, static_cast<size_t>(std::floor(leftHz / hzPerBin)));
        const size_t kEnd = std::min(maxBin, static_cast<size_t>(std::ceil(rightHz / hzPerBin)));

        MelBandFilter filt;
        filt.binStart = kStart;
        float weightSum = 0.0f;

        if (kEnd >= kStart) {
            filt.weights.reserve(kEnd - kStart + 1);
            for (size_t k = kStart; k <= kEnd; ++k) {
                const double binHz = static_cast<double>(k) * hzPerBin;
                float w = 0.0f;
                if (binHz >= leftHz && binHz <= centerHz && centerHz > leftHz) {
                    w = static_cast<float>((binHz - leftHz) / (centerHz - leftHz));
                } else if (binHz > centerHz && binHz <= rightHz && rightHz > centerHz) {
                    w = static_cast<float>((rightHz - binHz) / (rightHz - centerHz));
                }
                filt.weights.push_back(w);
                weightSum += w;
            }
        }

        if (weightSum > 1e-6f) {
            const float invSum = 1.0f / weightSum;
            for (float& w : filt.weights) {
                w *= invSum;
            }
        } else {
            // Narrow low-frequency band fell between integer FFT bins: smooth linear interpolation fallback.
            filt.weights.clear();
            const double centerBinF = std::clamp(centerHz / hzPerBin, 0.0, static_cast<double>(maxBin));
            const size_t lo = static_cast<size_t>(std::floor(centerBinF));
            const size_t hi = std::min(maxBin, lo + 1);
            filt.fallbackLo = lo;
            filt.fallbackHi = hi;
            filt.fallbackFrac = static_cast<float>(centerBinF - static_cast<double>(lo));
        }

        filters[static_cast<size_t>(b)] = std::move(filt);
    }

    return filters;
}

void computeSpectrogram(const std::vector<float>& monoPcm, AudioAnalysisData& out) {
    if (monoPcm.size() < static_cast<size_t>(kWindowSize)) {
        return;
    }

    const size_t hop = static_cast<size_t>(kTargetSampleRate / kSpecColsPerSecond);
    const size_t numCols = (monoPcm.size() - static_cast<size_t>(kWindowSize)) / hop + 1;
    out.spectrogramBins = kSpecBins;
    out.spectrogramColumnsPerSecond = kSpecColsPerSecond;
    out.spectrogramMinHz = kSpecMinHz;
    out.spectrogramMaxHz = kSpecMaxHz;
    out.spectrogramFloorDb = kSpecFloorDb;
    out.spectrogramLogScale = true;
    out.spectrogramData.assign(numCols * static_cast<size_t>(kSpecBins), 0);
    out.vocalBandEnergy.assign(numCols, 0.0f);

    std::vector<float> hann(static_cast<size_t>(kWindowSize));
    float winSum = 0.0f;
    for (size_t i = 0; i < hann.size(); ++i) {
        const float w = 0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) /
                                                  static_cast<float>(kWindowSize - 1)));
        hann[i] = w;
        winSum += w;
    }
    const float winNorm = std::max(1.0f, winSum * 0.5f);

    const auto melFilters = buildMelFilterbank(
        kSpecBins,
        kFftSize,
        kTargetSampleRate,
        static_cast<double>(kSpecMinHz),
        static_cast<double>(kSpecMaxHz)
    );

    const size_t usableBins = static_cast<size_t>(kFftSize / 2) + 1;
    const size_t vocalK0 = std::max<size_t>(
        1,
        static_cast<size_t>(std::floor(kVocalLoHz * static_cast<double>(kFftSize) / static_cast<double>(kTargetSampleRate)))
    );
    const size_t vocalK1 = std::min<size_t>(
        usableBins,
        static_cast<size_t>(std::ceil(kVocalHiHz * static_cast<double>(kFftSize) / static_cast<double>(kTargetSampleRate)))
    );

    std::vector<std::complex<float>> buf(static_cast<size_t>(kFftSize));
    std::vector<float> mag(usableBins, 0.0f);

    for (size_t col = 0; col < numCols; ++col) {
        const size_t offset = col * hop;
        // Apply first-order pre-emphasis filter y[i] = x[i] - 0.97 * x[i-1] with 512-sample Hann window
        for (size_t i = 0; i < static_cast<size_t>(kWindowSize); ++i) {
            const size_t idx = offset + i;
            const float x = monoPcm[idx];
            const float prevX = (idx > 0) ? monoPcm[idx - 1] : 0.0f;
            const float preEmph = x - kPreEmphasisCoeff * prevX;
            buf[i] = std::complex<float>(preEmph * hann[i], 0.0f);
        }
        // Zero-pad remaining 512 samples for 1024-pt FFT frequency interpolation
        for (size_t i = static_cast<size_t>(kWindowSize); i < static_cast<size_t>(kFftSize); ++i) {
            buf[i] = std::complex<float>(0.0f, 0.0f);
        }

        radix2Fft(buf);

        for (size_t k = 0; k < usableBins; ++k) {
            mag[k] = std::abs(buf[k]);
        }

        // Compute decoupled vocal-band energy (~300Hz-3500Hz) directly from linear FFT bins
        if (vocalK1 > vocalK0) {
            float vSum = 0.0f;
            for (size_t k = vocalK0; k < vocalK1; ++k) {
                vSum += mag[k];
            }
            const float vAvg = vSum / static_cast<float>(vocalK1 - vocalK0);
            const float vDb = 20.0f * std::log10(vAvg / winNorm + 1e-6f);
            out.vocalBandEnergy[col] = std::clamp((vDb - kSpecFloorDb) / (-kSpecFloorDb), 0.0f, 1.0f);
        }

        // Map linear FFT magnitudes through 128-bin Mel triangular filterbank spanning [80 Hz, 8000 Hz]
        const size_t colBase = col * static_cast<size_t>(kSpecBins);
        for (size_t b = 0; b < static_cast<size_t>(kSpecBins); ++b) {
            const MelBandFilter& f = melFilters[b];
            float melMag = 0.0f;
            if (!f.weights.empty()) {
                for (size_t j = 0; j < f.weights.size(); ++j) {
                    melMag += mag[f.binStart + j] * f.weights[j];
                }
            } else {
                const float m0 = mag[f.fallbackLo];
                const float m1 = mag[f.fallbackHi];
                melMag = m0 + (m1 - m0) * f.fallbackFrac;
            }
            const float db = 20.0f * std::log10(melMag / winNorm + 1e-6f);
            const float norm = std::clamp((db - kSpecFloorDb) / (-kSpecFloorDb), 0.0f, 1.0f);
            out.spectrogramData[colBase + b] = static_cast<uint8_t>(std::lround(norm * 255.0f));
        }
    }
}

} // namespace

AudioWaveformExtractor::AudioWaveformExtractor(QObject* parent)
    : QObject(parent) {
    qRegisterMetaType<std::shared_ptr<aegicut::media::AudioAnalysisData>>();
    qRegisterMetaType<aegicut::media::AudioTrackInfo>();
    qRegisterMetaType<QVector<aegicut::media::AudioTrackInfo>>();
}

AudioWaveformExtractor::~AudioWaveformExtractor() {
    cancel();
}

void AudioWaveformExtractor::cancel() {
    m_cancel.store(true);
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void AudioWaveformExtractor::analyzeFile(const QString& filePath, int mpvAudioTrackId) {
    cancel();
    m_cancel.store(false);
    emit analysisStarted(filePath);

    m_worker = std::thread([this, filePath, mpvAudioTrackId]() {
        QString err;
        auto data = runExtraction(filePath, mpvAudioTrackId, m_cancel, err);
        if (m_cancel.load()) {
            return;
        }
        if (data) {
            QMetaObject::invokeMethod(
                this,
                [this, data = std::move(data)]() {
                    emit analysisFinished(data);
                },
                Qt::QueuedConnection
            );
        } else {
            QMetaObject::invokeMethod(
                this,
                [this, err]() {
                    emit analysisFailed(err);
                },
                Qt::QueuedConnection
            );
        }
    });
}

std::shared_ptr<AudioAnalysisData> AudioWaveformExtractor::runExtraction(
    const QString& filePath,
    int requestedMpvAudioTrackId,
    const std::atomic<bool>& cancelFlag,
    QString& errorOut
) {
    AVFormatContext* fmtCtx = nullptr;
    const QByteArray utf8Path = filePath.toUtf8();
    if (avformat_open_input(&fmtCtx, utf8Path.constData(), nullptr, nullptr) < 0) {
        errorOut = QStringLiteral("FFmpeg failed to open media: %1").arg(filePath);
        return nullptr;
    }

    struct AvFormatDeleter {
        void operator()(AVFormatContext* p) const noexcept {
            if (p) {
                avformat_close_input(&p);
            }
        }
    };
    std::unique_ptr<AVFormatContext, AvFormatDeleter> fmtGuard(fmtCtx);

    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        errorOut = QStringLiteral("FFmpeg failed to inspect stream info.");
        return nullptr;
    }

    auto result = std::make_shared<AudioAnalysisData>();
    result->sampleRate = kTargetSampleRate;
    result->peaksPerSecond = kPeaksPerSecond;
    if (fmtCtx->duration > 0) {
        result->durationMs = (fmtCtx->duration * 1000) / AV_TIME_BASE;
    }

    // Enumerate all audio tracks and MKV embedded font attachments
    int audioOrdinal = 0;
    for (unsigned int i = 0; i < fmtCtx->nb_streams; ++i) {
        const AVStream* st = fmtCtx->streams[i];
        if (!st || !st->codecpar) {
            continue;
        }
        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            ++audioOrdinal;
            AudioTrackInfo info;
            info.ffStreamIndex = static_cast<int>(i);
            info.mpvTrackId = audioOrdinal;
            info.language = readMetadataTag(st->metadata, "language");
            info.title = readMetadataTag(st->metadata, "title");
            if (const char* cname = avcodec_get_name(st->codecpar->codec_id)) {
                info.codecName = QString::fromUtf8(cname);
            }
            info.channels = st->codecpar->ch_layout.nb_channels;
            info.sampleRate = st->codecpar->sample_rate;
            info.isDefault = (st->disposition & AV_DISPOSITION_DEFAULT) != 0;
            result->audioTracks.push_back(std::move(info));
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_ATTACHMENT) {
            const QString filename = readMetadataTag(st->metadata, "filename");
            const QString mimeType = readMetadataTag(st->metadata, "mimetype");
            if (isFontAttachment(filename, mimeType)) {
                EmbeddedFontInfo font;
                font.filename = filename;
                font.mimeType = mimeType;
                font.sizeBytes = static_cast<int64_t>(st->codecpar->extradata_size);
                constexpr int kMaxEmbeddedFontBytes = 16 * 1024 * 1024;
                if (st->codecpar->extradata && st->codecpar->extradata_size > 0 &&
                    st->codecpar->extradata_size <= kMaxEmbeddedFontBytes) {
                    const char* raw = reinterpret_cast<const char*>(st->codecpar->extradata);
                    font.fontData.assign(raw, raw + st->codecpar->extradata_size);
                }
                result->embeddedFonts.push_back(std::move(font));
            }
        }
    }

    int audioIdx = -1;
    if (requestedMpvAudioTrackId > 0) {
        for (const auto& track : result->audioTracks) {
            if (track.mpvTrackId == requestedMpvAudioTrackId) {
                audioIdx = track.ffStreamIndex;
                result->activeAudioTrackId = track.mpvTrackId;
                break;
            }
        }
    }
    if (audioIdx < 0) {
        audioIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        for (const auto& track : result->audioTracks) {
            if (track.ffStreamIndex == audioIdx) {
                result->activeAudioTrackId = track.mpvTrackId;
                break;
            }
        }
    }

    int videoIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (videoIdx >= 0 && fmtCtx->streams[videoIdx] &&
        (fmtCtx->streams[videoIdx]->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
        videoIdx = -1;
    }

    AVCodecContext* audioDecCtx = nullptr;
    SwrContext* swrCtx = nullptr;

    if (audioIdx >= 0) {
        const AVStream* aStream = fmtCtx->streams[audioIdx];
        const AVCodec* decoder = avcodec_find_decoder(aStream->codecpar->codec_id);
        if (decoder) {
            audioDecCtx = avcodec_alloc_context3(decoder);
            if (audioDecCtx &&
                avcodec_parameters_to_context(audioDecCtx, aStream->codecpar) >= 0 &&
                avcodec_open2(audioDecCtx, decoder, nullptr) >= 0) {
                AVChannelLayout outLayout{};
                av_channel_layout_default(&outLayout, 1);
                AVChannelLayout inLayout{};
                if (audioDecCtx->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
                    av_channel_layout_default(&inLayout, std::max(1, audioDecCtx->ch_layout.nb_channels));
                } else {
                    av_channel_layout_copy(&inLayout, &audioDecCtx->ch_layout);
                }
                if (swr_alloc_set_opts2(
                        &swrCtx,
                        &outLayout,
                        AV_SAMPLE_FMT_FLT,
                        kTargetSampleRate,
                        &inLayout,
                        audioDecCtx->sample_fmt,
                        audioDecCtx->sample_rate,
                        0,
                        nullptr
                    ) >= 0) {
                    if (swr_init(swrCtx) < 0) {
                        swr_free(&swrCtx);
                    }
                }
                av_channel_layout_uninit(&inLayout);
                av_channel_layout_uninit(&outLayout);
            }
        }
    }

    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    std::vector<float> monoPcm;
    if (result->durationMs > 0) {
        const size_t estSamples = static_cast<size_t>((result->durationMs * kTargetSampleRate) / 1000);
        // Cap PCM buffer at ~20 minutes of 16kHz float (~76 MB) to stay memory-bounded
        monoPcm.reserve(std::min<size_t>(estSamples, static_cast<size_t>(16000) * 60 * 20));
    }

    const size_t maxPcmSamples = static_cast<size_t>(16000) * 60 * 30; // 30 min cap for spectrogram PCM

    while (!cancelFlag.load() && av_read_frame(fmtCtx, pkt) >= 0) {
        if (pkt->stream_index == videoIdx) {
            const int64_t ts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : pkt->dts;
            if (ts != AV_NOPTS_VALUE) {
                const AVRational tb = fmtCtx->streams[videoIdx]->time_base;
                const int64_t ms = static_cast<int64_t>(
                    std::llround(static_cast<double>(ts) * av_q2d(tb) * 1000.0)
                );
                if (ms >= 0) {
                    if (result->frameTimesMs.size() < kMaxIndexedVideoFrames) {
                        result->frameTimesMs.push_back(ms);
                    }
                    if ((pkt->flags & AV_PKT_FLAG_KEY) != 0) {
                        result->keyframeTimesMs.push_back(ms);
                    }
                }
            }
        } else if (pkt->stream_index == audioIdx && audioDecCtx && swrCtx && monoPcm.size() < maxPcmSamples) {
            if (avcodec_send_packet(audioDecCtx, pkt) >= 0) {
                while (avcodec_receive_frame(audioDecCtx, frame) == 0) {
                    const int outSamples = swr_get_out_samples(swrCtx, frame->nb_samples);
                    if (outSamples > 0) {
                        std::vector<float> chunk(static_cast<size_t>(outSamples));
                        uint8_t* outPlanes[1] = {reinterpret_cast<uint8_t*>(chunk.data())};
                        const int converted = swr_convert(
                            swrCtx,
                            outPlanes,
                            outSamples,
                            const_cast<const uint8_t**>(frame->extended_data),
                            frame->nb_samples
                        );
                        if (converted > 0) {
                            const size_t toAppend = std::min<size_t>(
                                static_cast<size_t>(converted),
                                maxPcmSamples - monoPcm.size()
                            );
                            monoPcm.insert(monoPcm.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(toAppend));
                        }
                    }
                    av_frame_unref(frame);
                }
            }
        }
        av_packet_unref(pkt);
    }

    // Flush audio decoder and resampler at EOF
    if (!cancelFlag.load() && audioDecCtx && swrCtx && monoPcm.size() < maxPcmSamples) {
        if (avcodec_send_packet(audioDecCtx, nullptr) >= 0) {
            while (avcodec_receive_frame(audioDecCtx, frame) == 0 && monoPcm.size() < maxPcmSamples) {
                const int outSamples = swr_get_out_samples(swrCtx, frame->nb_samples);
                if (outSamples > 0) {
                    std::vector<float> chunk(static_cast<size_t>(outSamples));
                    uint8_t* outPlanes[1] = {reinterpret_cast<uint8_t*>(chunk.data())};
                    const int converted = swr_convert(
                        swrCtx,
                        outPlanes,
                        outSamples,
                        const_cast<const uint8_t**>(frame->extended_data),
                        frame->nb_samples
                    );
                    if (converted > 0) {
                        const size_t toAppend = std::min<size_t>(
                            static_cast<size_t>(converted),
                            maxPcmSamples - monoPcm.size()
                        );
                        monoPcm.insert(monoPcm.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(toAppend));
                    }
                }
                av_frame_unref(frame);
            }
        }
        const int delayed = swr_get_out_samples(swrCtx, 0);
        if (delayed > 0 && monoPcm.size() < maxPcmSamples) {
            std::vector<float> chunk(static_cast<size_t>(delayed));
            uint8_t* outPlanes[1] = {reinterpret_cast<uint8_t*>(chunk.data())};
            const int converted = swr_convert(swrCtx, outPlanes, delayed, nullptr, 0);
            if (converted > 0) {
                const size_t toAppend = std::min<size_t>(
                    static_cast<size_t>(converted),
                    maxPcmSamples - monoPcm.size()
                );
                monoPcm.insert(monoPcm.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(toAppend));
            }
        }
    }

    av_frame_free(&frame);
    av_packet_free(&pkt);
    if (swrCtx) {
        swr_free(&swrCtx);
    }
    if (audioDecCtx) {
        avcodec_free_context(&audioDecCtx);
    }

    if (cancelFlag.load()) {
        return nullptr;
    }

    std::sort(result->frameTimesMs.begin(), result->frameTimesMs.end());
    result->frameTimesMs.erase(
        std::unique(result->frameTimesMs.begin(), result->frameTimesMs.end()),
        result->frameTimesMs.end()
    );

    std::sort(result->keyframeTimesMs.begin(), result->keyframeTimesMs.end());
    result->keyframeTimesMs.erase(
        std::unique(result->keyframeTimesMs.begin(), result->keyframeTimesMs.end()),
        result->keyframeTimesMs.end()
    );

    if (!monoPcm.empty()) {
        const int64_t audioDurMs = static_cast<int64_t>((monoPcm.size() * 1000u) / static_cast<size_t>(kTargetSampleRate));
        result->durationMs = std::max(result->durationMs, audioDurMs);

        const size_t samplesPerBucket = static_cast<size_t>(kTargetSampleRate / kPeaksPerSecond);
        const size_t bucketCount = (monoPcm.size() + samplesPerBucket - 1) / samplesPerBucket;
        result->peakMin.resize(bucketCount, 0.0f);
        result->peakMax.resize(bucketCount, 0.0f);

        for (size_t b = 0; b < bucketCount; ++b) {
            const size_t start = b * samplesPerBucket;
            const size_t end = std::min(monoPcm.size(), start + samplesPerBucket);
            float mn = 0.0f;
            float mx = 0.0f;
            for (size_t i = start; i < end; ++i) {
                const float sample = std::clamp(monoPcm[i], -1.0f, 1.0f);
                mn = std::min(mn, sample);
                mx = std::max(mx, sample);
            }
            result->peakMin[b] = mn;
            result->peakMax[b] = mx;
        }

        // Retain compact 16kHz mono int16 PCM for instant click-free audio scrubbing
        auto pcm16 = std::make_shared<std::vector<int16_t>>(monoPcm.size());
        for (size_t i = 0; i < monoPcm.size(); ++i) {
            const float sample = std::clamp(monoPcm[i], -1.0f, 1.0f);
            (*pcm16)[i] = static_cast<int16_t>(std::lround(sample * 32767.0f));
        }
        result->scrubPcm16 = std::move(pcm16);

        computeSpectrogram(monoPcm, *result);
    }

    return result;
}

std::vector<int64_t> AudioWaveformExtractor::detectSceneChanges(
    const QString& filePath,
    double threshold,
    const std::atomic<bool>* cancelFlag,
    QString* errorOut
) {
    std::vector<int64_t> cuts;
    if (filePath.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Empty media path for scene detection.");
        }
        return cuts;
    }

    const double clampedThreshold = std::clamp(threshold, 0.05, 0.99);
    AVFormatContext* fmtCtx = nullptr;
    const QByteArray utf8Path = filePath.toUtf8();
    if (avformat_open_input(&fmtCtx, utf8Path.constData(), nullptr, nullptr) < 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("FFmpeg failed to open media: %1").arg(filePath);
        }
        return cuts;
    }
    struct AvFormatDeleter {
        void operator()(AVFormatContext* p) const noexcept {
            if (p) avformat_close_input(&p);
        }
    };
    std::unique_ptr<AVFormatContext, AvFormatDeleter> fmtGuard(fmtCtx);

    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("FFmpeg failed to inspect stream info for scene detection.");
        }
        return cuts;
    }

    const int videoIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (videoIdx < 0 || !fmtCtx->streams[videoIdx] ||
        (fmtCtx->streams[videoIdx]->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("No video stream available for scene detection.");
        }
        return cuts;
    }

    const AVStream* vStream = fmtCtx->streams[videoIdx];
    const AVCodec* decoder = avcodec_find_decoder(vStream->codecpar->codec_id);
    if (!decoder) {
        if (errorOut) {
            *errorOut = QStringLiteral("No video decoder found for scene detection.");
        }
        return cuts;
    }

    AVCodecContext* decCtx = avcodec_alloc_context3(decoder);
    if (!decCtx ||
        avcodec_parameters_to_context(decCtx, vStream->codecpar) < 0 ||
        avcodec_open2(decCtx, decoder, nullptr) < 0) {
        if (decCtx) avcodec_free_context(&decCtx);
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to open video decoder for scene detection.");
        }
        return cuts;
    }

    constexpr int kThumbW = 64;
    constexpr int kThumbH = 36;
    constexpr size_t kPixels = static_cast<size_t>(kThumbW) * static_cast<size_t>(kThumbH);
    constexpr size_t kHistBins = 64;
    constexpr int64_t kMinCutSpacingMs = 100;

    SwsContext* swsCtx = nullptr;
    AVPacket* pkt = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    std::vector<uint8_t> curGray(kPixels, 0);
    std::vector<uint8_t> prevGray(kPixels, 0);
    std::array<uint32_t, kHistBins> curHist{};
    std::array<uint32_t, kHistBins> prevHist{};
    bool hasPrev = false;
    int64_t lastCutMs = -kMinCutSpacingMs;
    const AVRational tb = vStream->time_base;

    auto processFrame = [&](const AVFrame* decoded) {
        if (!decoded || decoded->width <= 0 || decoded->height <= 0) {
            return;
        }
        if (!swsCtx) {
            swsCtx = sws_getContext(
                decoded->width,
                decoded->height,
                static_cast<AVPixelFormat>(decoded->format),
                kThumbW,
                kThumbH,
                AV_PIX_FMT_GRAY8,
                SWS_FAST_BILINEAR,
                nullptr,
                nullptr,
                nullptr
            );
            if (!swsCtx) {
                return;
            }
        }
        uint8_t* dstData[4] = {curGray.data(), nullptr, nullptr, nullptr};
        int dstLinesize[4] = {kThumbW, 0, 0, 0};
        sws_scale(
            swsCtx,
            decoded->data,
            decoded->linesize,
            0,
            decoded->height,
            dstData,
            dstLinesize
        );

        curHist.fill(0);
        for (size_t i = 0; i < kPixels; ++i) {
            curHist[curGray[i] >> 2u] += 1u;
        }

        if (hasPrev) {
            uint64_t sad = 0;
            for (size_t i = 0; i < kPixels; ++i) {
                sad += static_cast<uint64_t>(std::abs(static_cast<int>(curGray[i]) - static_cast<int>(prevGray[i])));
            }
            const double sadScore = static_cast<double>(sad) / (static_cast<double>(kPixels) * 255.0);

            uint64_t histDiff = 0;
            for (size_t b = 0; b < kHistBins; ++b) {
                histDiff += static_cast<uint64_t>(std::abs(static_cast<int64_t>(curHist[b]) - static_cast<int64_t>(prevHist[b])));
            }
            const double histScore = static_cast<double>(histDiff) / (2.0 * static_cast<double>(kPixels));
            const double metric = std::max(sadScore, histScore);

            if (metric >= clampedThreshold) {
                const int64_t pts = (decoded->best_effort_timestamp != AV_NOPTS_VALUE)
                                        ? decoded->best_effort_timestamp
                                        : decoded->pts;
                if (pts != AV_NOPTS_VALUE) {
                    const int64_t ms = static_cast<int64_t>(
                        std::llround(static_cast<double>(pts) * av_q2d(tb) * 1000.0)
                    );
                    if (ms >= 0 && ms - lastCutMs >= kMinCutSpacingMs) {
                        cuts.push_back(ms);
                        lastCutMs = ms;
                    }
                }
            }
        }

        prevGray.swap(curGray);
        prevHist = curHist;
        hasPrev = true;
    };

    while (!(cancelFlag && cancelFlag->load()) && av_read_frame(fmtCtx, pkt) >= 0) {
        if (pkt->stream_index == videoIdx) {
            if (avcodec_send_packet(decCtx, pkt) >= 0) {
                while (avcodec_receive_frame(decCtx, frame) == 0) {
                    processFrame(frame);
                    av_frame_unref(frame);
                }
            }
        }
        av_packet_unref(pkt);
    }

    if (!(cancelFlag && cancelFlag->load()) && avcodec_send_packet(decCtx, nullptr) >= 0) {
        while (avcodec_receive_frame(decCtx, frame) == 0) {
            processFrame(frame);
            av_frame_unref(frame);
        }
    }

    if (swsCtx) {
        sws_freeContext(swsCtx);
    }
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&decCtx);

    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    return cuts;
}

bool AudioWaveformExtractor::exportWavRange(
    const AudioAnalysisData& audio,
    int64_t startMs,
    int64_t endMs,
    const QString& outPath,
    QString* errorOut
) {
    if (!audio.scrubPcm16 || audio.scrubPcm16->empty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("No decoded PCM audio available for export.");
        }
        return false;
    }
    if (outPath.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Output WAV path is empty.");
        }
        return false;
    }
    if (endMs <= startMs) {
        if (errorOut) {
            *errorOut = QStringLiteral("Invalid export range: endMs must be greater than startMs.");
        }
        return false;
    }

    const int sampleRate = (audio.sampleRate > 0) ? audio.sampleRate : kTargetSampleRate;
    const auto& pcm = *audio.scrubPcm16;
    const int64_t clampedStartMs = std::max<int64_t>(0, startMs);
    const size_t startSample = std::min(
        pcm.size(),
        static_cast<size_t>((clampedStartMs * static_cast<int64_t>(sampleRate)) / 1000)
    );
    const size_t endSample = std::min(
        pcm.size(),
        static_cast<size_t>((endMs * static_cast<int64_t>(sampleRate)) / 1000)
    );
    if (endSample <= startSample) {
        if (errorOut) {
            *errorOut = QStringLiteral("Selected range contains zero audio samples.");
        }
        return false;
    }

    const size_t sampleCount = endSample - startSample;
    const uint32_t dataBytes = static_cast<uint32_t>(sampleCount * sizeof(int16_t));
    const uint32_t riffChunkSize = 36u + dataBytes;
    const uint32_t fmtChunkSize = 16u;
    const uint16_t audioFormat = 1u; // PCM
    const uint16_t numChannels = 1u; // Mono
    const uint32_t sr = static_cast<uint32_t>(sampleRate);
    const uint32_t byteRate = sr * static_cast<uint32_t>(numChannels) * static_cast<uint32_t>(sizeof(int16_t));
    const uint16_t blockAlign = static_cast<uint16_t>(numChannels * sizeof(int16_t));
    const uint16_t bitsPerSample = 16u;

    auto writeU16LE = [](QFile& f, uint16_t v) {
        const char buf[2] = {
            static_cast<char>(v & 0xFFu),
            static_cast<char>((v >> 8u) & 0xFFu)
        };
        return f.write(buf, 2) == 2;
    };
    auto writeU32LE = [](QFile& f, uint32_t v) {
        const char buf[4] = {
            static_cast<char>(v & 0xFFu),
            static_cast<char>((v >> 8u) & 0xFFu),
            static_cast<char>((v >> 16u) & 0xFFu),
            static_cast<char>((v >> 24u) & 0xFFu)
        };
        return f.write(buf, 4) == 4;
    };

    QFile file(outPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to open WAV output file: %1").arg(outPath);
        }
        return false;
    }

    const bool headerOk =
        file.write("RIFF", 4) == 4 &&
        writeU32LE(file, riffChunkSize) &&
        file.write("WAVE", 4) == 4 &&
        file.write("fmt ", 4) == 4 &&
        writeU32LE(file, fmtChunkSize) &&
        writeU16LE(file, audioFormat) &&
        writeU16LE(file, numChannels) &&
        writeU32LE(file, sr) &&
        writeU32LE(file, byteRate) &&
        writeU16LE(file, blockAlign) &&
        writeU16LE(file, bitsPerSample) &&
        file.write("data", 4) == 4 &&
        writeU32LE(file, dataBytes);

    if (!headerOk) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to write WAV header.");
        }
        return false;
    }

    const char* rawBytes = reinterpret_cast<const char*>(pcm.data() + startSample);
    const qint64 bytesWritten = file.write(rawBytes, static_cast<qint64>(dataBytes));
    file.close();
    if (bytesWritten != static_cast<qint64>(dataBytes)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to write complete PCM payload to WAV file.");
        }
        return false;
    }
    return true;
}

} // namespace aegicut::media

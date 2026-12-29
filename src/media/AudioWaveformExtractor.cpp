#include "media/AudioWaveformExtractor.hpp"

#include <QMetaObject>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace aegicut::media {

namespace {

constexpr int kTargetSampleRate = 16000;
constexpr int kPeaksPerSecond = 200;
constexpr int kFftSize = 512;
constexpr int kSpecBins = 64;
constexpr int kSpecColsPerSecond = 50;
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

void computeSpectrogram(const std::vector<float>& monoPcm, AudioAnalysisData& out) {
    if (monoPcm.size() < static_cast<size_t>(kFftSize)) {
        return;
    }

    const size_t hop = static_cast<size_t>(kTargetSampleRate / kSpecColsPerSecond);
    const size_t numCols = (monoPcm.size() - static_cast<size_t>(kFftSize)) / hop + 1;
    out.spectrogramBins = kSpecBins;
    out.spectrogramColumnsPerSecond = kSpecColsPerSecond;
    out.spectrogramData.assign(numCols * static_cast<size_t>(kSpecBins), 0);

    std::vector<float> hann(static_cast<size_t>(kFftSize));
    for (size_t i = 0; i < hann.size(); ++i) {
        hann[i] = 0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) /
                                          static_cast<float>(kFftSize - 1)));
    }

    std::vector<std::complex<float>> buf(static_cast<size_t>(kFftSize));
    const size_t usableBins = static_cast<size_t>(kFftSize / 2);

    for (size_t col = 0; col < numCols; ++col) {
        const size_t offset = col * hop;
        for (size_t i = 0; i < static_cast<size_t>(kFftSize); ++i) {
            buf[i] = std::complex<float>(monoPcm[offset + i] * hann[i], 0.0f);
        }
        radix2Fft(buf);

        for (size_t b = 0; b < static_cast<size_t>(kSpecBins); ++b) {
            const size_t binStart = (b * usableBins) / static_cast<size_t>(kSpecBins);
            const size_t binEnd = std::max(binStart + 1, ((b + 1) * usableBins) / static_cast<size_t>(kSpecBins));
            float magSum = 0.0f;
            for (size_t k = binStart; k < binEnd && k < usableBins; ++k) {
                magSum += std::abs(buf[k]);
            }
            const float avgMag = magSum / static_cast<float>(binEnd - binStart);
            // Convert magnitude to dB range [-60 dB .. 0 dB] -> [0..255]
            const float db = 20.0f * std::log10(avgMag / (static_cast<float>(kFftSize) / 4.0f) + 1e-6f);
            const float norm = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
            out.spectrogramData[col * static_cast<size_t>(kSpecBins) + b] =
                static_cast<uint8_t>(std::lround(norm * 255.0f));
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

} // namespace aegicut::media

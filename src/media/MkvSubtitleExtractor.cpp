#include "media/MkvSubtitleExtractor.hpp"

#include "core/AssTime.hpp"

#include <QByteArray>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
}

namespace aegicut::media {

namespace {

QString ffmpegErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

QString readDictTag(const AVDictionary* dict, const char* key) {
    if (!dict || !key) {
        return {};
    }
    if (const AVDictionaryEntry* entry = av_dict_get(dict, key, nullptr, 0);
        entry && entry->value) {
        return QString::fromUtf8(entry->value);
    }
    return {};
}

bool isTextSubtitleCodec(AVCodecID id) noexcept {
    switch (id) {
        case AV_CODEC_ID_ASS:
        case AV_CODEC_ID_SSA:
        case AV_CODEC_ID_SUBRIP:
        case AV_CODEC_ID_SRT:
        case AV_CODEC_ID_TEXT:
        case AV_CODEC_ID_WEBVTT:
        case AV_CODEC_ID_MOV_TEXT:
            return true;
        default:
            return false;
    }
}

std::string stripTrailingCrLf(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) {
        s.pop_back();
    }
    return s;
}

std::string escapePlainTextToAss(const std::string& raw) {
    std::string out;
    out.reserve(raw.size() + 8);
    for (size_t i = 0; i < raw.size(); ++i) {
        const char ch = raw[i];
        if (ch == '\r') {
            if (i + 1 < raw.size() && raw[i + 1] == '\n') {
                ++i;
            }
            out += "\\N";
        } else if (ch == '\n') {
            out += "\\N";
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

struct ExtractedDialogueRow {
    int64_t readOrder{0};
    int64_t sequence{0};
    std::string assLine;
};

// Converts FFmpeg's decoded AVSubtitleRect::ass event ("ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text")
// into a standard ASS "Dialogue: Layer,Start,End,Style,Name,MarginL,MarginR,MarginV,Effect,Text" line.
std::optional<ExtractedDialogueRow> formatDecodedAssRect(
    const char* rawAss,
    int64_t startMs,
    int64_t endMs,
    int64_t sequence
) {
    if (!rawAss || rawAss[0] == '\0') {
        return std::nullopt;
    }
    std::string line = stripTrailingCrLf(std::string(rawAss));
    if (line.empty()) {
        return std::nullopt;
    }

    // Already formatted as a full Dialogue/Comment line (legacy or custom decoder output)
    if (line.rfind("Dialogue:", 0) == 0 || line.rfind("Comment:", 0) == 0) {
        return ExtractedDialogueRow{sequence, sequence, std::move(line)};
    }

    const size_t firstComma = line.find(',');
    if (firstComma == std::string::npos) {
        return std::nullopt;
    }
    const size_t secondComma = line.find(',', firstComma + 1);
    if (secondComma == std::string::npos) {
        return std::nullopt;
    }

    const std::string readOrderStr = line.substr(0, firstComma);
    char* parseEnd = nullptr;
    const long long parsedOrder = std::strtoll(readOrderStr.c_str(), &parseEnd, 10);
    const int64_t readOrder = (parseEnd != readOrderStr.c_str())
                                  ? static_cast<int64_t>(parsedOrder)
                                  : sequence;

    std::string layerStr = line.substr(firstComma + 1, secondComma - firstComma - 1);
    if (layerStr.empty()) {
        layerStr = "0";
    }
    const std::string rest = line.substr(secondComma + 1);

    const int64_t clampedStart = std::max<int64_t>(0, startMs);
    const int64_t clampedEnd = std::max<int64_t>(clampedStart + 10, endMs);

    std::string dialogue = "Dialogue: ";
    dialogue += layerStr;
    dialogue += ',';
    dialogue += core::AssTime(clampedStart).toString();
    dialogue += ',';
    dialogue += core::AssTime(clampedEnd).toString();
    dialogue += ',';
    dialogue += rest;

    return ExtractedDialogueRow{readOrder, sequence, std::move(dialogue)};
}

std::string buildAssHeaderBase(const AVCodecContext* decCtx) {
    std::string header;
    if (decCtx && decCtx->subtitle_header && decCtx->subtitle_header_size > 0) {
        header.assign(
            reinterpret_cast<const char*>(decCtx->subtitle_header),
            static_cast<size_t>(decCtx->subtitle_header_size)
        );
    }

    if (header.empty()) {
        header =
            "[Script Info]\n"
            "; Extracted by Takari\n"
            "ScriptType: v4.00+\n"
            "PlayResX: 1920\n"
            "PlayResY: 1080\n"
            "WrapStyle: 0\n"
            "ScaledBorderAndShadow: yes\n\n"
            "[V4+ Styles]\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
            "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
            "Alignment, MarginL, MarginR, MarginV, Encoding\n"
            "Style: Default,Arial,54,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2,1,2,20,20,20,1\n\n"
            "[Events]\n"
            "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
        return header;
    }

    if (header.back() != '\n') {
        header.push_back('\n');
    }

    const bool hasEvents = (header.find("[Events]") != std::string::npos) ||
                           (header.find("[events]") != std::string::npos);
    if (!hasEvents) {
        header += "\n[Events]\n"
                  "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
    } else {
        size_t evPos = header.find("[Events]");
        if (evPos == std::string::npos) {
            evPos = header.find("[events]");
        }
        const size_t searchFrom = (evPos != std::string::npos) ? evPos : 0;
        if (header.find("Format:", searchFrom) == std::string::npos) {
            header += "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
        }
    }
    return header;
}

} // namespace

QVector<EmbeddedSubtitleTrackInfo> probeEmbeddedSubtitles(
    const QString& mediaPath,
    QString* errorOut
) {
    QVector<EmbeddedSubtitleTrackInfo> tracks;
    if (mediaPath.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Media path is empty.");
        return tracks;
    }

    AVFormatContext* fmtCtx = nullptr;
    const QByteArray encodedPath = mediaPath.toUtf8();
    int ret = avformat_open_input(&fmtCtx, encodedPath.constData(), nullptr, nullptr);
    if (ret < 0 || !fmtCtx) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to open media container: %1").arg(ffmpegErrorString(ret));
        }
        return tracks;
    }

    ret = avformat_find_stream_info(fmtCtx, nullptr);
    if (ret < 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to read stream metadata: %1").arg(ffmpegErrorString(ret));
        }
        avformat_close_input(&fmtCtx);
        return tracks;
    }

    int subOrder = 0;
    for (unsigned int i = 0; i < fmtCtx->nb_streams; ++i) {
        const AVStream* stream = fmtCtx->streams[i];
        if (!stream || !stream->codecpar || stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) {
            continue;
        }
        ++subOrder;
        EmbeddedSubtitleTrackInfo info;
        info.ffStreamIndex = static_cast<int>(i);
        info.subtitleOrder = subOrder;
        const char* cname = avcodec_get_name(stream->codecpar->codec_id);
        info.codecName = cname ? QString::fromUtf8(cname) : QStringLiteral("unknown");
        info.language = readDictTag(stream->metadata, "language");
        info.title = readDictTag(stream->metadata, "title");
        info.isTextBased = isTextSubtitleCodec(stream->codecpar->codec_id);
        info.isDefault = (stream->disposition & AV_DISPOSITION_DEFAULT) != 0;
        tracks.push_back(std::move(info));
    }

    avformat_close_input(&fmtCtx);
    return tracks;
}

std::optional<core::AssDocument> extractSubtitleTrackToAss(
    const QString& mediaPath,
    int ffStreamIndex,
    QString* errorOut
) {
    if (mediaPath.isEmpty() || ffStreamIndex < 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid media path or subtitle stream index.");
        return std::nullopt;
    }

    AVFormatContext* fmtCtx = nullptr;
    const QByteArray encodedPath = mediaPath.toUtf8();
    int ret = avformat_open_input(&fmtCtx, encodedPath.constData(), nullptr, nullptr);
    if (ret < 0 || !fmtCtx) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not open container: %1").arg(ffmpegErrorString(ret));
        }
        return std::nullopt;
    }

    ret = avformat_find_stream_info(fmtCtx, nullptr);
    if (ret < 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("Could not inspect container streams: %1").arg(ffmpegErrorString(ret));
        }
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    const unsigned int streamIdxU = static_cast<unsigned int>(ffStreamIndex);
    if (streamIdxU >= fmtCtx->nb_streams) {
        if (errorOut) *errorOut = QStringLiteral("Subtitle stream index out of range.");
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    AVStream* stream = fmtCtx->streams[streamIdxU];
    if (!stream || !stream->codecpar || stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) {
        if (errorOut) *errorOut = QStringLiteral("Selected stream is not a subtitle track.");
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    if (!isTextSubtitleCodec(stream->codecpar->codec_id)) {
        if (errorOut) {
            const char* cname = avcodec_get_name(stream->codecpar->codec_id);
            *errorOut = QStringLiteral("Subtitle codec '%1' is bitmap/image-based (PGS/VobSub/DVB) and cannot be extracted as editable ASS text.")
                            .arg(cname ? QString::fromUtf8(cname) : QStringLiteral("unknown"));
        }
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) {
        if (errorOut) *errorOut = QStringLiteral("No FFmpeg decoder available for this subtitle codec.");
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    AVCodecContext* decCtx = avcodec_alloc_context3(codec);
    if (!decCtx) {
        if (errorOut) *errorOut = QStringLiteral("Failed to allocate subtitle decoder context.");
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    ret = avcodec_parameters_to_context(decCtx, stream->codecpar);
    if (ret < 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to copy subtitle stream parameters: %1").arg(ffmpegErrorString(ret));
        }
        avcodec_free_context(&decCtx);
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    // Explicitly set pkt_timebase so decoders that compute timing internally work accurately
    decCtx->pkt_timebase = stream->time_base;

    ret = avcodec_open2(decCtx, codec, nullptr);
    if (ret < 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to open subtitle decoder: %1").arg(ffmpegErrorString(ret));
        }
        avcodec_free_context(&decCtx);
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    // Discard non-target streams to make MKV demuxing super fast
    for (unsigned int i = 0; i < fmtCtx->nb_streams; ++i) {
        if (i != streamIdxU && fmtCtx->streams[i]) {
            fmtCtx->streams[i]->discard = AVDISCARD_ALL;
        }
    }

    std::string assScript = buildAssHeaderBase(decCtx);
    std::vector<ExtractedDialogueRow> rows;

    AVPacket* pkt = av_packet_alloc();
    if (!pkt) {
        if (errorOut) *errorOut = QStringLiteral("Failed to allocate AVPacket.");
        avcodec_free_context(&decCtx);
        avformat_close_input(&fmtCtx);
        return std::nullopt;
    }

    const AVRational msBase{1, 1000};
    const AVRational avTimeBase{1, AV_TIME_BASE};
    int64_t seqCounter = 0;

    while (av_read_frame(fmtCtx, pkt) >= 0) {
        if (pkt->stream_index != ffStreamIndex) {
            av_packet_unref(pkt);
            continue;
        }

        AVSubtitle sub{};
        int gotSub = 0;
        const int decRet = avcodec_decode_subtitle2(decCtx, &sub, &gotSub, pkt);
        if (decRet >= 0 && gotSub != 0) {
            int64_t baseMs = 0;
            if (pkt->pts != AV_NOPTS_VALUE) {
                baseMs = av_rescale_q(pkt->pts, stream->time_base, msBase);
            } else if (sub.pts != AV_NOPTS_VALUE) {
                baseMs = av_rescale_q(sub.pts, avTimeBase, msBase);
            }

            const int64_t startMs = std::max<int64_t>(0, baseMs + static_cast<int64_t>(sub.start_display_time));
            int64_t endMs = startMs + 2000;
            if (sub.end_display_time > sub.start_display_time && sub.end_display_time < 36'000'000U) {
                endMs = baseMs + static_cast<int64_t>(sub.end_display_time);
            } else if (pkt->duration > 0) {
                endMs = startMs + av_rescale_q(pkt->duration, stream->time_base, msBase);
            }
            if (endMs <= startMs) {
                endMs = startMs + 100;
            }

            for (unsigned int r = 0; r < sub.num_rects; ++r) {
                const AVSubtitleRect* rect = sub.rects[r];
                if (!rect) {
                    continue;
                }
                if (rect->type == SUBTITLE_ASS && rect->ass) {
                    if (auto row = formatDecodedAssRect(rect->ass, startMs, endMs, seqCounter++)) {
                        rows.push_back(std::move(*row));
                    }
                } else if (rect->type == SUBTITLE_TEXT && rect->text) {
                    std::string line = "Dialogue: 0,";
                    line += core::AssTime(startMs).toString();
                    line += ',';
                    line += core::AssTime(endMs).toString();
                    line += ",Default,,0,0,0,,";
                    line += escapePlainTextToAss(std::string(rect->text));
                    rows.push_back(ExtractedDialogueRow{seqCounter, seqCounter, std::move(line)});
                    ++seqCounter;
                }
            }
            avsubtitle_free(&sub);
        }
        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);
    avcodec_free_context(&decCtx);
    avformat_close_input(&fmtCtx);

    // Restore original script order via MKV ReadOrder while preserving packet order on ties
    std::stable_sort(rows.begin(), rows.end(), [](const ExtractedDialogueRow& a, const ExtractedDialogueRow& b) {
        if (a.readOrder != b.readOrder) {
            return a.readOrder < b.readOrder;
        }
        return a.sequence < b.sequence;
    });

    for (const auto& row : rows) {
        assScript += row.assLine;
        assScript.push_back('\n');
    }

    core::AssDocument doc = core::AssDocument::parse(assScript);
    return doc;
}

} // namespace aegicut::media

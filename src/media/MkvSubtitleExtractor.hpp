#pragma once

#include "core/AssDocument.hpp"

#include <QString>
#include <QVector>

#include <optional>

namespace aegicut::media {

struct EmbeddedSubtitleTrackInfo {
    int ffStreamIndex{-1};
    int subtitleOrder{0}; // 1-based subtitle track index
    QString codecName;
    QString language;
    QString title;
    bool isTextBased{false};
    bool isDefault{false};
};

// Probes an MKV/MP4/container media file for embedded subtitle streams via FFmpeg libavformat.
[[nodiscard]] QVector<EmbeddedSubtitleTrackInfo> probeEmbeddedSubtitles(
    const QString& mediaPath,
    QString* errorOut = nullptr
);

// Extracts a text-based embedded subtitle stream (ASS, SSA, SubRip/SRT, WebVTT, mov_text)
// directly into a lossless core::AssDocument preserving original styles and PlayRes when present.
[[nodiscard]] std::optional<core::AssDocument> extractSubtitleTrackToAss(
    const QString& mediaPath,
    int ffStreamIndex,
    QString* errorOut = nullptr
);

} // namespace aegicut::media

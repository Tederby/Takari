#pragma once

#include "core/AssDocument.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace aegicut::core {

// SubRip (.srt) import & export
[[nodiscard]] AssDocument importFromSrt(std::string_view srtContent);
[[nodiscard]] std::string exportToSrt(const AssDocument& doc);

// WebVTT (.vtt) import & export
[[nodiscard]] AssDocument importFromVtt(std::string_view vttContent);
[[nodiscard]] std::string exportToVtt(const AssDocument& doc);

// YouTube SubViewer (.sbv) import & export
[[nodiscard]] AssDocument importFromSbv(std::string_view sbvContent);
[[nodiscard]] std::string exportToSbv(const AssDocument& doc);

// MicroDVD (.sub) frame-based import
[[nodiscard]] AssDocument importFromMicroDvdSub(std::string_view subContent, double defaultFps = 23.976);

// Standard & Enhanced LRC (.lrc) karaoke lyrics import & export
[[nodiscard]] AssDocument importFromLrc(std::string_view lrcContent);
[[nodiscard]] std::string exportToLrc(const AssDocument& doc, bool enhancedKaraoke = true);

// W3C TTML / DFXP (.ttml / .dfxp) import & export
[[nodiscard]] AssDocument importFromTtml(std::string_view ttmlContent);
[[nodiscard]] std::string exportToTtml(const AssDocument& doc);

// YouTube Stylish Subtitles (.ytt / .srv3 XML) export
// Preserves per-style colors, opacity, bold/italic/underline, outline/shadow, alignment, and karaoke timing.
[[nodiscard]] std::string exportToYouTubeYtt(const AssDocument& doc);

// Plain Text (.txt) lyrics / script import & export (1 non-empty line = 1 timed clip)
[[nodiscard]] AssDocument importFromPlainText(
    std::string_view txtContent,
    int64_t clipDurationMs = 3000,
    int64_t gapMs = 0
);
[[nodiscard]] std::string exportToPlainText(const AssDocument& doc, bool includeTimestamps = false);

// Unified multi-format subtitle importer dispatching by lowercase extension (without leading dot)
[[nodiscard]] AssDocument importSubtitleByExtension(
    std::string_view content,
    std::string_view extensionLower,
    double defaultFps = 23.976
);

// UTF-8 Windows-safe file helper for writing exported text formats
[[nodiscard]] bool writeUtf8TextFile(
    const std::string& path,
    std::string_view content,
    std::string* errorOut = nullptr
);

[[nodiscard]] std::optional<std::string> readUtf8TextFile(
    const std::string& path,
    std::string* errorOut = nullptr
);

} // namespace aegicut::core

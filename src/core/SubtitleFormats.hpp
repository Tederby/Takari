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

// WebVTT (.vtt) export
[[nodiscard]] std::string exportToVtt(const AssDocument& doc);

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

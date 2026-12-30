#pragma once

#include "core/AssDocument.hpp"
#include "core/AssStyle.hpp"

#include <QImage>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

struct ass_library;
struct ass_renderer;

namespace aegicut::media {

struct LibassExtents {
    double width{0.0};
    double height{0.0};
    double descent{0.0};
    double extLead{0.0};
};

// Thread-safe, mutex-guarded libass glyph shaping & bounding-box metrics provider.
// Delivers pixel-identical text extents matching libmpv/libass (including CJK, italics,
// kerning, scaleX/Y, spacing, and MKV embedded fonts registered via ass_add_font).
// Lives strictly in aegicut_media so aegicut_automation remains zero-Qt and zero-libass.
class LibassTextMetrics {
public:
    LibassTextMetrics();
    ~LibassTextMetrics();

    LibassTextMetrics(const LibassTextMetrics&) = delete;
    LibassTextMetrics& operator=(const LibassTextMetrics&) = delete;

    [[nodiscard]] bool isAvailable() const noexcept;

    void addEmbeddedFont(std::string_view fileName, const char* data, size_t sizeBytes);
    void clearEmbeddedFonts();
    void clearCache();

    // Measures pixel-accurate ASS text extents for (style, text).
    // Returns std::nullopt if libass is unavailable or produced no glyphs (allowing caller fallback).
    [[nodiscard]] std::optional<LibassExtents> measure(
        const core::AssStyle& style,
        std::string_view text
    );

    // Renders all active ASS subtitle events at `timeMs` onto a transparent ARGB32_Premultiplied image.
    [[nodiscard]] QImage renderSubtitleFrameRgba(
        const core::AssDocument& doc,
        int64_t timeMs,
        int width,
        int height
    );

    // Exports a transparent-background PNG snapshot of the subtitle frame at `timeMs`.
    [[nodiscard]] bool exportSubtitlePng(
        const core::AssDocument& doc,
        int64_t timeMs,
        int width,
        int height,
        const QString& outPath,
        QString* errorOut = nullptr
    );

private:
    struct RenderBounds {
        bool valid{false};
        int minX{0};
        int maxX{0};
        int minY{0};
        int maxY{0};
    };

    [[nodiscard]] RenderBounds renderSingleLineBounds(
        const core::AssStyle& style,
        std::string_view assTextBody
    );

    mutable std::mutex m_mutex;
    ass_library* m_library{nullptr};
    ass_renderer* m_renderer{nullptr};
    std::unordered_map<std::string, LibassExtents> m_cache;
};

} // namespace aegicut::media

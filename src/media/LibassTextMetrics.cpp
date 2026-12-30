#include "media/LibassTextMetrics.hpp"

#include "core/LocaleSafeText.hpp"

#include <ass/ass.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <vector>

namespace aegicut::media {

namespace {

void silentLibassMessageCb(int /*level*/, const char* /*fmt*/, va_list /*args*/, void* /*data*/) {}

std::string sanitizeFontName(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (const char c : raw) {
        if (c == ',' || c == '\r' || c == '\n') {
            out.push_back(' ');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? std::string("Arial") : out;
}

// Neutralize characters that would open ASS override blocks or trigger line breaks in our probe line
std::string escapeProbeText(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r' || c == '\n') {
            out.push_back(' ');
        } else if (c == '{') {
            out.push_back('(');
        } else if (c == '}') {
            out.push_back(')');
        } else if (c == '\\' && i + 1 < text.size() &&
                   (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h')) {
            out.push_back('\\');
            out += "\xE2\x80\x8B"; // Zero-width space prevents ASS \N/\n/\h interpretation
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string buildStyleKey(const core::AssStyle& style, std::string_view text) {
    std::string key;
    key.reserve(style.fontName.size() + text.size() + 60);
    key.append(style.fontName);
    key.push_back('|');
    key.append(std::to_string(static_cast<int>(std::lround(style.fontSize * 10.0))));
    key.push_back('|');
    key.push_back(style.bold ? '1' : '0');
    key.push_back(style.italic ? '1' : '0');
    key.push_back(style.underline ? '1' : '0');
    key.push_back(style.strikeOut ? '1' : '0');
    key.push_back('|');
    key.append(std::to_string(static_cast<int>(std::lround(style.scaleX * 10.0))));
    key.push_back('|');
    key.append(std::to_string(static_cast<int>(std::lround(style.scaleY * 10.0))));
    key.push_back('|');
    key.append(std::to_string(static_cast<int>(std::lround(style.spacing * 10.0))));
    key.push_back('|');
    key.append(std::to_string(style.encoding));
    key.push_back('|');
    key.append(text);
    return key;
}

} // namespace

LibassTextMetrics::LibassTextMetrics() {
    m_library = ass_library_init();
    if (!m_library) {
        return;
    }
    ass_set_message_cb(m_library, &silentLibassMessageCb, nullptr);
    ass_set_extract_fonts(m_library, 1);

    m_renderer = ass_renderer_init(m_library);
    if (!m_renderer) {
        ass_library_done(m_library);
        m_library = nullptr;
        return;
    }

    ass_set_frame_size(m_renderer, 4096, 1024);
    ass_set_storage_size(m_renderer, 4096, 1024);
    ass_set_fonts(m_renderer, nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
}

LibassTextMetrics::~LibassTextMetrics() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_renderer) {
        ass_renderer_done(m_renderer);
        m_renderer = nullptr;
    }
    if (m_library) {
        ass_library_done(m_library);
        m_library = nullptr;
    }
}

bool LibassTextMetrics::isAvailable() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_library != nullptr && m_renderer != nullptr;
}

void LibassTextMetrics::addEmbeddedFont(std::string_view fileName, const char* data, size_t sizeBytes) {
    if (fileName.empty() || !data || sizeBytes == 0 || sizeBytes > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_library) {
        return;
    }
    std::string mutableName(fileName);
    std::vector<char> mutableData(data, data + sizeBytes);
    ass_add_font(m_library, mutableName.data(), mutableData.data(), static_cast<int>(mutableData.size()));
    if (m_renderer) {
        ass_set_fonts(m_renderer, nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
    }
    m_cache.clear();
}

void LibassTextMetrics::clearEmbeddedFonts() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_library) {
        ass_clear_fonts(m_library);
    }
    if (m_renderer) {
        ass_set_fonts(m_renderer, nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
    }
    m_cache.clear();
}

void LibassTextMetrics::clearCache() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cache.clear();
}

LibassTextMetrics::RenderBounds LibassTextMetrics::renderSingleLineBounds(
    const core::AssStyle& style,
    std::string_view assTextBody
) {
    RenderBounds bounds;
    if (!m_library || !m_renderer) {
        return bounds;
    }

    const double fs = std::clamp(std::isfinite(style.fontSize) && style.fontSize > 0.0 ? style.fontSize : 48.0, 4.0, 600.0);
    const double sx = std::clamp(std::isfinite(style.scaleX) && style.scaleX > 0.0 ? style.scaleX : 100.0, 1.0, 1000.0);
    const double sy = std::clamp(std::isfinite(style.scaleY) && style.scaleY > 0.0 ? style.scaleY : 100.0, 1.0, 1000.0);
    const double sp = std::isfinite(style.spacing) ? style.spacing : 0.0;
    const std::string fontName = sanitizeFontName(style.fontName);

    std::string script;
    script.reserve(512 + fontName.size() + assTextBody.size());
    script += "[Script Info]\n"
              "ScriptType: v4.00+\n"
              "PlayResX: 4096\n"
              "PlayResY: 1024\n"
              "WrapStyle: 2\n"
              "ScaledBorderAndShadow: yes\n\n"
              "[V4+ Styles]\n"
              "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
              "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
              "Alignment, MarginL, MarginR, MarginV, Encoding\n"
              "Style: Measure,";
    script += fontName;
    script += ",";
    script += core::formatDoubleInvariant(fs, 2);
    script += ",&H00FFFFFF,&H000000FF,&H00000000,&H00000000,";
    script += (style.bold ? "-1" : "0");
    script += ",";
    script += (style.italic ? "-1" : "0");
    script += ",";
    script += (style.underline ? "-1" : "0");
    script += ",";
    script += (style.strikeOut ? "-1" : "0");
    script += ",";
    script += core::formatDoubleInvariant(sx, 2);
    script += ",";
    script += core::formatDoubleInvariant(sy, 2);
    script += ",";
    script += core::formatDoubleInvariant(sp, 2);
    script += ",0,1,0,0,7,0,0,0,";
    script += core::formatInt64Invariant(style.encoding);
    script += "\n\n[Events]\n"
              "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
              "Dialogue: 0,0:00:00.00,0:00:05.00,Measure,,0,0,0,,{\\an7\\pos(100,100)}";
    script += assTextBody;
    script += "\n";

    ASS_Track* track = ass_read_memory(m_library, script.data(), script.size(), nullptr);
    if (!track) {
        return bounds;
    }

    int detectChange = 0;
    ASS_Image* img = ass_render_frame(m_renderer, track, 1000, &detectChange);

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();
    bool anyBitmap = false;

    for (ASS_Image* cur = img; cur != nullptr; cur = cur->next) {
        if (cur->w <= 0 || cur->h <= 0) {
            continue;
        }
        anyBitmap = true;
        minX = std::min(minX, cur->dst_x);
        minY = std::min(minY, cur->dst_y);
        maxX = std::max(maxX, cur->dst_x + cur->w);
        maxY = std::max(maxY, cur->dst_y + cur->h);
    }

    ass_free_track(track);

    if (anyBitmap && maxX >= minX && maxY >= minY) {
        bounds.valid = true;
        bounds.minX = minX;
        bounds.maxX = maxX;
        bounds.minY = minY;
        bounds.maxY = maxY;
    }
    return bounds;
}

std::optional<LibassExtents> LibassTextMetrics::measure(
    const core::AssStyle& style,
    std::string_view text
) {
    const std::string key = buildStyleKey(style, text);
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_library || !m_renderer) {
        return std::nullopt;
    }
    if (const auto it = m_cache.find(key); it != m_cache.end()) {
        return it->second;
    }

    const double fs = std::clamp(std::isfinite(style.fontSize) && style.fontSize > 0.0 ? style.fontSize : 48.0, 4.0, 600.0);
    const double sy = std::clamp(std::isfinite(style.scaleY) && style.scaleY > 0.0 ? style.scaleY / 100.0 : 1.0, 0.01, 10.0);

    if (text.empty()) {
        LibassExtents emptyExt{0.0, fs * sy, fs * 0.22 * sy, 0.0};
        m_cache.emplace(key, emptyExt);
        return emptyExt;
    }

    // Sandwich text between vertical bar sentinels ("|" + text + "|") vs baseline "||"
    // so leading/trailing whitespace advance and kerning are measured pixel-identically to libass.
    const RenderBounds basePair = renderSingleLineBounds(style, "||");
    if (!basePair.valid) {
        return std::nullopt;
    }

    const std::string wrapped = "|" + escapeProbeText(text) + "|";
    const RenderBounds measured = renderSingleLineBounds(style, wrapped);
    if (!measured.valid) {
        return std::nullopt;
    }

    const double baseW = static_cast<double>(basePair.maxX - basePair.minX);
    const double wrappedW = static_cast<double>(measured.maxX - measured.minX);
    const double advanceW = std::max(0.0, wrappedW - baseW);
    const double renderedH = static_cast<double>(measured.maxY - measured.minY);
    const double height = std::max(fs * sy, renderedH);

    LibassExtents ext;
    ext.width = advanceW;
    ext.height = height;
    ext.descent = height * 0.22;
    ext.extLead = std::max(0.0, height - fs * sy) * 0.25;

    if (m_cache.size() > 8192) {
        m_cache.clear();
    }
    m_cache.emplace(key, ext);
    return ext;
}

QImage LibassTextMetrics::renderSubtitleFrameRgba(
    const core::AssDocument& doc,
    int64_t timeMs,
    int width,
    int height
) {
    if (width <= 0 || height <= 0) {
        return {};
    }

    QImage img(width, height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_library || !m_renderer) {
        return img;
    }

    std::string assContent = doc.serialize();
    if (assContent.empty()) {
        return img;
    }

    ASS_Track* track = ass_read_memory(m_library, assContent.data(), assContent.size(), nullptr);
    if (!track) {
        return img;
    }

    ass_set_frame_size(m_renderer, width, height);
    ass_set_storage_size(m_renderer, width, height);

    int detectChange = 0;
    const long long renderTimeMs = static_cast<long long>(std::max<int64_t>(0, timeMs));
    ASS_Image* layers = ass_render_frame(m_renderer, track, renderTimeMs, &detectChange);

    for (ASS_Image* cur = layers; cur != nullptr; cur = cur->next) {
        if (!cur->bitmap || cur->w <= 0 || cur->h <= 0) {
            continue;
        }
        const uint32_t srcR = (cur->color >> 24u) & 0xFFu;
        const uint32_t srcG = (cur->color >> 16u) & 0xFFu;
        const uint32_t srcB = (cur->color >> 8u) & 0xFFu;
        const uint32_t baseA = 255u - (cur->color & 0xFFu);
        if (baseA == 0u) {
            continue;
        }

        const int x0 = std::max(0, cur->dst_x);
        const int y0 = std::max(0, cur->dst_y);
        const int x1 = std::min(width, cur->dst_x + cur->w);
        const int y1 = std::min(height, cur->dst_y + cur->h);

        for (int y = y0; y < y1; ++y) {
            const int sy = y - cur->dst_y;
            const unsigned char* srcRow = cur->bitmap + static_cast<ptrdiff_t>(sy) * static_cast<ptrdiff_t>(cur->stride);
            QRgb* dstRow = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = x0; x < x1; ++x) {
                const int sx = x - cur->dst_x;
                const uint32_t cov = srcRow[sx];
                if (cov == 0u) {
                    continue;
                }
                const uint32_t sa = (baseA * cov + 127u) / 255u;
                if (sa == 0u) {
                    continue;
                }
                const uint32_t invSa = 255u - sa;
                const uint32_t srp = (srcR * sa + 127u) / 255u;
                const uint32_t sgp = (srcG * sa + 127u) / 255u;
                const uint32_t sbp = (srcB * sa + 127u) / 255u;

                const QRgb dst = dstRow[x];
                const uint32_t da = static_cast<uint32_t>(qAlpha(dst));
                const uint32_t drp = static_cast<uint32_t>(qRed(dst));
                const uint32_t dgp = static_cast<uint32_t>(qGreen(dst));
                const uint32_t dbp = static_cast<uint32_t>(qBlue(dst));

                const uint32_t outA = std::min<uint32_t>(255u, sa + (da * invSa + 127u) / 255u);
                const uint32_t outR = std::min<uint32_t>(255u, srp + (drp * invSa + 127u) / 255u);
                const uint32_t outG = std::min<uint32_t>(255u, sgp + (dgp * invSa + 127u) / 255u);
                const uint32_t outB = std::min<uint32_t>(255u, sbp + (dbp * invSa + 127u) / 255u);

                dstRow[x] = qRgba(
                    static_cast<int>(outR),
                    static_cast<int>(outG),
                    static_cast<int>(outB),
                    static_cast<int>(outA)
                );
            }
        }
    }

    ass_free_track(track);

    // Restore measurement renderer dimensions so subsequent measure() calls stay pixel-consistent.
    ass_set_frame_size(m_renderer, 4096, 1024);
    ass_set_storage_size(m_renderer, 4096, 1024);
    return img;
}

bool LibassTextMetrics::exportSubtitlePng(
    const core::AssDocument& doc,
    int64_t timeMs,
    int width,
    int height,
    const QString& outPath,
    QString* errorOut
) {
    if (outPath.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Output PNG path is empty.");
        }
        return false;
    }
    const QImage frame = renderSubtitleFrameRgba(doc, timeMs, width, height);
    if (frame.isNull()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to render subtitle frame (invalid dimensions).");
        }
        return false;
    }
    if (!frame.save(outPath, "PNG")) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to save PNG file: %1").arg(outPath);
        }
        return false;
    }
    return true;
}

} // namespace aegicut::media

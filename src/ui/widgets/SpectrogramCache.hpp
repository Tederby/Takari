#pragma once

#include "media/AudioWaveformExtractor.hpp"

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QRectF>
#include <QRgb>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aegicut::ui {

// Shared pre-rendered QImage tile cache for FFT Spectrogram rendering.
// Eliminates per-frame QPainter::fillRect storms in both TimelineCanvasWidget and PrecisionAudioZoomWidget
// by rasterizing spectrogram columns once on setAudioAnalysis() and blitting visible slices via drawImage().
class SpectrogramCache {
public:
    static constexpr int kMaxTileCols = 8192;

    void clear() {
        m_tiles.clear();
        m_totalCols = 0;
        m_bins = 0;
        m_colsPerSec = 50.0;
        m_sourcePtr = nullptr;
        m_highlightVocalBand = false;
    }

    [[nodiscard]] bool isValid() const noexcept {
        return !m_tiles.empty() && m_totalCols > 0 && m_bins > 0;
    }

    [[nodiscard]] int totalColumns() const noexcept { return m_totalCols; }
    [[nodiscard]] int binCount() const noexcept { return m_bins; }
    [[nodiscard]] double columnsPerSecond() const noexcept { return m_colsPerSec; }

    void rebuild(const media::AudioAnalysisData* data, bool highlightVocalBand = false) {
        if (data == m_sourcePtr && highlightVocalBand == m_highlightVocalBand && isValid()) {
            return;
        }
        clear();
        if (!data || data->spectrogramData.empty() || data->spectrogramBins <= 0) {
            return;
        }

        const size_t bins = static_cast<size_t>(data->spectrogramBins);
        const size_t numCols = data->spectrogramData.size() / bins;
        if (numCols == 0) {
            return;
        }

        m_sourcePtr = data;
        m_highlightVocalBand = highlightVocalBand;
        m_bins = data->spectrogramBins;
        m_totalCols = static_cast<int>(numCols);
        m_colsPerSec = static_cast<double>(std::max(1, data->spectrogramColumnsPerSecond));

        const auto& normalLut = normalColorLut();
        const auto& vocalLut = vocalColorLut();

        const size_t vocalB0 = std::max<size_t>(1, (bins * 4u) / 100u);
        const size_t vocalB1 = std::min(bins, std::max(vocalB0 + 1, (bins * 44u) / 100u));

        const size_t tileCount = (numCols + static_cast<size_t>(kMaxTileCols) - 1u) / static_cast<size_t>(kMaxTileCols);
        m_tiles.reserve(tileCount);

        for (size_t tileStart = 0; tileStart < numCols; tileStart += static_cast<size_t>(kMaxTileCols)) {
            const size_t tileCols = std::min<size_t>(static_cast<size_t>(kMaxTileCols), numCols - tileStart);
            QImage img(static_cast<int>(tileCols), m_bins, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);

            for (size_t b = 0; b < bins; ++b) {
                const int row = m_bins - 1 - static_cast<int>(b);
                auto* scan = reinterpret_cast<QRgb*>(img.scanLine(row));
                const bool isVocal = highlightVocalBand && (b >= vocalB0 && b < vocalB1);
                const auto& lut = isVocal ? vocalLut : normalLut;
                for (size_t localC = 0; localC < tileCols; ++localC) {
                    const size_t globalC = tileStart + localC;
                    const uint8_t mag = data->spectrogramData[globalC * bins + b];
                    scan[localC] = lut[mag];
                }
            }
            m_tiles.push_back(std::move(img));
        }
    }

    void draw(
        QPainter& painter,
        const QRectF& targetRect,
        double viewStartSec,
        double viewEndSec,
        double opacity = 1.0
    ) const {
        if (!isValid() || targetRect.width() <= 0.0 || targetRect.height() <= 0.0 || viewEndSec <= viewStartSec) {
            return;
        }

        const double viewSpanSec = viewEndSec - viewStartSec;
        const double colStartF = viewStartSec * m_colsPerSec;
        const double colEndF = viewEndSec * m_colsPerSec;
        const double clampedStartF = std::clamp(colStartF, 0.0, static_cast<double>(m_totalCols));
        const double clampedEndF = std::clamp(colEndF, 0.0, static_cast<double>(m_totalCols));
        if (clampedEndF <= clampedStartF) {
            return;
        }

        const size_t firstTile = static_cast<size_t>(clampedStartF) / static_cast<size_t>(kMaxTileCols);
        const size_t lastTile = std::min(
            m_tiles.size() - 1u,
            static_cast<size_t>(std::max(0.0, std::ceil(clampedEndF) - 1.0)) / static_cast<size_t>(kMaxTileCols)
        );

        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        if (opacity < 0.999) {
            painter.setOpacity(painter.opacity() * std::clamp(opacity, 0.0, 1.0));
        }

        for (size_t t = firstTile; t <= lastTile; ++t) {
            const double tileCol0 = static_cast<double>(t * static_cast<size_t>(kMaxTileCols));
            const double tileCol1 = tileCol0 + static_cast<double>(m_tiles[t].width());
            const double segCol0 = std::max(clampedStartF, tileCol0);
            const double segCol1 = std::min(clampedEndF, tileCol1);
            if (segCol1 <= segCol0) {
                continue;
            }

            const double segSec0 = segCol0 / m_colsPerSec;
            const double segSec1 = segCol1 / m_colsPerSec;
            const double dstX0 = targetRect.left() + ((segSec0 - viewStartSec) / viewSpanSec) * targetRect.width();
            const double dstX1 = targetRect.left() + ((segSec1 - viewStartSec) / viewSpanSec) * targetRect.width();
            if (dstX1 <= dstX0) {
                continue;
            }

            const QRectF srcRect(segCol0 - tileCol0, 0.0, segCol1 - segCol0, static_cast<double>(m_bins));
            const QRectF dstRect(dstX0, targetRect.top(), dstX1 - dstX0, targetRect.height());
            painter.drawImage(dstRect, m_tiles[t], srcRect);
        }

        painter.restore();
    }

private:
    static QRgb buildHeatRgb(uint8_t mag, bool vocal) noexcept {
        if (mag < 18) {
            return qRgba(0, 0, 0, 0);
        }
        const double t = static_cast<double>(mag) / 255.0;
        int r = 0;
        int g = 0;
        int b = 0;
        if (vocal) {
            if (t < 0.35) {
                const double u = t / 0.35;
                r = static_cast<int>(std::lround(20.0 + u * 80.0));
                g = static_cast<int>(std::lround(24.0 + u * 50.0));
                b = static_cast<int>(std::lround(55.0 + u * 95.0));
            } else if (t < 0.72) {
                const double u = (t - 0.35) / 0.37;
                r = static_cast<int>(std::lround(100.0 + u * 145.0));
                g = static_cast<int>(std::lround(74.0 + u * 92.0));
                b = static_cast<int>(std::lround(150.0 - u * 115.0));
            } else {
                const double u = (t - 0.72) / 0.28;
                r = 255;
                g = static_cast<int>(std::lround(166.0 + u * 82.0));
                b = static_cast<int>(std::lround(35.0 + u * 155.0));
            }
        } else {
            if (t < 0.33) {
                const double u = t / 0.33;
                r = static_cast<int>(std::lround(16.0 + u * 30.0));
                g = static_cast<int>(std::lround(24.0 + u * 72.0));
                b = static_cast<int>(std::lround(56.0 + u * 118.0));
            } else if (t < 0.68) {
                const double u = (t - 0.33) / 0.35;
                r = static_cast<int>(std::lround(46.0 + u * 184.0));
                g = static_cast<int>(std::lround(96.0 + u * 76.0));
                b = static_cast<int>(std::lround(174.0 - u * 134.0));
            } else {
                const double u = (t - 0.68) / 0.32;
                r = static_cast<int>(std::lround(230.0 + u * 25.0));
                g = static_cast<int>(std::lround(172.0 + u * 72.0));
                b = static_cast<int>(std::lround(40.0 + u * 140.0));
            }
        }
        return qPremultiply(qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255), 245));
    }

    static const std::array<QRgb, 256>& normalColorLut() noexcept {
        static const std::array<QRgb, 256> lut = []() {
            std::array<QRgb, 256> arr{};
            for (int i = 0; i < 256; ++i) {
                arr[static_cast<size_t>(i)] = buildHeatRgb(static_cast<uint8_t>(i), false);
            }
            return arr;
        }();
        return lut;
    }

    static const std::array<QRgb, 256>& vocalColorLut() noexcept {
        static const std::array<QRgb, 256> lut = []() {
            std::array<QRgb, 256> arr{};
            for (int i = 0; i < 256; ++i) {
                arr[static_cast<size_t>(i)] = buildHeatRgb(static_cast<uint8_t>(i), true);
            }
            return arr;
        }();
        return lut;
    }

    std::vector<QImage> m_tiles;
    int m_totalCols{0};
    int m_bins{0};
    double m_colsPerSec{50.0};
    const media::AudioAnalysisData* m_sourcePtr{nullptr};
    bool m_highlightVocalBand{false};
};

} // namespace aegicut::ui

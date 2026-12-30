#pragma once

#include "media/AudioWaveformExtractor.hpp"

#include <QColor>
#include <QImage>
#include <QList>
#include <QPainter>
#include <QRectF>
#include <QRgb>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aegicut::ui {

enum class SpectrogramColormap {
    AegisubBlue = 0,
    Inferno = 1,
    Magma = 2,
    Grayscale = 3
};

// Shared pre-rendered QImage tile cache for FFT Spectrogram rendering.
// Uses QImage::Format_Indexed8 so changing colormap, gain (dB), or noise floor (dB)
// only swaps the 256-entry color table on each tile (zero FFT cost, zero pixel re-rasterization).
class SpectrogramCache {
public:
    static constexpr int kMaxTileCols = 8192;

    void clear() {
        m_tiles.clear();
        m_totalCols = 0;
        m_bins = 0;
        m_colsPerSec = 100.0;
        m_minHz = 80.0f;
        m_maxHz = 8000.0f;
        m_sourceFloorDb = -90.0f;
        m_logScale = true;
        m_sourcePtr = nullptr;
    }

    [[nodiscard]] bool isValid() const noexcept {
        return !m_tiles.empty() && m_totalCols > 0 && m_bins > 0;
    }

    [[nodiscard]] int totalColumns() const noexcept { return m_totalCols; }
    [[nodiscard]] int binCount() const noexcept { return m_bins; }
    [[nodiscard]] double columnsPerSecond() const noexcept { return m_colsPerSec; }
    [[nodiscard]] float minHz() const noexcept { return m_minHz; }
    [[nodiscard]] float maxHz() const noexcept { return m_maxHz; }
    [[nodiscard]] bool isLogScale() const noexcept { return m_logScale; }

    [[nodiscard]] SpectrogramColormap colormap() const noexcept { return m_colormap; }
    [[nodiscard]] double gainDb() const noexcept { return m_gainDb; }
    [[nodiscard]] double floorDb() const noexcept { return m_floorDb; }

    void setColormap(SpectrogramColormap map) {
        if (m_colormap == map) {
            return;
        }
        m_colormap = map;
        applyColorTable();
    }

    void setGainDb(double gainDb) {
        const double clamped = std::clamp(std::isfinite(gainDb) ? gainDb : 0.0, -24.0, 36.0);
        if (std::abs(m_gainDb - clamped) < 1e-4) {
            return;
        }
        m_gainDb = clamped;
        applyColorTable();
    }

    void setFloorDb(double floorDb) {
        const double clamped = std::clamp(std::isfinite(floorDb) ? floorDb : -90.0, -90.0, -12.0);
        if (std::abs(m_floorDb - clamped) < 1e-4) {
            return;
        }
        m_floorDb = clamped;
        applyColorTable();
    }

    // `highlightVocalBand` is retained as a no-op parameter for API compatibility;
    // the artificial dual-LUT color seam has been replaced by a single continuous colormap.
    void rebuild(const media::AudioAnalysisData* data, bool /*highlightVocalBand*/ = false) {
        if (data == m_sourcePtr && isValid()) {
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
        m_bins = data->spectrogramBins;
        m_totalCols = static_cast<int>(numCols);
        m_colsPerSec = static_cast<double>(std::max(1, data->spectrogramColumnsPerSecond));
        m_minHz = (data->spectrogramMinHz > 0.0f) ? data->spectrogramMinHz : 80.0f;
        m_maxHz = (data->spectrogramMaxHz > m_minHz) ? data->spectrogramMaxHz : 8000.0f;
        m_sourceFloorDb = (data->spectrogramFloorDb < -1.0f) ? data->spectrogramFloorDb : -90.0f;
        m_logScale = data->spectrogramLogScale;

        const QList<QRgb> lut = buildColorTable(m_colormap, m_gainDb, m_floorDb, static_cast<double>(m_sourceFloorDb));

        const size_t tileCount = (numCols + static_cast<size_t>(kMaxTileCols) - 1u) / static_cast<size_t>(kMaxTileCols);
        m_tiles.reserve(tileCount);

        for (size_t tileStart = 0; tileStart < numCols; tileStart += static_cast<size_t>(kMaxTileCols)) {
            const size_t tileCols = std::min<size_t>(static_cast<size_t>(kMaxTileCols), numCols - tileStart);
            QImage img(static_cast<int>(tileCols), m_bins, QImage::Format_Indexed8);
            img.setColorTable(lut);

            for (size_t b = 0; b < bins; ++b) {
                const int row = m_bins - 1 - static_cast<int>(b);
                auto* scan = img.scanLine(row);
                for (size_t localC = 0; localC < tileCols; ++localC) {
                    const size_t globalC = tileStart + localC;
                    scan[localC] = data->spectrogramData[globalC * bins + b];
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
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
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

    [[nodiscard]] static QList<QRgb> buildColorTable(
        SpectrogramColormap map,
        double gainDb = 0.0,
        double floorDb = -90.0,
        double sourceFloorDb = -90.0
    ) {
        QList<QRgb> lut;
        lut.resize(256);
        const double srcFloor = std::min(-6.0, sourceFloorDb);
        const double srcSpan = -srcFloor;
        const double effFloor = std::clamp(floorDb, -90.0, -6.0);
        const double effSpan = std::max(6.0, -effFloor);

        for (int i = 0; i < 256; ++i) {
            const double rawDb = srcFloor + (static_cast<double>(i) / 255.0) * srcSpan;
            const double boostedDb = rawDb + gainDb;
            const double t = std::clamp((boostedDb - effFloor) / effSpan, 0.0, 1.0);
            lut[i] = evaluateColormap(map, t);
        }
        return lut;
    }

private:
    struct RgbStop {
        double pos;
        int r;
        int g;
        int b;
    };

    template <size_t N>
    [[nodiscard]] static QRgb sampleStops(const std::array<RgbStop, N>& stops, double t) noexcept {
        const double clamped = std::clamp(t, 0.0, 1.0);
        for (size_t i = 1; i < N; ++i) {
            if (clamped <= stops[i].pos) {
                const auto& a = stops[i - 1];
                const auto& b = stops[i];
                const double span = std::max(1e-9, b.pos - a.pos);
                const double u = (clamped - a.pos) / span;
                const int r = static_cast<int>(std::lround(static_cast<double>(a.r) + u * static_cast<double>(b.r - a.r)));
                const int g = static_cast<int>(std::lround(static_cast<double>(a.g) + u * static_cast<double>(b.g - a.g)));
                const int bl = static_cast<int>(std::lround(static_cast<double>(a.b) + u * static_cast<double>(b.b - a.b)));
                return qRgb(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(bl, 0, 255));
            }
        }
        const auto& last = stops.back();
        return qRgb(last.r, last.g, last.b);
    }

    [[nodiscard]] static QRgb evaluateColormap(SpectrogramColormap map, double t) noexcept {
        switch (map) {
            case SpectrogramColormap::AegisubBlue: {
                // Continuous dark-navy -> royal blue -> cyan -> bright ice/white (Aegisub-inspired, zero seam)
                static constexpr std::array<RgbStop, 6> kStops = {{
                    {0.00,   6,   9,  20},
                    {0.20,  14,  28,  68},
                    {0.42,  26,  68, 138},
                    {0.64,  48, 138, 200},
                    {0.84, 132, 212, 238},
                    {1.00, 245, 250, 255}
                }};
                return sampleStops(kStops, t);
            }
            case SpectrogramColormap::Inferno: {
                static constexpr std::array<RgbStop, 7> kStops = {{
                    {0.00,   0,   0,   4},
                    {0.18,  40,  11,  84},
                    {0.36, 101,  21, 110},
                    {0.54, 159,  42,  99},
                    {0.72, 212,  72,  66},
                    {0.88, 245, 125,  21},
                    {1.00, 252, 255, 164}
                }};
                return sampleStops(kStops, t);
            }
            case SpectrogramColormap::Magma: {
                static constexpr std::array<RgbStop, 7> kStops = {{
                    {0.00,   0,   0,   4},
                    {0.18,  28,  16,  68},
                    {0.36,  79,  18, 123},
                    {0.54, 129,  37, 129},
                    {0.72, 181,  54, 122},
                    {0.88, 238, 106,  92},
                    {1.00, 252, 253, 191}
                }};
                return sampleStops(kStops, t);
            }
            case SpectrogramColormap::Grayscale: {
                const int v = std::clamp(static_cast<int>(std::lround(std::clamp(t, 0.0, 1.0) * 255.0)), 0, 255);
                return qRgb(v, v, v);
            }
        }
        return qRgb(0, 0, 0);
    }

    void applyColorTable() {
        if (m_tiles.empty()) {
            return;
        }
        const QList<QRgb> lut = buildColorTable(m_colormap, m_gainDb, m_floorDb, static_cast<double>(m_sourceFloorDb));
        for (auto& tile : m_tiles) {
            tile.setColorTable(lut);
        }
    }

    std::vector<QImage> m_tiles;
    int m_totalCols{0};
    int m_bins{0};
    double m_colsPerSec{100.0};
    float m_minHz{80.0f};
    float m_maxHz{8000.0f};
    float m_sourceFloorDb{-90.0f};
    bool m_logScale{true};
    SpectrogramColormap m_colormap{SpectrogramColormap::AegisubBlue};
    double m_gainDb{0.0};
    double m_floorDb{-90.0};
    const media::AudioAnalysisData* m_sourcePtr{nullptr};
};

} // namespace aegicut::ui

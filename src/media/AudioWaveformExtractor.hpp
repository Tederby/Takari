#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace aegicut::media {

struct AudioTrackInfo {
    int ffStreamIndex{-1};   // FFmpeg stream index (or -1 when populated from libmpv only)
    int mpvTrackId{0};       // 1-based audio track ID matching libmpv `aid`
    QString language;
    QString title;
    QString codecName;
    int channels{0};
    int sampleRate{0};
    bool isDefault{false};
};

struct EmbeddedFontInfo {
    QString filename;
    QString mimeType;
    int64_t sizeBytes{0};
    std::vector<char> fontData; // Raw attachment bytes (capped at 16MB per font) for libass ass_add_font
};

struct AudioAnalysisData {
    int64_t durationMs{0};
    int sampleRate{16000};
    int peaksPerSecond{200};                 // 5ms per peak bucket
    std::vector<float> peakMin;              // [-1.0 .. 0.0]
    std::vector<float> peakMax;              // [ 0.0 .. 1.0]
    std::shared_ptr<const std::vector<int16_t>> scrubPcm16; // 16kHz mono PCM for zero-latency audio scrubbing

    // High-Resolution Mel FFT Spectrogram (normalized 0..255 dB magnitudes)
    int spectrogramBins{128};
    int spectrogramColumnsPerSecond{100};    // 10ms hop
    float spectrogramMinHz{80.0f};
    float spectrogramMaxHz{8000.0f};
    float spectrogramFloorDb{-90.0f};
    bool spectrogramLogScale{true};
    std::vector<uint8_t> spectrogramData;    // column-major: col * spectrogramBins + bin
    std::vector<float> vocalBandEnergy;      // 1 value per col: linear FFT ~300Hz-3500Hz energy [0..1]

    // Video I-frame / keyframe timestamps, full per-frame timestamps, and detected shot/scene cuts
    std::vector<int64_t> keyframeTimesMs;
    std::vector<int64_t> frameTimesMs;
    std::vector<int64_t> sceneChangeTimesMs;

    // Multi-track audio metadata & MKV embedded fonts
    std::vector<AudioTrackInfo> audioTracks;
    int activeAudioTrackId{0};
    std::vector<EmbeddedFontInfo> embeddedFonts;
};

class AudioWaveformExtractor : public QObject {
    Q_OBJECT

public:
    explicit AudioWaveformExtractor(QObject* parent = nullptr);
    ~AudioWaveformExtractor() override;

    // mpvAudioTrackId <= 0 selects FFmpeg's default/best audio stream.
    void analyzeFile(const QString& filePath, int mpvAudioTrackId = -1);
    void cancel();

    // On-demand FFmpeg video shot/scene change detector using normalized grayscale SAD + histogram delta.
    [[nodiscard]] static std::vector<int64_t> detectSceneChanges(
        const QString& filePath,
        double threshold = 0.35,
        const std::atomic<bool>* cancelFlag = nullptr,
        QString* errorOut = nullptr
    );

    // Exports [startMs, endMs] from scrubPcm16 as a standard 16-bit mono PCM RIFF/WAVE (.wav) file.
    [[nodiscard]] static bool exportWavRange(
        const AudioAnalysisData& audio,
        int64_t startMs,
        int64_t endMs,
        const QString& outPath,
        QString* errorOut = nullptr
    );

signals:
    void analysisStarted(const QString& filePath);
    void analysisFinished(std::shared_ptr<aegicut::media::AudioAnalysisData> data);
    void analysisFailed(const QString& errorMessage);

private:
    static std::shared_ptr<AudioAnalysisData> runExtraction(
        const QString& filePath,
        int requestedMpvAudioTrackId,
        const std::atomic<bool>& cancelFlag,
        QString& errorOut
    );

    std::atomic<bool> m_cancel{false};
    std::thread m_worker;
};

} // namespace aegicut::media

Q_DECLARE_METATYPE(std::shared_ptr<aegicut::media::AudioAnalysisData>)
Q_DECLARE_METATYPE(aegicut::media::AudioTrackInfo)
Q_DECLARE_METATYPE(QVector<aegicut::media::AudioTrackInfo>)

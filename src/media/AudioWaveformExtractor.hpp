#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace aegicut::media {

struct AudioAnalysisData {
    int64_t durationMs{0};
    int sampleRate{16000};
    int peaksPerSecond{200};                 // 5ms per peak bucket
    std::vector<float> peakMin;              // [-1.0 .. 0.0]
    std::vector<float> peakMax;              // [ 0.0 .. 1.0]

    // Compact FFT Spectrogram (normalized 0..255 dB magnitudes)
    int spectrogramBins{64};
    int spectrogramColumnsPerSecond{50};     // 20ms hop
    std::vector<uint8_t> spectrogramData;    // column-major: col * spectrogramBins + bin

    // Video I-frame / keyframe timestamps in milliseconds
    std::vector<int64_t> keyframeTimesMs;
};

class AudioWaveformExtractor : public QObject {
    Q_OBJECT

public:
    explicit AudioWaveformExtractor(QObject* parent = nullptr);
    ~AudioWaveformExtractor() override;

    void analyzeFile(const QString& filePath);
    void cancel();

signals:
    void analysisStarted(const QString& filePath);
    void analysisFinished(std::shared_ptr<aegicut::media::AudioAnalysisData> data);
    void analysisFailed(const QString& errorMessage);

private:
    static std::shared_ptr<AudioAnalysisData> runExtraction(
        const QString& filePath,
        const std::atomic<bool>& cancelFlag,
        QString& errorOut
    );

    std::atomic<bool> m_cancel{false};
    std::thread m_worker;
};

} // namespace aegicut::media

Q_DECLARE_METATYPE(std::shared_ptr<aegicut::media::AudioAnalysisData>)

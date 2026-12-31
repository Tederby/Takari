#pragma once

#include "core/AssDocument.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QByteArray>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QStackedWidget>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <vector>

namespace aegicut::ui {

// Native FFmpeg Hardsub (libass burn-in) & Softsub (lossless MKV mux) Video Export Dialog.
class VideoExportDialog : public QDialog {
    Q_OBJECT

public:
    enum class ExportMode {
        HardsubBurnIn = 0,
        SoftsubMkvMux = 1
    };

    VideoExportDialog(
        const core::AssDocument& document,
        const QString& defaultVideoPath,
        int64_t mediaDurationMs,
        QWidget* parent = nullptr
    );
    ~VideoExportDialog() override;

    // Pure helpers exposed for unit tests & verification
    [[nodiscard]] static QString escapePathForFfmpegFilter(const QString& path);
    [[nodiscard]] static QString mapPresetForCodec(const QString& vcodec, const QString& uiPreset);
    [[nodiscard]] static bool isHardwareCodec(const QString& vcodec);
    [[nodiscard]] static QString ensureMkvExtension(const QString& path);
    [[nodiscard]] static QString checkContainerAudioCompatibility(
        ExportMode mode,
        const QString& sourcePath,
        const QString& outputPath,
        const QString& audioMode
    );
    [[nodiscard]] QStringList buildFfmpegArguments(
        const QString& tempAssPath,
        const QString& fontsDirPath = {}
    ) const;
    [[nodiscard]] QComboBox* videoCodecCombo() const noexcept { return m_videoCodecCombo; }
    void setExportMode(ExportMode mode);
    void setOutputFilePath(const QString& path);
    void setRenderRange(bool enabled, const QString& startTime, const QString& endTime);
    void setEmbeddedFonts(const std::vector<media::EmbeddedFontInfo>& fonts);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    struct FfmpegProbeResult {
        bool ffmpegFound{false};
        bool hasAssFilter{true};
        QSet<QString> availableEncoders;
        QHash<QString, QString> unavailableReasons;
        QString vaapiDevice;
    };

    enum class ProbeStage {
        Idle = 0,
        Encoders,
        Filters,
        HwSmokeTest
    };

    void updateSuggestedOutputPath();
    void updateCodecUiOptions();
    void updateCompatibilityHint();
    void setRunningState(bool running);
    static QHash<QString, FfmpegProbeResult>& probeCache();
    void startFfmpegProbe(bool forceRefresh = false);
    void advanceFfmpegProbe();
    void handleProbeFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void applyProbeResult(const FfmpegProbeResult& result);
    void startExport();
    void cancelExport();
    void handleProcessStdout();
    void handleProcessStderr();
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    [[nodiscard]] bool stageEmbeddedFonts(const QString& jobId);
    void cleanupTempFiles();

    QByteArray m_assUtf8;
    int64_t m_mediaDurationMs{0};
    std::vector<media::EmbeddedFontInfo> m_embeddedFonts;
    QString m_tempAssPath;
    QString m_tempFontsDir;
    QString m_activeFfmpegPath;
    QString m_stdoutBuffer;
    QString m_lastSpeedText;
    int64_t m_activeRangeStartMs{0};
    int64_t m_activeDurationMs{0};
    bool m_userCancelled{false};
    bool m_fallbackAttempted{false};

    // Async FFmpeg binary & hardware encoder capability probe
    QProcess* m_probeProcess{nullptr};
    ProbeStage m_probeStage{ProbeStage::Idle};
    QString m_probeBinaryPath;
    FfmpegProbeResult m_pendingProbe;
    QStringList m_pendingHwSmokeQueue;
    QString m_currentSmokeCodec;
    QString m_probedVaapiDevice;
    bool m_probeHasAssFilter{true};

    QProcess* m_process{nullptr};
    QComboBox* m_modeCombo{nullptr};
    QLineEdit* m_sourceVideoEdit{nullptr};
    QLineEdit* m_outputFileEdit{nullptr};
    QLineEdit* m_ffmpegPathEdit{nullptr};
    QStackedWidget* m_optionsStack{nullptr};

    // Hardsub options
    QComboBox* m_videoCodecCombo{nullptr};
    ScrubSpinBox* m_crfSpin{nullptr};
    QComboBox* m_presetCombo{nullptr};
    QComboBox* m_audioModeCombo{nullptr};
    QCheckBox* m_cpuFallbackCheck{nullptr};
    QCheckBox* m_rangeRenderCheck{nullptr};
    QLineEdit* m_rangeStartEdit{nullptr};
    QLineEdit* m_rangeEndEdit{nullptr};

    // Softsub MKV options
    QLineEdit* m_softLangEdit{nullptr};
    QLineEdit* m_softTitleEdit{nullptr};
    QCheckBox* m_softDefaultCheck{nullptr};
    QCheckBox* m_softKeepExistingSubsCheck{nullptr};

    // Execution feedback
    QLabel* m_compatWarningLabel{nullptr};
    QProgressBar* m_progressBar{nullptr};
    QLabel* m_statusLabel{nullptr};
    QPlainTextEdit* m_logView{nullptr};
    QPushButton* m_openFolderBtn{nullptr};
    QPushButton* m_startBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
    QPushButton* m_closeBtn{nullptr};
};

} // namespace aegicut::ui

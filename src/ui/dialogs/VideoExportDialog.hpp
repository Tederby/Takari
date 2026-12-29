#pragma once

#include "core/AssDocument.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QByteArray>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QString>
#include <QStringList>

#include <cstdint>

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

    // Pure helper exposed for unit tests & verification
    [[nodiscard]] static QString escapePathForFfmpegFilter(const QString& path);
    [[nodiscard]] QStringList buildFfmpegArguments(const QString& tempAssPath) const;
    [[nodiscard]] QComboBox* videoCodecCombo() const noexcept { return m_videoCodecCombo; }
    void setRenderRange(bool enabled, const QString& startTime, const QString& endTime);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void updateSuggestedOutputPath();
    void setRunningState(bool running);
    void startExport();
    void cancelExport();
    void handleProcessStdout();
    void handleProcessStderr();
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void cleanupTempAssFile();

    QByteArray m_assUtf8;
    int64_t m_mediaDurationMs{0};
    QString m_tempAssPath;
    QString m_stdoutBuffer;
    QString m_lastSpeedText;
    int64_t m_activeDurationMs{0};
    bool m_userCancelled{false};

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
    QCheckBox* m_rangeRenderCheck{nullptr};
    QLineEdit* m_rangeStartEdit{nullptr};
    QLineEdit* m_rangeEndEdit{nullptr};

    // Softsub MKV options
    QLineEdit* m_softLangEdit{nullptr};
    QLineEdit* m_softTitleEdit{nullptr};
    QCheckBox* m_softDefaultCheck{nullptr};
    QCheckBox* m_softKeepExistingSubsCheck{nullptr};

    // Execution feedback
    QProgressBar* m_progressBar{nullptr};
    QLabel* m_statusLabel{nullptr};
    QPlainTextEdit* m_logView{nullptr};
    QPushButton* m_openFolderBtn{nullptr};
    QPushButton* m_startBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
    QPushButton* m_closeBtn{nullptr};
};

} // namespace aegicut::ui

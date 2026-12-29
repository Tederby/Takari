#include "ui/dialogs/VideoExportDialog.hpp"

#include "core/AssTime.hpp"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QUrl>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>

namespace aegicut::ui {

VideoExportDialog::VideoExportDialog(
    const core::AssDocument& document,
    const QString& defaultVideoPath,
    int64_t mediaDurationMs,
    QWidget* parent
)
    : QDialog(parent),
      m_assUtf8(QByteArray::fromStdString(document.serialize())),
      m_mediaDurationMs(std::max<int64_t>(0, mediaDurationMs)) {
    setWindowTitle(QStringLiteral("Render Hardsub / Mux Softsub Video (FFmpeg)"));
    resize(640, 520);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    // 1. Mode & Paths
    auto* topForm = new QFormLayout();
    topForm->setSpacing(6);

    m_modeCombo = new QComboBox(this);
    m_modeCombo->addItem(
        QStringLiteral("Hardsub Burn-In (.mp4 / .mkv) — Render styled ASS/karaoke onto video"),
        static_cast<int>(ExportMode::HardsubBurnIn)
    );
    m_modeCombo->addItem(
        QStringLiteral("Softsub Lossless MKV Mux (.mkv) — Zero re-encode, instant mux"),
        static_cast<int>(ExportMode::SoftsubMkvMux)
    );
    topForm->addRow(QStringLiteral("Export Mode"), m_modeCombo);

    auto* srcRow = new QHBoxLayout();
    srcRow->setSpacing(4);
    m_sourceVideoEdit = new QLineEdit(defaultVideoPath, this);
    m_sourceVideoEdit->setPlaceholderText(QStringLiteral("Select source video file (.mp4, .mkv, .mov...)"));
    auto* srcBrowse = new QPushButton(QStringLiteral("Browse..."), this);
    srcBrowse->setProperty("compact", true);
    srcRow->addWidget(m_sourceVideoEdit, 1);
    srcRow->addWidget(srcBrowse);
    topForm->addRow(QStringLiteral("Source Video"), srcRow);

    auto* outRow = new QHBoxLayout();
    outRow->setSpacing(4);
    m_outputFileEdit = new QLineEdit(this);
    m_outputFileEdit->setPlaceholderText(QStringLiteral("Select output video path..."));
    auto* outBrowse = new QPushButton(QStringLiteral("Save As..."), this);
    outBrowse->setProperty("compact", true);
    outRow->addWidget(m_outputFileEdit, 1);
    outRow->addWidget(outBrowse);
    topForm->addRow(QStringLiteral("Output File"), outRow);

    auto* ffRow = new QHBoxLayout();
    ffRow->setSpacing(4);
    const QString detectedFfmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    m_ffmpegPathEdit = new QLineEdit(
        detectedFfmpeg.isEmpty() ? QStringLiteral("ffmpeg") : detectedFfmpeg,
        this
    );
    auto* ffBrowse = new QPushButton(QStringLiteral("Locate..."), this);
    ffBrowse->setProperty("compact", true);
    ffRow->addWidget(m_ffmpegPathEdit, 1);
    ffRow->addWidget(ffBrowse);
    topForm->addRow(QStringLiteral("FFmpeg Binary"), ffRow);

    root->addLayout(topForm);

    // 2. Mode-Specific Settings Stack
    m_optionsStack = new QStackedWidget(this);

    // Page 0: Hardsub Settings
    auto* hardPage = new QWidget(this);
    auto* hardForm = new QFormLayout(hardPage);
    hardForm->setContentsMargins(0, 4, 0, 4);
    hardForm->setSpacing(6);

    m_videoCodecCombo = new QComboBox(hardPage);
    m_videoCodecCombo->addItem(QStringLiteral("H.264 CPU (libx264) — Maximum compatibility"), QStringLiteral("libx264"));
    m_videoCodecCombo->addItem(QStringLiteral("H.265 / HEVC CPU (libx265) — Smaller file size"), QStringLiteral("libx265"));
    m_videoCodecCombo->addItem(QStringLiteral("H.264 NVIDIA GPU (h264_nvenc) — 5-10x faster"), QStringLiteral("h264_nvenc"));
    m_videoCodecCombo->addItem(QStringLiteral("H.265 NVIDIA GPU (hevc_nvenc) — Fast HEVC"), QStringLiteral("hevc_nvenc"));
    m_videoCodecCombo->addItem(QStringLiteral("H.264 Intel QuickSync (h264_qsv) — Hardware"), QStringLiteral("h264_qsv"));
    m_videoCodecCombo->addItem(QStringLiteral("H.264 AMD AMF (h264_amf) — Hardware"), QStringLiteral("h264_amf"));
    m_videoCodecCombo->addItem(QStringLiteral("H.264 Linux VA-API (h264_vaapi) — Hardware"), QStringLiteral("h264_vaapi"));
    hardForm->addRow(QStringLiteral("Video Codec"), m_videoCodecCombo);

    m_crfSpin = new ScrubSpinBox(hardPage);
    m_crfSpin->setRange(12, 34);
    m_crfSpin->setValue(18);
    m_crfSpin->setSuffix(QStringLiteral(" CRF"));
    m_crfSpin->setToolTip(QStringLiteral("Constant Rate Factor: 16-18 visually lossless, 20-23 smaller file"));
    hardForm->addRow(QStringLiteral("Quality"), m_crfSpin);

    m_presetCombo = new QComboBox(hardPage);
    m_presetCombo->addItems({
        QStringLiteral("ultrafast"),
        QStringLiteral("veryfast"),
        QStringLiteral("fast"),
        QStringLiteral("medium"),
        QStringLiteral("slow")
    });
    m_presetCombo->setCurrentText(QStringLiteral("medium"));
    hardForm->addRow(QStringLiteral("Speed Preset"), m_presetCombo);

    m_audioModeCombo = new QComboBox(hardPage);
    m_audioModeCombo->addItem(QStringLiteral("Copy original audio stream (Lossless & fast)"), QStringLiteral("copy"));
    m_audioModeCombo->addItem(QStringLiteral("Encode AAC 192 kbps (Best MP4 compatibility)"), QStringLiteral("aac"));
    hardForm->addRow(QStringLiteral("Audio"), m_audioModeCombo);

    auto* rangeRow = new QHBoxLayout();
    rangeRow->setSpacing(6);
    m_rangeRenderCheck = new QCheckBox(QStringLiteral("Range Only"), hardPage);
    m_rangeRenderCheck->setToolTip(QStringLiteral("Render only a short time range for fast QC preview"));
    m_rangeStartEdit = new QLineEdit(QStringLiteral("0:00:00.00"), hardPage);
    m_rangeStartEdit->setFixedWidth(92);
    m_rangeStartEdit->setEnabled(false);
    m_rangeEndEdit = new QLineEdit(QStringLiteral("0:00:30.00"), hardPage);
    m_rangeEndEdit->setFixedWidth(92);
    m_rangeEndEdit->setEnabled(false);
    rangeRow->addWidget(m_rangeRenderCheck);
    rangeRow->addWidget(m_rangeStartEdit);
    rangeRow->addWidget(new QLabel(QStringLiteral("to"), hardPage));
    rangeRow->addWidget(m_rangeEndEdit);
    rangeRow->addStretch();
    hardForm->addRow(QStringLiteral("Time Range"), rangeRow);
    connect(m_rangeRenderCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_rangeStartEdit->setEnabled(on);
        m_rangeEndEdit->setEnabled(on);
    });

    m_optionsStack->addWidget(hardPage);

    // Page 1: Softsub MKV Settings
    auto* softPage = new QWidget(this);
    auto* softForm = new QFormLayout(softPage);
    softForm->setContentsMargins(0, 4, 0, 4);
    softForm->setSpacing(6);

    m_softLangEdit = new QLineEdit(QStringLiteral("ind"), softPage);
    m_softLangEdit->setMaxLength(8);
    m_softLangEdit->setPlaceholderText(QStringLiteral("ISO 639-2 code: ind, eng, jpn..."));
    softForm->addRow(QStringLiteral("Language Tag"), m_softLangEdit);

    m_softTitleEdit = new QLineEdit(QStringLiteral("Takari Subtitles"), softPage);
    softForm->addRow(QStringLiteral("Track Title"), m_softTitleEdit);

    m_softDefaultCheck = new QCheckBox(QStringLiteral("Mark new ASS track as Default"), softPage);
    m_softDefaultCheck->setChecked(true);
    softForm->addRow(QString(), m_softDefaultCheck);

    m_softKeepExistingSubsCheck = new QCheckBox(
        QStringLiteral("Keep existing subtitle tracks from source container"),
        softPage
    );
    m_softKeepExistingSubsCheck->setChecked(true);
    softForm->addRow(QString(), m_softKeepExistingSubsCheck);

    m_optionsStack->addWidget(softPage);
    root->addWidget(m_optionsStack);

    // 3. Progress & Log
    m_statusLabel = new QLabel(QStringLiteral("Ready to export."), this);
    m_statusLabel->setObjectName(QStringLiteral("subtleLabel"));
    root->addWidget(m_statusLabel);

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setTextVisible(true);
    root->addWidget(m_progressBar);

    m_logView = new QPlainTextEdit(this);
    m_logView->setReadOnly(true);
    m_logView->setMaximumBlockCount(400);
    m_logView->setPlaceholderText(QStringLiteral("FFmpeg execution output will appear here..."));
    root->addWidget(m_logView, 1);

    // 4. Footer Buttons
    auto* btnRow = new QHBoxLayout();
    m_openFolderBtn = new QPushButton(QStringLiteral("Open Folder"), this);
    m_openFolderBtn->setEnabled(false);
    m_openFolderBtn->setToolTip(QStringLiteral("Reveal the exported file's folder in the system file manager"));
    btnRow->addWidget(m_openFolderBtn);
    btnRow->addStretch();
    m_startBtn = new QPushButton(QStringLiteral("Start Export"), this);
    m_startBtn->setDefault(true);
    m_cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    m_cancelBtn->setEnabled(false);
    m_closeBtn = new QPushButton(QStringLiteral("Close"), this);
    btnRow->addWidget(m_startBtn);
    btnRow->addWidget(m_cancelBtn);
    btnRow->addWidget(m_closeBtn);
    root->addLayout(btnRow);

    // Process instance
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &VideoExportDialog::handleProcessStdout);
    connect(m_process, &QProcess::readyReadStandardError, this, &VideoExportDialog::handleProcessStderr);
    connect(
        m_process,
        qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        this,
        &VideoExportDialog::handleProcessFinished
    );
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (m_userCancelled) {
            return;
        }
        setRunningState(false);
        cleanupTempAssFile();
        QString reason = QStringLiteral("FFmpeg process error.");
        if (err == QProcess::FailedToStart) {
            reason = QStringLiteral("Could not launch FFmpeg executable. Verify FFmpeg is installed and in PATH or click 'Locate...'.");
        }
        m_statusLabel->setText(reason);
        m_logView->appendPlainText(QStringLiteral("[ERROR] ") + reason);
    });

    // Wiring
    connect(m_modeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_optionsStack->setCurrentIndex(idx);
        updateSuggestedOutputPath();
    });
    connect(srcBrowse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Select Source Video"),
            m_sourceVideoEdit->text(),
            QStringLiteral("Video Files (*.mkv *.mp4 *.mov *.webm *.avi *.ts);;All Files (*.*)")
        );
        if (!path.isEmpty()) {
            m_sourceVideoEdit->setText(path);
            updateSuggestedOutputPath();
        }
    });
    connect(outBrowse, &QPushButton::clicked, this, [this]() {
        const bool isSoft = (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::SoftsubMkvMux));
        const QString filter = isSoft
                                   ? QStringLiteral("Matroska Video (*.mkv);;All Files (*.*)")
                                   : QStringLiteral("MP4 Video (*.mp4);;Matroska Video (*.mkv);;All Files (*.*)");
        const QString path = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Save Exported Video"),
            m_outputFileEdit->text(),
            filter
        );
        if (!path.isEmpty()) {
            m_outputFileEdit->setText(path);
        }
    });
    connect(ffBrowse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Locate FFmpeg Executable"),
            m_ffmpegPathEdit->text(),
            QStringLiteral("Executables (*.exe *);;All Files (*.*)")
        );
        if (!path.isEmpty()) {
            m_ffmpegPathEdit->setText(path);
        }
    });

    connect(m_openFolderBtn, &QPushButton::clicked, this, [this]() {
        const QString outDir = QFileInfo(m_outputFileEdit->text().trimmed()).absolutePath();
        if (!outDir.isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(outDir));
        }
    });
    connect(m_startBtn, &QPushButton::clicked, this, &VideoExportDialog::startExport);
    connect(m_cancelBtn, &QPushButton::clicked, this, &VideoExportDialog::cancelExport);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::close);

    updateSuggestedOutputPath();
}

VideoExportDialog::~VideoExportDialog() {
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_userCancelled = true;
        m_process->kill();
        m_process->waitForFinished(1500);
    }
    cleanupTempAssFile();
}

QString VideoExportDialog::escapePathForFfmpegFilter(const QString& path) {
    QString normalized = path;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));

    QString out;
    out.reserve(normalized.size() + 16);
    for (const QChar ch : normalized) {
        if (ch == QLatin1Char(':') || ch == QLatin1Char('\'') ||
            ch == QLatin1Char('[') || ch == QLatin1Char(']') ||
            ch == QLatin1Char(',') || ch == QLatin1Char(';') ||
            ch == QLatin1Char('=') || ch == QLatin1Char(' ')) {
            out.append(QLatin1Char('\\'));
        }
        out.append(ch);
    }
    return out;
}

void VideoExportDialog::setRenderRange(bool enabled, const QString& startTime, const QString& endTime) {
    if (m_rangeRenderCheck) {
        m_rangeRenderCheck->setChecked(enabled);
    }
    if (m_rangeStartEdit) {
        m_rangeStartEdit->setText(startTime);
    }
    if (m_rangeEndEdit) {
        m_rangeEndEdit->setText(endTime);
    }
}

QStringList VideoExportDialog::buildFfmpegArguments(const QString& tempAssPath) const {
    QStringList args;
    args << QStringLiteral("-y")
         << QStringLiteral("-hide_banner")
         << QStringLiteral("-nostats")
         << QStringLiteral("-progress") << QStringLiteral("pipe:1");

    const bool isSoft = (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::SoftsubMkvMux));
    const QString vcodec = m_videoCodecCombo->currentData().toString();
    if (!isSoft && vcodec == QStringLiteral("h264_vaapi")) {
        args << QStringLiteral("-vaapi_device") << QStringLiteral("/dev/dri/renderD128");
    }

    args << QStringLiteral("-i") << m_sourceVideoEdit->text().trimmed();

    if (isSoft) {
        args << QStringLiteral("-i") << tempAssPath;
        if (m_softKeepExistingSubsCheck->isChecked()) {
            // Map our new ASS track as subtitle stream #0 while preserving existing subtitles and font attachments
            args << QStringLiteral("-map") << QStringLiteral("0:v")
                 << QStringLiteral("-map") << QStringLiteral("0:a?")
                 << QStringLiteral("-map") << QStringLiteral("1:0")
                 << QStringLiteral("-map") << QStringLiteral("0:s?")
                 << QStringLiteral("-map") << QStringLiteral("0:t?");
        } else {
            args << QStringLiteral("-map") << QStringLiteral("0:v")
                 << QStringLiteral("-map") << QStringLiteral("0:a?")
                 << QStringLiteral("-map") << QStringLiteral("1:0")
                 << QStringLiteral("-map") << QStringLiteral("0:t?");
        }
        args << QStringLiteral("-c") << QStringLiteral("copy");

        const QString lang = m_softLangEdit->text().trimmed();
        if (!lang.isEmpty()) {
            args << QStringLiteral("-metadata:s:s:0") << QStringLiteral("language=%1").arg(lang);
        }
        const QString title = m_softTitleEdit->text().trimmed();
        if (!title.isEmpty()) {
            args << QStringLiteral("-metadata:s:s:0") << QStringLiteral("title=%1").arg(title);
        }
        if (m_softDefaultCheck->isChecked()) {
            args << QStringLiteral("-disposition:s") << QStringLiteral("0")
                 << QStringLiteral("-disposition:s:0") << QStringLiteral("default");
        }
    } else {
        if (m_rangeRenderCheck && m_rangeRenderCheck->isChecked()) {
            const auto startOpt = core::AssTime::parse(m_rangeStartEdit->text().trimmed().toStdString());
            const auto endOpt = core::AssTime::parse(m_rangeEndEdit->text().trimmed().toStdString());
            if (startOpt && endOpt && endOpt->milliseconds() > startOpt->milliseconds()) {
                args << QStringLiteral("-ss") << QString::number(static_cast<double>(startOpt->milliseconds()) / 1000.0, 'f', 3)
                     << QStringLiteral("-to") << QString::number(static_cast<double>(endOpt->milliseconds()) / 1000.0, 'f', 3);
            }
        }

        const QString escapedAss = escapePathForFfmpegFilter(tempAssPath);
        const QString qualityStr = QString::number(m_crfSpin->value());
        const QString preset = m_presetCombo->currentText();

        if (vcodec == QStringLiteral("h264_vaapi")) {
            args << QStringLiteral("-vf")
                 << QStringLiteral("ass=filename=%1,format=nv12,hwupload").arg(escapedAss)
                 << QStringLiteral("-c:v") << vcodec
                 << QStringLiteral("-qp") << qualityStr;
        } else {
            args << QStringLiteral("-vf") << QStringLiteral("ass=filename=%1").arg(escapedAss)
                 << QStringLiteral("-c:v") << vcodec;
            if (vcodec == QStringLiteral("h264_nvenc") || vcodec == QStringLiteral("hevc_nvenc")) {
                QString nvPreset = QStringLiteral("p4");
                if (preset == QStringLiteral("ultrafast")) nvPreset = QStringLiteral("p1");
                else if (preset == QStringLiteral("veryfast")) nvPreset = QStringLiteral("p2");
                else if (preset == QStringLiteral("fast")) nvPreset = QStringLiteral("p3");
                else if (preset == QStringLiteral("slow")) nvPreset = QStringLiteral("p6");
                args << QStringLiteral("-rc") << QStringLiteral("vbr")
                     << QStringLiteral("-cq") << qualityStr
                     << QStringLiteral("-b:v") << QStringLiteral("0")
                     << QStringLiteral("-preset") << nvPreset
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else if (vcodec == QStringLiteral("h264_qsv")) {
                args << QStringLiteral("-global_quality") << qualityStr
                     << QStringLiteral("-preset") << preset
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else if (vcodec == QStringLiteral("h264_amf")) {
                args << QStringLiteral("-rc") << QStringLiteral("cqp")
                     << QStringLiteral("-qp_i") << qualityStr
                     << QStringLiteral("-qp_p") << qualityStr
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else {
                args << QStringLiteral("-crf") << qualityStr
                     << QStringLiteral("-preset") << preset
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            }
        }

        const QString audioMode = m_audioModeCombo->currentData().toString();
        if (audioMode == QStringLiteral("aac")) {
            args << QStringLiteral("-c:a") << QStringLiteral("aac")
                 << QStringLiteral("-b:a") << QStringLiteral("192k");
        } else {
            args << QStringLiteral("-c:a") << QStringLiteral("copy");
        }

        if (m_outputFileEdit->text().trimmed().endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive)) {
            args << QStringLiteral("-movflags") << QStringLiteral("+faststart");
        }
    }

    args << m_outputFileEdit->text().trimmed();
    return args;
}

void VideoExportDialog::closeEvent(QCloseEvent* event) {
    if (m_process && m_process->state() != QProcess::NotRunning) {
        const auto reply = QMessageBox::question(
            this,
            QStringLiteral("Cancel Export?"),
            QStringLiteral("FFmpeg export is still running. Stop it and close?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No
        );
        if (reply != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        cancelExport();
    }
    cleanupTempAssFile();
    QDialog::closeEvent(event);
}

void VideoExportDialog::updateSuggestedOutputPath() {
    const QString src = m_sourceVideoEdit->text().trimmed();
    if (src.isEmpty()) {
        return;
    }
    const QFileInfo fi(src);
    const bool isSoft = (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::SoftsubMkvMux));
    const QString suffix = isSoft ? QStringLiteral("_softsub.mkv") : QStringLiteral("_hardsub.mp4");
    const QString suggested = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + suffix;
    m_outputFileEdit->setText(suggested);
}

void VideoExportDialog::setRunningState(bool running) {
    m_modeCombo->setEnabled(!running);
    m_sourceVideoEdit->setEnabled(!running);
    m_outputFileEdit->setEnabled(!running);
    m_ffmpegPathEdit->setEnabled(!running);
    m_optionsStack->setEnabled(!running);
    m_startBtn->setEnabled(!running);
    m_cancelBtn->setEnabled(running);
}

void VideoExportDialog::startExport() {
    const QString srcPath = m_sourceVideoEdit->text().trimmed();
    const QString outPath = m_outputFileEdit->text().trimmed();
    const QString ffPath = m_ffmpegPathEdit->text().trimmed();

    if (srcPath.isEmpty() || !QFileInfo::exists(srcPath)) {
        QMessageBox::warning(this, QStringLiteral("Source Video Missing"), QStringLiteral("Please select an existing source video file."));
        return;
    }
    if (outPath.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Output Path Missing"), QStringLiteral("Please choose an output destination file."));
        return;
    }
    if (QFileInfo(srcPath).canonicalFilePath() == QFileInfo(outPath).canonicalFilePath() &&
        !QFileInfo(srcPath).canonicalFilePath().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Invalid Output"), QStringLiteral("Output file cannot overwrite the source video file in-place."));
        return;
    }
    if (ffPath.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("FFmpeg Missing"), QStringLiteral("Please specify the FFmpeg binary path."));
        return;
    }

    cleanupTempAssFile();
    m_tempAssPath = QDir::tempPath() + QStringLiteral("/takari_export_%1.ass").arg(QCoreApplication::applicationPid());
    QFile tempFile(m_tempAssPath);
    if (!tempFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::critical(this, QStringLiteral("Temp File Error"), QStringLiteral("Could not write temporary ASS script for FFmpeg."));
        return;
    }
    tempFile.write(m_assUtf8);
    tempFile.close();

    const QStringList args = buildFfmpegArguments(m_tempAssPath);

    m_logView->clear();
    m_logView->appendPlainText(QStringLiteral("$ %1 %2").arg(ffPath, args.join(QLatin1Char(' '))));
    m_stdoutBuffer.clear();
    m_lastSpeedText.clear();
    m_userCancelled = false;
    m_openFolderBtn->setEnabled(false);

    m_activeDurationMs = m_mediaDurationMs;
    if (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::HardsubBurnIn) &&
        m_rangeRenderCheck && m_rangeRenderCheck->isChecked()) {
        const auto startOpt = core::AssTime::parse(m_rangeStartEdit->text().trimmed().toStdString());
        const auto endOpt = core::AssTime::parse(m_rangeEndEdit->text().trimmed().toStdString());
        if (startOpt && endOpt && endOpt->milliseconds() > startOpt->milliseconds()) {
            m_activeDurationMs = endOpt->milliseconds() - startOpt->milliseconds();
        }
    }

    if (m_activeDurationMs > 0) {
        m_progressBar->setRange(0, 100);
        m_progressBar->setValue(0);
    } else {
        m_progressBar->setRange(0, 0);
    }

    m_statusLabel->setText(QStringLiteral("Exporting with FFmpeg..."));
    setRunningState(true);
    m_process->start(ffPath, args);
}

void VideoExportDialog::cancelExport() {
    if (!m_process || m_process->state() == QProcess::NotRunning) {
        return;
    }
    m_userCancelled = true;
    m_statusLabel->setText(QStringLiteral("Cancelling export..."));
    m_process->terminate();
    if (!m_process->waitForFinished(1500)) {
        m_process->kill();
        m_process->waitForFinished(1500);
    }
    setRunningState(false);
    cleanupTempAssFile();
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_statusLabel->setText(QStringLiteral("Export cancelled."));
    m_logView->appendPlainText(QStringLiteral("[CANCELLED] FFmpeg process terminated by user."));
}

void VideoExportDialog::handleProcessStdout() {
    m_stdoutBuffer += QString::fromUtf8(m_process->readAllStandardOutput());
    qsizetype nlIdx = m_stdoutBuffer.indexOf(QLatin1Char('\n'));
    while (nlIdx >= 0) {
        const QString line = m_stdoutBuffer.left(nlIdx).trimmed();
        m_stdoutBuffer.remove(0, nlIdx + 1);

        int64_t outMs = -1;
        if (line.startsWith(QStringLiteral("out_time_us="))) {
            bool ok = false;
            const qlonglong us = line.mid(12).toLongLong(&ok);
            if (ok && us >= 0) {
                outMs = static_cast<int64_t>(us / 1000);
            }
        } else if (line.startsWith(QStringLiteral("out_time_ms="))) {
            bool ok = false;
            const qlonglong us = line.mid(12).toLongLong(&ok);
            if (ok && us >= 0) {
                // FFmpeg reports out_time_ms in microseconds despite the key name
                outMs = static_cast<int64_t>(us / 1000);
            }
        } else if (line.startsWith(QStringLiteral("speed="))) {
            const QString spd = line.mid(6).trimmed();
            if (!spd.isEmpty() && spd != QStringLiteral("N/A")) {
                m_lastSpeedText = spd;
            }
        } else if (line == QStringLiteral("progress=end")) {
            m_progressBar->setRange(0, 100);
            m_progressBar->setValue(100);
        }

        const int64_t denomMs = (m_activeDurationMs > 0) ? m_activeDurationMs : m_mediaDurationMs;
        if (outMs >= 0 && denomMs > 0) {
            const int pct = std::clamp(
                static_cast<int>((outMs * 100) / denomMs),
                0,
                99
            );
            m_progressBar->setValue(pct);
            const QString speedSuffix = m_lastSpeedText.isEmpty()
                                            ? QString()
                                            : QStringLiteral("  •  %1").arg(m_lastSpeedText);
            m_statusLabel->setText(
                QStringLiteral("Exporting... %1% (%2 / %3)%4")
                    .arg(pct)
                    .arg(QString::fromStdString(core::AssTime(outMs).toString()),
                         QString::fromStdString(core::AssTime(denomMs).toString()),
                         speedSuffix)
            );
        }
        nlIdx = m_stdoutBuffer.indexOf(QLatin1Char('\n'));
    }
}

void VideoExportDialog::handleProcessStderr() {
    const QString text = QString::fromUtf8(m_process->readAllStandardError()).trimmed();
    if (!text.isEmpty()) {
        m_logView->appendPlainText(text);
    }
}

void VideoExportDialog::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    setRunningState(false);
    cleanupTempAssFile();
    if (m_userCancelled) {
        return;
    }

    m_progressBar->setRange(0, 100);
    if (exitStatus == QProcess::NormalExit && exitCode == 0) {
        m_progressBar->setValue(100);
        m_openFolderBtn->setEnabled(true);
        m_statusLabel->setText(
            QStringLiteral("Export completed successfully: %1")
                .arg(QFileInfo(m_outputFileEdit->text().trimmed()).fileName())
        );
        m_logView->appendPlainText(QStringLiteral("[DONE] Export finished with exit code 0."));
    } else {
        m_statusLabel->setText(QStringLiteral("FFmpeg failed (exit code %1). Check log below.").arg(exitCode));
        m_logView->appendPlainText(QStringLiteral("[FAILED] Exit code %1.").arg(exitCode));
    }
}

void VideoExportDialog::cleanupTempAssFile() {
    if (!m_tempAssPath.isEmpty()) {
        QFile::remove(m_tempAssPath);
        m_tempAssPath.clear();
    }
}

} // namespace aegicut::ui

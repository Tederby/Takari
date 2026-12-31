#include "ui/dialogs/VideoExportDialog.hpp"

#include "core/AssTime.hpp"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

namespace aegicut::ui {

namespace {

constexpr int kRoleBaseLabel = Qt::UserRole + 1;

QString findReadableVaapiDevice() {
#ifdef Q_OS_LINUX
    for (int idx = 128; idx <= 131; ++idx) {
        const QString dev = QStringLiteral("/dev/dri/renderD%1").arg(idx);
        const QFileInfo fi(dev);
        if (fi.exists() && fi.isReadable()) {
            return dev;
        }
    }
#endif
    return {};
}

QSet<QString> parseCompiledVideoEncoders(const QString& encodersOutput) {
    QSet<QString> found;
    const QStringList lines = encodersOutput.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.size() < 8 || line[0] != QLatin1Char('V')) {
            continue;
        }
        const QStringList tokens = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (tokens.size() >= 2 && tokens[0].size() == 6 && tokens[0][0] == QLatin1Char('V')) {
            found.insert(tokens[1]);
        }
    }
    return found;
}

bool parseHasAssFilter(const QString& filtersOutput) {
    const QStringList lines = filtersOutput.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines) {
        const QStringList tokens = rawLine.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (tokens.size() >= 2 && tokens[1] == QLatin1String("ass")) {
            return true;
        }
    }
    return false;
}

} // namespace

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
    auto addCodecItem = [&](const QString& label, const QString& codecId) {
        m_videoCodecCombo->addItem(label, codecId);
        m_videoCodecCombo->setItemData(m_videoCodecCombo->count() - 1, label, kRoleBaseLabel);
    };
    addCodecItem(QStringLiteral("H.264 CPU (libx264) — Maximum compatibility"), QStringLiteral("libx264"));
    addCodecItem(QStringLiteral("H.265 / HEVC CPU (libx265) — Smaller file size"), QStringLiteral("libx265"));
    addCodecItem(QStringLiteral("H.264 NVIDIA GPU (h264_nvenc) — Hardware"), QStringLiteral("h264_nvenc"));
    addCodecItem(QStringLiteral("H.265 NVIDIA GPU (hevc_nvenc) — Hardware"), QStringLiteral("hevc_nvenc"));
    addCodecItem(QStringLiteral("H.264 Intel QuickSync (h264_qsv) — Hardware"), QStringLiteral("h264_qsv"));
    addCodecItem(QStringLiteral("H.264 AMD AMF (h264_amf) — Hardware"), QStringLiteral("h264_amf"));
    addCodecItem(QStringLiteral("H.264 Linux VA-API (h264_vaapi) — Hardware"), QStringLiteral("h264_vaapi"));
    addCodecItem(QStringLiteral("H.264 Apple VideoToolbox (h264_videotoolbox) — Hardware"), QStringLiteral("h264_videotoolbox"));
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

    m_cpuFallbackCheck = new QCheckBox(
        QStringLiteral("Auto-fallback to H.264 CPU (libx264) if hardware encoder fails"),
        hardPage
    );
    m_cpuFallbackCheck->setChecked(true);
    hardForm->addRow(QString(), m_cpuFallbackCheck);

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

    m_compatWarningLabel = new QLabel(this);
    m_compatWarningLabel->setProperty("badge", QStringLiteral("warn"));
    m_compatWarningLabel->setWordWrap(true);
    m_compatWarningLabel->setVisible(false);
    root->addWidget(m_compatWarningLabel);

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
        cleanupTempFiles();
        QString reason = QStringLiteral("FFmpeg process error.");
        if (err == QProcess::FailedToStart) {
            reason = QStringLiteral("Could not launch FFmpeg executable. Verify FFmpeg is installed and in PATH or click 'Locate...'.");
        }
        m_statusLabel->setText(reason);
        m_logView->appendPlainText(QStringLiteral("[ERROR] ") + reason);
    });

    m_probeProcess = new QProcess(this);
    connect(
        m_probeProcess,
        qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        this,
        &VideoExportDialog::handleProbeFinished
    );
    connect(m_probeProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (m_probeStage == ProbeStage::Idle || err != QProcess::FailedToStart) {
            return;
        }
        if (m_probeStage == ProbeStage::Encoders) {
            m_pendingProbe.ffmpegFound = false;
            m_probeStage = ProbeStage::Idle;
            applyProbeResult(m_pendingProbe);
        } else {
            handleProbeFinished(1, QProcess::CrashExit);
        }
    });

    // Wiring
    connect(m_modeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_optionsStack->setCurrentIndex(idx);
        updateSuggestedOutputPath();
        updateCompatibilityHint();
    });
    connect(m_videoCodecCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        updateCodecUiOptions();
    });
    connect(m_audioModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        updateCompatibilityHint();
    });
    connect(m_sourceVideoEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        updateCompatibilityHint();
    });
    connect(m_outputFileEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        updateCompatibilityHint();
    });
    connect(srcBrowse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Select Source Video"),
            m_sourceVideoEdit->text(),
            QStringLiteral("Video Files (*.mkv *.mp4 *.mov *.webm *.avi *.ts);;All Files (*.*)")
        );
        if (!path.isEmpty()) {
            if (path != m_sourceVideoEdit->text().trimmed()) {
                m_embeddedFonts.clear();
            }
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
            m_outputFileEdit->setText(isSoft ? ensureMkvExtension(path) : path);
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
            startFfmpegProbe(true);
        }
    });
    connect(m_ffmpegPathEdit, &QLineEdit::editingFinished, this, [this]() {
        startFfmpegProbe(false);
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
    updateCodecUiOptions();
    updateCompatibilityHint();
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QTimer::singleShot(0, this, [this]() { startFfmpegProbe(false); });
    }
}

VideoExportDialog::~VideoExportDialog() {
    if (m_probeProcess && m_probeProcess->state() != QProcess::NotRunning) {
        m_probeStage = ProbeStage::Idle;
        m_probeProcess->kill();
        m_probeProcess->waitForFinished(1000);
    }
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_userCancelled = true;
        m_process->kill();
        m_process->waitForFinished(1500);
    }
    cleanupTempFiles();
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

QString VideoExportDialog::mapPresetForCodec(const QString& vcodec, const QString& uiPreset) {
    if (vcodec == QLatin1String("h264_nvenc") || vcodec == QLatin1String("hevc_nvenc")) {
        if (uiPreset == QLatin1String("ultrafast")) return QStringLiteral("p1");
        if (uiPreset == QLatin1String("veryfast")) return QStringLiteral("p2");
        if (uiPreset == QLatin1String("fast")) return QStringLiteral("p3");
        if (uiPreset == QLatin1String("slow")) return QStringLiteral("p6");
        return QStringLiteral("p4");
    }
    if (vcodec == QLatin1String("h264_qsv")) {
        // Intel QuickSync rejects libx264's "ultrafast"; clamp to "veryfast"
        if (uiPreset == QLatin1String("ultrafast") || uiPreset == QLatin1String("veryfast")) {
            return QStringLiteral("veryfast");
        }
        if (uiPreset == QLatin1String("fast")) return QStringLiteral("fast");
        if (uiPreset == QLatin1String("slow")) return QStringLiteral("slow");
        return QStringLiteral("medium");
    }
    if (vcodec == QLatin1String("h264_amf")) {
        if (uiPreset == QLatin1String("ultrafast") || uiPreset == QLatin1String("veryfast")) {
            return QStringLiteral("speed");
        }
        if (uiPreset == QLatin1String("slow")) return QStringLiteral("quality");
        return QStringLiteral("balanced");
    }
    return uiPreset;
}

bool VideoExportDialog::isHardwareCodec(const QString& vcodec) {
    return vcodec != QLatin1String("libx264") && vcodec != QLatin1String("libx265");
}

QString VideoExportDialog::ensureMkvExtension(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    if (trimmed.endsWith(QStringLiteral(".mkv"), Qt::CaseInsensitive)) {
        return trimmed;
    }
    const QFileInfo fi(trimmed);
    const QString suffix = fi.suffix();
    if (suffix.isEmpty()) {
        return trimmed + QStringLiteral(".mkv");
    }
    return trimmed.chopped(suffix.size() + 1) + QStringLiteral(".mkv");
}

QString VideoExportDialog::checkContainerAudioCompatibility(
    ExportMode mode,
    const QString& sourcePath,
    const QString& outputPath,
    const QString& audioMode
) {
    const QString src = sourcePath.trimmed();
    const QString out = outputPath.trimmed();
    if (mode == ExportMode::SoftsubMkvMux) {
        if (!out.isEmpty() && !out.endsWith(QStringLiteral(".mkv"), Qt::CaseInsensitive)) {
            return QStringLiteral(
                "Softsub MKV Mux requires a .mkv output container (.mp4 cannot mux raw ASS tracks). "
                "Output extension will be corrected to .mkv before export."
            );
        }
        return {};
    }

    if (audioMode == QLatin1String("copy") &&
        out.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive) &&
        (src.endsWith(QStringLiteral(".mkv"), Qt::CaseInsensitive) ||
         src.endsWith(QStringLiteral(".webm"), Qt::CaseInsensitive))) {
        const QString ext = src.endsWith(QStringLiteral(".webm"), Qt::CaseInsensitive)
                                ? QStringLiteral(".webm")
                                : QStringLiteral(".mkv");
        return QStringLiteral(
            "Compatibility tip: Source is %1 and output is .mp4 with Audio Copy. "
            "MKV/WebM audio (FLAC, Opus, PCM, DTS) often fails in MP4 — switching Audio to \"Encode AAC 192 kbps\" is recommended."
        ).arg(ext);
    }
    return {};
}

void VideoExportDialog::setExportMode(ExportMode mode) {
    if (m_modeCombo) {
        m_modeCombo->setCurrentIndex(static_cast<int>(mode));
    }
}

void VideoExportDialog::setOutputFilePath(const QString& path) {
    if (m_outputFileEdit) {
        m_outputFileEdit->setText(path);
    }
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

void VideoExportDialog::setEmbeddedFonts(const std::vector<media::EmbeddedFontInfo>& fonts) {
    m_embeddedFonts = fonts;
}

QStringList VideoExportDialog::buildFfmpegArguments(
    const QString& tempAssPath,
    const QString& fontsDirPath
) const {
    QStringList args;
    args << QStringLiteral("-y")
         << QStringLiteral("-hide_banner")
         << QStringLiteral("-nostats")
         << QStringLiteral("-progress") << QStringLiteral("pipe:1");

    const bool isSoft = (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::SoftsubMkvMux));
    const QString vcodec = m_videoCodecCombo->currentData().toString();
    if (!isSoft && vcodec == QStringLiteral("h264_vaapi")) {
        args << QStringLiteral("-vaapi_device")
             << (m_probedVaapiDevice.isEmpty() ? QStringLiteral("/dev/dri/renderD128") : m_probedVaapiDevice);
    }

    // Fast input-side seeking with -copyts keeps original PTS so libass subtitles align accurately
    if (!isSoft && m_rangeRenderCheck && m_rangeRenderCheck->isChecked()) {
        const auto startOpt = core::AssTime::parse(m_rangeStartEdit->text().trimmed().toStdString());
        const auto endOpt = core::AssTime::parse(m_rangeEndEdit->text().trimmed().toStdString());
        if (startOpt && endOpt && endOpt->milliseconds() > startOpt->milliseconds()) {
            args << QStringLiteral("-ss") << QString::number(static_cast<double>(startOpt->milliseconds()) / 1000.0, 'f', 3)
                 << QStringLiteral("-copyts")
                 << QStringLiteral("-to") << QString::number(static_cast<double>(endOpt->milliseconds()) / 1000.0, 'f', 3);
        }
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
        const QString escapedAss = escapePathForFfmpegFilter(tempAssPath);
        QString assFilter = QStringLiteral("ass=filename=%1").arg(escapedAss);
        if (!fontsDirPath.isEmpty()) {
            assFilter += QStringLiteral(":fontsdir=%1").arg(escapePathForFfmpegFilter(fontsDirPath));
        }

        const int qualityVal = m_crfSpin->value();
        const QString qualityStr = QString::number(qualityVal);
        const QString uiPreset = m_presetCombo->currentText();
        const QString mappedPreset = mapPresetForCodec(vcodec, uiPreset);

        if (vcodec == QStringLiteral("h264_vaapi")) {
            args << QStringLiteral("-vf")
                 << QStringLiteral("%1,format=nv12,hwupload").arg(assFilter)
                 << QStringLiteral("-c:v") << vcodec
                 << QStringLiteral("-qp") << qualityStr;
        } else {
            args << QStringLiteral("-vf") << assFilter
                 << QStringLiteral("-c:v") << vcodec;
            if (vcodec == QStringLiteral("h264_nvenc") || vcodec == QStringLiteral("hevc_nvenc")) {
                args << QStringLiteral("-rc") << QStringLiteral("vbr")
                     << QStringLiteral("-cq") << qualityStr
                     << QStringLiteral("-b:v") << QStringLiteral("0")
                     << QStringLiteral("-preset") << mappedPreset
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else if (vcodec == QStringLiteral("h264_qsv")) {
                args << QStringLiteral("-global_quality") << qualityStr
                     << QStringLiteral("-preset") << mappedPreset
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else if (vcodec == QStringLiteral("h264_amf")) {
                args << QStringLiteral("-rc") << QStringLiteral("cqp")
                     << QStringLiteral("-qp_i") << qualityStr
                     << QStringLiteral("-qp_p") << qualityStr
                     << QStringLiteral("-quality") << mappedPreset
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else if (vcodec == QStringLiteral("h264_videotoolbox")) {
                const int vtQuality = std::clamp(100 - (qualityVal - 12) * 3, 25, 95);
                args << QStringLiteral("-q:v") << QString::number(vtQuality)
                     << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
            } else {
                args << QStringLiteral("-crf") << qualityStr
                     << QStringLiteral("-preset") << mappedPreset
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
    cleanupTempFiles();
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

void VideoExportDialog::updateCompatibilityHint() {
    if (!m_compatWarningLabel || !m_modeCombo || !m_sourceVideoEdit || !m_outputFileEdit || !m_audioModeCombo) {
        return;
    }
    const auto mode = static_cast<ExportMode>(m_modeCombo->currentIndex());
    const QString warning = checkContainerAudioCompatibility(
        mode,
        m_sourceVideoEdit->text(),
        m_outputFileEdit->text(),
        m_audioModeCombo->currentData().toString()
    );
    m_compatWarningLabel->setText(warning);
    m_compatWarningLabel->setVisible(!warning.isEmpty());
}

void VideoExportDialog::updateCodecUiOptions() {
    if (!m_videoCodecCombo || !m_crfSpin || !m_presetCombo) {
        return;
    }
    const QString vcodec = m_videoCodecCombo->currentData().toString();
    if (vcodec == QLatin1String("h264_nvenc") || vcodec == QLatin1String("hevc_nvenc")) {
        m_crfSpin->setSuffix(QStringLiteral(" CQ"));
        m_presetCombo->setEnabled(true);
        m_presetCombo->setToolTip(QStringLiteral("Mapped to NVENC presets p1 (fastest) through p6 (highest quality)"));
    } else if (vcodec == QLatin1String("h264_qsv")) {
        m_crfSpin->setSuffix(QStringLiteral(" ICQ"));
        m_presetCombo->setEnabled(true);
        m_presetCombo->setToolTip(QStringLiteral("Intel QuickSync speed preset (ultrafast maps to veryfast)"));
    } else if (vcodec == QLatin1String("h264_amf")) {
        m_crfSpin->setSuffix(QStringLiteral(" QP"));
        m_presetCombo->setEnabled(true);
        m_presetCombo->setToolTip(QStringLiteral("Mapped to AMF -quality (speed / balanced / quality)"));
    } else if (vcodec == QLatin1String("h264_vaapi")) {
        m_crfSpin->setSuffix(QStringLiteral(" QP"));
        m_presetCombo->setEnabled(false);
        m_presetCombo->setToolTip(QStringLiteral("VA-API hardware encoding does not use x264 speed presets"));
    } else if (vcodec == QLatin1String("h264_videotoolbox")) {
        m_crfSpin->setSuffix(QStringLiteral(" Q"));
        m_presetCombo->setEnabled(false);
        m_presetCombo->setToolTip(QStringLiteral("Apple VideoToolbox does not use x264 speed presets"));
    } else {
        m_crfSpin->setSuffix(QStringLiteral(" CRF"));
        m_presetCombo->setEnabled(true);
        m_presetCombo->setToolTip(QStringLiteral("CPU encoder speed vs compression efficiency preset"));
    }
}

QHash<QString, VideoExportDialog::FfmpegProbeResult>& VideoExportDialog::probeCache() {
    static QHash<QString, FfmpegProbeResult> cache;
    return cache;
}

void VideoExportDialog::startFfmpegProbe(bool forceRefresh) {
    if (!m_probeProcess || !m_ffmpegPathEdit) {
        return;
    }
    const QString ffPath = m_ffmpegPathEdit->text().trimmed();
    if (ffPath.isEmpty()) {
        return;
    }
    if (m_probeProcess->state() != QProcess::NotRunning) {
        m_probeStage = ProbeStage::Idle;
        m_probeProcess->kill();
        m_probeProcess->waitForFinished(500);
    }

    auto& cache = probeCache();
    if (!forceRefresh && cache.contains(ffPath)) {
        applyProbeResult(cache.value(ffPath));
        return;
    }

    m_probeBinaryPath = ffPath;
    m_pendingProbe = FfmpegProbeResult{};
    m_pendingHwSmokeQueue.clear();
    m_currentSmokeCodec.clear();
    m_probeStage = ProbeStage::Encoders;
    m_probeProcess->start(ffPath, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
}

void VideoExportDialog::advanceFfmpegProbe() {
    while (!m_pendingHwSmokeQueue.isEmpty()) {
        const QString codec = m_pendingHwSmokeQueue.takeFirst();
        if (codec == QLatin1String("h264_vaapi")) {
            const QString dev = findReadableVaapiDevice();
            if (dev.isEmpty()) {
                m_pendingProbe.unavailableReasons.insert(
                    codec,
                    QStringLiteral("No readable VA-API render node (/dev/dri/renderD128..131)")
                );
                continue;
            }
            m_pendingProbe.vaapiDevice = dev;
        }

        m_currentSmokeCodec = codec;
        m_probeStage = ProbeStage::HwSmokeTest;
        QStringList smokeArgs;
        smokeArgs << QStringLiteral("-hide_banner")
                  << QStringLiteral("-loglevel") << QStringLiteral("error");
        if (codec == QLatin1String("h264_vaapi")) {
            smokeArgs << QStringLiteral("-vaapi_device") << m_pendingProbe.vaapiDevice;
        }
        smokeArgs << QStringLiteral("-f") << QStringLiteral("lavfi")
                  << QStringLiteral("-i") << QStringLiteral("nullsrc=s=256x256:d=0.1")
                  << QStringLiteral("-frames:v") << QStringLiteral("1");
        if (codec == QLatin1String("h264_vaapi")) {
            smokeArgs << QStringLiteral("-vf") << QStringLiteral("format=nv12,hwupload");
        }
        smokeArgs << QStringLiteral("-c:v") << codec
                  << QStringLiteral("-f") << QStringLiteral("null")
                  << QStringLiteral("-");
        m_probeProcess->start(m_probeBinaryPath, smokeArgs);
        return;
    }

    m_probeStage = ProbeStage::Idle;
    probeCache().insert(m_probeBinaryPath, m_pendingProbe);
    applyProbeResult(m_pendingProbe);
}

void VideoExportDialog::handleProbeFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (m_probeStage == ProbeStage::Idle) {
        return;
    }
    const QString out = QString::fromUtf8(m_probeProcess->readAllStandardOutput());
    const QString err = QString::fromUtf8(m_probeProcess->readAllStandardError()).trimmed();

    if (m_probeStage == ProbeStage::Encoders) {
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            m_pendingProbe.ffmpegFound = false;
            m_probeStage = ProbeStage::Idle;
            applyProbeResult(m_pendingProbe);
            return;
        }
        m_pendingProbe.ffmpegFound = true;
        const QSet<QString> compiled = parseCompiledVideoEncoders(out);
        for (int i = 0; i < m_videoCodecCombo->count(); ++i) {
            const QString codec = m_videoCodecCombo->itemData(i).toString();
            if (!compiled.contains(codec)) {
                m_pendingProbe.unavailableReasons.insert(
                    codec,
                    QStringLiteral("Not compiled in this FFmpeg build")
                );
            } else if (!isHardwareCodec(codec)) {
                m_pendingProbe.availableEncoders.insert(codec);
            } else {
                m_pendingHwSmokeQueue.push_back(codec);
            }
        }
        m_probeStage = ProbeStage::Filters;
        m_probeProcess->start(m_probeBinaryPath, {QStringLiteral("-hide_banner"), QStringLiteral("-filters")});
        return;
    }

    if (m_probeStage == ProbeStage::Filters) {
        m_pendingProbe.hasAssFilter = (exitStatus == QProcess::NormalExit && exitCode == 0)
            ? parseHasAssFilter(out)
            : true;
        advanceFfmpegProbe();
        return;
    }

    if (m_probeStage == ProbeStage::HwSmokeTest) {
        if (exitStatus == QProcess::NormalExit && exitCode == 0) {
            m_pendingProbe.availableEncoders.insert(m_currentSmokeCodec);
        } else {
            const QString firstLine = err.section(QLatin1Char('\n'), 0, 0).trimmed();
            m_pendingProbe.unavailableReasons.insert(
                m_currentSmokeCodec,
                firstLine.isEmpty()
                    ? QStringLiteral("No compatible GPU/driver detected")
                    : QStringLiteral("Hardware probe failed: %1").arg(firstLine)
            );
        }
        advanceFfmpegProbe();
    }
}

void VideoExportDialog::applyProbeResult(const FfmpegProbeResult& result) {
    m_probeHasAssFilter = result.hasAssFilter;
    if (!result.vaapiDevice.isEmpty()) {
        m_probedVaapiDevice = result.vaapiDevice;
    }

    auto* itemModel = qobject_cast<QStandardItemModel*>(m_videoCodecCombo->model());
    for (int i = 0; i < m_videoCodecCombo->count(); ++i) {
        const QString codec = m_videoCodecCombo->itemData(i).toString();
        const QString baseLabel = m_videoCodecCombo->itemData(i, kRoleBaseLabel).toString();
        if (!result.ffmpegFound) {
            m_videoCodecCombo->setItemText(i, baseLabel);
            m_videoCodecCombo->setItemData(i, QString(), Qt::ToolTipRole);
            if (itemModel) {
                if (auto* it = itemModel->item(i)) it->setEnabled(true);
            }
            continue;
        }
        const bool ok = result.availableEncoders.contains(codec);
        m_videoCodecCombo->setItemText(i, ok ? baseLabel : QStringLiteral("%1 [Unavailable]").arg(baseLabel));
        m_videoCodecCombo->setItemData(
            i,
            ok ? QStringLiteral("Verified available in this FFmpeg build")
               : result.unavailableReasons.value(codec, QStringLiteral("Unavailable in this FFmpeg build")),
            Qt::ToolTipRole
        );
        if (itemModel) {
            if (auto* it = itemModel->item(i)) it->setEnabled(ok);
        }
    }

    if (result.ffmpegFound) {
        const QString curCodec = m_videoCodecCombo->currentData().toString();
        if (!result.availableEncoders.contains(curCodec)) {
            const int x264Idx = m_videoCodecCombo->findData(QStringLiteral("libx264"));
            if (x264Idx >= 0 && result.availableEncoders.contains(QStringLiteral("libx264"))) {
                m_videoCodecCombo->setCurrentIndex(x264Idx);
            } else {
                for (int i = 0; i < m_videoCodecCombo->count(); ++i) {
                    if (result.availableEncoders.contains(m_videoCodecCombo->itemData(i).toString())) {
                        m_videoCodecCombo->setCurrentIndex(i);
                        break;
                    }
                }
            }
        }
        if (!result.hasAssFilter) {
            m_statusLabel->setText(
                QStringLiteral("Warning: Selected FFmpeg lacks the 'ass' (libass) filter — Hardsub Burn-In is unavailable.")
            );
        }
    } else {
        m_statusLabel->setText(
            QStringLiteral("FFmpeg executable not found — click 'Locate...' to choose ffmpeg.")
        );
    }
    updateCodecUiOptions();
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

bool VideoExportDialog::stageEmbeddedFonts(const QString& jobId) {
    if (m_embeddedFonts.empty()) {
        return false;
    }
    const QString fontsDir = QDir::tempPath() + QStringLiteral("/takari_fonts_%1").arg(jobId);
    if (!QDir().mkpath(fontsDir)) {
        return false;
    }

    int written = 0;
    for (size_t i = 0; i < m_embeddedFonts.size(); ++i) {
        const auto& ef = m_embeddedFonts[i];
        if (ef.fontData.empty()) {
            continue;
        }
        QString safeName = QFileInfo(ef.filename).fileName().trimmed();
        if (safeName.isEmpty()) {
            safeName = QStringLiteral("font_%1.ttf").arg(static_cast<qulonglong>(i));
        }
        QString destPath = fontsDir + QLatin1Char('/') + safeName;
        if (QFileInfo::exists(destPath)) {
            destPath = fontsDir + QLatin1Char('/') + QStringLiteral("%1_%2").arg(static_cast<qulonglong>(i)).arg(safeName);
        }
        QFile f(destPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(ef.fontData.data(), static_cast<qint64>(ef.fontData.size()));
            f.close();
            ++written;
        }
    }

    if (written <= 0) {
        QDir(fontsDir).removeRecursively();
        return false;
    }
    m_tempFontsDir = fontsDir;
    return true;
}

void VideoExportDialog::startExport() {
    const QString srcPath = m_sourceVideoEdit->text().trimmed();
    QString outPath = m_outputFileEdit->text().trimmed();
    const QString ffPath = m_ffmpegPathEdit->text().trimmed();
    const bool isSoft = (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::SoftsubMkvMux));

    if (srcPath.isEmpty() || !QFileInfo::exists(srcPath)) {
        QMessageBox::warning(this, QStringLiteral("Source Video Missing"), QStringLiteral("Please select an existing source video file."));
        return;
    }
    if (outPath.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Output Path Missing"), QStringLiteral("Please choose an output destination file."));
        return;
    }
    if (isSoft && !outPath.endsWith(QStringLiteral(".mkv"), Qt::CaseInsensitive)) {
        const QString corrected = ensureMkvExtension(outPath);
        if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
            const auto reply = QMessageBox::question(
                this,
                QStringLiteral("MKV Container Required"),
                QStringLiteral(
                    "Softsub MKV Mux requires a .mkv output container (MP4 does not support lossless ASS copy).\n\n"
                    "Switch output file to:\n%1?"
                ).arg(corrected),
                QMessageBox::Yes | QMessageBox::Cancel,
                QMessageBox::Yes
            );
            if (reply != QMessageBox::Yes) {
                return;
            }
        }
        outPath = corrected;
        m_outputFileEdit->setText(outPath);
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
    if (!isSoft && !m_probeHasAssFilter) {
        QMessageBox::warning(
            this,
            QStringLiteral("Missing libass Filter"),
            QStringLiteral("The selected FFmpeg binary does not include the 'ass' (libass) filter required for Hardsub Burn-In.")
        );
        return;
    }

    cleanupTempFiles();
    const QString jobId = QUuid::createUuid().toString(QUuid::Id128);
    m_tempAssPath = QDir::tempPath() + QStringLiteral("/takari_export_%1.ass").arg(jobId);
    QFile tempFile(m_tempAssPath);
    if (!tempFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::critical(this, QStringLiteral("Temp File Error"), QStringLiteral("Could not write temporary ASS script for FFmpeg."));
        return;
    }
    tempFile.write(m_assUtf8);
    tempFile.close();

    bool stagedFonts = false;
    if (!isSoft) {
        stagedFonts = stageEmbeddedFonts(jobId);
    }

    const QStringList args = buildFfmpegArguments(m_tempAssPath, m_tempFontsDir);

    m_logView->clear();
    if (stagedFonts) {
        m_logView->appendPlainText(
            QStringLiteral("[FONTS] Staged %1 embedded MKV font(s) to %2")
                .arg(static_cast<qulonglong>(m_embeddedFonts.size()))
                .arg(m_tempFontsDir)
        );
    }
    m_logView->appendPlainText(QStringLiteral("$ %1 %2").arg(ffPath, args.join(QLatin1Char(' '))));
    m_activeFfmpegPath = ffPath;
    m_stdoutBuffer.clear();
    m_lastSpeedText.clear();
    m_userCancelled = false;
    m_fallbackAttempted = false;
    m_openFolderBtn->setEnabled(false);

    m_activeRangeStartMs = 0;
    m_activeDurationMs = m_mediaDurationMs;
    if (!isSoft && m_rangeRenderCheck && m_rangeRenderCheck->isChecked()) {
        const auto startOpt = core::AssTime::parse(m_rangeStartEdit->text().trimmed().toStdString());
        const auto endOpt = core::AssTime::parse(m_rangeEndEdit->text().trimmed().toStdString());
        if (startOpt && endOpt && endOpt->milliseconds() > startOpt->milliseconds()) {
            m_activeRangeStartMs = startOpt->milliseconds();
            m_activeDurationMs = endOpt->milliseconds() - m_activeRangeStartMs;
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
    cleanupTempFiles();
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
            // Subtract m_activeRangeStartMs because -copyts reports absolute timestamps during range renders
            const int64_t elapsedMs = std::max<int64_t>(0, outMs - m_activeRangeStartMs);
            const int pct = std::clamp(
                static_cast<int>((elapsedMs * 100) / denomMs),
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
                    .arg(QString::fromStdString(core::AssTime(elapsedMs).toString()),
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
    if (m_userCancelled) {
        setRunningState(false);
        cleanupTempFiles();
        return;
    }

    const bool isSoft = (m_modeCombo->currentIndex() == static_cast<int>(ExportMode::SoftsubMkvMux));
    const QString curCodec = m_videoCodecCombo->currentData().toString();
    const bool failed = (exitStatus != QProcess::NormalExit || exitCode != 0);

    // Graceful automatic fallback to CPU libx264 if a hardware encoder fails at runtime
    if (failed && !isSoft && isHardwareCodec(curCodec) &&
        !m_fallbackAttempted && m_cpuFallbackCheck && m_cpuFallbackCheck->isChecked()) {
        const int x264Idx = m_videoCodecCombo->findData(QStringLiteral("libx264"));
        if (x264Idx >= 0 && !m_tempAssPath.isEmpty()) {
            m_fallbackAttempted = true;
            m_logView->appendPlainText(
                QStringLiteral("[FALLBACK] Hardware encoder '%1' failed (exit code %2). Retrying with H.264 CPU (libx264)...")
                    .arg(curCodec)
                    .arg(exitCode)
            );
            m_videoCodecCombo->setCurrentIndex(x264Idx);
            const QStringList fallbackArgs = buildFfmpegArguments(m_tempAssPath, m_tempFontsDir);
            m_logView->appendPlainText(QStringLiteral("$ %1 %2").arg(m_activeFfmpegPath, fallbackArgs.join(QLatin1Char(' '))));
            m_stdoutBuffer.clear();
            m_lastSpeedText.clear();
            m_statusLabel->setText(QStringLiteral("Hardware encoder failed — retrying with H.264 CPU (libx264)..."));
            m_progressBar->setValue(0);
            m_process->start(m_activeFfmpegPath, fallbackArgs);
            return;
        }
    }

    setRunningState(false);
    cleanupTempFiles();

    m_progressBar->setRange(0, 100);
    if (!failed) {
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

void VideoExportDialog::cleanupTempFiles() {
    if (!m_tempAssPath.isEmpty()) {
        QFile::remove(m_tempAssPath);
        m_tempAssPath.clear();
    }
    if (!m_tempFontsDir.isEmpty()) {
        QDir(m_tempFontsDir).removeRecursively();
        m_tempFontsDir.clear();
    }
}

} // namespace aegicut::ui

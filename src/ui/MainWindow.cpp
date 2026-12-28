#include "ui/MainWindow.hpp"

#include "core/TimelineOps.hpp"
#include "ui/UndoCommands.hpp"

#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QTextEdit>
#include <QToolBar>
#include <QUrl>

#include <algorithm>
#include <cstdlib>

static void initAegiCutQtResources() {
    Q_INIT_RESOURCE(resources);
}

namespace aegicut::ui {

namespace {

bool isSubtitleExtension(const QString& suffixLower) {
    return suffixLower == QLatin1String("ass") || suffixLower == QLatin1String("ssa");
}

bool isMediaExtension(const QString& suffixLower) {
    static const QStringList kExts = {
        QStringLiteral("mkv"), QStringLiteral("mp4"), QStringLiteral("webm"),
        QStringLiteral("mov"), QStringLiteral("avi"), QStringLiteral("ts"),
        QStringLiteral("m2ts"), QStringLiteral("flv"), QStringLiteral("wmv"),
        QStringLiteral("mp3"), QStringLiteral("flac"), QStringLiteral("wav"),
        QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("m4a"),
        QStringLiteral("aac"), QStringLiteral("ac3")
    };
    return kExts.contains(suffixLower);
}

} // namespace

void initUiResources() {
    static const bool initialized = []() {
        initAegiCutQtResources();
        return true;
    }();
    (void)initialized;
}

QString loadPremiereDarkStyleSheet() {
    initUiResources();
    QFile qssFile(QStringLiteral(":/themes/premiere_dark.qss"));
    if (qssFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(qssFile.readAll());
    }
    return {};
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    initUiResources();
    setDockNestingEnabled(true);
    setAcceptDrops(true);
    resize(1440, 900);

    m_model = new SubtitleTableModel(this);
    m_undoStack = new QUndoStack(this);
    m_audioExtractor = new media::AudioWaveformExtractor(this);

    m_assSyncTimer = new QTimer(this);
    m_assSyncTimer->setSingleShot(true);
    m_assSyncTimer->setInterval(60);
    connect(m_assSyncTimer, &QTimer::timeout, this, &MainWindow::syncLiveAssToPlayer);

    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setInterval(60'000);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::performAutosave);
    m_autosaveTimer->start();

    setupDockWorkspace();
    setupMenusAndToolbar();
    resetPremiereLayout();

    connect(m_undoStack, &QUndoStack::cleanChanged, this, [this](bool) {
        updateWindowTitle();
    });
    connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
        scheduleLiveAssSync();
        if (m_subtitleGrid && m_subtitleGrid->currentIndex().row() == row) {
            if (const auto* ev = m_model->eventAt(row)) {
                m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
            }
        }
    });
    connect(m_model, &SubtitleTableModel::documentReset, this, &MainWindow::scheduleLiveAssSync);
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &MainWindow::scheduleLiveAssSync);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &MainWindow::scheduleLiveAssSync);

    connect(m_audioExtractor, &media::AudioWaveformExtractor::analysisStarted, this, [this](const QString& path) {
        statusBar()->showMessage(QStringLiteral("Analyzing audio waveform, FFT spectrum & video frame index: %1...")
                                     .arg(QFileInfo(path).fileName()));
    });
    connect(m_audioExtractor, &media::AudioWaveformExtractor::analysisFinished, this,
            [this](std::shared_ptr<media::AudioAnalysisData> data) {
                const size_t kfCount = data ? data->keyframeTimesMs.size() : 0;
                const size_t frameCount = data ? data->frameTimesMs.size() : 0;
                const int fontCount = data ? static_cast<int>(data->embeddedFonts.size()) : 0;

                if (data) {
                    core::FrameTimeIndex frameIdx(data->frameTimesMs, data->keyframeTimesMs);
                    const bool isVfr = frameIdx.isVfr();
                    m_programMonitor->setFrameTimeIndex(std::move(frameIdx));
                    m_programMonitor->setEmbeddedFontCount(fontCount);

                    // Populate audio track selector from FFmpeg metadata if libmpv hasn't populated it yet
                    if (m_programMonitor->audioTrackCombo()->count() == 0 && !data->audioTracks.empty()) {
                        QVector<media::AudioTrackInfo> tracks;
                        tracks.reserve(static_cast<qsizetype>(data->audioTracks.size()));
                        for (const auto& t : data->audioTracks) {
                            tracks.push_back(t);
                        }
                        m_programMonitor->setAudioTracks(tracks, data->activeAudioTrackId);
                    }

                    m_timeline->setAudioAnalysis(std::move(data));

                    QString msg = QStringLiteral("Media ready: %1 frames (%2), %3 keyframes")
                                      .arg(frameCount)
                                      .arg(isVfr ? QStringLiteral("VFR") : QStringLiteral("CFR"))
                                      .arg(kfCount);
                    if (fontCount > 0) {
                        msg += QStringLiteral(", %1 MKV embedded font%2")
                                   .arg(fontCount)
                                   .arg(fontCount == 1 ? QString() : QStringLiteral("s"));
                    }
                    statusBar()->showMessage(msg, 5000);
                } else {
                    m_timeline->setAudioAnalysis(nullptr);
                }
            });
    connect(m_audioExtractor, &media::AudioWaveformExtractor::analysisFailed, this, [this](const QString& err) {
        statusBar()->showMessage(err, 5000);
    });

    if (qApp) {
        qApp->installEventFilter(this);
    }

    selectRow(0);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("AegiCut Ready | Premiere Pro Shortcuts Active (Space/J/K/L, V/C/S, [/], Ctrl+K, M)"));
}

MainWindow::~MainWindow() {
    if (qApp) {
        qApp->removeEventFilter(this);
    }
    if (m_assSyncTimer) {
        m_assSyncTimer->stop();
        m_assSyncTimer->disconnect(this);
    }
    if (m_autosaveTimer) {
        m_autosaveTimer->stop();
        m_autosaveTimer->disconnect(this);
    }
    if (m_programMonitor) {
        m_programMonitor->disconnect(this);
    }
    if (m_timeline) {
        m_timeline->disconnect(this);
    }
    if (m_audioExtractor) {
        m_audioExtractor->disconnect(this);
        m_audioExtractor->cancel();
    }
    if (m_undoStack) {
        m_undoStack->disconnect(this);
    }
    if (m_model) {
        m_model->disconnect(this);
    }
    if (m_subtitleGrid && m_subtitleGrid->selectionModel()) {
        m_subtitleGrid->selectionModel()->disconnect(this);
    }
}

void MainWindow::setupDockWorkspace() {
    // Central: Program Monitor
    m_programMonitor = new ProgramMonitorPanel(this);
    setCentralWidget(m_programMonitor);

    // Left: Effect Controls (Inspector)
    m_effectControls = new EffectControlsPanel(m_model, m_undoStack, this);
    m_effectDock = new QDockWidget(QStringLiteral("Effect Controls"), this);
    m_effectDock->setObjectName(QStringLiteral("EffectControlsDock"));
    m_effectDock->setWidget(m_effectControls);
    m_effectDock->setMinimumWidth(290);

    // Right: Subtitle Grid (virtualized QTableView)
    m_subtitleGrid = new QTableView(this);
    m_subtitleGrid->setModel(m_model);
    m_subtitleGrid->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_subtitleGrid->setSelectionMode(QAbstractItemView::SingleSelection);
    m_subtitleGrid->setAlternatingRowColors(true);
    m_subtitleGrid->verticalHeader()->setVisible(false);
    m_subtitleGrid->verticalHeader()->setDefaultSectionSize(22);
    m_subtitleGrid->horizontalHeader()->setStretchLastSection(true);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColIndex, 44);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColLayer, 32);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColStart, 88);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColEnd, 88);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColDuration, 56);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColStyle, 90);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColActor, 80);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColCps, 48);

    m_gridDock = new QDockWidget(QStringLiteral("Subtitle Grid"), this);
    m_gridDock->setObjectName(QStringLiteral("SubtitleGridDock"));
    m_gridDock->setWidget(m_subtitleGrid);

    // Raw ASS Editor
    m_rawAssEditor = new RawAssEditorPanel(m_model, m_undoStack, this);
    m_rawEditorDock = new QDockWidget(QStringLiteral("Raw ASS Editor"), this);
    m_rawEditorDock->setObjectName(QStringLiteral("RawAssEditorDock"));
    m_rawEditorDock->setWidget(m_rawAssEditor);

    // Bottom: Multi-Track NLE Timeline
    m_timeline = new TimelinePanel(m_model, m_undoStack, this);
    m_timelineDock = new QDockWidget(QStringLiteral("Timeline"), this);
    m_timelineDock->setObjectName(QStringLiteral("TimelineDock"));
    m_timelineDock->setWidget(m_timeline);

    connect(m_subtitleGrid->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& current, const QModelIndex&) {
                onActiveRowChanged(current.isValid() ? current.row() : -1);
            });

    // Program Monitor <-> Timeline bidirectional sync
    connect(m_programMonitor, &ProgramMonitorPanel::positionChanged, this, [this](int64_t ms) {
        m_playheadMs = ms;
        m_timeline->setPlayheadMs(ms);
        if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs && ms >= m_loopOutMs && !m_programMonitor->isPaused()) {
            m_programMonitor->seekMs(m_loopInMs);
        }
    });
    connect(m_programMonitor, &ProgramMonitorPanel::mediaError, this, [this](const QString& err) {
        statusBar()->showMessage(QStringLiteral("Media Error: %1").arg(err), 8000);
    });
    connect(m_programMonitor, &ProgramMonitorPanel::audioTrackSelected, this, [this](int trackId) {
        if (m_programMonitor->videoWidget()) {
            m_programMonitor->videoWidget()->setAudioTrack(trackId);
        }
        if (!m_currentMediaPath.isEmpty()) {
            m_audioExtractor->analyzeFile(m_currentMediaPath, trackId);
            statusBar()->showMessage(
                QStringLiteral("Switched to Audio Track A%1 — updating waveform & FFT...").arg(trackId),
                4000
            );
        }
    });

    connect(m_timeline, &TimelinePanel::playheadScrubbed, this, [this](int64_t ms) {
        setPlayheadMs(ms);
    });
    connect(m_timeline, &TimelinePanel::rowSelected, this, &MainWindow::selectRow);
    connect(m_timeline, &TimelinePanel::razorSplitRequested, this, &MainWindow::handleRazorSplit);
    connect(m_timeline, &TimelinePanel::liveSplitAtPlayheadRequested, this, &MainWindow::liveSplitAtPlayhead);
    connect(m_timeline, &TimelinePanel::liveTrimStartRequested, this, &MainWindow::liveTrimStartAtPlayhead);
    connect(m_timeline, &TimelinePanel::liveTrimEndRequested, this, &MainWindow::liveTrimEndAtPlayhead);
    connect(m_timeline, &TimelinePanel::addMarkerOrTapRequested, this, &MainWindow::addMarkerOrTapKaraoke);
    connect(m_timeline, &TimelinePanel::splitAtMarkersRequested, this, &MainWindow::splitSelectedAtMarkers);
    connect(m_timeline, &TimelinePanel::karaokeTapModeToggled, this, [this](bool enabled) {
        if (enabled) {
            startKaraokeAutoSyllabify();
        } else {
            m_karaokeSession.reset();
            m_karaokeTargetRow = -1;
        }
    });
    connect(m_timeline, &TimelinePanel::karaokeAutoSyllabifyRequested, this, &MainWindow::startKaraokeAutoSyllabify);
    connect(m_timeline, &TimelinePanel::karaokeUndoTapRequested, this, &MainWindow::undoKaraokeTap);
    connect(m_timeline, &TimelinePanel::karaokeFinalizeRequested, this, &MainWindow::finalizeKaraokeTap);
}

void MainWindow::resetPremiereLayout() {
    addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
    addDockWidget(Qt::RightDockWidgetArea, m_gridDock);
    addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
    addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);

    splitDockWidget(m_rawEditorDock, m_gridDock, Qt::Vertical);

    m_effectDock->show();
    m_gridDock->show();
    m_rawEditorDock->show();
    m_timelineDock->show();
}

void MainWindow::setupMenusAndToolbar() {
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    auto* newAct = fileMenu->addAction(QStringLiteral("&New Script"), QKeySequence::New, this, [this]() {
        if (maybeSaveBeforeDiscard()) {
            newDocument();
        }
    });
    auto* openAct = fileMenu->addAction(QStringLiteral("&Open .ass/.ssa..."), QKeySequence::Open, this, [this]() {
        if (!maybeSaveBeforeDiscard()) {
            return;
        }
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Open Subtitle Script"),
            QString(),
            QStringLiteral("ASS/SSA Subtitles (*.ass *.ssa);;All Files (*)")
        );
        if (!path.isEmpty() && !openFile(path)) {
            QMessageBox::warning(this, QStringLiteral("Open Failed"), QStringLiteral("Could not open subtitle file."));
        }
    });
    auto* openMediaAct = fileMenu->addAction(
        QStringLiteral("Open &Video / Audio..."),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O),
        this,
        [this]() {
            const QString path = QFileDialog::getOpenFileName(
                this,
                QStringLiteral("Open Video or Audio Media"),
                QString(),
                QStringLiteral("Media Files (*.mkv *.mp4 *.webm *.mov *.avi *.ts *.m2ts *.mp3 *.flac *.wav *.ogg *.opus *.m4a);;All Files (*)")
            );
            if (!path.isEmpty() && !openMediaFile(path)) {
                QMessageBox::warning(this, QStringLiteral("Media Failed"), QStringLiteral("Could not load media file."));
            }
        }
    );
    auto* saveAct = fileMenu->addAction(QStringLiteral("&Save"), QKeySequence::Save, this, [this]() {
        if (m_currentFilePath.isEmpty()) {
            const QString path = QFileDialog::getSaveFileName(
                this,
                QStringLiteral("Save Subtitle Script"),
                QStringLiteral("untitled.ass"),
                QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
            );
            if (!path.isEmpty()) {
                saveFile(path);
            }
        } else {
            saveFile(m_currentFilePath);
        }
    });
    fileMenu->addAction(QStringLiteral("Save &As..."), QKeySequence::SaveAs, this, [this]() {
        const QString path = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Save Subtitle Script As"),
            m_currentFilePath.isEmpty() ? QStringLiteral("untitled.ass") : m_currentFilePath,
            QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
        );
        if (!path.isEmpty()) {
            saveFile(path);
        }
    });
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    auto* editMenu = menuBar()->addMenu(QStringLiteral("&Edit"));
    auto* undoAct = m_undoStack->createUndoAction(this, QStringLiteral("&Undo"));
    undoAct->setShortcut(QKeySequence::Undo);
    auto* redoAct = m_undoStack->createRedoAction(this, QStringLiteral("&Redo"));
    redoAct->setShortcuts({QKeySequence::Redo, QKeySequence(Qt::CTRL | Qt::Key_Y)});
    editMenu->addAction(undoAct);
    editMenu->addAction(redoAct);
    editMenu->addSeparator();
    auto* insertAct = editMenu->addAction(QStringLiteral("&Insert Line"), QKeySequence(Qt::CTRL | Qt::Key_I),
                                          this, &MainWindow::insertLineAfterSelected);
    auto* deleteAct = editMenu->addAction(QStringLiteral("&Delete Line"), QKeySequence::Delete,
                                          this, &MainWindow::deleteSelectedLine);
    editMenu->addSeparator();
    auto* addEditAct = editMenu->addAction(QStringLiteral("Add Edit / Split at Playhead"), QKeySequence(Qt::CTRL | Qt::Key_K),
                                           this, &MainWindow::liveSplitAtPlayhead);
    editMenu->addAction(QStringLiteral("Trim Start & Cut Previous Overlap  [ / Q"), this, &MainWindow::liveTrimStartAtPlayhead);
    editMenu->addAction(QStringLiteral("Trim End & Discard Right Tail  ] / W"), this, &MainWindow::liveTrimEndAtPlayhead);
    editMenu->addAction(QStringLiteral("Split Active Clip at All Markers"), this, &MainWindow::splitSelectedAtMarkers);

    auto* playbackMenu = menuBar()->addMenu(QStringLiteral("&Playback"));
    playbackMenu->addAction(QStringLiteral("Play / Pause (Space)"), this, [this]() {
        m_programMonitor->togglePlayPause();
    });
    playbackMenu->addAction(QStringLiteral("Previous Keyframe"), QKeySequence(Qt::CTRL | Qt::Key_Left), this, [this]() {
        jumpToAdjacentKeyframe(-1);
    });
    playbackMenu->addAction(QStringLiteral("Next Keyframe"), QKeySequence(Qt::CTRL | Qt::Key_Right), this, [this]() {
        jumpToAdjacentKeyframe(1);
    });
    playbackMenu->addSeparator();

    auto* hwDecMenu = playbackMenu->addMenu(QStringLiteral("Hardware Decoding"));
    auto* hwDecGroup = new QActionGroup(this);
    hwDecGroup->setExclusive(true);

    auto* hwAutoCopy = hwDecMenu->addAction(QStringLiteral("Auto Copy (Recommended — 10-bit Safe)"));
    hwAutoCopy->setCheckable(true);
    hwAutoCopy->setChecked(true);
    hwDecGroup->addAction(hwAutoCopy);
    connect(hwAutoCopy, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::AutoCopy);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Auto Copy (recommended for Windows/10-bit)"), 3000);
    });

    auto* hwAutoSafe = hwDecMenu->addAction(QStringLiteral("Auto Safe (Zero-Copy GPU)"));
    hwAutoSafe->setCheckable(true);
    hwDecGroup->addAction(hwAutoSafe);
    connect(hwAutoSafe, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::AutoSafe);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Auto Safe"), 3000);
    });

    auto* hwSoftware = hwDecMenu->addAction(QStringLiteral("Software CPU (Fallback)"));
    hwSoftware->setCheckable(true);
    hwDecGroup->addAction(hwSoftware);
    connect(hwSoftware, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::Software);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Software CPU Fallback"), 3000);
    });

    auto* windowMenu = menuBar()->addMenu(QStringLiteral("&Window"));
    windowMenu->addAction(m_effectDock->toggleViewAction());
    windowMenu->addAction(m_rawEditorDock->toggleViewAction());
    windowMenu->addAction(m_gridDock->toggleViewAction());
    windowMenu->addAction(m_timelineDock->toggleViewAction());
    windowMenu->addSeparator();
    windowMenu->addAction(QStringLiteral("Reset Premiere Layout"), this, &MainWindow::resetPremiereLayout);

    auto* toolbar = addToolBar(QStringLiteral("Main"));
    toolbar->setMovable(false);
    toolbar->addAction(newAct);
    toolbar->addAction(openAct);
    toolbar->addAction(openMediaAct);
    toolbar->addAction(saveAct);
    toolbar->addSeparator();
    toolbar->addAction(undoAct);
    toolbar->addAction(redoAct);
    toolbar->addSeparator();
    toolbar->addAction(insertAct);
    toolbar->addAction(deleteAct);
    toolbar->addAction(addEditAct);
}

bool MainWindow::hasUnsavedChanges() const noexcept {
    return (m_undoStack && !m_undoStack->isClean()) || m_recoveredUnsaved;
}

QString MainWindow::recoveryDirectoryPath() const {
    if (!m_recoveryDirOverride.isEmpty()) {
        return m_recoveryDirOverride;
    }
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return appData + QStringLiteral("/autosave");
}

QString MainWindow::recoveryAssPath() const {
    return recoveryDirectoryPath() + QStringLiteral("/recovery.ass");
}

QString MainWindow::recoveryMetaPath() const {
    return recoveryDirectoryPath() + QStringLiteral("/recovery.meta");
}

void MainWindow::setRecoveryDirectoryOverride(const QString& dirPath) {
    m_recoveryDirOverride = dirPath;
}

bool MainWindow::performAutosave() {
    if (!hasUnsavedChanges() || !m_model) {
        return false;
    }
    QDir dir(recoveryDirectoryPath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }

    const std::string serialized = m_model->document().serialize();
    QSaveFile assFile(recoveryAssPath());
    if (!assFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    if (assFile.write(serialized.data(), static_cast<qint64>(serialized.size())) !=
            static_cast<qint64>(serialized.size()) ||
        !assFile.commit()) {
        assFile.cancelWriting();
        return false;
    }

    QSaveFile meta(recoveryMetaPath());
    if (meta.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        meta.write(m_currentFilePath.toUtf8());
        meta.commit();
    }
    return true;
}

void MainWindow::clearRecoveryFiles() {
    QFile::remove(recoveryAssPath());
    QFile::remove(recoveryMetaPath());
}

bool MainWindow::hasRecoveryFile() const {
    const QFileInfo fi(recoveryAssPath());
    return fi.exists() && fi.size() > 0;
}

bool MainWindow::restoreRecoveryFile() {
    if (!hasRecoveryFile()) {
        return false;
    }
    QFile assFile(recoveryAssPath());
    if (!assFile.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage(QStringLiteral("Recovery failed: cannot open backup file."), 5000);
        return false;
    }
    const QByteArray rawBytes = assFile.readAll();
    assFile.close();
    auto doc = core::AssDocument::parse(std::string_view(rawBytes.constData(), static_cast<size_t>(rawBytes.size())));

    QString originalPath;
    QFile meta(recoveryMetaPath());
    if (meta.open(QIODevice::ReadOnly | QIODevice::Text)) {
        originalPath = QString::fromUtf8(meta.readAll()).trimmed();
        meta.close();
    }

    m_model->setDocument(std::move(doc));
    m_undoStack->clear();
    m_currentFilePath = originalPath;
    m_recoveredUnsaved = true;
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Recovered unsaved session from auto-save backup. Press Ctrl+S to save."), 6000);
    return true;
}

void MainWindow::checkCrashRecovery() {
    if (!hasRecoveryFile()) {
        return;
    }
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("Recover Unsaved Session"),
        QStringLiteral("An auto-saved subtitle backup from a previous session was found.\nDo you want to restore it?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes
    );
    if (reply == QMessageBox::Yes) {
        restoreRecoveryFile();
    } else {
        clearRecoveryFiles();
    }
}

bool MainWindow::maybeSaveBeforeDiscard() {
    if (!hasUnsavedChanges()) {
        return true;
    }
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return true;
    }
    const QString docName = m_currentFilePath.isEmpty()
                                ? QStringLiteral("Untitled.ass")
                                : QFileInfo(m_currentFilePath).fileName();
    const auto choice = QMessageBox::warning(
        this,
        QStringLiteral("Unsaved Changes"),
        QStringLiteral("The subtitle script \"%1\" has unsaved changes.\nDo you want to save before continuing?").arg(docName),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save
    );
    if (choice == QMessageBox::Save) {
        QString targetPath = m_currentFilePath;
        if (targetPath.isEmpty()) {
            targetPath = QFileDialog::getSaveFileName(
                this,
                QStringLiteral("Save Subtitle Script"),
                QStringLiteral("untitled.ass"),
                QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
            );
            if (targetPath.isEmpty()) {
                return false;
            }
        }
        return saveFile(targetPath);
    }
    return choice == QMessageBox::Discard;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!event || !event->mimeData() || !event->mimeData()->hasUrls()) {
        return;
    }
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString ext = QFileInfo(url.toLocalFile()).suffix().toLower();
        if (isSubtitleExtension(ext) || isMediaExtension(ext)) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (!event || !event->mimeData() || !event->mimeData()->hasUrls()) {
        return;
    }

    QString subtitlePath;
    QString mediaPath;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString localPath = url.toLocalFile();
        const QString ext = QFileInfo(localPath).suffix().toLower();
        if (subtitlePath.isEmpty() && isSubtitleExtension(ext)) {
            subtitlePath = localPath;
        } else if (mediaPath.isEmpty() && isMediaExtension(ext)) {
            mediaPath = localPath;
        }
    }

    if (subtitlePath.isEmpty() && mediaPath.isEmpty()) {
        return;
    }

    if (!subtitlePath.isEmpty()) {
        if (maybeSaveBeforeDiscard()) {
            openFile(subtitlePath);
        }
    }
    if (!mediaPath.isEmpty()) {
        openMediaFile(mediaPath);
    }
    event->acceptProposedAction();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!maybeSaveBeforeDiscard()) {
        event->ignore();
        return;
    }
    clearRecoveryFiles();
    event->accept();
}

bool MainWindow::isTextInputFocused() const {
    QWidget* fw = focusWidget();
    if (!fw) {
        return false;
    }
    return qobject_cast<QPlainTextEdit*>(fw) != nullptr ||
           qobject_cast<QTextEdit*>(fw) != nullptr ||
           qobject_cast<QLineEdit*>(fw) != nullptr ||
           qobject_cast<QAbstractSpinBox*>(fw) != nullptr;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::KeyPress) {
        return QMainWindow::eventFilter(watched, event);
    }

    auto* targetWidget = qobject_cast<QWidget*>(watched);
    if (!targetWidget || (targetWidget != this && !isAncestorOf(targetWidget))) {
        return QMainWindow::eventFilter(watched, event);
    }

    if (isTextInputFocused()) {
        return QMainWindow::eventFilter(watched, event);
    }

    auto* ke = static_cast<QKeyEvent*>(event);
    const Qt::KeyboardModifiers mods = ke->modifiers();
    const bool noCtrlAlt = (mods & (Qt::ControlModifier | Qt::AltModifier)) == 0;

    if (!noCtrlAlt) {
        return QMainWindow::eventFilter(watched, event);
    }

    switch (ke->key()) {
        case Qt::Key_Space:
            m_programMonitor->togglePlayPause();
            return true;
        case Qt::Key_J:
            applyShuttleKey(-1);
            return true;
        case Qt::Key_K:
            applyShuttleKey(0);
            return true;
        case Qt::Key_L:
            applyShuttleKey(1);
            return true;
        case Qt::Key_Left:
            m_programMonitor->stepFrames((mods & Qt::ShiftModifier) ? -5 : -1);
            return true;
        case Qt::Key_Right:
            m_programMonitor->stepFrames((mods & Qt::ShiftModifier) ? 5 : 1);
            return true;
        case Qt::Key_V:
            m_timeline->setTool(TimelineTool::Select);
            statusBar()->showMessage(QStringLiteral("Tool: Selection [V]"), 1500);
            return true;
        case Qt::Key_C:
            m_timeline->setTool(TimelineTool::Razor);
            statusBar()->showMessage(QStringLiteral("Tool: Razor [C]"), 1500);
            return true;
        case Qt::Key_S:
            m_timeline->toggleSnapping();
            return true;
        case Qt::Key_M:
            addMarkerOrTapKaraoke();
            return true;
        case Qt::Key_BracketLeft:
        case Qt::Key_Q:
            liveTrimStartAtPlayhead();
            return true;
        case Qt::Key_BracketRight:
        case Qt::Key_W:
            if (m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
                finalizeKaraokeTap();
            } else {
                liveTrimEndAtPlayhead();
            }
            return true;
        case Qt::Key_Backspace:
            if (m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
                undoKaraokeTap();
                return true;
            }
            break;
        case Qt::Key_I:
            m_loopInMs = m_playheadMs;
            m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
            m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
            return true;
        case Qt::Key_O:
            m_loopOutMs = m_playheadMs;
            m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
            m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
            return true;
        case Qt::Key_Equal:
        case Qt::Key_Plus:
            m_timeline->zoomIn();
            return true;
        case Qt::Key_Minus:
            m_timeline->zoomOut();
            return true;
        case Qt::Key_Backslash:
            m_timeline->zoomToFit();
            return true;
        default:
            break;
    }

    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::jumpToAdjacentKeyframe(int direction) {
    if (!m_programMonitor || !m_programMonitor->videoWidget()) {
        return;
    }
    const auto& idx = m_programMonitor->videoWidget()->frameTimeIndex();
    if (const auto target = idx.nearestKeyframeMs(m_playheadMs, direction)) {
        setPlayheadMs(*target);
    }
}

void MainWindow::applyShuttleKey(int direction) {
    if (direction == 0) {
        m_shuttleStep = 0;
        m_programMonitor->setPaused(true);
        m_programMonitor->setPlaybackSpeed(1.0);
        return;
    }
    if (direction > 0) {
        m_shuttleStep = std::clamp(m_shuttleStep <= 0 ? 1 : m_shuttleStep + 1, 1, 3);
        const double speeds[3] = {1.0, 1.5, 2.0};
        m_programMonitor->setPlaybackSpeed(speeds[m_shuttleStep - 1]);
        m_programMonitor->setPaused(false);
    } else {
        // J steps backward cleanly when paused or slows forward playback
        if (!m_programMonitor->isPaused() && m_shuttleStep > 1) {
            --m_shuttleStep;
            const double speeds[3] = {1.0, 1.5, 2.0};
            m_programMonitor->setPlaybackSpeed(speeds[m_shuttleStep - 1]);
        } else {
            m_shuttleStep = 0;
            m_programMonitor->stepFrames(-5);
        }
    }
}

void MainWindow::newDocument() {
    m_model->setDocument(core::AssDocument::createDefault());
    m_undoStack->clear();
    m_currentFilePath.clear();
    m_recoveredUnsaved = false;
    m_timeline->clearMarkers();
    m_karaokeSession.reset();
    clearRecoveryFiles();
    selectRow(0);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("New ASS document created"), 3000);
}

bool MainWindow::openFile(const QString& filePath) {
    std::string err;
    auto doc = core::AssDocument::loadFromFile(filePath.toStdString(), &err);
    if (!doc) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }

    m_model->setDocument(std::move(*doc));
    m_undoStack->clear();
    m_currentFilePath = filePath;
    m_recoveredUnsaved = false;
    clearRecoveryFiles();

    if (const auto rx = m_model->document().scriptInfo("PlayResX")) {
        if (const auto ry = m_model->document().scriptInfo("PlayResY")) {
            m_programMonitor->setResolution(std::atoi(rx->c_str()), std::atoi(ry->c_str()));
        }
    }

    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Opened %1 (%2 lines)")
                                 .arg(QFileInfo(filePath).fileName())
                                 .arg(m_model->rowCount()), 4000);
    return true;
}

bool MainWindow::saveFile(const QString& filePath) {
    std::string err;
    if (!m_model->document().saveToFile(filePath.toStdString(), &err)) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }
    m_currentFilePath = filePath;
    m_undoStack->setClean();
    m_recoveredUnsaved = false;
    clearRecoveryFiles();
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(filePath).fileName()), 3000);
    return true;
}

bool MainWindow::openMediaFile(const QString& filePath) {
    if (!m_programMonitor->loadMedia(filePath)) {
        return false;
    }
    m_currentMediaPath = filePath;
    m_audioExtractor->analyzeFile(filePath);
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Loaded media: %1").arg(QFileInfo(filePath).fileName()), 4000);
    return true;
}

void MainWindow::selectRow(int row) {
    if (row < 0 || row >= m_model->rowCount()) {
        onActiveRowChanged(-1);
        return;
    }
    const QModelIndex idx = m_model->index(row, 0);
    m_subtitleGrid->setCurrentIndex(idx);
    m_subtitleGrid->selectRow(row);
    onActiveRowChanged(row);
}

void MainWindow::setPlayheadMs(int64_t ms) {
    m_playheadMs = std::max<int64_t>(0, ms);
    m_timeline->setPlayheadMs(m_playheadMs);
    m_programMonitor->seekMs(m_playheadMs);
    m_programMonitor->setTimecode(QString::fromStdString(core::AssTime(m_playheadMs).toString()));
}

int MainWindow::resolveTargetRowForPlayhead() const {
    const int selected = m_subtitleGrid ? m_subtitleGrid->currentIndex().row() : -1;
    if (selected >= 0 && selected < m_model->rowCount()) {
        return selected;
    }
    // Fallback: find clip currently spanning playhead
    const int n = m_model->rowCount();
    for (int i = 0; i < n; ++i) {
        if (const auto* ev = m_model->eventAt(i)) {
            if (ev->start.milliseconds() <= m_playheadMs && m_playheadMs <= ev->end.milliseconds()) {
                return i;
            }
        }
    }
    return -1;
}

void MainWindow::handleRazorSplit(int row, int64_t ms) {
    if (row < 0 || row >= m_model->rowCount()) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::splitEventAtTime(after, static_cast<size_t>(row), core::AssTime(ms), true);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Split Subtitle Clip")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::liveSplitAtPlayhead() {
    const int row = resolveTargetRowForPlayhead();
    if (row < 0) {
        return;
    }
    handleRazorSplit(row, m_playheadMs);
}

void MainWindow::liveTrimStartAtPlayhead() {
    const int row = resolveTargetRowForPlayhead();
    if (row < 0) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::trimStartToTime(after, static_cast<size_t>(row), core::AssTime(m_playheadMs), true);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Trim Start & Cut Previous Overlap")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::liveTrimEndAtPlayhead() {
    const int row = resolveTargetRowForPlayhead();
    if (row < 0) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::trimEndToTime(after, static_cast<size_t>(row), core::AssTime(m_playheadMs));
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Trim End (Discard Right Tail)")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::addMarkerOrTapKaraoke() {
    if (m_timeline->isKaraokeTapMode()) {
        if (!m_karaokeSession.isActive()) {
            startKaraokeAutoSyllabify();
        }
        if (!m_karaokeSession.isActive()) {
            return;
        }
        m_karaokeSession.setTagType(m_timeline->selectedKaraokeTagType());
        if (m_karaokeSession.tap(core::AssTime(m_playheadMs))) {
            m_timeline->updateKaraokeHud(m_karaokeSession);
            // Live-apply tapped karaoke tags to the active subtitle line
            if (const auto* cur = m_model->eventAt(m_karaokeTargetRow)) {
                core::AssEvent updated = *cur;
                updated.start = m_karaokeSession.effectiveStart();
                if (m_karaokeSession.isComplete()) {
                    updated.end = m_karaokeSession.effectiveEnd();
                }
                updated.text = m_karaokeSession.buildAssText();
                m_undoStack->push(new EditEventCommand(
                    m_model,
                    m_karaokeTargetRow,
                    *cur,
                    updated,
                    QStringLiteral("Karaoke Beat Tap"),
                    EditMergeGroup::RawText
                ));
            }
        }
        return;
    }

    m_timeline->addMarkerAt(m_playheadMs);
    statusBar()->showMessage(
        QStringLiteral("Marker added at %1").arg(QString::fromStdString(core::AssTime(m_playheadMs).toString())),
        1500
    );
}

void MainWindow::splitSelectedAtMarkers() {
    const int row = resolveTargetRowForPlayhead();
    if (row < 0 || m_timeline->markersMs().empty()) {
        return;
    }
    std::vector<core::AssTime> markerTimes;
    markerTimes.reserve(m_timeline->markersMs().size());
    for (const int64_t ms : m_timeline->markersMs()) {
        markerTimes.emplace_back(ms);
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::splitEventAtMarkers(after, static_cast<size_t>(row), markerTimes, true);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Split Clip at Markers")));
    selectRow(static_cast<int>(res.activeRow));
}

void MainWindow::setKaraokeTapMode(bool enabled) {
    m_timeline->setKaraokeTapMode(enabled);
    if (enabled) {
        startKaraokeAutoSyllabify();
    } else {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
    }
}

void MainWindow::startKaraokeAutoSyllabify() {
    const int row = resolveTargetRowForPlayhead();
    const auto* ev = m_model->eventAt(row);
    if (!ev) {
        return;
    }
    const std::string plain = ev->visibleText();
    const auto syllables = core::autoSyllabify(plain);
    if (syllables.empty()) {
        statusBar()->showMessage(QStringLiteral("Active line has no visible text to syllabify."), 3000);
        return;
    }
    m_karaokeTargetRow = row;
    m_karaokeSession.start(ev->text, syllables, ev->start, ev->end, m_timeline->selectedKaraokeTagType());
    m_timeline->updateKaraokeHud(m_karaokeSession);
    statusBar()->showMessage(
        QStringLiteral("Karaoke Tap Ready: %1 syllables detected. Press Space to play & tap [M] per syllable.")
            .arg(syllables.size()),
        4000
    );
}

void MainWindow::undoKaraokeTap() {
    if (m_karaokeSession.undoTap()) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
    }
}

void MainWindow::finalizeKaraokeTap() {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    m_karaokeSession.setTagType(m_timeline->selectedKaraokeTagType());
    if (!m_karaokeSession.finalize(core::AssTime(m_playheadMs))) {
        return;
    }
    m_timeline->updateKaraokeHud(m_karaokeSession);
    if (const auto* cur = m_model->eventAt(m_karaokeTargetRow)) {
        core::AssEvent updated = *cur;
        updated.start = m_karaokeSession.effectiveStart();
        updated.end = m_karaokeSession.effectiveEnd();
        updated.text = m_karaokeSession.buildAssText();
        m_undoStack->push(new EditEventCommand(
            m_model,
            m_karaokeTargetRow,
            *cur,
            updated,
            QStringLiteral("Finalize Karaoke Timing")
        ));
    }
}

void MainWindow::insertLineAfterSelected() {
    const int current = m_subtitleGrid->currentIndex().row();
    const int insertAt = (current >= 0) ? (current + 1) : m_model->rowCount();

    core::AssEvent ev;
    if (const auto* prev = m_model->eventAt(current)) {
        ev.start = prev->end;
        ev.end = prev->end + 3000;
        ev.style = prev->style;
    } else {
        ev.start = core::AssTime(0);
        ev.end = core::AssTime(3000);
    }

    m_undoStack->push(new InsertEventCommand(m_model, insertAt, ev));
    selectRow(insertAt);
}

void MainWindow::deleteSelectedLine() {
    const int current = m_subtitleGrid->currentIndex().row();
    if (current < 0 || current >= m_model->rowCount()) {
        return;
    }
    m_undoStack->push(new RemoveEventCommand(m_model, current));
    if (m_model->rowCount() > 0) {
        selectRow(std::min(current, m_model->rowCount() - 1));
    } else {
        selectRow(-1);
    }
}

void MainWindow::onActiveRowChanged(int row) {
    m_effectControls->setActiveRow(row);
    m_rawAssEditor->setActiveRow(row);
    m_timeline->setSelectedRow(row);

    if (const auto* ev = m_model->eventAt(row)) {
        m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
        if (!m_programMonitor->isMediaLoaded()) {
            m_playheadMs = ev->start.milliseconds();
            m_timeline->setPlayheadMs(m_playheadMs);
            m_programMonitor->setTimecode(QString::fromStdString(ev->start.toString()));
        }
    } else {
        m_programMonitor->setPreviewSubtitleText(QString());
        if (!m_programMonitor->isMediaLoaded()) {
            m_programMonitor->setTimecode(QStringLiteral("0:00:00.00"));
        }
    }
}

void MainWindow::scheduleLiveAssSync() {
    if (m_programMonitor && m_programMonitor->isMediaLoaded() && m_assSyncTimer) {
        m_assSyncTimer->start();
    }
}

void MainWindow::syncLiveAssToPlayer() {
    if (!m_programMonitor || !m_programMonitor->isMediaLoaded()) {
        return;
    }
    const std::string serialized = m_model->document().serialize();
    m_programMonitor->updateAssSubtitleContent(QByteArray(serialized.data(), static_cast<qsizetype>(serialized.size())));
}

void MainWindow::updateWindowTitle() {
    const QString name = m_currentFilePath.isEmpty()
                             ? QStringLiteral("Untitled.ass")
                             : QFileInfo(m_currentFilePath).fileName();
    const QString dirtyMark = hasUnsavedChanges() ? QStringLiteral("*") : QString();
    setWindowTitle(QStringLiteral("%1%2 - AegiCut").arg(name, dirtyMark));
}

} // namespace aegicut::ui

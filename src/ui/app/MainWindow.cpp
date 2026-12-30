#include "ui/app/MainWindow.hpp"

#include "ui/models/UndoCommands.hpp"

#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QIcon>
#include <QItemSelectionModel>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QPaintEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <set>

static void initAegiCutQtResources() {
    Q_INIT_RESOURCE(resources);
}

namespace aegicut::ui {

void initUiResources() {
    static const bool initialized = []() {
        initAegiCutQtResources();
        return true;
    }();
    (void)initialized;
}

QString loadPremiereDarkStyleSheet() {
    initUiResources();
    QFile qssFile(QStringLiteral(":/themes/takari_dark.qss"));
    if (qssFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(qssFile.readAll());
    }
    QFile fallback(QStringLiteral(":/themes/premiere_dark.qss"));
    if (fallback.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(fallback.readAll());
    }
    return {};
}

// ---------------- TakariDockTitleBar ----------------

TakariDockTitleBar::TakariDockTitleBar(const QString& title, QWidget* parent)
    : QWidget(parent), m_title(title) {
    setFixedHeight(26);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize TakariDockTitleBar::sizeHint() const {
    return QSize(96, 26);
}

QSize TakariDockTitleBar::minimumSizeHint() const {
    return QSize(48, 26);
}

void TakariDockTitleBar::setFocused(bool focused) {
    if (m_focused == focused) {
        return;
    }
    m_focused = focused;
    update();
}

void TakariDockTitleBar::setTitle(const QString& title) {
    if (m_title == title) {
        return;
    }
    m_title = title;
    update();
}

void TakariDockTitleBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.fillRect(rect(), m_focused ? QColor(32, 35, 44) : QColor(25, 27, 33));

    // Top 2px Steel Blue focus indicator (zero layout reflow; pure repaint)
    if (m_focused) {
        p.fillRect(0, 0, width(), 2, QColor(59, 142, 234));
    }

    // Bottom hairline
    p.setPen(QColor(38, 41, 50));
    p.drawLine(0, height() - 1, width(), height() - 1);

    QFont f = font();
    f.setPointSizeF(8.5);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(m_focused ? QColor(232, 234, 240) : QColor(142, 147, 162));
    p.drawText(rect().adjusted(9, 2, -9, 0), Qt::AlignVCenter | Qt::AlignLeft, m_title);
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    initUiResources();
    QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
    QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
    QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);

    setDockOptions(
        QMainWindow::AnimatedDocks |
        QMainWindow::AllowNestedDocks |
        QMainWindow::AllowTabbedDocks |
        QMainWindow::GroupedDragging
    );
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
    setAcceptDrops(true);
    setWindowIcon(QIcon(QStringLiteral(":/icons/takari.svg")));
    setMinimumSize(860, 520);
    resize(1360, 820);

    m_model = new SubtitleTableModel(this);
    m_undoStack = new QUndoStack(this);
    m_model->setUndoStack(m_undoStack);
    m_audioExtractor = new media::AudioWaveformExtractor(this);

    m_assSyncTimer = new QTimer(this);
    m_assSyncTimer->setSingleShot(true);
    m_assSyncTimer->setInterval(60);
    connect(m_assSyncTimer, &QTimer::timeout, this, &MainWindow::syncLiveAssToPlayer);

    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setInterval(60'000);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::performAutosave);
    m_autosaveTimer->start();

    m_reverseShuttleTimer = new QTimer(this);
    m_reverseShuttleTimer->setInterval(40);
    connect(m_reverseShuttleTimer, &QTimer::timeout, this, [this]() {
        const int64_t stepMs = static_cast<int64_t>(std::llround(40.0 * m_reverseShuttleSpeed));
        const int64_t nextMs = std::max<int64_t>(0, m_playheadMs - stepMs);
        setPlayheadMs(nextMs);
        if (nextMs <= 0) {
            stopReverseShuttle();
        }
    });

    m_scrubSeekTimer = new QTimer(this);
    m_scrubSeekTimer->setSingleShot(true);
    m_scrubSeekTimer->setInterval(25);
    connect(m_scrubSeekTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingScrubSeekMs >= 0 && m_programMonitor) {
            const int64_t targetMs = m_pendingScrubSeekMs;
            m_pendingScrubSeekMs = -1;
            m_programMonitor->seekMs(targetMs);
        }
    });

    m_keymap.loadFromSettings();

    setupDockWorkspace();
    setupMenusAndToolbar();
    initAutomationSubsystem();
    loadSessionSettings();

    connect(m_undoStack, &QUndoStack::cleanChanged, this, [this](bool) {
        updateWindowTitle();
    });
    connect(m_undoStack, &QUndoStack::indexChanged, this, [this](int) {
        reconcileSelectionAfterModelChange();
    });
    connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
        scheduleLiveAssSync();
        if (m_programMonitor && m_timeline && m_timeline->canvas()) {
            m_programMonitor->setTimelineDurationMs(
                static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0))
            );
        }
        if (currentGridSourceRow() == row) {
            if (const auto* ev = m_model->eventAt(row)) {
                m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
            }
        }
    });
    connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
        scheduleLiveAssSync();
        reconcileSelectionAfterModelChange();
        if (m_programMonitor && m_timeline && m_timeline->canvas()) {
            m_programMonitor->setTimelineDurationMs(
                static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0))
            );
        }
    });
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &MainWindow::scheduleLiveAssSync);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() {
        scheduleLiveAssSync();
        reconcileSelectionAfterModelChange();
    });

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
                    m_keyframeTimesMs = data->keyframeTimesMs;
                    core::FrameTimeIndex frameIdx(data->frameTimesMs, data->keyframeTimesMs);
                    const bool isVfr = frameIdx.isVfr();
                    m_programMonitor->setFrameTimeIndex(std::move(frameIdx));
                    m_programMonitor->setEmbeddedFontCount(fontCount);

                    if (m_programMonitor->audioTrackCombo()->count() == 0 && !data->audioTracks.empty()) {
                        QVector<media::AudioTrackInfo> tracks;
                        tracks.reserve(static_cast<qsizetype>(data->audioTracks.size()));
                        for (const auto& t : data->audioTracks) {
                            tracks.push_back(t);
                        }
                        m_programMonitor->setAudioTracks(tracks, data->activeAudioTrackId);
                    }

                    if (data->durationMs > 0) {
                        m_programMonitor->setTimelineDurationMs(data->durationMs);
                    }
                    m_programMonitor->setAudioScrubData(data->sampleRate, data->scrubPcm16);
                    m_audioAnalysis = data;

                    if (m_libassMetrics) {
                        m_libassMetrics->clearEmbeddedFonts();
                        for (const auto& ef : data->embeddedFonts) {
                            if (!ef.fontData.empty()) {
                                m_libassMetrics->addEmbeddedFont(
                                    ef.filename.toStdString(),
                                    ef.fontData.data(),
                                    ef.fontData.size()
                                );
                            }
                        }
                    }

                    // Precompute lightweight VAD speech regions, vocal onsets & Lua AudioFeaturesSnapshot
                    core::AudioFeatureView featView;
                    featView.durationMs = data->durationMs;
                    featView.peaksPerSecond = data->peaksPerSecond;
                    featView.peakMax = data->peakMax;
                    featView.spectrogramBins = data->spectrogramBins;
                    featView.spectrogramColsPerSecond = data->spectrogramColumnsPerSecond;
                    featView.spectrogramData = data->spectrogramData;
                    m_speechRegions = core::detectSpeechRegions(featView);
                    m_vocalOnsetsMs = core::detectVocalOnsets(featView, 0, data->durationMs, 0.55, 80);

                    auto snap = std::make_shared<automation::AudioFeaturesSnapshot>();
                    snap->durationMs = data->durationMs;
                    snap->sampleRateHz = data->sampleRate > 0 ? data->sampleRate : 16000;
                    snap->peaksPerSecond = data->peaksPerSecond;
                    snap->peakMax = data->peakMax;
                    snap->spectrogramBins = data->spectrogramBins;
                    snap->spectrogramColsPerSecond = data->spectrogramColumnsPerSecond;
                    snap->spectrogramData = data->spectrogramData;
                    snap->onsetTimesMs = m_vocalOnsetsMs;
                    m_audioFeaturesSnapshot = std::move(snap);

                    if (m_audioSyncWorkbench) {
                        m_audioSyncWorkbench->setAudioAnalysis(data);
                        m_audioSyncWorkbench->setKeyframesMs(m_keyframeTimesMs);
                        m_audioSyncWorkbench->setSpeechRegions(m_speechRegions);
                        m_audioSyncWorkbench->setOnsetTimesMs(m_vocalOnsetsMs);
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
                    m_keyframeTimesMs.clear();
                    m_audioAnalysis.reset();
                    m_speechRegions.clear();
                    m_vocalOnsetsMs.clear();
                    m_audioFeaturesSnapshot.reset();
                    if (m_libassMetrics) {
                        m_libassMetrics->clearEmbeddedFonts();
                    }
                    m_programMonitor->setAudioScrubData(16000, nullptr);
                    if (m_audioSyncWorkbench) {
                        m_audioSyncWorkbench->setAudioAnalysis(nullptr);
                        m_audioSyncWorkbench->setKeyframesMs({});
                        m_audioSyncWorkbench->setSpeechRegions({});
                        m_audioSyncWorkbench->setOnsetTimesMs({});
                    }
                    m_timeline->setAudioAnalysis(nullptr);
                }
            });
    connect(m_audioExtractor, &media::AudioWaveformExtractor::analysisFailed, this, [this](const QString& err) {
        statusBar()->showMessage(err, 5000);
    });

    if (qApp) {
        qApp->installEventFilter(this);
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
            updateActivePanelFocus(now);
        });
    }

    selectRow(0);
    updateWindowTitle();
    updateActivePanelFocus(m_timeline);
    statusBar()->showMessage(QStringLiteral("Ready  •  %1").arg(m_keymap.profileDisplayName()));
}

MainWindow::~MainWindow() {
    if (qApp) {
        qApp->removeEventFilter(this);
        qApp->disconnect(this);
    }
    if (m_assSyncTimer) {
        m_assSyncTimer->stop();
        m_assSyncTimer->disconnect(this);
    }
    if (m_autosaveTimer) {
        m_autosaveTimer->stop();
        m_autosaveTimer->disconnect(this);
    }
    if (m_reverseShuttleTimer) {
        m_reverseShuttleTimer->stop();
        m_reverseShuttleTimer->disconnect(this);
    }
    if (m_scrubSeekTimer) {
        m_scrubSeekTimer->stop();
        m_scrubSeekTimer->disconnect(this);
    }
    if (m_luaPreviewTimer) {
        m_luaPreviewTimer->stop();
        m_luaPreviewTimer->disconnect(this);
    }
    if (m_luaWorker) {
        m_luaWorker->disconnect(this);
        m_luaWorker->cancelActive();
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
    if (m_gridPanel) {
        m_gridPanel->disconnect(this);
    }
    if (m_subtitleGrid && m_subtitleGrid->selectionModel()) {
        m_subtitleGrid->selectionModel()->disconnect(this);
    }
}

void MainWindow::setupDockWorkspace() {
    // Empty-workspace recovery fallback: hidden whenever at least one dock is open so docks tile 100% of window
    m_emptyWorkspaceWidget = new QWidget(this);
    m_emptyWorkspaceWidget->setObjectName(QStringLiteral("EmptyWorkspaceOverlay"));
    auto* emptyLay = new QVBoxLayout(m_emptyWorkspaceWidget);
    emptyLay->setAlignment(Qt::AlignCenter);
    emptyLay->setSpacing(10);
    auto* emptyTitle = new QLabel(QStringLiteral("All workspace panels are closed"), m_emptyWorkspaceWidget);
    emptyTitle->setStyleSheet(QStringLiteral("color: #CFD6E6; font-size: 14px; font-weight: 600;"));
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto* emptyHint = new QLabel(QStringLiteral("Restore the active workspace layout or reopen Preview from the Window menu."), m_emptyWorkspaceWidget);
    emptyHint->setStyleSheet(QStringLiteral("color: #8E95A6; font-size: 11px;"));
    emptyHint->setAlignment(Qt::AlignCenter);
    auto* emptyBtns = new QHBoxLayout();
    emptyBtns->setAlignment(Qt::AlignCenter);
    emptyBtns->setSpacing(8);
    auto* restoreWsBtn = new QPushButton(QStringLiteral("Restore Workspace"), m_emptyWorkspaceWidget);
    restoreWsBtn->setProperty("primary", true);
    auto* showPreviewBtn = new QPushButton(QStringLiteral("Show Preview"), m_emptyWorkspaceWidget);
    connect(restoreWsBtn, &QPushButton::clicked, this, &MainWindow::resetActiveWorkspaceLayout);
    connect(showPreviewBtn, &QPushButton::clicked, this, [this]() {
        if (m_programMonitorDock) {
            m_programMonitorDock->show();
            m_programMonitorDock->raise();
        }
    });
    emptyBtns->addWidget(restoreWsBtn);
    emptyBtns->addWidget(showPreviewBtn);
    emptyLay->addWidget(emptyTitle);
    emptyLay->addWidget(emptyHint);
    emptyLay->addLayout(emptyBtns);
    setCentralWidget(m_emptyWorkspaceWidget);
    m_emptyWorkspaceWidget->hide();

    m_dockEntries.clear();
    auto configureDock = [this](QDockWidget* dock, TakariDockTitleBar* titleBar, const char* objectName, int minW, int minH) {
        dock->setObjectName(QString::fromLatin1(objectName));
        dock->setAllowedAreas(Qt::AllDockWidgetAreas);
        dock->setFeatures(
            QDockWidget::DockWidgetMovable |
            QDockWidget::DockWidgetFloatable |
            QDockWidget::DockWidgetClosable
        );
        dock->setMinimumWidth(minW);
        dock->setMinimumHeight(minH);
        connect(dock, &QDockWidget::visibilityChanged, this, [this](bool) {
            updateEmptyWorkspaceOverlay();
        }, Qt::QueuedConnection);
        connect(dock, &QDockWidget::topLevelChanged, this, [this](bool) {
            updateEmptyWorkspaceOverlay();
        }, Qt::QueuedConnection);
        m_dockEntries.push_back(DockEntry{dock, titleBar, objectName, minW, minH, false});
    };

    // Standalone Dockable Premiere Pro-style Tools Palette (14 unified AppTool buttons)
    m_toolsPanel = new ToolsPanel(this);
    m_toolsDock = new QDockWidget(QStringLiteral("Tools"), this);
    m_toolsTitleBar = new TakariDockTitleBar(QString(), m_toolsDock);
    m_toolsDock->setTitleBarWidget(m_toolsTitleBar);
    m_toolsDock->setWidget(m_toolsPanel);
    configureDock(m_toolsDock, m_toolsTitleBar, "ToolsDock", 38, 120);
    connect(m_toolsPanel, &ToolsPanel::toolSelected, this, &MainWindow::setActiveTool);

    // Dockable Preview / Program Monitor (can float, tile, or dock anywhere like Premiere Pro)
    m_programMonitor = new ProgramMonitorPanel(this);
    m_programMonitor->bindVisualOverlay(m_model, m_undoStack);
    syncScriptResolutionToOverlay();
    connect(m_programMonitor, &ProgramMonitorPanel::appToolSelected, this, &MainWindow::setActiveTool);
    if (m_programMonitor->visualOverlay()) {
        connect(m_programMonitor->visualOverlay(), &VideoOverlayWidget::statusMessage, this,
                [this](const QString& msg) { statusBar()->showMessage(msg, 3000); });
    }
    m_programMonitorDock = new QDockWidget(QStringLiteral("Preview"), this);
    m_programMonitorTitleBar = new TakariDockTitleBar(QStringLiteral("Preview"), m_programMonitorDock);
    m_programMonitorDock->setTitleBarWidget(m_programMonitorTitleBar);
    m_programMonitorDock->setWidget(m_programMonitor);
    configureDock(m_programMonitorDock, m_programMonitorTitleBar, "ProgramMonitorDock", 300, 170);

    // Properties / Effect Controls (Collapsible NLE Inspector)
    m_effectControls = new EffectControlsPanel(m_model, m_undoStack, this);
    m_effectDock = new QDockWidget(QStringLiteral("Properties"), this);
    m_effectTitleBar = new TakariDockTitleBar(QStringLiteral("Properties"), m_effectDock);
    m_effectDock->setTitleBarWidget(m_effectTitleBar);
    m_effectDock->setWidget(m_effectControls);
    configureDock(m_effectDock, m_effectTitleBar, "EffectControlsDock", 300, 120);

    // Subtitle Grid (Virtualized QTableView + Instant Search/Filter + Context Menu)
    m_gridPanel = new SubtitleGridPanel(m_model, this);
    m_subtitleGrid = m_gridPanel->tableView();
    m_gridDock = new QDockWidget(QStringLiteral("Subtitle Grid"), this);
    m_gridTitleBar = new TakariDockTitleBar(QStringLiteral("Subtitle Grid"), m_gridDock);
    m_gridDock->setTitleBarWidget(m_gridTitleBar);
    m_gridDock->setWidget(m_gridPanel);
    configureDock(m_gridDock, m_gridTitleBar, "SubtitleGridDock", 380, 140);

    // Subtitle Editor (Clean Text + Raw ASS dual mode + Previous Line Context)
    m_rawAssEditor = new RawAssEditorPanel(m_model, m_undoStack, this);
    m_rawEditorDock = new QDockWidget(QStringLiteral("Subtitle Editor"), this);
    m_rawEditorTitleBar = new TakariDockTitleBar(QStringLiteral("Subtitle Editor"), m_rawEditorDock);
    m_rawEditorDock->setTitleBarWidget(m_rawEditorTitleBar);
    m_rawEditorDock->setWidget(m_rawAssEditor);
    configureDock(m_rawEditorDock, m_rawEditorTitleBar, "RawAssEditorDock", 280, 120);

    // Dedicated Audio & Sync Workbench Dock (Dialogue Sync + Timed Unit Sync)
    m_audioSyncWorkbench = new AudioSyncWorkbenchPanel(this);
    m_karaokeDock = new QDockWidget(QStringLiteral("Audio & Sync"), this);
    m_karaokeTitleBar = new TakariDockTitleBar(QStringLiteral("Audio & Sync"), m_karaokeDock);
    m_karaokeDock->setTitleBarWidget(m_karaokeTitleBar);
    m_karaokeDock->setWidget(m_audioSyncWorkbench);
    configureDock(m_karaokeDock, m_karaokeTitleBar, "AudioSyncWorkbenchDock", 340, 140);

    // Review & Export Workspace Docks (QC Auditor + Multi-Format Export Hub)
    m_qcPanel = new QcAuditorPanel(m_model, this);
    m_qcDock = new QDockWidget(QStringLiteral("QC Auditor"), this);
    m_qcTitleBar = new TakariDockTitleBar(QStringLiteral("QC Auditor"), m_qcDock);
    m_qcDock->setTitleBarWidget(m_qcTitleBar);
    m_qcDock->setWidget(m_qcPanel);
    configureDock(m_qcDock, m_qcTitleBar, "QcAuditorDock", 290, 140);

    m_exportPanel = new ExportHubPanel(m_model, this);
    m_exportDock = new QDockWidget(QStringLiteral("Export & Deliver"), this);
    m_exportTitleBar = new TakariDockTitleBar(QStringLiteral("Export & Deliver"), m_exportDock);
    m_exportDock->setTitleBarWidget(m_exportTitleBar);
    m_exportDock->setWidget(m_exportPanel);
    configureDock(m_exportDock, m_exportTitleBar, "ExportHubDock", 270, 140);

    // Lua Automation & Visual Pipeline Studio Workspace Docks
    m_luaLibraryPanel = new LuaLibraryPanel(this);
    m_luaLibraryDock = new QDockWidget(QStringLiteral("Lua Library & Params"), this);
    m_luaLibraryTitleBar = new TakariDockTitleBar(QStringLiteral("Lua Library & Params"), m_luaLibraryDock);
    m_luaLibraryDock->setTitleBarWidget(m_luaLibraryTitleBar);
    m_luaLibraryDock->setWidget(m_luaLibraryPanel);
    configureDock(m_luaLibraryDock, m_luaLibraryTitleBar, "LuaLibraryDock", 220, 100);

    m_luaStudioPanel = new LuaStudioPanel(this);
    m_luaStudioDock = new QDockWidget(QStringLiteral("Lua Studio"), this);
    m_luaStudioTitleBar = new TakariDockTitleBar(QStringLiteral("Lua Studio"), m_luaStudioDock);
    m_luaStudioDock->setTitleBarWidget(m_luaStudioTitleBar);
    m_luaStudioDock->setWidget(m_luaStudioPanel);
    configureDock(m_luaStudioDock, m_luaStudioTitleBar, "LuaStudioDock", 300, 120);

    // Multi-Track NLE Timeline
    m_timeline = new TimelinePanel(m_model, m_undoStack, this);
    m_timelineDock = new QDockWidget(QStringLiteral("Timeline"), this);
    m_timelineTitleBar = new TakariDockTitleBar(QStringLiteral("Timeline"), m_timelineDock);
    m_timelineDock->setTitleBarWidget(m_timelineTitleBar);
    m_timelineDock->setWidget(m_timeline);
    configureDock(m_timelineDock, m_timelineTitleBar, "TimelineDock", 300, 120);

    // Style Manager & active-row filter pinning hooks from Properties & Subtitle Editor
    connect(m_effectControls, &EffectControlsPanel::styleManagerRequested, this, &MainWindow::openStyleManagerDialog);
    connect(m_rawAssEditor, &RawAssEditorPanel::styleManagerRequested, this, &MainWindow::openStyleManagerDialog);
    connect(m_rawAssEditor, &RawAssEditorPanel::editingActiveRowChanged,
            m_gridPanel, &SubtitleGridPanel::setPinnedSourceRow);

    // Audio & Sync Workbench hooks (Precision Audio Stage, Dialogue Sync, Word/Syllable, Quick FX Lua)
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::seekRequested, this, &MainWindow::setPlayheadMs);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::lineBoundsDragged, this, &MainWindow::handleAudioLineBoundsDragged);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::boundaryDragged, this, &MainWindow::handleKaraokeBoundaryDraggedExt);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::inlineSplitAtTimeRequested, this, &MainWindow::handleInlineSplitAtTime);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::inlineMergeDividerRequested, this, &MainWindow::handleInlineMergeDivider);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::unitSplitRequested, this, &MainWindow::handleUnitSplitAtIndex);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::unitMergeWithNextRequested, this, &MainWindow::handleUnitMergeWithNext);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::unitAuditionRequested, this, &MainWindow::auditionAudioUnit);

    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::auditionPreRollRequested, this, [this]() { auditionActiveLineSlice(0, false); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::auditionHeadRequested, this, [this]() { auditionActiveLineSlice(1, false); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::auditionLineRequested, this, [this](bool loop) { auditionActiveLineSlice(2, loop); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::auditionTailRequested, this, [this]() { auditionActiveLineSlice(3, false); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::auditionPostRollRequested, this, [this]() { auditionActiveLineSlice(4, false); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::playbackSpeedRequested, this, [this](double speed) {
        setUserPlaybackSpeed(speed);
    });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::vocalFocusToggled, this, [this](bool enabled) {
        if (m_programMonitor) m_programMonitor->setVocalFocusEnabled(enabled);
        statusBar()->showMessage(enabled ? QStringLiteral("Vocal Focus EQ: ON (280Hz–3.6kHz monitoring)")
                                         : QStringLiteral("Vocal Focus EQ: OFF"), 2000);
    });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::frameLyricOnTimelineRequested, this, [this]() {
        const int row = (m_karaokeTargetRow >= 0) ? m_karaokeTargetRow : currentGridSourceRow();
        if (const auto* ev = m_model ? m_model->eventAt(row) : nullptr; ev && m_timeline) {
            m_timeline->zoomToTimeRange(ev->start.milliseconds(), ev->end.milliseconds());
        }
    });

    // Dialogue Sync actions
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::snapStartToKeyframeRequested, this, [this]() { snapActiveLineToKeyframe(false); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::snapEndToKeyframeRequested, this, [this]() { snapActiveLineToKeyframe(true); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::applyLeadInRequested, this, [this](int ms) { applyQuickLeadInOut(false, ms); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::applyLeadOutRequested, this, [this](int ms) { applyQuickLeadInOut(true, ms); });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::closeAdjacentGapRequested, this, &MainWindow::closeActiveAdjacentGap);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::snapLineToSpeechRequested, this, &MainWindow::snapActiveLineToSpeech);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::linearDriftSyncRequested, this, &MainWindow::openLinearDriftSyncDialog);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::commitAndNextLineRequested, this, [this]() { selectNextSubtitle(false); });

    // Word Sync & Syllable / Karaoke actions (direct wiring — no TimelinePanel middleman)
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::autoWordSplitRequested, this, &MainWindow::startWordSyncSplit);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::autoSyllabifyRequested, this, [this](bool) {
        startKaraokeAutoSyllabify(true);
    });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::smartOnsetPreSplitRequested, this, &MainWindow::applySmartOnsetPreSplit);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::chorusRhythmCloneRequested, this, &MainWindow::openChorusCloneDialog);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::kanjiTimerRequested, this, &MainWindow::openKanjiTimerDialog);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::tapModeToggled, this, &MainWindow::setKaraokeTapMode);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::tapRequested, this, &MainWindow::tapKaraokeSyllable);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::tagTypeChanged, this, &MainWindow::changeKaraokeTagType);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::anchorStartToggled, this, [this](bool) {
        if (m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeTargetRow >= 0) {
            loadKaraokeRow(m_karaokeTargetRow, true);
        }
    });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::shiftTimingRequested, this, &MainWindow::shiftKaraokeTiming);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::customSplitApplied, this, &MainWindow::applyKaraokeCustomSplit);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::syllableChipClicked, this, &MainWindow::handleKaraokeChipClicked);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::undoTapRequested, this, &MainWindow::undoKaraokeTap);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::clearTapsRequested, this, &MainWindow::clearKaraokeTaps);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::stripTagsRequested, this, &MainWindow::stripKaraokeFromSelected);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::finalizeRequested, this, &MainWindow::finalizeKaraokeTap);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::runKaraTemplaterRequested, this, &MainWindow::runBuiltInKaraTemplater);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::openLuaFxWorkspaceRequested, this, [this]() {
        setWorkspacePreset(WorkspacePreset::Lua, true);
    });

    // Review & Export QC / Deliver hooks
    connect(m_qcPanel, &QcAuditorPanel::qcProfileChanged,
            m_exportPanel, &ExportHubPanel::setQcProfile);
    m_exportPanel->setQcProfile(m_qcPanel->activeProfile());
    connect(m_qcPanel, &QcAuditorPanel::issueSelected, this, [this](int row, int64_t ts) {
        selectRow(row);
        setPlayheadMs(ts);
        if (m_timeline) m_timeline->ensureTimeVisible(ts);
    });
    connect(m_qcPanel, &QcAuditorPanel::safeCleanupRequested, this, &MainWindow::runSafeQcCleanups);
    connect(m_qcPanel, &QcAuditorPanel::timingPostProcessRequested, this, [this]() {
        openTimingToolsDialog(TimingToolsDialog::ModeTab::PostProcessor);
    });
    connect(m_qcPanel, &QcAuditorPanel::shiftTimesRequested, this, [this]() {
        openTimingToolsDialog(TimingToolsDialog::ModeTab::ShiftTimes);
    });

    connect(m_exportPanel, &ExportHubPanel::saveAssRequested, this, [this]() {
        if (m_currentFilePath.isEmpty()) {
            const QString path = QFileDialog::getSaveFileName(
                this, QStringLiteral("Save Subtitle Script"), QStringLiteral("untitled.ass"),
                QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
            );
            if (!path.isEmpty()) saveFile(path);
        } else {
            saveFile(m_currentFilePath);
        }
    });
    connect(m_exportPanel, &ExportHubPanel::exportSrtRequested, this, &MainWindow::exportSrtFileDialog);
    connect(m_exportPanel, &ExportHubPanel::exportVttRequested, this, &MainWindow::exportVttFileDialog);
    connect(m_exportPanel, &ExportHubPanel::exportYttRequested, this, &MainWindow::exportYttFileDialog);
    connect(m_exportPanel, &ExportHubPanel::exportTtmlRequested, this, &MainWindow::exportTtmlFileDialog);
    connect(m_exportPanel, &ExportHubPanel::exportLrcRequested, this, &MainWindow::exportLrcFileDialog);
    connect(m_exportPanel, &ExportHubPanel::exportSbvRequested, this, &MainWindow::exportSbvFileDialog);
    connect(m_exportPanel, &ExportHubPanel::exportTxtRequested, this, &MainWindow::exportTxtFileDialog);
    connect(m_exportPanel, &ExportHubPanel::videoExportRequested, this, &MainWindow::openVideoExportDialog);
    connect(m_exportPanel, &ExportHubPanel::scriptPropertiesRequested, this, &MainWindow::openScriptPropertiesDialog);
    connect(m_exportPanel, &ExportHubPanel::styleManagerRequested, this, &MainWindow::openStyleManagerDialog);

    if (m_programMonitor && m_programMonitor->videoWidget()) {
        connect(m_programMonitor->videoWidget(), &media::MpvVideoWidget::videoResolutionChanged, this,
                [this](int w, int h) {
                    if (w > 0 && h > 0) {
                        m_lastVideoWidth = w;
                        m_lastVideoHeight = h;
                    }
                });
    }

    connect(m_gridPanel, &SubtitleGridPanel::activeSourceRowChanged, this, [this](int sourceRow) {
        if (!m_syncingSelection) {
            onActiveRowChanged(sourceRow);
        }
    });
    connect(m_gridPanel, &SubtitleGridPanel::sourceSelectionChanged, this, [this]() {
        if (!m_syncingSelection) {
            onGridSelectionChanged();
        }
    });
    connect(m_gridPanel, &SubtitleGridPanel::userRowClicked, this, [this](int row) {
        if (!m_model || !m_programMonitor || m_updatingFromPlayhead) {
            return;
        }
        const auto* ev = m_model->eventAt(row);
        if (!ev) {
            return;
        }
        const int64_t targetMs = ev->start.milliseconds();
        if (m_timeline) {
            m_timeline->ensureTimeVisible(targetMs);
        }
        if (!m_programMonitor->isMediaLoaded() || m_programMonitor->isPaused()) {
            m_playheadMs = targetMs;
            if (m_timeline) {
                m_timeline->setPlayheadMs(m_playheadMs);
            }
            if (m_audioSyncWorkbench) {
                m_audioSyncWorkbench->setPlayheadMs(m_playheadMs);
            }
            if (m_effectControls) {
                m_effectControls->setPlayheadMs(m_playheadMs);
            }
            if (m_programMonitor->isMediaLoaded()) {
                m_manualScrubClock.restart();
                m_programMonitor->seekMs(m_playheadMs);
            }
            m_programMonitor->setTimecode(QString::fromStdString(ev->start.toString()));
        }
        // Sync Follow boundary state so selectionFollowsPlayhead does not yank away from the clicked row
        m_lastFollowMatchedRow = findSubtitleAtTimeMs(m_playheadMs);
    });
    connect(m_gridPanel, &SubtitleGridPanel::insertAtPlayheadRequested, this, &MainWindow::insertLineAtPlayhead);
    connect(m_gridPanel, &SubtitleGridPanel::insertAfterSelectedRequested, this, &MainWindow::insertLineAfterSelected);
    connect(m_gridPanel, &SubtitleGridPanel::duplicateRequested, this, &MainWindow::duplicateSelectedLines);
    connect(m_gridPanel, &SubtitleGridPanel::splitAtPlayheadRequested, this, &MainWindow::liveSplitAtPlayhead);
    connect(m_gridPanel, &SubtitleGridPanel::joinSelectedRequested, this, &MainWindow::joinSelectedLines);
    connect(m_gridPanel, &SubtitleGridPanel::toggleCommentRequested, this, &MainWindow::toggleSelectedComment);
    connect(m_gridPanel, &SubtitleGridPanel::assignStyleRequested, this, &MainWindow::assignStyleToSelected);
    connect(m_gridPanel, &SubtitleGridPanel::sortByStartRequested, this, &MainWindow::sortScriptByStartTime);
    connect(m_gridPanel, &SubtitleGridPanel::copyPlainTextRequested, this, &MainWindow::copySelectedPlainText);
    connect(m_gridPanel, &SubtitleGridPanel::deleteRequested, this, &MainWindow::deleteSelectedLine);
    connect(m_gridPanel, &SubtitleGridPanel::rippleDeleteRequested, this, &MainWindow::rippleDeleteSelectedLines);

    // Program Monitor <-> Timeline bidirectional sync + quick-start empty-state actions
    connect(m_programMonitor, &ProgramMonitorPanel::userPlaybackSpeedSelected, this, [this](double speed) {
        m_userPlaybackSpeed = std::clamp(speed, 0.1, 4.0);
    });
    connect(m_programMonitor, &ProgramMonitorPanel::openMediaRequested, this, &MainWindow::openMediaFileDialog);
    connect(m_programMonitor, &ProgramMonitorPanel::openSubtitleRequested, this, &MainWindow::openSubtitleFileDialog);
    connect(m_programMonitor, &ProgramMonitorPanel::seekRequested, this, [this](int64_t ms) {
        m_manualScrubClock.restart();
        m_playheadMs = std::max<int64_t>(0, ms);
        m_timeline->setPlayheadMs(m_playheadMs);
        if (m_audioSyncWorkbench) m_audioSyncWorkbench->setPlayheadMs(m_playheadMs);
        if (m_effectControls) m_effectControls->setPlayheadMs(m_playheadMs);
        m_programMonitor->setTimecode(QString::fromStdString(core::AssTime(m_playheadMs).toString()));
        syncSelectionToPlayhead();
        m_pendingScrubSeekMs = m_playheadMs;
        if (m_scrubSeekTimer && !m_scrubSeekTimer->isActive()) {
            m_scrubSeekTimer->start();
        }
        if (m_audioScrubbingEnabled && m_programMonitor && m_programMonitor->isPaused()) {
            m_programMonitor->scrubAudioAtMs(m_playheadMs, 65);
        }
    });
    connect(m_programMonitor, &ProgramMonitorPanel::positionChanged, this, [this](int64_t ms) {
        // Ignore stale async mpv time-pos reports while user is actively scrubbing playhead
        if ((m_timeline && m_timeline->isScrubbingPlayhead()) ||
            (m_programMonitor && m_programMonitor->isScrubbing()) ||
            (m_manualScrubClock.isValid() && m_manualScrubClock.elapsed() < 140)) {
            return;
        }
        m_playheadMs = ms;
        if (m_timeline) {
            m_timeline->setPlayheadMs(ms);
        }
        if (m_audioSyncWorkbench) {
            m_audioSyncWorkbench->setPlayheadMs(ms);
        }
        if (m_effectControls) {
            m_effectControls->setPlayheadMs(ms);
        }
        if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs && ms >= m_loopOutMs &&
            m_programMonitor && !m_programMonitor->isPaused()) {
            m_programMonitor->seekMs(m_loopInMs);
            return;
        }
        syncSelectionToPlayhead();
    });
    connect(m_programMonitor, &ProgramMonitorPanel::mediaError, this, [this](const QString& err) {
        statusBar()->showMessage(QStringLiteral("Media Error: %1").arg(err), 8000);
    });
    connect(m_programMonitor, &ProgramMonitorPanel::mediaDiagnostic, this, [this](const QString& diag) {
        statusBar()->showMessage(QStringLiteral("Renderer note: %1").arg(diag), 3500);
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
        m_manualScrubClock.restart();
        m_playheadMs = std::max<int64_t>(0, ms);
        if (m_audioSyncWorkbench) m_audioSyncWorkbench->setPlayheadMs(m_playheadMs);
        if (m_effectControls) m_effectControls->setPlayheadMs(m_playheadMs);
        m_programMonitor->setTimecode(QString::fromStdString(core::AssTime(m_playheadMs).toString()));
        syncSelectionToPlayhead();
        m_pendingScrubSeekMs = m_playheadMs;
        if (m_scrubSeekTimer && !m_scrubSeekTimer->isActive()) {
            m_scrubSeekTimer->start();
        }
        if (m_audioScrubbingEnabled && m_programMonitor && m_programMonitor->isPaused()) {
            m_programMonitor->scrubAudioAtMs(m_playheadMs, 65);
        }
    });
    connect(m_timeline, &TimelinePanel::playheadScrubFinished, this, [this](int64_t ms) {
        m_manualScrubClock.restart();
        if (m_scrubSeekTimer && m_scrubSeekTimer->isActive()) {
            m_scrubSeekTimer->stop();
        }
        m_pendingScrubSeekMs = -1;
        m_playheadMs = std::max<int64_t>(0, ms);
        if (m_programMonitor) {
            m_programMonitor->seekMs(m_playheadMs);
            m_programMonitor->setTimecode(QString::fromStdString(core::AssTime(m_playheadMs).toString()));
        }
    });
    connect(m_timeline, &TimelinePanel::followTargetLayerChanged, this, [this](int assLayer) {
        m_lastFollowMatchedRow = -2;
        if (m_selectionFollowsPlayhead) {
            syncSelectionToPlayhead();
        }
        statusBar()->showMessage(
            assLayer >= 0
                ? QStringLiteral("Follow pinned to Track Layer L%1 (click track header again for default)").arg(assLayer)
                : QStringLiteral("Follow reset to default (lowest active non-hidden track)"),
            2500
        );
    });
    connect(m_timeline, &TimelinePanel::audioScrubbingToggled, this, &MainWindow::setAudioScrubbingEnabled);
    connect(m_timeline, &TimelinePanel::rowSelected, this, [this](int row) {
        if (!m_syncingSelection) {
            selectRow(row);
        }
    });
    connect(m_timeline, &TimelinePanel::clipDoubleClicked, this, [this](int row) {
        selectRow(row);
        if (m_rawAssEditor) {
            m_rawAssEditor->focusTextEditor(false);
        }
    });
    connect(m_timeline, &TimelinePanel::selectionChanged, this, [this](const QVector<int>& rows, int primaryRow) {
        if (m_syncingSelection) {
            return;
        }
        std::set<int> rowSet(rows.begin(), rows.end());
        selectRows(rowSet, primaryRow);
    });
    connect(m_timeline, &TimelinePanel::selectionFollowsPlayheadToggled, this, &MainWindow::setSelectionFollowsPlayhead);
    connect(m_timeline, &TimelinePanel::razorSplitRequested, this, &MainWindow::handleRazorSplit);
    connect(m_timeline, &TimelinePanel::razorSplitAllRequested, this, &MainWindow::liveSplitAllTracksAtTime);
    connect(m_timeline, &TimelinePanel::liveSplitAtPlayheadRequested, this, &MainWindow::liveSplitAtPlayhead);
    connect(m_timeline, &TimelinePanel::liveTrimStartRequested, this, &MainWindow::liveTrimStartAtPlayhead);
    connect(m_timeline, &TimelinePanel::liveTrimEndRequested, this, &MainWindow::liveTrimEndAtPlayhead);
    connect(m_timeline, &TimelinePanel::addMarkerOrTapRequested, this, &MainWindow::addTimelineMarker);
    connect(m_timeline, &TimelinePanel::splitAtMarkersRequested, this, &MainWindow::splitSelectedAtMarkers);
    connect(m_timeline, &TimelinePanel::karaokeBoundaryDragged, this, &MainWindow::handleKaraokeBoundaryDragged);
    connect(m_timeline, &TimelinePanel::layerVisibilityChanged, this, &MainWindow::scheduleLiveAssSync);
    connect(m_timeline, &TimelinePanel::deleteTrackRequested, this, &MainWindow::deleteTrackLayer);
    connect(m_timeline, &TimelinePanel::splitAtSingleMarkerRequested, this, [this](int64_t ms) {
        const int row = resolveTargetRowForPlayhead(false);
        if (row >= 0) {
            handleRazorSplit(row, ms);
        }
    });
    connect(m_timeline, &TimelinePanel::clipInsertRequested, this, [this](int64_t atMs, int assLayer) {
        if (!m_model || !m_undoStack) return;
        core::AssEvent ev;
        ev.start = core::AssTime(std::max<int64_t>(0, atMs));
        ev.end = ev.start + 3000;
        ev.layer = std::max(0, assLayer);
        if (const auto* cur = m_model->eventAt(currentGridSourceRow())) {
            ev.style = cur->style;
        }
        int insertAt = m_model->rowCount();
        for (int i = 0; i < m_model->rowCount(); ++i) {
            if (const auto* existing = m_model->eventAt(i); existing && existing->start > ev.start) {
                insertAt = i;
                break;
            }
        }
        m_undoStack->push(new InsertEventCommand(m_model, insertAt, ev, QStringLiteral("Insert Subtitle")));
        selectRow(insertAt);
        if (m_rawAssEditor) m_rawAssEditor->focusTextEditor(false);
    });
    connect(m_timeline, &TimelinePanel::clipDuplicateRequested, this, &MainWindow::duplicateSelectedLines);
    connect(m_timeline, &TimelinePanel::clipDeleteRequested, this, &MainWindow::deleteSelectedLine);
    connect(m_timeline, &TimelinePanel::clipRippleDeleteRequested, this, &MainWindow::rippleDeleteSelectedLines);
    connect(m_timeline, &TimelinePanel::clipToggleCommentRequested, this, &MainWindow::toggleSelectedComment);
    connect(m_timeline, &TimelinePanel::appToolSelected, this, &MainWindow::setActiveTool);
    connect(m_timeline, &TimelinePanel::clipAssignStyleRequested, this, &MainWindow::assignStyleToSelected);
    updateToolTooltips();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!maybeSaveBeforeDiscard()) {
        event->ignore();
        return;
    }
    saveSessionSettings();
    clearRecoveryFiles();
    event->accept();
}

void MainWindow::setActiveTool(AppTool tool) {
    m_activeTool = tool;

    if (m_toolsPanel) {
        m_toolsPanel->setActiveTool(tool);
    }

    if (m_timeline) {
        m_timeline->setActiveAppTool(tool);
        TimelineTool tlTool = TimelineTool::Select;
        switch (tool) {
            case AppTool::Select:
                tlTool = TimelineTool::Select;
                break;
            case AppTool::TrackSelectForward:
                tlTool = TimelineTool::TrackSelectForward;
                break;
            case AppTool::TrackSelectBackward:
                tlTool = TimelineTool::TrackSelectBackward;
                break;
            case AppTool::RippleEdit:
                tlTool = TimelineTool::RippleEdit;
                break;
            case AppTool::RollingEdit:
                tlTool = TimelineTool::RollingEdit;
                break;
            case AppTool::Razor:
                tlTool = TimelineTool::Razor;
                break;
            case AppTool::Slide:
                tlTool = TimelineTool::Slide;
                break;
            case AppTool::Hand:
                tlTool = TimelineTool::Hand;
                break;
            case AppTool::Zoom:
                tlTool = TimelineTool::Zoom;
                break;
            case AppTool::VisualPosition:
            case AppTool::VisualScale:
            case AppTool::VisualRotateOrigin:
            case AppTool::VisualRectClip:
            case AppTool::VisualEyedropper:
                tlTool = TimelineTool::Select;
                break;
        }
        m_timeline->setTool(tlTool);
    }

    if (m_programMonitor) {
        m_programMonitor->setHandPanActive(tool == AppTool::Hand);
        VisualToolMode vMode = VisualToolMode::Off;
        switch (tool) {
            case AppTool::VisualPosition:
                vMode = VisualToolMode::PositionMove;
                break;
            case AppTool::VisualScale:
                vMode = VisualToolMode::Scale;
                break;
            case AppTool::VisualRotateOrigin:
                vMode = VisualToolMode::RotateOrigin;
                break;
            case AppTool::VisualRectClip:
                vMode = VisualToolMode::RectClip;
                break;
            case AppTool::VisualEyedropper:
                vMode = VisualToolMode::Eyedropper;
                break;
            default:
                vMode = VisualToolMode::Off;
                break;
        }
        m_programMonitor->setVisualToolMode(vMode);
        m_programMonitor->setActiveAppTool(tool);
    }

    const auto& meta = appToolMeta(tool);
    statusBar()->showMessage(
        QStringLiteral("Tool: %1 (%2)")
            .arg(QString::fromLatin1(meta.label), QString::fromLatin1(meta.defaultShortcut)),
        1500
    );
}

void MainWindow::updateToolTooltips() {
    if (m_toolsPanel) {
        m_toolsPanel->updateToolTooltips(m_keymap);
    }
    if (m_timeline) {
        m_timeline->updateToolTooltips(m_keymap);
    }
    if (m_programMonitor) {
        m_programMonitor->updateToolTooltips(m_keymap);
    }
}

void MainWindow::updateActivePanelFocus(QWidget* newFocusWidget) {
    auto containsWidget = [](QWidget* container, QWidget* w) -> bool {
        return container && w && (w == container || container->isAncestorOf(w));
    };

    for (const auto& entry : m_dockEntries) {
        if (entry.titleBar) {
            entry.titleBar->setFocused(containsWidget(entry.dock, newFocusWidget));
        }
    }
    if (m_programMonitor) {
        m_programMonitor->setPanelFocused(containsWidget(m_programMonitor, newFocusWidget));
    }
}

void MainWindow::updateWindowTitle() {
    const QString name = m_currentFilePath.isEmpty()
                             ? QStringLiteral("Untitled.ass")
                             : QFileInfo(m_currentFilePath).fileName();
    const QString dirtyMark = hasUnsavedChanges() ? QStringLiteral("*") : QString();
    if (!m_currentMediaPath.isEmpty()) {
        const QString mediaName = QFileInfo(m_currentMediaPath).fileName();
        setWindowTitle(QStringLiteral("%1%2 — %3 - Takari").arg(name, dirtyMark, mediaName));
    } else {
        setWindowTitle(QStringLiteral("%1%2 - Takari").arg(name, dirtyMark));
    }
}

// ---------------- Phase B Dialogs, Multi-Format I/O & Non-Destructive Karaoke FX ----------------

} // namespace aegicut::ui

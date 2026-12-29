#include "ui/app/MainWindow.hpp"

#include "core/QcAnalyzer.hpp"
#include "core/SubtitleFormats.hpp"
#include "core/TimelineOps.hpp"
#include "core/TimingProcessor.hpp"
#include "media/MkvSubtitleExtractor.hpp"
#include "ui/dialogs/ScriptPropertiesDialog.hpp"
#include "ui/dialogs/StyleManagerDialog.hpp"
#include "ui/models/UndoCommands.hpp"
#include "ui/dialogs/VideoExportDialog.hpp"

#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QTextEdit>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <set>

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
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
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

    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
    setAcceptDrops(true);
    setWindowIcon(QIcon(QStringLiteral(":/icons/takari.svg")));
    resize(1440, 900);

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

    m_keymap.loadFromSettings();

    setupDockWorkspace();
    setupMenusAndToolbar();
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
                    if (m_karaokeWorkbench) {
                        m_karaokeWorkbench->setAudioAnalysis(data);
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
                    if (m_karaokeWorkbench) {
                        m_karaokeWorkbench->setAudioAnalysis(nullptr);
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
    statusBar()->showMessage(QStringLiteral(
        "Takari Ready  •  Space/J/K/L Playback  •  V/A/N/C/H/Z Tools  •  Q/W & Ctrl+K Live Cut  •  Alt+Wheel Zoom  •  Esc Exit Text"
    ));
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
    // Central: Program Monitor (with embedded Visual Typesetting overlay)
    m_programMonitor = new ProgramMonitorPanel(this);
    m_programMonitor->bindVisualOverlay(m_model, m_undoStack);
    syncScriptResolutionToOverlay();
    if (m_programMonitor->visualOverlay()) {
        connect(m_programMonitor->visualOverlay(), &VideoOverlayWidget::statusMessage, this,
                [this](const QString& msg) { statusBar()->showMessage(msg, 3000); });
    }
    setCentralWidget(m_programMonitor);

    // Properties / Effect Controls (Collapsible NLE Inspector)
    m_effectControls = new EffectControlsPanel(m_model, m_undoStack, this);
    m_effectDock = new QDockWidget(QStringLiteral("Properties"), this);
    m_effectDock->setObjectName(QStringLiteral("EffectControlsDock"));
    m_effectTitleBar = new TakariDockTitleBar(QStringLiteral("Properties"), m_effectDock);
    m_effectDock->setTitleBarWidget(m_effectTitleBar);
    m_effectDock->setWidget(m_effectControls);
    m_effectDock->setMinimumWidth(250);

    // Subtitle Grid (Virtualized QTableView + Instant Search/Filter + Context Menu)
    m_gridPanel = new SubtitleGridPanel(m_model, this);
    m_subtitleGrid = m_gridPanel->tableView();
    m_gridDock = new QDockWidget(QStringLiteral("Subtitle Grid"), this);
    m_gridDock->setObjectName(QStringLiteral("SubtitleGridDock"));
    m_gridTitleBar = new TakariDockTitleBar(QStringLiteral("Subtitle Grid"), m_gridDock);
    m_gridDock->setTitleBarWidget(m_gridTitleBar);
    m_gridDock->setWidget(m_gridPanel);
    m_gridDock->setMinimumWidth(260);

    // Subtitle Editor (Clean Text + Raw ASS dual mode + Translation Reference)
    m_rawAssEditor = new RawAssEditorPanel(m_model, m_undoStack, this);
    m_rawEditorDock = new QDockWidget(QStringLiteral("Subtitle Editor"), this);
    m_rawEditorDock->setObjectName(QStringLiteral("RawAssEditorDock"));
    m_rawEditorTitleBar = new TakariDockTitleBar(QStringLiteral("Subtitle Editor"), m_rawEditorDock);
    m_rawEditorDock->setTitleBarWidget(m_rawEditorTitleBar);
    m_rawEditorDock->setWidget(m_rawAssEditor);
    m_rawEditorDock->setMinimumWidth(280);

    // Dedicated Karaoke Studio Dock (auto-zoomed audio + Fansub FX generator)
    m_karaokeWorkbench = new KaraokeWorkbenchPanel(this);
    m_karaokeDock = new QDockWidget(QStringLiteral("Karaoke Studio"), this);
    m_karaokeDock->setObjectName(QStringLiteral("KaraokeWorkbenchDock"));
    m_karaokeTitleBar = new TakariDockTitleBar(QStringLiteral("Karaoke Studio"), m_karaokeDock);
    m_karaokeDock->setTitleBarWidget(m_karaokeTitleBar);
    m_karaokeDock->setWidget(m_karaokeWorkbench);
    m_karaokeDock->setMinimumWidth(340);

    // Review & Export Workspace Docks (QC Auditor + Multi-Format Export Hub)
    m_qcPanel = new QcAuditorPanel(m_model, this);
    m_qcDock = new QDockWidget(QStringLiteral("QC Auditor"), this);
    m_qcDock->setObjectName(QStringLiteral("QcAuditorDock"));
    m_qcTitleBar = new TakariDockTitleBar(QStringLiteral("QC Auditor"), m_qcDock);
    m_qcDock->setTitleBarWidget(m_qcTitleBar);
    m_qcDock->setWidget(m_qcPanel);
    m_qcDock->setMinimumWidth(290);

    m_exportPanel = new ExportHubPanel(m_model, this);
    m_exportDock = new QDockWidget(QStringLiteral("Export & Deliver"), this);
    m_exportDock->setObjectName(QStringLiteral("ExportHubDock"));
    m_exportTitleBar = new TakariDockTitleBar(QStringLiteral("Export & Deliver"), m_exportDock);
    m_exportDock->setTitleBarWidget(m_exportTitleBar);
    m_exportDock->setWidget(m_exportPanel);
    m_exportDock->setMinimumWidth(270);

    // Multi-Track NLE Timeline
    m_timeline = new TimelinePanel(m_model, m_undoStack, this);
    m_timeline->setKaraokeWorkbench(m_karaokeWorkbench);
    m_timelineDock = new QDockWidget(QStringLiteral("Timeline"), this);
    m_timelineDock->setObjectName(QStringLiteral("TimelineDock"));
    m_timelineTitleBar = new TakariDockTitleBar(QStringLiteral("Timeline"), m_timelineDock);
    m_timelineDock->setTitleBarWidget(m_timelineTitleBar);
    m_timelineDock->setWidget(m_timeline);

    // Style Manager hooks from Properties & Subtitle Editor
    connect(m_effectControls, &EffectControlsPanel::styleManagerRequested, this, &MainWindow::openStyleManagerDialog);
    connect(m_rawAssEditor, &RawAssEditorPanel::styleManagerRequested, this, &MainWindow::openStyleManagerDialog);

    // Karaoke Studio zoomed audio & Fansub FX hooks
    connect(m_karaokeWorkbench, &KaraokeWorkbenchPanel::seekRequested, this, &MainWindow::setPlayheadMs);
    connect(m_karaokeWorkbench, &KaraokeWorkbenchPanel::boundaryDragged, this, &MainWindow::handleKaraokeBoundaryDragged);
    connect(m_karaokeWorkbench, &KaraokeWorkbenchPanel::applyFxToCurrentLineRequested, this,
            [this](const core::KaraokeFxConfig& cfg) { applyKaraokeFx(false, cfg); });
    connect(m_karaokeWorkbench, &KaraokeWorkbenchPanel::applyFxToAllLinesRequested, this,
            [this](const core::KaraokeFxConfig& cfg) { applyKaraokeFx(true, cfg); });
    connect(m_karaokeWorkbench, &KaraokeWorkbenchPanel::revertFxRequested, this, &MainWindow::revertKaraokeFx);

    // Review & Export QC / Deliver hooks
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
    connect(m_exportPanel, &ExportHubPanel::exportTxtRequested, this, &MainWindow::exportTxtFileDialog);
    connect(m_exportPanel, &ExportHubPanel::videoExportRequested, this, &MainWindow::openVideoExportDialog);
    connect(m_exportPanel, &ExportHubPanel::importSrtRequested, this, &MainWindow::importSrtFileDialog);
    connect(m_exportPanel, &ExportHubPanel::importTxtRequested, this, &MainWindow::importPlainTextDialog);
    connect(m_exportPanel, &ExportHubPanel::extractMkvSubRequested, this, &MainWindow::extractSubtitleFromMediaDialog);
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
    connect(m_programMonitor, &ProgramMonitorPanel::openMediaRequested, this, &MainWindow::openMediaFileDialog);
    connect(m_programMonitor, &ProgramMonitorPanel::openSubtitleRequested, this, &MainWindow::openSubtitleFileDialog);
    connect(m_programMonitor, &ProgramMonitorPanel::seekRequested, this, &MainWindow::setPlayheadMs);
    connect(m_programMonitor, &ProgramMonitorPanel::positionChanged, this, [this](int64_t ms) {
        m_playheadMs = ms;
        m_timeline->setPlayheadMs(ms);
        if (m_karaokeWorkbench) {
            m_karaokeWorkbench->setPlayheadMs(ms);
        }
        if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs && ms >= m_loopOutMs && !m_programMonitor->isPaused()) {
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
        setPlayheadMs(ms);
    });
    connect(m_timeline, &TimelinePanel::rowSelected, this, &MainWindow::selectRow);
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
    connect(m_timeline, &TimelinePanel::addMarkerOrTapRequested, this, &MainWindow::addMarkerOrTapKaraoke);
    connect(m_timeline, &TimelinePanel::splitAtMarkersRequested, this, &MainWindow::splitSelectedAtMarkers);
    connect(m_timeline, &TimelinePanel::karaokeTapModeToggled, this, [this](bool enabled) {
        if (enabled) {
            if (m_karaokeDock && !m_karaokeDock->isVisible()) {
                m_karaokeDock->show();
                m_karaokeDock->raise();
            }
            startKaraokeAutoSyllabify(false);
        } else {
            m_karaokeSession.reset();
            m_karaokeTargetRow = -1;
        }
    });
    connect(m_timeline, &TimelinePanel::karaokeTagTypeChanged, this, &MainWindow::changeKaraokeTagType);
    connect(m_timeline, &TimelinePanel::karaokeAutoSyllabifyRequested, this, [this]() {
        startKaraokeAutoSyllabify(true);
    });
    connect(m_timeline, &TimelinePanel::karaokeAnchorStartToggled, this, [this](bool) {
        if (m_timeline->isKaraokeTapMode() && m_karaokeTargetRow >= 0) {
            loadKaraokeRow(m_karaokeTargetRow, true);
        }
    });
    connect(m_timeline, &TimelinePanel::karaokeShiftTimingRequested, this, &MainWindow::shiftKaraokeTiming);
    connect(m_timeline, &TimelinePanel::karaokeCustomSplitApplied, this, &MainWindow::applyKaraokeCustomSplit);
    connect(m_timeline, &TimelinePanel::karaokeSyllableChipClicked, this, &MainWindow::handleKaraokeChipClicked);
    connect(m_timeline, &TimelinePanel::karaokeBoundaryDragged, this, &MainWindow::handleKaraokeBoundaryDragged);
    connect(m_timeline, &TimelinePanel::karaokeUndoTapRequested, this, &MainWindow::undoKaraokeTap);
    connect(m_timeline, &TimelinePanel::karaokeClearTapsRequested, this, &MainWindow::clearKaraokeTaps);
    connect(m_timeline, &TimelinePanel::karaokeStripTagsRequested, this, &MainWindow::stripKaraokeFromSelected);
    connect(m_timeline, &TimelinePanel::karaokeFinalizeRequested, this, &MainWindow::finalizeKaraokeTap);
    connect(m_timeline, &TimelinePanel::layerVisibilityChanged, this, &MainWindow::scheduleLiveAssSync);
    connect(m_timeline, &TimelinePanel::deleteTrackRequested, this, &MainWindow::deleteTrackLayer);
    connect(m_timeline, &TimelinePanel::splitAtSingleMarkerRequested, this, [this](int64_t ms) {
        const int row = resolveTargetRowForPlayhead(false);
        if (row >= 0) {
            handleRazorSplit(row, ms);
        }
    });
}

void MainWindow::resetPremiereLayout() {
    applyWorkspaceLayout(m_workspace);
}

void MainWindow::resetActiveWorkspaceLayout() {
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.remove(QStringLiteral("workspaces/%1/state").arg(workspacePresetKey(m_workspace)));
    }
    applyWorkspaceLayout(m_workspace);
    statusBar()->showMessage(QStringLiteral("Reset %1 workspace layout").arg(workspacePresetName(m_workspace)), 2000);
}

void MainWindow::setWorkspacePreset(WorkspacePreset preset, bool restoreSavedState) {
    if (m_panelMaximized) {
        toggleMaximizePanelUnderCursor();
    }
    if (m_workspace != preset) {
        saveWorkspaceState();
    }
    // Disarm intrusive Karaoke Tap Mode when leaving Karaoke workspace so shortcuts never leak
    if (m_workspace == WorkspacePreset::Karaoke && preset != WorkspacePreset::Karaoke &&
        m_timeline && m_timeline->isKaraokeTapMode()) {
        setKaraokeTapMode(false);
    }

    m_workspace = preset;
    if (m_workspaceBar) {
        m_workspaceBar->setActiveWorkspace(preset);
    }

    const bool restored = restoreSavedState && restoreWorkspaceState(preset);
    if (!restored) {
        applyWorkspaceLayout(preset);
    }

    // Apply workspace-specific ergonomic defaults
    if (m_timeline && m_timeline->canvas()) {
        if (preset == WorkspacePreset::Karaoke) {
            m_timeline->canvas()->setAudioLaneHeight(100);
        } else if (preset == WorkspacePreset::Typesetting) {
            m_timeline->canvas()->setAudioLaneHeight(50);
        } else {
            m_timeline->canvas()->setAudioLaneHeight(58);
        }
    }
    if (preset == WorkspacePreset::Karaoke) {
        const int cur = currentGridSourceRow();
        if (cur >= 0) {
            loadKaraokeRow(cur, false);
        }
    }
    if (preset == WorkspacePreset::Review) {
        if (m_qcPanel) m_qcPanel->refreshAudit();
        if (m_exportPanel) m_exportPanel->refreshSummary();
    }
    if (m_programMonitor) {
        if (preset == WorkspacePreset::Typesetting) {
            m_programMonitor->setVisualToolbarVisible(true);
            m_programMonitor->setVisualToolMode(VisualToolMode::PositionMove);
        } else {
            m_programMonitor->setVisualToolMode(VisualToolMode::Off);
            m_programMonitor->setVisualToolbarVisible(false);
        }
    }
    statusBar()->showMessage(QStringLiteral("Workspace: %1").arg(workspacePresetName(preset)), 2000);
}

void MainWindow::applyWorkspaceLayout(WorkspacePreset preset) {
    // Detach and re-place docks deterministically with explicit NLE proportions
    removeDockWidget(m_effectDock);
    removeDockWidget(m_gridDock);
    removeDockWidget(m_rawEditorDock);
    removeDockWidget(m_timelineDock);
    removeDockWidget(m_karaokeDock);
    removeDockWidget(m_qcDock);
    removeDockWidget(m_exportDock);

    m_effectDock->setFloating(false);
    m_gridDock->setFloating(false);
    m_rawEditorDock->setFloating(false);
    m_timelineDock->setFloating(false);
    m_karaokeDock->setFloating(false);
    m_qcDock->setFloating(false);
    m_exportDock->setFloating(false);

    switch (preset) {
        case WorkspacePreset::Subtitling: {
            // Default general-purpose workspace:
            // Top: Properties (left) | Program Monitor (center) | Subtitle Editor (right)
            // Bottom (100% width): Full-width Subtitle Grid stacked cleanly above Timeline
            addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
            addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            splitDockWidget(m_gridDock, m_timelineDock, Qt::Vertical);

            m_effectDock->show();
            m_rawEditorDock->show();
            m_gridDock->show();
            m_timelineDock->show();
            m_karaokeDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();

            resizeDocks({m_effectDock, m_rawEditorDock}, {272, 410}, Qt::Horizontal);
            resizeDocks({m_gridDock, m_timelineDock}, {190, 220}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Typesetting: {
            // Visual Typesetting workspace:
            // Large Program Monitor; right side has Properties + Editor; slim tabbed bottom
            addDockWidget(Qt::RightDockWidgetArea, m_effectDock);
            addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            splitDockWidget(m_effectDock, m_rawEditorDock, Qt::Vertical);
            tabifyDockWidget(m_timelineDock, m_gridDock);

            m_effectDock->show();
            m_rawEditorDock->show();
            m_timelineDock->show();
            m_gridDock->show();
            m_karaokeDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            m_timelineDock->raise();

            resizeDocks({m_effectDock}, {330}, Qt::Horizontal);
            resizeDocks({m_effectDock, m_rawEditorDock}, {380, 180}, Qt::Vertical);
            resizeDocks({m_timelineDock}, {195}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Karaoke: {
            // Rebuilt Karaoke Studio workspace:
            // Right side: Spacious 2-tab Karaoke Studio (Auto-Zoomed Waveform + Fansub FX)
            // Bottom: Full-width Timeline + tabbed Subtitle Grid
            addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            tabifyDockWidget(m_karaokeDock, m_rawEditorDock);
            tabifyDockWidget(m_timelineDock, m_gridDock);

            m_effectDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            m_karaokeDock->show();
            m_rawEditorDock->show();
            m_timelineDock->show();
            m_gridDock->show();
            m_karaokeDock->raise();
            m_timelineDock->raise();

            resizeDocks({m_karaokeDock}, {520}, Qt::Horizontal);
            resizeDocks({m_timelineDock}, {245}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Review: {
            // Purpose-built Final Finishing Workspace ("Review & Export"):
            // Left: Live QC Issue Auditor + Timing Polish | Center: Clean Program Monitor | Right: Multi-Format Export Hub
            // Bottom: Slim Full-Width Subtitle Grid to inspect/fix clicked QC issues immediately
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
            addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            tabifyDockWidget(m_gridDock, m_timelineDock);

            m_effectDock->hide();
            m_rawEditorDock->hide();
            m_karaokeDock->hide();
            m_qcDock->show();
            m_exportDock->show();
            m_gridDock->show();
            m_timelineDock->show();
            m_gridDock->raise();

            resizeDocks({m_qcDock, m_exportDock}, {340, 310}, Qt::Horizontal);
            resizeDocks({m_gridDock}, {195}, Qt::Vertical);
            break;
        }
    }
}

void MainWindow::saveWorkspaceState() const {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    settings.setValue(QStringLiteral("workspaces/%1/state").arg(workspacePresetKey(m_workspace)), saveState());
}

bool MainWindow::restoreWorkspaceState(WorkspacePreset preset) {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return false;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    const QByteArray state = settings.value(QStringLiteral("workspaces/%1/state").arg(workspacePresetKey(preset))).toByteArray();
    if (state.isEmpty()) {
        return false;
    }
    // Always ensure docks are attached before restoreState so Qt restores visibility & split ratios reliably
    applyWorkspaceLayout(preset);
    return restoreState(state);
}

void MainWindow::loadSessionSettings() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        applyWorkspaceLayout(WorkspacePreset::Subtitling);
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    m_recentFiles = settings.value(QStringLiteral("files/recent")).toStringList();
    rebuildRecentFilesMenu();

    const QByteArray geom = settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geom.isEmpty()) {
        restoreGeometry(geom);
    }
    const WorkspacePreset savedWs = workspacePresetFromKey(
        settings.value(QStringLiteral("workspaces/active"), QStringLiteral("subtitling")).toString()
    );
    setWorkspacePreset(savedWs, true);
}

void MainWindow::saveSessionSettings() const {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("workspaces/active"), workspacePresetKey(m_workspace));
    settings.setValue(QStringLiteral("files/recent"), m_recentFiles);
    saveWorkspaceState();
}

void MainWindow::addRecentFile(const QString& filePath) {
    const QString cleaned = QDir::toNativeSeparators(QFileInfo(filePath).absoluteFilePath());
    if (cleaned.isEmpty()) {
        return;
    }
    m_recentFiles.removeAll(cleaned);
    m_recentFiles.prepend(cleaned);
    while (m_recentFiles.size() > 10) {
        m_recentFiles.removeLast();
    }
    rebuildRecentFilesMenu();
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(QStringLiteral("files/recent"), m_recentFiles);
    }
}

void MainWindow::rebuildRecentFilesMenu() {
    if (!m_recentFilesMenu) {
        return;
    }
    m_recentFilesMenu->clear();
    if (m_recentFiles.isEmpty()) {
        auto* emptyAct = m_recentFilesMenu->addAction(QStringLiteral("(No Recent Files)"));
        emptyAct->setEnabled(false);
        return;
    }
    for (const QString& path : m_recentFiles) {
        const QFileInfo fi(path);
        const QString label = QStringLiteral("%1  (%2)").arg(fi.fileName(), fi.path());
        m_recentFilesMenu->addAction(label, this, [this, path]() {
            const QString ext = QFileInfo(path).suffix().toLower();
            if (isSubtitleExtension(ext)) {
                if (maybeSaveBeforeDiscard()) {
                    openFile(path);
                }
            } else if (isMediaExtension(ext)) {
                openMediaFile(path);
            }
        });
    }
    m_recentFilesMenu->addSeparator();
    m_recentFilesMenu->addAction(QStringLiteral("Clear Recent Files"), this, [this]() {
        m_recentFiles.clear();
        rebuildRecentFilesMenu();
        if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
            QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
            settings.remove(QStringLiteral("files/recent"));
        }
    });
}

void MainWindow::openSubtitleFileDialog() {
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
}

void MainWindow::openMediaFileDialog() {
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

int MainWindow::currentGridSourceRow() const {
    return m_gridPanel ? m_gridPanel->currentSourceRow() : -1;
}

void MainWindow::setupMenusAndToolbar() {
    // 1. &File
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    auto* newAct = fileMenu->addAction(QIcon(QStringLiteral(":/icons/new.svg")), QStringLiteral("&New Script"), QKeySequence::New, this, [this]() {
        if (maybeSaveBeforeDiscard()) {
            newDocument();
        }
    });
    auto* openAct = fileMenu->addAction(QIcon(QStringLiteral(":/icons/open.svg")), QStringLiteral("&Open .ass/.ssa..."), QKeySequence::Open, this, &MainWindow::openSubtitleFileDialog);
    auto* openMediaAct = fileMenu->addAction(
        QIcon(QStringLiteral(":/icons/open-media.svg")),
        QStringLiteral("Open &Video / Audio..."),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O),
        this,
        &MainWindow::openMediaFileDialog
    );
    m_recentFilesMenu = fileMenu->addMenu(QStringLiteral("Open &Recent"));
    rebuildRecentFilesMenu();
    auto* saveAct = fileMenu->addAction(QIcon(QStringLiteral(":/icons/save.svg")), QStringLiteral("&Save"), QKeySequence::Save, this, [this]() {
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
    auto* importMenu = fileMenu->addMenu(QStringLiteral("&Import"));
    importMenu->addAction(QStringLiteral("Extract Subtitle from Video (.mkv / .mp4)..."), this, &MainWindow::extractSubtitleFromMediaDialog);
    importMenu->addAction(QStringLiteral("SubRip Subtitle (.srt)..."), this, &MainWindow::importSrtFileDialog);
    importMenu->addAction(QStringLiteral("Plain Text Lyrics / Transcript (.txt)..."), this, &MainWindow::importPlainTextDialog);

    auto* exportMenu = fileMenu->addMenu(QStringLiteral("&Export"));
    exportMenu->addAction(QStringLiteral("Render Hardsub / Mux MKV Video (FFmpeg)..."), this, &MainWindow::openVideoExportDialog);
    exportMenu->addSeparator();
    exportMenu->addAction(QStringLiteral("YouTube Stylish (.ytt / .srv3)..."), this, &MainWindow::exportYttFileDialog);
    exportMenu->addAction(QStringLiteral("SubRip (.srt)..."), this, &MainWindow::exportSrtFileDialog);
    exportMenu->addAction(QStringLiteral("WebVTT (.vtt)..."), this, &MainWindow::exportVttFileDialog);
    exportMenu->addAction(QStringLiteral("Plain Text Transcript (.txt)..."), this, &MainWindow::exportTxtFileDialog);

    fileMenu->addAction(QStringLiteral("Script &Properties && Resample..."), this, &MainWindow::openScriptPropertiesDialog);
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    // 2. &Edit (Premiere Pro Undo Ctrl+Z & Redo Ctrl+Shift+Z / Ctrl+Y)
    auto* editMenu = menuBar()->addMenu(QStringLiteral("&Edit"));
    auto* undoAct = m_undoStack->createUndoAction(this, QStringLiteral("&Undo"));
    undoAct->setIcon(QIcon(QStringLiteral(":/icons/undo.svg")));
    undoAct->setShortcut(QKeySequence::Undo);
    undoAct->setToolTip(QStringLiteral("Undo (Ctrl+Z)"));
    auto* redoAct = m_undoStack->createRedoAction(this, QStringLiteral("&Redo"));
    redoAct->setIcon(QIcon(QStringLiteral(":/icons/redo.svg")));
    redoAct->setShortcuts({
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z),
        QKeySequence(Qt::CTRL | Qt::Key_Y)
    });
    redoAct->setToolTip(QStringLiteral("Redo (Ctrl+Shift+Z / Ctrl+Y)"));
    editMenu->addAction(undoAct);
    editMenu->addAction(redoAct);
    editMenu->addSeparator();

    // Note: Ctrl+A & Delete are dispatched via eventFilter so they never hijack text editing
    editMenu->addAction(QStringLiteral("Select &All\tCtrl+A"), this, &MainWindow::selectAllLines);
    editMenu->addAction(QStringLiteral("Dese&lect All"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A),
                        this, &MainWindow::deselectAllLines);
    editMenu->addAction(QStringLiteral("&Filter Subtitle Grid..."), QKeySequence::Find,
                        this, &MainWindow::focusGridFilter);
    editMenu->addAction(QStringLiteral("Find && &Replace..."), QKeySequence(Qt::CTRL | Qt::Key_H),
                        this, &MainWindow::openFindReplaceDialog);
    editMenu->addSeparator();

    auto* insertAtPlayheadAct = editMenu->addAction(
        QIcon(QStringLiteral(":/icons/insert.svg")),
        QStringLiteral("&Insert Subtitle at Playhead"),
        QKeySequence(Qt::CTRL | Qt::Key_I),
        this,
        &MainWindow::insertLineAtPlayhead
    );
    insertAtPlayheadAct->setToolTip(QStringLiteral("Insert Subtitle at Playhead (Ctrl+I)"));
    auto* insertAfterAct = editMenu->addAction(
        QStringLiteral("Insert Subtitle &After Selected"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I),
        this,
        &MainWindow::insertLineAfterSelected
    );
    auto* insertLoopAct = editMenu->addAction(
        QStringLiteral("Insert Subtitle for &Loop Range (I..O)"),
        this,
        &MainWindow::insertLineForLoopRange
    );
    editMenu->addAction(QStringLiteral("Du&plicate Selected"), QKeySequence(Qt::CTRL | Qt::Key_D),
                        this, &MainWindow::duplicateSelectedLines);
    auto* deleteAct = editMenu->addAction(QIcon(QStringLiteral(":/icons/delete.svg")), QStringLiteral("&Delete Selected\tDel"), this, &MainWindow::deleteSelectedLine);
    editMenu->addAction(QStringLiteral("Ripple De&lete Selected\tShift+Del"), this, &MainWindow::rippleDeleteSelectedLines);
    editMenu->addSeparator();

    auto* keymapMenu = editMenu->addMenu(QStringLiteral("&Keymap Profile"));
    auto* keymapGroup = new QActionGroup(this);
    keymapGroup->setExclusive(true);
    m_premiereProfileAction = keymapMenu->addAction(QStringLiteral("&Premiere Pro (Default)"));
    m_premiereProfileAction->setCheckable(true);
    m_premiereProfileAction->setChecked(m_keymap.profile() == KeymapProfile::PremiereDefault);
    keymapGroup->addAction(m_premiereProfileAction);
    connect(m_premiereProfileAction, &QAction::triggered, this, [this]() {
        setKeymapProfile(KeymapProfile::PremiereDefault);
    });
    m_aegisubProfileAction = keymapMenu->addAction(QStringLiteral("&Aegisub Classic (S/Q/W/G Audio Timing)"));
    m_aegisubProfileAction->setCheckable(true);
    m_aegisubProfileAction->setChecked(m_keymap.profile() == KeymapProfile::AegisubClassic);
    keymapGroup->addAction(m_aegisubProfileAction);
    connect(m_aegisubProfileAction, &QAction::triggered, this, [this]() {
        setKeymapProfile(KeymapProfile::AegisubClassic);
    });

    // 3. &Subtitle (Premiere Pro Clip menu equivalent)
    auto* subtitleMenu = menuBar()->addMenu(QStringLiteral("&Subtitle"));
    subtitleMenu->addAction(QStringLiteral("&Enable / Disable (Comment)\tShift+E"), this, &MainWindow::toggleSelectedComment);
    subtitleMenu->addAction(QStringLiteral("Select Clip at &Playhead\tD"), this, &MainWindow::selectClipAtPlayhead);
    subtitleMenu->addAction(QStringLiteral("&Edit Subtitle Text\tEnter"), this, [this]() {
        m_rawAssEditor->focusTextEditor(false);
    });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Next Subtitle\tTab"), this, [this]() { selectNextSubtitle(false); });
    subtitleMenu->addAction(QStringLiteral("Pre&vious Subtitle\tShift+Tab"), this, [this]() { selectPreviousSubtitle(false); });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Nudge &Left 1 Frame\tAlt+Left"), this, [this]() { nudgeSelectedLines(-1); });
    subtitleMenu->addAction(QStringLiteral("Nudge &Right 1 Frame\tAlt+Right"), this, [this]() { nudgeSelectedLines(1); });
    subtitleMenu->addAction(QStringLiteral("Nudge Left 5 Frames\tShift+Alt+Left"), this, [this]() { nudgeSelectedLines(-5); });
    subtitleMenu->addAction(QStringLiteral("Nudge Right 5 Frames\tShift+Alt+Right"), this, [this]() { nudgeSelectedLines(5); });
    subtitleMenu->addAction(QStringLiteral("Move to Layer &Up\tAlt+Up"), this, [this]() { changeSelectedLayer(1); });
    subtitleMenu->addAction(QStringLiteral("Move to Layer &Down\tAlt+Down"), this, [this]() { changeSelectedLayer(-1); });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Snap Start to Video Frame\tCtrl+3"), this, [this]() { snapLineBoundaryToPlayhead(false); });
    subtitleMenu->addAction(QStringLiteral("Snap End to Video Frame\tCtrl+4"), this, [this]() { snapLineBoundaryToPlayhead(true); });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Join Selected Lines (\\N)"), QKeySequence(Qt::CTRL | Qt::Key_J),
                            this, [this]() { joinSelectedLines(QStringLiteral("\\N")); });
    subtitleMenu->addAction(QStringLiteral("&Sort Script by Start Time"), this, &MainWindow::sortScriptByStartTime);
    subtitleMenu->addAction(QStringLiteral("Copy &Plain Text"), this, &MainWindow::copySelectedPlainText);
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Style Manager..."), this, &MainWindow::openStyleManagerDialog);
    subtitleMenu->addAction(QStringLiteral("S&hift Times..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), this, [this]() {
        openTimingToolsDialog(TimingToolsDialog::ModeTab::ShiftTimes);
    });
    subtitleMenu->addAction(QStringLiteral("Timing &Post-Processor..."), this, [this]() {
        openTimingToolsDialog(TimingToolsDialog::ModeTab::PostProcessor);
    });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Remove &Karaoke Tags (\\k/\\kf/\\ko)"), this, &MainWindow::stripKaraokeFromSelected);

    // 4. &Sequence (Premiere Pro Sequence menu equivalent)
    auto* sequenceMenu = menuBar()->addMenu(QStringLiteral("Se&quence"));
    auto* addEditAct = sequenceMenu->addAction(QIcon(QStringLiteral(":/icons/split.svg")), QStringLiteral("&Add Edit (Split at Playhead)"), QKeySequence(Qt::CTRL | Qt::Key_K),
                                               this, &MainWindow::liveSplitAtPlayhead);
    sequenceMenu->addAction(QStringLiteral("Add Edit to All &Tracks"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K),
                            this, &MainWindow::liveSplitAllTracksAtPlayhead);
    sequenceMenu->addAction(QStringLiteral("Trim &Start & Cut Previous Overlap\tQ / ["), this, &MainWindow::liveTrimStartAtPlayhead);
    sequenceMenu->addAction(QStringLiteral("Trim &End (Discard Right Tail)\tW / ]"), this, &MainWindow::liveTrimEndAtPlayhead);
    sequenceMenu->addSeparator();

    m_followPlayheadAction = sequenceMenu->addAction(QStringLiteral("Selection &Follows Playhead (Auto-Select)"));
    m_followPlayheadAction->setCheckable(true);
    m_followPlayheadAction->setChecked(m_selectionFollowsPlayhead);
    connect(m_followPlayheadAction, &QAction::toggled, this, &MainWindow::setSelectionFollowsPlayhead);

    sequenceMenu->addAction(QStringLiteral("Toggle S&napping\tS"), this, [this]() { m_timeline->toggleSnapping(); });
    sequenceMenu->addSeparator();
    sequenceMenu->addAction(QStringLiteral("Selection Tool\tV"), this, [this]() { m_timeline->setTool(TimelineTool::Select); });
    sequenceMenu->addAction(QStringLiteral("Track Select &Forward Tool\tA"), this, [this]() { m_timeline->setTool(TimelineTool::TrackSelectForward); });
    sequenceMenu->addAction(QStringLiteral("Rolling &Edit Tool\tN"), this, [this]() { m_timeline->setTool(TimelineTool::RollingEdit); });
    sequenceMenu->addAction(QStringLiteral("&Razor Tool\tC"), this, [this]() { m_timeline->setTool(TimelineTool::Razor); });
    sequenceMenu->addAction(QStringLiteral("&Hand (Pan) Tool\tH"), this, [this]() { m_timeline->setTool(TimelineTool::Hand); });
    sequenceMenu->addAction(QStringLiteral("&Zoom Tool\tZ"), this, [this]() { m_timeline->setTool(TimelineTool::Zoom); });
    sequenceMenu->addSeparator();
    sequenceMenu->addAction(QStringLiteral("Zoom &In\t="), this, [this]() { m_timeline->zoomIn(); });
    sequenceMenu->addAction(QStringLiteral("Zoom &Out\t-"), this, [this]() { m_timeline->zoomOut(); });
    sequenceMenu->addAction(QStringLiteral("Zoom to &Fit\t\\"), this, [this]() { m_timeline->zoomToFit(); });

    // 5. &Markers (Premiere Pro Markers menu)
    auto* markersMenu = menuBar()->addMenu(QStringLiteral("&Markers"));
    markersMenu->addAction(QStringLiteral("&Add Marker / Karaoke Tap\tM"), this, &MainWindow::addMarkerOrTapKaraoke);
    markersMenu->addAction(QStringLiteral("Go to &Next Marker\tShift+M"), this, [this]() { jumpToAdjacentMarker(1); });
    markersMenu->addAction(QStringLiteral("Go to &Previous Marker"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M),
                           this, [this]() { jumpToAdjacentMarker(-1); });
    markersMenu->addSeparator();
    markersMenu->addAction(QStringLiteral("&Split Selected Clip at Markers"), this, &MainWindow::splitSelectedAtMarkers);
    markersMenu->addAction(QStringLiteral("&Delete Marker at Playhead"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_M),
                           this, &MainWindow::deleteMarkerAtPlayhead);
    markersMenu->addAction(QStringLiteral("&Clear All Markers"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_M),
                           this, [this]() {
                               m_timeline->clearMarkers();
                               statusBar()->showMessage(QStringLiteral("Cleared all markers"), 2000);
                           });

    // 6. &Playback
    auto* playbackMenu = menuBar()->addMenu(QStringLiteral("&Playback"));
    playbackMenu->addAction(QStringLiteral("&Play / Pause\tSpace"), this, [this]() {
        m_shuttleStep = 0;
        m_programMonitor->setPlaybackSpeed(1.0);
        m_programMonitor->togglePlayPause();
    });
    playbackMenu->addAction(QStringLiteral("Step Back 1 Frame\tLeft"), this, [this]() { m_programMonitor->stepFrames(-1); });
    playbackMenu->addAction(QStringLiteral("Step Forward 1 Frame\tRight"), this, [this]() { m_programMonitor->stepFrames(1); });
    playbackMenu->addAction(QStringLiteral("Previous &Edit Point\tUp"), this, [this]() { jumpToAdjacentEditPoint(-1); });
    playbackMenu->addAction(QStringLiteral("Next Edit &Point\tDown"), this, [this]() { jumpToAdjacentEditPoint(1); });
    playbackMenu->addAction(QStringLiteral("Previous &Keyframe"), QKeySequence(Qt::CTRL | Qt::Key_Left),
                            this, [this]() { jumpToAdjacentKeyframe(-1); });
    playbackMenu->addAction(QStringLiteral("Next Key&frame"), QKeySequence(Qt::CTRL | Qt::Key_Right),
                            this, [this]() { jumpToAdjacentKeyframe(1); });
    playbackMenu->addAction(QStringLiteral("Jump to Active Line Start\tCtrl+1"), this, [this]() { jumpVideoToLineBoundary(false); });
    playbackMenu->addAction(QStringLiteral("Jump to Active Line End\tCtrl+2"), this, [this]() { jumpVideoToLineBoundary(true); });
    playbackMenu->addAction(QStringLiteral("Go to &Start\tHome"), this, [this]() { setPlayheadMs(0); });
    playbackMenu->addAction(QStringLiteral("Go to En&d\tEnd"), this, [this]() {
        setPlayheadMs(static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0)));
    });
    playbackMenu->addSeparator();
    playbackMenu->addAction(QStringLiteral("Set Loop &In\tI"), this, [this]() {
        m_loopInMs = m_playheadMs;
        m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
        m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
    });
    playbackMenu->addAction(QStringLiteral("Set Loop &Out\tO"), this, [this]() {
        m_loopOutMs = m_playheadMs;
        m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
        m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
    });
    playbackMenu->addAction(QStringLiteral("Clear Loop In / Out\tAlt+X"), this, &MainWindow::clearLoopRange);
    playbackMenu->addSeparator();

    auto* hwDecMenu = playbackMenu->addMenu(QStringLiteral("&Hardware Decoding"));
    auto* hwDecGroup = new QActionGroup(this);
    hwDecGroup->setExclusive(true);

    auto* hwAutoCopy = hwDecMenu->addAction(QStringLiteral("Auto &Copy (Recommended — 10-bit Safe)"));
    hwAutoCopy->setCheckable(true);
    hwAutoCopy->setChecked(true);
    hwDecGroup->addAction(hwAutoCopy);
    connect(hwAutoCopy, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::AutoCopy);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Auto Copy (recommended for Windows/10-bit)"), 3000);
    });

    auto* hwAutoSafe = hwDecMenu->addAction(QStringLiteral("Auto &Safe (Zero-Copy GPU)"));
    hwAutoSafe->setCheckable(true);
    hwDecGroup->addAction(hwAutoSafe);
    connect(hwAutoSafe, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::AutoSafe);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Auto Safe"), 3000);
    });

    auto* hwSoftware = hwDecMenu->addAction(QStringLiteral("Software &CPU (Fallback)"));
    hwSoftware->setCheckable(true);
    hwDecGroup->addAction(hwSoftware);
    connect(hwSoftware, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::Software);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Software CPU Fallback"), 3000);
    });

    // 7. &Window
    auto* windowMenu = menuBar()->addMenu(QStringLiteral("&Window"));
    auto* wsMenu = windowMenu->addMenu(QStringLiteral("&Workspaces"));
    wsMenu->addAction(QStringLiteral("&Subtitling (Default)"), this, [this]() { setWorkspacePreset(WorkspacePreset::Subtitling); });
    wsMenu->addAction(QStringLiteral("&Typesetting"), this, [this]() { setWorkspacePreset(WorkspacePreset::Typesetting); });
    wsMenu->addAction(QStringLiteral("&Karaoke"), this, [this]() { setWorkspacePreset(WorkspacePreset::Karaoke); });
    wsMenu->addAction(QStringLiteral("&Review && Translation"), this, [this]() { setWorkspacePreset(WorkspacePreset::Review); });
    windowMenu->addSeparator();
    windowMenu->addAction(m_effectDock->toggleViewAction());
    windowMenu->addAction(m_rawEditorDock->toggleViewAction());
    windowMenu->addAction(m_gridDock->toggleViewAction());
    windowMenu->addAction(m_timelineDock->toggleViewAction());
    windowMenu->addAction(m_karaokeDock->toggleViewAction());
    windowMenu->addAction(m_qcDock->toggleViewAction());
    windowMenu->addAction(m_exportDock->toggleViewAction());
    windowMenu->addSeparator();
    windowMenu->addAction(QStringLiteral("&Maximize / Restore Panel Under Cursor\t`"), this, &MainWindow::toggleMaximizePanelUnderCursor);
    windowMenu->addAction(QStringLiteral("&Reset Current Workspace Layout"), this, &MainWindow::resetActiveWorkspaceLayout);

    // Main Toolbar — monochrome tool actions left, flat NLE Workspace Switcher centered
    auto* toolbar = addToolBar(QStringLiteral("Main"));
    toolbar->setObjectName(QStringLiteral("MainToolBar"));
    toolbar->setMovable(false);
    toolbar->setIconSize(QSize(15, 15));
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->addAction(newAct);
    toolbar->addAction(openAct);
    toolbar->addAction(openMediaAct);
    toolbar->addAction(saveAct);
    toolbar->addSeparator();
    toolbar->addAction(undoAct);
    toolbar->addAction(redoAct);
    toolbar->addSeparator();
    auto* insertMenu = new QMenu(this);
    insertMenu->addAction(insertAtPlayheadAct);
    insertMenu->addAction(insertAfterAct);
    insertMenu->addAction(insertLoopAct);
    auto* insertToolBtn = new QToolButton(toolbar);
    insertToolBtn->setDefaultAction(insertAtPlayheadAct);
    insertToolBtn->setMenu(insertMenu);
    insertToolBtn->setPopupMode(QToolButton::MenuButtonPopup);
    toolbar->addWidget(insertToolBtn);
    toolbar->addAction(deleteAct);
    toolbar->addAction(addEditAct);

    auto* leftSpacer = new QWidget(toolbar);
    leftSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(leftSpacer);

    m_workspaceBar = new WorkspaceSwitcherBar(toolbar);
    m_workspaceBar->setActiveWorkspace(m_workspace);
    connect(m_workspaceBar, &WorkspaceSwitcherBar::workspaceSelected, this, [this](WorkspacePreset preset) {
        setWorkspacePreset(preset, true);
    });
    toolbar->addWidget(m_workspaceBar);

    auto* rightSpacer = new QWidget(toolbar);
    rightSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(rightSpacer);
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
    syncScriptResolutionToOverlay();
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
    saveSessionSettings();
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
    auto* targetWidget = qobject_cast<QWidget*>(watched);
    if (!targetWidget || (targetWidget != this && !isAncestorOf(targetWidget))) {
        return QMainWindow::eventFilter(watched, event);
    }

    // Track Alt consumption on Wheel / Mouse (e.g. Alt+Wheel zoom, Alt+Drag) so releasing Alt
    // does not hand focus to QMenuBar on Windows, while a bare Alt tap still opens the menu bar.
    if (event->type() == QEvent::Wheel) {
        const auto* we = static_cast<const QWheelEvent*>(event);
        if ((we->modifiers() & Qt::AltModifier) != 0) {
            m_altConsumedByShortcutOrWheel = true;
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::MouseButtonPress) {
        const auto* me = static_cast<const QMouseEvent*>(event);
        if ((me->modifiers() & Qt::AltModifier) != 0) {
            m_altConsumedByShortcutOrWheel = true;
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::WindowDeactivate) {
        m_keyKHeld = false;
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() == QEvent::KeyRelease) {
        const auto* ke = static_cast<const QKeyEvent*>(event);
        if (ke->key() == Qt::Key_K && !ke->isAutoRepeat()) {
            m_keyKHeld = false;
        }
        if (ke->key() == Qt::Key_Alt && m_altConsumedByShortcutOrWheel) {
            m_altConsumedByShortcutOrWheel = false;
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    if (event->type() != QEvent::KeyPress) {
        return QMainWindow::eventFilter(watched, event);
    }

    auto* ke = static_cast<QKeyEvent*>(event);
    if (ke->key() == Qt::Key_Alt && !ke->isAutoRepeat()) {
        m_altConsumedByShortcutOrWheel = false;
        return QMainWindow::eventFilter(watched, event);
    }
    if (ke->key() == Qt::Key_K && !ke->isAutoRepeat() && !isTextInputFocused()) {
        m_keyKHeld = true;
    }

    const Qt::KeyboardModifiers mods = ke->modifiers();
    const bool hasCtrl = (mods & Qt::ControlModifier) != 0;
    const bool hasAlt = (mods & Qt::AltModifier) != 0;
    const bool hasShift = (mods & Qt::ShiftModifier) != 0;

    // 1. Esc: exit any text input immediately back to Timeline shortcut mode, or cancel timeline drag
    if (ke->key() == Qt::Key_Escape && !hasCtrl && !hasAlt) {
        const bool targetIsText = qobject_cast<QPlainTextEdit*>(targetWidget) != nullptr ||
                                  qobject_cast<QTextEdit*>(targetWidget) != nullptr ||
                                  qobject_cast<QLineEdit*>(targetWidget) != nullptr ||
                                  qobject_cast<QAbstractSpinBox*>(targetWidget) != nullptr;
        if (isTextInputFocused() || targetIsText) {
            if (QWidget* fw = focusWidget()) {
                fw->clearFocus();
            }
            targetWidget->clearFocus();
            if (m_timeline && m_timeline->canvas()) {
                m_timeline->canvas()->setFocus(Qt::OtherFocusReason);
            }
            statusBar()->showMessage(QStringLiteral("Exited text input — Timeline shortcuts active"), 1500);
            return true;
        }
        if (m_timeline && m_timeline->isDragging()) {
            m_timeline->cancelActiveDrag();
            return true;
        }
        if (m_timeline && m_timeline->isKaraokeTapMode()) {
            setKaraokeTapMode(false);
            statusBar()->showMessage(QStringLiteral("Exited Karaoke Tap Mode"), 1500);
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    // 2. Tab / Shift+Tab: jump directly to Next / Previous subtitle
    if ((ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) && !hasCtrl && !hasAlt) {
        const bool isBacktab = (ke->key() == Qt::Key_Backtab) || hasShift;
        const bool inMainTextEdit = m_rawAssEditor && (
            focusWidget() == m_rawAssEditor->textEdit() || targetWidget == m_rawAssEditor->textEdit() ||
            focusWidget() == m_rawAssEditor->cleanTextEdit() || targetWidget == m_rawAssEditor->cleanTextEdit()
        );
        if (inMainTextEdit) {
            if (isBacktab) {
                selectPreviousSubtitle(true);
            } else {
                selectNextSubtitle(true);
            }
            return true;
        }
        if (!isTextInputFocused()) {
            if (isBacktab) {
                selectPreviousSubtitle(false);
            } else {
                selectNextSubtitle(false);
            }
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    // 3. Inside main Subtitle text editor (Text or Raw ASS), route Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y directly to QUndoStack
    if (m_rawAssEditor && (
            focusWidget() == m_rawAssEditor->textEdit() || targetWidget == m_rawAssEditor->textEdit() ||
            focusWidget() == m_rawAssEditor->cleanTextEdit() || targetWidget == m_rawAssEditor->cleanTextEdit()
        ) && hasCtrl && !hasAlt) {
        if (!hasShift && ke->key() == Qt::Key_Z) {
            m_undoStack->undo();
            return true;
        }
        if ((hasShift && ke->key() == Qt::Key_Z) || (!hasShift && ke->key() == Qt::Key_Y)) {
            m_undoStack->redo();
            return true;
        }
    }

    // 4a. Ctrl+Z while in active Karaoke Tap Mode undoes the last syllable tap first
    if (!isTextInputFocused() && hasCtrl && !hasAlt && !hasShift && ke->key() == Qt::Key_Z &&
        m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
        const size_t minTaps = m_karaokeSession.isStartAnchored() ? 1u : 0u;
        if (m_karaokeSession.tapCount() > minTaps) {
            undoKaraokeTap();
            return true;
        }
    }

    // 4b. Backspace / Enter / F2 non-text special handlers
    if (!isTextInputFocused() && !hasCtrl && !hasAlt && !hasShift) {
        if (ke->key() == Qt::Key_Backspace) {
            if (m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
                undoKaraokeTap();
                return true;
            }
            if (m_timeline && m_timeline->deleteSelectedMarker()) {
                statusBar()->showMessage(QStringLiteral("Deleted selected marker"), 1500);
                return true;
            }
            deleteSelectedLine();
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter || ke->key() == Qt::Key_F2) {
            if (m_rawAssEditor && m_rawAssEditor->isEnabled()) {
                m_rawAssEditor->focusTextEditor(false);
                return true;
            }
        }
    }

    // 4c. Visual Typesetting keyboard position nudge (Ctrl+Shift+Arrows = 5px, Ctrl+Up/Down = 1px) when overlay tool active
    if (!isTextInputFocused() && hasCtrl && !hasAlt &&
        m_programMonitor && m_programMonitor->visualOverlay() &&
        m_programMonitor->visualOverlay()->toolMode() != VisualToolMode::Off) {
        const double step = hasShift ? 5.0 : 1.0;
        if (hasShift && ke->key() == Qt::Key_Left) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(-step, 0.0);
            return true;
        }
        if (hasShift && ke->key() == Qt::Key_Right) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(step, 0.0);
            return true;
        }
        if (ke->key() == Qt::Key_Up) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(0.0, -step);
            return true;
        }
        if (ke->key() == Qt::Key_Down) {
            m_programMonitor->visualOverlay()->nudgeActivePosition(0.0, step);
            return true;
        }
    }

    // 5. Data-driven KeymapRegistry dispatch (Premiere Default vs Aegisub Classic + typing-safe Ctrl+Space/Enter/1..4)
    if (const auto action = m_keymap.resolve(ke, isTextInputFocused(), focusWidget() == m_subtitleGrid, m_keyKHeld)) {
        if (hasAlt) {
            m_altConsumedByShortcutOrWheel = true;
        }
        executeShortcutAction(*action);
        return true;
    }

    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::executeShortcutAction(ShortcutAction action) {
    switch (action) {
        case ShortcutAction::PlayPause:
        case ShortcutAction::PlayPauseWhileTyping:
            stopReverseShuttle();
            m_shuttleStep = 0;
            m_programMonitor->setPlaybackSpeed(1.0);
            m_programMonitor->togglePlayPause();
            break;
        case ShortcutAction::CommitAndNextWhileTyping:
            selectNextSubtitle(true);
            break;
        case ShortcutAction::ShuttleReverse:
            applyShuttleKey(-1, false);
            break;
        case ShortcutAction::ShuttleStop:
            applyShuttleKey(0, false);
            break;
        case ShortcutAction::ShuttleForward:
            applyShuttleKey(1, false);
            break;
        case ShortcutAction::ShuttleSlowReverse:
            applyShuttleKey(-1, true);
            break;
        case ShortcutAction::ShuttleSlowForward:
            applyShuttleKey(1, true);
            break;
        case ShortcutAction::StepBack1:
            stopReverseShuttle();
            m_programMonitor->stepFrames(-1);
            break;
        case ShortcutAction::StepForward1:
            stopReverseShuttle();
            m_programMonitor->stepFrames(1);
            break;
        case ShortcutAction::StepBack5:
            stopReverseShuttle();
            m_programMonitor->stepFrames(-5);
            break;
        case ShortcutAction::StepForward5:
            stopReverseShuttle();
            m_programMonitor->stepFrames(5);
            break;
        case ShortcutAction::PrevEditPoint:
            jumpToAdjacentEditPoint(-1);
            break;
        case ShortcutAction::NextEditPoint:
            jumpToAdjacentEditPoint(1);
            break;
        case ShortcutAction::GoToStart:
            stopReverseShuttle();
            setPlayheadMs(0);
            break;
        case ShortcutAction::GoToEnd:
            stopReverseShuttle();
            setPlayheadMs(static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0)));
            break;
        case ShortcutAction::ToolSelect:
            m_timeline->setTool(TimelineTool::Select);
            statusBar()->showMessage(QStringLiteral("Tool: Selection (V)"), 1500);
            break;
        case ShortcutAction::ToolTrackSelect:
            m_timeline->setTool(TimelineTool::TrackSelectForward);
            statusBar()->showMessage(QStringLiteral("Tool: Track Select Forward (A)"), 1500);
            break;
        case ShortcutAction::ToolRollingEdit:
            m_timeline->setTool(TimelineTool::RollingEdit);
            statusBar()->showMessage(QStringLiteral("Tool: Rolling Edit (N)"), 1500);
            break;
        case ShortcutAction::ToolRazor:
            m_timeline->setTool(TimelineTool::Razor);
            statusBar()->showMessage(QStringLiteral("Tool: Razor (C)"), 1500);
            break;
        case ShortcutAction::ToolHand:
            m_timeline->setTool(TimelineTool::Hand);
            statusBar()->showMessage(QStringLiteral("Tool: Hand Pan (H)"), 1500);
            break;
        case ShortcutAction::ToolZoom:
            m_timeline->setTool(TimelineTool::Zoom);
            statusBar()->showMessage(QStringLiteral("Tool: Zoom (Z)"), 1500);
            break;
        case ShortcutAction::ToggleSnap:
            m_timeline->toggleSnapping();
            break;
        case ShortcutAction::SelectClipAtPlayhead:
            selectClipAtPlayhead();
            break;
        case ShortcutAction::AddMarkerOrTap:
            addMarkerOrTapKaraoke();
            break;
        case ShortcutAction::NextMarker:
            jumpToAdjacentMarker(1);
            break;
        case ShortcutAction::TrimStart:
            liveTrimStartAtPlayhead();
            break;
        case ShortcutAction::TrimEnd:
            if (m_timeline->isKaraokeTapMode() && m_karaokeSession.isActive()) {
                finalizeKaraokeTap();
            } else {
                liveTrimEndAtPlayhead();
            }
            break;
        case ShortcutAction::ToggleComment:
            toggleSelectedComment();
            break;
        case ShortcutAction::DeleteSelected:
            if (m_timeline && m_timeline->deleteSelectedMarker()) {
                statusBar()->showMessage(QStringLiteral("Deleted selected marker"), 1500);
            } else {
                deleteSelectedLine();
            }
            break;
        case ShortcutAction::RippleDelete:
            rippleDeleteSelectedLines();
            break;
        case ShortcutAction::SelectAll:
            selectAllLines();
            break;
        case ShortcutAction::NudgeLeft1:
            nudgeSelectedLines(-1);
            break;
        case ShortcutAction::NudgeRight1:
            nudgeSelectedLines(1);
            break;
        case ShortcutAction::NudgeLeft5:
            nudgeSelectedLines(-5);
            break;
        case ShortcutAction::NudgeRight5:
            nudgeSelectedLines(5);
            break;
        case ShortcutAction::LayerUp:
            changeSelectedLayer(1);
            break;
        case ShortcutAction::LayerDown:
            changeSelectedLayer(-1);
            break;
        case ShortcutAction::SetLoopIn:
            m_loopInMs = m_playheadMs;
            m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
            m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
            break;
        case ShortcutAction::SetLoopOut:
            m_loopOutMs = m_playheadMs;
            m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
            m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
            break;
        case ShortcutAction::JumpLoopIn:
            if (m_loopInMs >= 0) setPlayheadMs(m_loopInMs);
            break;
        case ShortcutAction::JumpLoopOut:
            if (m_loopOutMs >= 0) setPlayheadMs(m_loopOutMs);
            break;
        case ShortcutAction::ClearLoop:
            clearLoopRange();
            break;
        case ShortcutAction::ZoomIn:
            m_timeline->zoomIn();
            break;
        case ShortcutAction::ZoomOut:
            m_timeline->zoomOut();
            break;
        case ShortcutAction::ZoomFit:
            m_timeline->zoomToFit();
            break;
        case ShortcutAction::HoverMaximizePanel:
            toggleMaximizePanelUnderCursor();
            break;
        case ShortcutAction::VideoJumpStart:
            jumpVideoToLineBoundary(false);
            break;
        case ShortcutAction::VideoJumpEnd:
            jumpVideoToLineBoundary(true);
            break;
        case ShortcutAction::SnapStartToVideo:
            snapLineBoundaryToPlayhead(false);
            break;
        case ShortcutAction::SnapEndToVideo:
            snapLineBoundaryToPlayhead(true);
            break;
        case ShortcutAction::AegisubPlaySelection: {
            const int row = m_subtitleGrid ? m_subtitleGrid->currentIndex().row() : -1;
            if (const auto* ev = m_model->eventAt(row)) {
                stopReverseShuttle();
                m_loopInMs = ev->start.milliseconds();
                m_loopOutMs = ev->end.milliseconds();
                m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
                m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
                setPlayheadMs(m_loopInMs);
                m_programMonitor->setPlaybackSpeed(1.0);
                m_programMonitor->setPaused(false);
            }
            break;
        }
        case ShortcutAction::AegisubPlayBeforeStart: {
            const int row = m_subtitleGrid ? m_subtitleGrid->currentIndex().row() : -1;
            if (const auto* ev = m_model->eventAt(row)) {
                stopReverseShuttle();
                setPlayheadMs(std::max<int64_t>(0, ev->start.milliseconds() - 500));
                m_programMonitor->setPaused(false);
            }
            break;
        }
        case ShortcutAction::AegisubPlayAfterEnd: {
            const int row = m_subtitleGrid ? m_subtitleGrid->currentIndex().row() : -1;
            if (const auto* ev = m_model->eventAt(row)) {
                stopReverseShuttle();
                setPlayheadMs(ev->end.milliseconds());
                m_programMonitor->setPaused(false);
            }
            break;
        }
        case ShortcutAction::AegisubCommitAndNext:
            selectNextSubtitle(false);
            break;
    }
}

void MainWindow::clearLoopRange() {
    m_loopInMs = -1;
    m_loopOutMs = -1;
    m_timeline->setLoopRange(-1, -1);
    m_programMonitor->setLoopRangeBadge(-1, -1);
    statusBar()->showMessage(QStringLiteral("Loop In / Out cleared"), 1500);
}

void MainWindow::jumpToAdjacentKeyframe(int direction) {
    if (!m_programMonitor || !m_programMonitor->videoWidget()) {
        return;
    }
    const auto& idx = m_programMonitor->videoWidget()->frameTimeIndex();
    if (const auto target = idx.nearestKeyframeMs(m_playheadMs, direction)) {
        setPlayheadMs(*target);
        return;
    }
    // Fallback to subtitle edit points when no video keyframe index is loaded
    jumpToAdjacentEditPoint(direction);
}

void MainWindow::jumpToAdjacentEditPoint(int direction) {
    if (!m_model || direction == 0) {
        return;
    }
    std::vector<int64_t> points;
    const int n = m_model->rowCount();
    points.reserve(static_cast<size_t>(n) * 2 + 1);
    points.push_back(0);
    for (int i = 0; i < n; ++i) {
        if (const auto* ev = m_model->eventAt(i)) {
            points.push_back(ev->start.milliseconds());
            points.push_back(ev->end.milliseconds());
        }
    }
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());

    if (direction > 0) {
        const auto it = std::upper_bound(points.begin(), points.end(), m_playheadMs);
        if (it != points.end()) {
            setPlayheadMs(*it);
        }
    } else {
        const auto it = std::lower_bound(points.begin(), points.end(), m_playheadMs);
        if (it != points.begin()) {
            setPlayheadMs(*std::prev(it));
        }
    }
}

void MainWindow::jumpToAdjacentMarker(int direction) {
    const auto& markers = m_timeline->markersMs();
    if (markers.empty() || direction == 0) {
        return;
    }
    if (direction > 0) {
        const auto it = std::upper_bound(markers.begin(), markers.end(), m_playheadMs);
        if (it != markers.end()) {
            setPlayheadMs(*it);
        }
    } else {
        const auto it = std::lower_bound(markers.begin(), markers.end(), m_playheadMs);
        if (it != markers.begin()) {
            setPlayheadMs(*std::prev(it));
        }
    }
}

void MainWindow::stopReverseShuttle() {
    if (m_reverseShuttleTimer && m_reverseShuttleTimer->isActive()) {
        m_reverseShuttleTimer->stop();
    }
}

void MainWindow::applyShuttleKey(int direction, bool slow) {
    if (direction == 0) {
        stopReverseShuttle();
        m_shuttleStep = 0;
        m_programMonitor->setPaused(true);
        m_programMonitor->setPlaybackSpeed(1.0);
        return;
    }
    if (direction > 0) {
        stopReverseShuttle();
        if (slow) {
            m_shuttleStep = 0;
            m_programMonitor->setPlaybackSpeed(0.5);
            m_programMonitor->setPaused(false);
            return;
        }
        m_shuttleStep = std::clamp(m_shuttleStep <= 0 ? 1 : m_shuttleStep + 1, 1, 3);
        const double speeds[3] = {1.0, 1.5, 2.0};
        m_programMonitor->setPlaybackSpeed(speeds[m_shuttleStep - 1]);
        m_programMonitor->setPaused(false);
    } else {
        if (slow) {
            stopReverseShuttle();
            m_shuttleStep = 0;
            m_programMonitor->stepFrames(-1);
            return;
        }
        if (!m_programMonitor->isPaused() && m_shuttleStep > 1) {
            --m_shuttleStep;
            const double speeds[3] = {1.0, 1.5, 2.0};
            m_programMonitor->setPlaybackSpeed(speeds[m_shuttleStep - 1]);
            return;
        }
        // True Reverse Shuttle (J): ramps -1x, -2x, -4x smoothly backward
        m_programMonitor->setPaused(true);
        m_shuttleStep = std::clamp(m_shuttleStep >= 0 ? -1 : m_shuttleStep - 1, -3, -1);
        const double revSpeeds[3] = {1.0, 2.0, 4.0};
        m_reverseShuttleSpeed = revSpeeds[(-m_shuttleStep) - 1];
        m_programMonitor->setPlaybackSpeedBadge(-m_reverseShuttleSpeed);
        if (m_reverseShuttleTimer && !m_reverseShuttleTimer->isActive()) {
            m_reverseShuttleTimer->start();
        }
    }
}

void MainWindow::toggleMaximizePanelUnderCursor() {
    if (m_panelMaximized) {
        if (m_programMonitor) m_programMonitor->setVisible(true);
        if (m_effectDock) m_effectDock->setVisible(m_preMaxEffectVisible);
        if (m_gridDock) m_gridDock->setVisible(m_preMaxGridVisible);
        if (m_rawEditorDock) m_rawEditorDock->setVisible(m_preMaxRawVisible);
        if (m_timelineDock) m_timelineDock->setVisible(m_preMaxTimelineVisible);
        if (m_karaokeDock) m_karaokeDock->setVisible(m_preMaxKaraokeVisible);
        if (m_qcDock) m_qcDock->setVisible(m_preMaxQcVisible);
        if (m_exportDock) m_exportDock->setVisible(m_preMaxExportVisible);
        if (!m_preMaximizeState.isEmpty()) {
            restoreState(m_preMaximizeState);
        }
        m_panelMaximized = false;
        statusBar()->showMessage(QStringLiteral("Restored workspace layout"), 1500);
        return;
    }

    const QPoint globalPos = QCursor::pos();
    auto underCursor = [&](QWidget* w) -> bool {
        if (!w || !w->isVisible()) return false;
        return w->rect().contains(w->mapFromGlobal(globalPos));
    };

    QWidget* target = nullptr;
    if (underCursor(m_timelineDock)) target = m_timelineDock;
    else if (underCursor(m_gridDock)) target = m_gridDock;
    else if (underCursor(m_rawEditorDock)) target = m_rawEditorDock;
    else if (underCursor(m_karaokeDock)) target = m_karaokeDock;
    else if (underCursor(m_effectDock)) target = m_effectDock;
    else if (underCursor(m_programMonitor)) target = m_programMonitor;
    else {
        // Fallback to focused panel when cursor is outside or in headless tests
        QWidget* fw = focusWidget();
        if (fw && m_timelineDock && (fw == m_timelineDock || m_timelineDock->isAncestorOf(fw))) target = m_timelineDock;
        else if (fw && m_gridDock && (fw == m_gridDock || m_gridDock->isAncestorOf(fw))) target = m_gridDock;
        else if (fw && m_rawEditorDock && (fw == m_rawEditorDock || m_rawEditorDock->isAncestorOf(fw))) target = m_rawEditorDock;
        else if (fw && m_karaokeDock && (fw == m_karaokeDock || m_karaokeDock->isAncestorOf(fw))) target = m_karaokeDock;
        else if (fw && m_effectDock && (fw == m_effectDock || m_effectDock->isAncestorOf(fw))) target = m_effectDock;
        else target = m_programMonitor;
    }

    m_preMaximizeState = saveState();
    m_preMaxEffectVisible = m_effectDock && m_effectDock->isVisible();
    m_preMaxGridVisible = m_gridDock && m_gridDock->isVisible();
    m_preMaxRawVisible = m_rawEditorDock && m_rawEditorDock->isVisible();
    m_preMaxTimelineVisible = m_timelineDock && m_timelineDock->isVisible();
    m_preMaxKaraokeVisible = m_karaokeDock && m_karaokeDock->isVisible();
    m_preMaxQcVisible = m_qcDock && m_qcDock->isVisible();
    m_preMaxExportVisible = m_exportDock && m_exportDock->isVisible();

    if (m_effectDock) m_effectDock->setVisible(target == m_effectDock);
    if (m_gridDock) m_gridDock->setVisible(target == m_gridDock);
    if (m_rawEditorDock) m_rawEditorDock->setVisible(target == m_rawEditorDock);
    if (m_timelineDock) m_timelineDock->setVisible(target == m_timelineDock);
    if (m_karaokeDock) m_karaokeDock->setVisible(target == m_karaokeDock);
    if (m_qcDock) m_qcDock->setVisible(target == m_qcDock);
    if (m_exportDock) m_exportDock->setVisible(target == m_exportDock);
    if (m_programMonitor) m_programMonitor->setVisible(target == m_programMonitor);

    m_panelMaximized = true;
    statusBar()->showMessage(QStringLiteral("Maximized panel (press ` again to restore)"), 1800);
}

void MainWindow::jumpVideoToLineBoundary(bool toEnd) {
    const int row = currentGridSourceRow();
    const auto* ev = m_model ? m_model->eventAt(row) : nullptr;
    if (!ev) {
        return;
    }
    stopReverseShuttle();
    const int64_t targetMs = toEnd ? ev->end.milliseconds() : ev->start.milliseconds();
    setPlayheadMs(targetMs);
    statusBar()->showMessage(
        QStringLiteral("Jumped to line %1 (%2)")
            .arg(toEnd ? QStringLiteral("end") : QStringLiteral("start"),
                 QString::fromStdString(core::AssTime(targetMs).toString())),
        1500
    );
}

void MainWindow::snapLineBoundaryToPlayhead(bool snapEnd) {
    const int row = currentGridSourceRow();
    const auto* orig = m_model ? m_model->eventAt(row) : nullptr;
    if (!orig) {
        return;
    }
    core::AssEvent updated = *orig;
    if (snapEnd) {
        updated.end = core::AssTime(std::max<int64_t>(orig->start.milliseconds() + 10, m_playheadMs));
    } else {
        updated.start = core::AssTime(std::min<int64_t>(m_playheadMs, std::max<int64_t>(0, orig->end.milliseconds() - 10)));
    }
    if (updated.start == orig->start && updated.end == orig->end) {
        return;
    }
    m_undoStack->push(new EditEventCommand(
        m_model,
        row,
        *orig,
        updated,
        snapEnd ? QStringLiteral("Snap End to Video Frame") : QStringLiteral("Snap Start to Video Frame"),
        EditMergeGroup::TimelineDrag
    ));
}

void MainWindow::setKeymapProfile(KeymapProfile profile) {
    m_keymap.setProfile(profile);
    m_keymap.saveToSettings();
    if (m_premiereProfileAction) {
        const QSignalBlocker b(m_premiereProfileAction);
        m_premiereProfileAction->setChecked(profile == KeymapProfile::PremiereDefault);
    }
    if (m_aegisubProfileAction) {
        const QSignalBlocker b(m_aegisubProfileAction);
        m_aegisubProfileAction->setChecked(profile == KeymapProfile::AegisubClassic);
    }
    statusBar()->showMessage(QStringLiteral("Keymap Profile: %1").arg(m_keymap.profileDisplayName()), 2500);
}

void MainWindow::rippleDeleteSelectedLines() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    std::vector<size_t> indices;
    indices.reserve(rows.size());
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<size_t>(r));
        }
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::rippleDeleteEvents(after, indices);
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Ripple Delete %1 Subtitle Line%2")
            .arg(rows.size())
            .arg(rows.size() == 1 ? QString() : QStringLiteral("s"))
    ));
    if (m_model->rowCount() > 0) {
        selectRow(static_cast<int>(res.activeRow));
    } else {
        deselectAllLines();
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
    syncScriptResolutionToOverlay();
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
    syncScriptResolutionToOverlay();

    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    addRecentFile(filePath);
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
    addRecentFile(filePath);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(filePath).fileName()), 3000);
    return true;
}

bool MainWindow::openMediaFile(const QString& filePath) {
    if (!m_programMonitor->loadMedia(filePath)) {
        return false;
    }
    m_currentMediaPath = filePath;
    addRecentFile(filePath);
    m_audioExtractor->analyzeFile(filePath);
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Loaded media: %1").arg(QFileInfo(filePath).fileName()), 4000);
    return true;
}

void MainWindow::selectRow(int row) {
    if (row < 0 || row >= m_model->rowCount()) {
        deselectAllLines();
        return;
    }
    selectRows({row}, row);
}

void MainWindow::selectRows(const std::set<int>& rows, int primaryRow) {
    const int n = m_model->rowCount();
    std::set<int> valid;
    for (const int r : rows) {
        if (r >= 0 && r < n) {
            valid.insert(r);
        }
    }
    int resolvedPrimary = (primaryRow >= 0 && primaryRow < n) ? primaryRow : -1;
    if (resolvedPrimary >= 0) {
        valid.insert(resolvedPrimary);
    } else if (!valid.empty()) {
        resolvedPrimary = *valid.begin();
    }

    m_syncingSelection = true;
    m_explicitlyDeselected = valid.empty();
    if (resolvedPrimary >= 0) {
        m_lastActiveRow = resolvedPrimary;
    }
    if (m_gridPanel) {
        m_gridPanel->selectSourceRows(valid, resolvedPrimary);
    }
    m_timeline->setSelectedRows(valid, resolvedPrimary);
    m_syncingSelection = false;

    onActiveRowChanged(resolvedPrimary);
}

void MainWindow::selectAllLines() {
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    std::set<int> all;
    for (int i = 0; i < n; ++i) {
        all.insert(i);
    }
    const int cur = currentGridSourceRow();
    selectRows(all, (cur >= 0 && cur < n) ? cur : 0);
    statusBar()->showMessage(QStringLiteral("Selected all %1 subtitle clips").arg(n), 1500);
}

void MainWindow::deselectAllLines() {
    m_syncingSelection = true;
    m_explicitlyDeselected = true;
    if (m_gridPanel) {
        m_gridPanel->clearSelection();
    }
    if (m_timeline) {
        m_timeline->setSelectedRows({}, -1);
    }
    m_syncingSelection = false;
    onActiveRowChanged(-1);
}

std::vector<int> MainWindow::selectedRows() const {
    return m_gridPanel ? m_gridPanel->selectedSourceRows() : std::vector<int>{};
}

void MainWindow::selectNextSubtitle(bool keepTextFocus) {
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    const int cur = currentGridSourceRow();
    const int next = (cur < 0) ? 0 : std::min(cur + 1, n - 1);
    if (next == cur && cur == n - 1) {
        statusBar()->showMessage(QStringLiteral("At last subtitle line (Ctrl+I to insert new)"), 1500);
        return;
    }
    selectRow(next);
    if (const auto* ev = m_model->eventAt(next)) {
        m_timeline->ensureTimeVisible(ev->start.milliseconds());
        if (m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::selectPreviousSubtitle(bool keepTextFocus) {
    const int n = m_model->rowCount();
    if (n <= 0) {
        return;
    }
    const int cur = currentGridSourceRow();
    const int prev = (cur < 0) ? 0 : std::max(0, cur - 1);
    if (prev == cur && cur == 0) {
        statusBar()->showMessage(QStringLiteral("At first subtitle line"), 1500);
        return;
    }
    selectRow(prev);
    if (const auto* ev = m_model->eventAt(prev)) {
        m_timeline->ensureTimeVisible(ev->start.milliseconds());
        if (m_programMonitor->isPaused()) {
            setPlayheadMs(ev->start.milliseconds());
        }
    }
    if (keepTextFocus && m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(true);
    }
}

void MainWindow::selectClipAtPlayhead() {
    const int row = findSubtitleAtTimeMs(m_playheadMs);
    if (row >= 0) {
        selectRow(row);
    } else {
        statusBar()->showMessage(QStringLiteral("No subtitle clip at playhead"), 1500);
    }
}

void MainWindow::setSelectionFollowsPlayhead(bool enabled) {
    if (m_selectionFollowsPlayhead == enabled) {
        return;
    }
    m_selectionFollowsPlayhead = enabled;
    if (m_followPlayheadAction) {
        const QSignalBlocker b(m_followPlayheadAction);
        m_followPlayheadAction->setChecked(enabled);
    }
    if (m_timeline) {
        m_timeline->setSelectionFollowsPlayhead(enabled);
    }
    if (enabled) {
        m_lastFollowMatchedRow = -2;
        syncSelectionToPlayhead();
        statusBar()->showMessage(QStringLiteral("Selection Follows Playhead: ON"), 2000);
    } else {
        m_lastFollowMatchedRow = -2;
        statusBar()->showMessage(QStringLiteral("Selection Follows Playhead: OFF"), 2000);
    }
}

int MainWindow::findSubtitleAtTimeMs(int64_t ms) const {
    if (!m_model) {
        return -1;
    }
    const int n = m_model->rowCount();
    // Prefer active Dialogue over Comment; use half-open [start, end) so cut boundaries select the incoming clip
    int commentFallback = -1;
    for (int i = 0; i < n; ++i) {
        const auto* ev = m_model->eventAt(i);
        if (!ev) {
            continue;
        }
        const int64_t s = ev->start.milliseconds();
        const int64_t e = ev->end.milliseconds();
        const bool inClip = (s == e) ? (ms == s) : (s <= ms && ms < e);
        if (inClip) {
            if (ev->type == core::AssEventType::Dialogue) {
                return i;
            }
            if (commentFallback < 0) {
                commentFallback = i;
            }
        }
    }
    return commentFallback;
}

void MainWindow::syncSelectionToPlayhead() {
    if (!m_selectionFollowsPlayhead || isTextInputFocused() ||
        (m_timeline && (m_timeline->isDraggingClipsOrMarquee() || m_timeline->isKaraokeTapMode()))) {
        return;
    }

    const int match = findSubtitleAtTimeMs(m_playheadMs);
    // Boundary-crossing rule: only auto-select when the playhead genuinely enters a different clip
    // or gap. If the user manually clicks another subtitle while playback stays inside the same clip,
    // Follow NEVER fights or yanks selection back!
    if (match == m_lastFollowMatchedRow) {
        return;
    }
    m_lastFollowMatchedRow = match;

    const int cur = currentGridSourceRow();
    if (match >= 0 && match != cur) {
        m_updatingFromPlayhead = true;
        selectRow(match);
        m_updatingFromPlayhead = false;
    } else if (match < 0 && cur >= 0) {
        m_updatingFromPlayhead = true;
        deselectAllLines();
        m_updatingFromPlayhead = false;
    }
}

void MainWindow::reconcileSelectionAfterModelChange() {
    const int n = m_model->rowCount();
    if (n <= 0) {
        deselectAllLines();
        return;
    }
    const int cur = currentGridSourceRow();
    if (cur >= 0 && cur < n) {
        m_lastActiveRow = cur;
        m_effectControls->setActiveRow(cur);
        m_rawAssEditor->setActiveRow(cur);
        onGridSelectionChanged();
    } else if (cur >= n) {
        selectRow(n - 1);
    } else if (!m_explicitlyDeselected) {
        selectRow(std::clamp(m_lastActiveRow, 0, n - 1));
    }
}

void MainWindow::setPlayheadMs(int64_t ms) {
    m_playheadMs = std::max<int64_t>(0, ms);
    m_timeline->setPlayheadMs(m_playheadMs);
    if (m_karaokeWorkbench) {
        m_karaokeWorkbench->setPlayheadMs(m_playheadMs);
    }
    m_programMonitor->seekMs(m_playheadMs);
    m_programMonitor->setTimecode(QString::fromStdString(core::AssTime(m_playheadMs).toString()));
    syncSelectionToPlayhead();
}

int MainWindow::resolveTargetRowForPlayhead(bool requireSpanningForSplit) const {
    const int selected = currentGridSourceRow();
    if (selected >= 0 && selected < m_model->rowCount()) {
        if (!requireSpanningForSplit) {
            return selected;
        }
        if (const auto* ev = m_model->eventAt(selected);
            ev && ev->start.milliseconds() < m_playheadMs && m_playheadMs < ev->end.milliseconds()) {
            return selected;
        }
    }
    // Fallback: find clip strictly spanning playhead
    const int n = m_model->rowCount();
    for (int i = 0; i < n; ++i) {
        if (const auto* ev = m_model->eventAt(i)) {
            if (requireSpanningForSplit) {
                if (ev->start.milliseconds() < m_playheadMs && m_playheadMs < ev->end.milliseconds()) {
                    return i;
                }
            } else if (ev->start.milliseconds() <= m_playheadMs && m_playheadMs <= ev->end.milliseconds()) {
                return i;
            }
        }
    }
    return selected >= 0 && selected < n ? selected : -1;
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
    const int row = resolveTargetRowForPlayhead(true);
    if (row < 0) {
        return;
    }
    handleRazorSplit(row, m_playheadMs);
}

void MainWindow::liveSplitAllTracksAtPlayhead() {
    liveSplitAllTracksAtTime(m_playheadMs);
}

void MainWindow::liveSplitAllTracksAtTime(int64_t ms) {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool changed = false;
    size_t lastActive = 0;

    // Respect locked tracks in TimelineCanvasWidget
    for (size_t i = after.eventCount(); i-- > 0;) {
        const auto& ev = after.eventAt(i);
        if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(ev.layer)) {
            continue;
        }
        const auto res = core::splitEventAtTime(after, i, core::AssTime(ms), true);
        if (res.changed) {
            changed = true;
            lastActive = res.activeRow;
        }
    }
    if (!changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(m_model, std::move(before), std::move(after),
                                                  QStringLiteral("Add Edit to All Tracks")));
    selectRow(static_cast<int>(lastActive));
}

void MainWindow::liveTrimStartAtPlayhead() {
    const int row = resolveTargetRowForPlayhead(false);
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
    const int row = resolveTargetRowForPlayhead(false);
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

void MainWindow::nudgeSelectedLines(int frameDelta) {
    const auto rows = selectedRows();
    if (rows.empty() || frameDelta == 0) {
        return;
    }
    const double fps = (m_programMonitor && m_programMonitor->videoWidget() &&
                        m_programMonitor->videoWidget()->fps() > 1.0)
                           ? m_programMonitor->videoWidget()->fps()
                           : 23.976;
    const int64_t deltaMs = static_cast<int64_t>(std::llround((1000.0 / fps) * static_cast<double>(frameDelta)));
    if (deltaMs == 0) {
        return;
    }

    if (rows.size() == 1) {
        const int r = rows.front();
        const auto* orig = m_model->eventAt(r);
        if (!orig) {
            return;
        }
        core::AssDocument temp = m_model->document();
        const auto res = core::nudgeEventByMs(temp, static_cast<size_t>(r), deltaMs);
        if (!res.changed) {
            return;
        }
        m_undoStack->push(new EditEventCommand(
            m_model,
            r,
            *orig,
            temp.eventAt(static_cast<size_t>(r)),
            QStringLiteral("Nudge Subtitle Clip"),
            EditMergeGroup::TimelineDrag
        ));
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    int64_t earliestStart = std::numeric_limits<int64_t>::max();
    for (const int r : rows) {
        if (r >= 0 && static_cast<size_t>(r) < after.eventCount()) {
            earliestStart = std::min(earliestStart, after.eventAt(static_cast<size_t>(r)).start.milliseconds());
        }
    }
    const int64_t groupDeltaMs = (earliestStart < std::numeric_limits<int64_t>::max())
                                     ? std::max(deltaMs, -earliestStart)
                                     : deltaMs;
    if (groupDeltaMs == 0) {
        return;
    }
    bool anyChanged = false;
    for (const int r : rows) {
        const auto res = core::nudgeEventByMs(after, static_cast<size_t>(r), groupDeltaMs);
        anyChanged = anyChanged || res.changed;
    }
    if (!anyChanged) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Nudge %1 Subtitle Clips").arg(rows.size())
    ));
    std::set<int> keepSet(rows.begin(), rows.end());
    selectRows(keepSet, rows.front());
}

void MainWindow::changeSelectedLayer(int deltaLayer) {
    const auto rows = selectedRows();
    if (rows.empty() || deltaLayer == 0) {
        return;
    }
    if (rows.size() == 1) {
        const int r = rows.front();
        const auto* orig = m_model->eventAt(r);
        if (!orig) {
            return;
        }
        core::AssDocument temp = m_model->document();
        const auto res = core::changeEventLayer(temp, static_cast<size_t>(r), deltaLayer);
        if (!res.changed) {
            return;
        }
        m_undoStack->push(new EditEventCommand(
            m_model,
            r,
            *orig,
            temp.eventAt(static_cast<size_t>(r)),
            QStringLiteral("Change Subtitle Layer")
        ));
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool anyChanged = false;
    for (const int r : rows) {
        const auto res = core::changeEventLayer(after, static_cast<size_t>(r), deltaLayer);
        anyChanged = anyChanged || res.changed;
    }
    if (!anyChanged) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Change Layer for %1 Clips").arg(rows.size())
    ));
    std::set<int> keepSet(rows.begin(), rows.end());
    selectRows(keepSet, rows.front());
}

void MainWindow::deleteTrackLayer(int assLayer) {
    if (!m_model || assLayer < 0) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t removedCount = 0;
    for (size_t i = after.eventCount(); i-- > 0;) {
        if (after.eventAt(i).layer == assLayer) {
            after.removeEvent(i);
            ++removedCount;
        }
    }
    if (m_timeline && m_timeline->canvas()) {
        m_timeline->canvas()->removeExplicitLayer(assLayer);
    }
    if (removedCount > 0) {
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model,
            std::move(before),
            std::move(after),
            QStringLiteral("Delete Track Layer %1 (%2 clips)").arg(assLayer).arg(removedCount)
        ));
        reconcileSelectionAfterModelChange();
        statusBar()->showMessage(QStringLiteral("Deleted Track Layer %1 (%2 clips removed)").arg(assLayer).arg(removedCount), 2500);
    } else {
        statusBar()->showMessage(QStringLiteral("Removed empty Track Layer %1").arg(assLayer), 2000);
    }
}

void MainWindow::deleteMarkerAtPlayhead() {
    if (!m_timeline) {
        return;
    }
    if (m_timeline->deleteSelectedMarker() || m_timeline->deleteMarkerNear(m_playheadMs, 350)) {
        statusBar()->showMessage(QStringLiteral("Deleted marker"), 1500);
    } else {
        statusBar()->showMessage(QStringLiteral("No marker selected or near playhead"), 1500);
    }
}

void MainWindow::toggleSelectedComment() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    if (rows.size() == 1) {
        const int r = rows.front();
        const auto* cur = m_model->eventAt(r);
        if (!cur) {
            return;
        }
        core::AssEvent updated = *cur;
        updated.type = (cur->type == core::AssEventType::Comment)
                           ? core::AssEventType::Dialogue
                           : core::AssEventType::Comment;
        m_undoStack->push(new EditEventCommand(
            m_model,
            r,
            *cur,
            updated,
            QStringLiteral("Toggle Comment / Enable Clip")
        ));
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    for (const int r : rows) {
        if (r < 0 || static_cast<size_t>(r) >= after.eventCount()) {
            continue;
        }
        core::AssEvent updated = after.eventAt(static_cast<size_t>(r));
        updated.type = (updated.type == core::AssEventType::Comment)
                           ? core::AssEventType::Dialogue
                           : core::AssEventType::Comment;
        after.setEvent(static_cast<size_t>(r), std::move(updated));
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Toggle %1 Clips Comment/Dialogue").arg(rows.size())
    ));
    std::set<int> keepSet(rows.begin(), rows.end());
    selectRows(keepSet, rows.front());
}

void MainWindow::duplicateSelectedLines() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t insertBase = static_cast<size_t>(rows.back()) + 1;
    std::set<int> newSelection;
    for (size_t i = 0; i < rows.size(); ++i) {
        const core::AssEvent& copy = before.eventAt(static_cast<size_t>(rows[i]));
        const size_t dst = insertBase + i;
        after.insertEvent(dst, copy);
        newSelection.insert(static_cast<int>(dst));
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Duplicate %1 Subtitle Line%2").arg(rows.size()).arg(rows.size() == 1 ? QString() : QStringLiteral("s"))
    ));
    selectRows(newSelection, *newSelection.begin());
}

void MainWindow::addMarkerOrTapKaraoke() {
    if (m_timeline->isKaraokeTapMode()) {
        if (!m_karaokeSession.isActive()) {
            startKaraokeAutoSyllabify(false);
        }
        if (!m_karaokeSession.isActive()) {
            return;
        }
        m_karaokeSession.setTagType(m_timeline->selectedKaraokeTagType());

        // High-precision playhead timestamp + human latency compensation during live playback
        const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                                  ? m_programMonitor->precisePositionMs()
                                  : m_playheadMs;
        const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                          ? static_cast<int64_t>(m_timeline->karaokeLatencyOffsetMs())
                                          : 0;
        const int64_t tapMs = std::max<int64_t>(0, rawMs + latencyOffset);

        if (m_karaokeSession.tap(core::AssTime(tapMs))) {
            m_timeline->updateKaraokeHud(m_karaokeSession);
            const bool completed = m_karaokeSession.isComplete();
            syncKaraokeSessionToModel(QStringLiteral("Karaoke Beat Tap"), completed);
            if (completed) {
                advanceKaraokeToNextLine();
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
    const int row = resolveTargetRowForPlayhead(false);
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
        if (m_karaokeDock && !m_karaokeDock->isVisible()) {
            m_karaokeDock->show();
            m_karaokeDock->raise();
        }
        startKaraokeAutoSyllabify(false);
    } else {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
    }
}

void MainWindow::loadKaraokeRow(int row, bool forceAutoSplit) {
    const auto* ev = m_model->eventAt(row);
    if (!ev) {
        m_karaokeSession.reset();
        m_karaokeTargetRow = -1;
        m_timeline->updateKaraokeHud(m_karaokeSession);
        return;
    }

    m_karaokeTargetRow = row;

    // If not forcing a fresh auto-split and the line already has timed \k syllables,
    // load them so the user can immediately shift or drag syllable dividers on A1.
    if (!forceAutoSplit) {
        const auto existing = core::parseKaraokeSyllables(ev->text);
        bool hasRealTimings = existing.size() >= 2;
        if (hasRealTimings) {
            int totalCs = 0;
            for (const auto& s : existing) {
                totalCs += s.durationCs;
            }
            hasRealTimings = (totalCs > 0);
        }
        if (hasRealTimings) {
            m_karaokeSession.loadTimedSyllables(ev->text, existing, ev->start, ev->end);
            m_timeline->updateKaraokeHud(m_karaokeSession);
            return;
        }
    }

    const std::string plain = ev->visibleText();
    const auto syllables = core::autoSyllabify(plain);
    if (syllables.empty()) {
        m_karaokeSession.reset();
        m_timeline->updateKaraokeHud(m_karaokeSession);
        statusBar()->showMessage(QStringLiteral("Active line has no visible text to syllabify."), 3000);
        return;
    }

    const bool anchorStart =
        m_timeline->isKaraokeAnchorStartEnabled() && (ev->end.milliseconds() > ev->start.milliseconds());
    m_karaokeSession.start(ev->text, syllables, ev->start, ev->end, m_timeline->selectedKaraokeTagType(), anchorStart);
    m_timeline->updateKaraokeHud(m_karaokeSession);
    statusBar()->showMessage(
        QStringLiteral("Karaoke Tap Ready (Row %1): %2 syllables. Press Space to play & tap [M] per syllable.")
            .arg(row + 1)
            .arg(syllables.size()),
        4000
    );
}

void MainWindow::startKaraokeAutoSyllabify(bool forceAutoSplit) {
    int row = resolveTargetRowForPlayhead(false);
    if (row < 0 && m_model->rowCount() > 0) {
        row = 0;
        selectRow(0);
    }
    if (row < 0) {
        return;
    }
    if (currentGridSourceRow() != row) {
        selectRow(row);
    }
    loadKaraokeRow(row, forceAutoSplit);
}

void MainWindow::applyKaraokeCustomSplit(const QString& delimitedText) {
    if (m_karaokeTargetRow < 0) {
        startKaraokeAutoSyllabify(false);
    }
    const auto* ev = m_model->eventAt(m_karaokeTargetRow);
    if (!ev) {
        return;
    }
    const auto customSyls = core::parsePipeSyllables(delimitedText.toStdString());
    if (customSyls.empty()) {
        return;
    }
    const bool anchorStart =
        m_timeline->isKaraokeAnchorStartEnabled() && (ev->end.milliseconds() > ev->start.milliseconds());
    m_karaokeSession.start(ev->text, customSyls, ev->start, ev->end, m_timeline->selectedKaraokeTagType(), anchorStart);
    m_timeline->updateKaraokeHud(m_karaokeSession);
    if (m_timeline && m_timeline->canvas()) {
        m_timeline->canvas()->setFocus(Qt::OtherFocusReason);
    }
    statusBar()->showMessage(QStringLiteral("Applied custom split (%1 syllables)").arg(customSyls.size()), 2500);
}

void MainWindow::changeKaraokeTagType(core::KaraokeTagType tagType) {
    if (m_karaokeSession.isActive() && m_karaokeTargetRow >= 0) {
        m_karaokeSession.setTagType(tagType);
        m_timeline->updateKaraokeHud(m_karaokeSession);
        // Immediately rewrite active lyric's \k / \kf / \ko tags live!
        const auto* cur = m_model->eventAt(m_karaokeTargetRow);
        if (cur && (!core::parseKaraokeSyllables(cur->text).empty() || m_karaokeSession.tapCount() > 1)) {
            syncKaraokeSessionToModel(QStringLiteral("Change Karaoke Animation Style"), m_karaokeSession.isComplete());
        }
        statusBar()->showMessage(
            QStringLiteral("Karaoke animation updated to \\%1")
                .arg(QString::fromUtf8(core::karaokeTagName(tagType).data(), static_cast<qsizetype>(core::karaokeTagName(tagType).size()))),
            1800
        );
    }
}

void MainWindow::clearKaraokeTaps() {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    const auto* cur = m_model->eventAt(m_karaokeTargetRow);
    m_karaokeSession.clearTaps();
    m_timeline->updateKaraokeHud(m_karaokeSession);
    if (cur) {
        core::AssEvent updated = *cur;
        updated.text = core::stripKaraokeTags(cur->text);
        if (updated.text != cur->text) {
            m_undoStack->push(new EditEventCommand(
                m_model,
                m_karaokeTargetRow,
                *cur,
                updated,
                QStringLiteral("Clear Karaoke Taps")
            ));
        }
    }
    statusBar()->showMessage(QStringLiteral("Cleared all karaoke taps on current line — ready to re-tap"), 2000);
}

void MainWindow::stripKaraokeFromSelected() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool anyChanged = false;
    for (const int r : rows) {
        if (r < 0 || static_cast<size_t>(r) >= after.eventCount()) {
            continue;
        }
        core::AssEvent updated = after.eventAt(static_cast<size_t>(r));
        const std::string stripped = core::stripKaraokeTags(updated.text);
        if (stripped != updated.text) {
            updated.text = stripped;
            after.setEvent(static_cast<size_t>(r), std::move(updated));
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        statusBar()->showMessage(QStringLiteral("Selected subtitle(s) have no karaoke tags to remove"), 2000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Remove Karaoke Tags")
    ));
    if (m_timeline && m_timeline->isKaraokeTapMode() && m_karaokeTargetRow >= 0) {
        loadKaraokeRow(m_karaokeTargetRow, true);
    }
    statusBar()->showMessage(QStringLiteral("Removed karaoke tags from selected line(s)"), 2000);
}

void MainWindow::handleKaraokeChipClicked(int syllableIndex) {
    if (!m_karaokeSession.isActive() || syllableIndex < 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(syllableIndex);
    int64_t jumpMs = m_karaokeSession.effectiveStart().milliseconds();
    if (idx < m_karaokeSession.tapTimes().size()) {
        jumpMs = m_karaokeSession.tapTimes()[idx].milliseconds();
    }
    if (m_karaokeSession.rewindToSyllable(idx)) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Rewind Karaoke Syllable"), false);
    }
    setPlayheadMs(jumpMs);
}

void MainWindow::syncKaraokeSessionToModel(const QString& undoDescription, bool updateEndTime) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    const auto* cur = m_model->eventAt(m_karaokeTargetRow);
    if (!cur) {
        return;
    }
    core::AssEvent updated = *cur;
    updated.start = m_karaokeSession.effectiveStart();
    if (updateEndTime) {
        updated.end = m_karaokeSession.effectiveEnd();
    }
    updated.text = m_karaokeSession.buildAssText();
    if (updated.start == cur->start && updated.end == cur->end && updated.text == cur->text) {
        return;
    }
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_karaokeTargetRow,
        *cur,
        updated,
        undoDescription,
        EditMergeGroup::RawText
    ));
}

void MainWindow::advanceKaraokeToNextLine() {
    if (!m_timeline->isKaraokeTapMode() || m_karaokeTargetRow < 0) {
        return;
    }
    const int nextRow = m_karaokeTargetRow + 1;
    if (nextRow < m_model->rowCount()) {
        selectRow(nextRow);
        loadKaraokeRow(nextRow, false);
        statusBar()->showMessage(QStringLiteral("Karaoke auto-advanced to line %1").arg(nextRow + 1), 2000);
    }
}

void MainWindow::shiftKaraokeTiming(int deltaMs) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    if (m_karaokeSession.shiftBoundariesMs(deltaMs)) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        syncKaraokeSessionToModel(QStringLiteral("Shift Karaoke Timing"), false);
        statusBar()->showMessage(QStringLiteral("Shifted karaoke boundaries by %1%2 ms")
                                     .arg(deltaMs > 0 ? QStringLiteral("+") : QString())
                                     .arg(deltaMs),
                                 1500);
    }
}

void MainWindow::handleKaraokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit) {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0 || tapIndex < 0) {
        return;
    }
    if (m_karaokeSession.setBoundaryTime(static_cast<size_t>(tapIndex), core::AssTime(newMs))) {
        m_timeline->updateKaraokeHud(m_karaokeSession);
        if (finalCommit) {
            syncKaraokeSessionToModel(QStringLiteral("Adjust Karaoke Syllable Boundary"), m_karaokeSession.isComplete());
        }
    }
}

void MainWindow::undoKaraokeTap() {
    if (!m_karaokeSession.isActive()) {
        return;
    }
    const auto prevTap = m_karaokeSession.lastTapTime();
    if (!m_karaokeSession.undoTap()) {
        return;
    }
    m_timeline->updateKaraokeHud(m_karaokeSession);
    syncKaraokeSessionToModel(QStringLiteral("Undo Karaoke Tap"), false);

    // Rewind playhead slightly before the undone boundary when media is loaded so user can re-tap smoothly
    if (prevTap.has_value() && m_programMonitor && m_programMonitor->isMediaLoaded()) {
        const int64_t lineStartMs = m_karaokeSession.effectiveStart().milliseconds();
        const int64_t rewindMs = std::max(lineStartMs, prevTap->milliseconds() - 300);
        setPlayheadMs(rewindMs);
    }
}

void MainWindow::finalizeKaraokeTap() {
    if (!m_karaokeSession.isActive() || m_karaokeTargetRow < 0) {
        return;
    }
    m_karaokeSession.setTagType(m_timeline->selectedKaraokeTagType());
    const int64_t rawMs = (m_programMonitor && m_programMonitor->isMediaLoaded())
                              ? m_programMonitor->precisePositionMs()
                              : m_playheadMs;
    const int64_t latencyOffset = (m_programMonitor && !m_programMonitor->isPaused())
                                      ? static_cast<int64_t>(m_timeline->karaokeLatencyOffsetMs())
                                      : 0;
    const int64_t endMs = std::max<int64_t>(0, rawMs + latencyOffset);
    if (!m_karaokeSession.finalize(core::AssTime(endMs))) {
        return;
    }
    m_timeline->updateKaraokeHud(m_karaokeSession);
    syncKaraokeSessionToModel(QStringLiteral("Finalize Karaoke Timing"), true);
    advanceKaraokeToNextLine();
}

void MainWindow::joinSelectedLines(const QString& separator) {
    const auto rows = selectedRows();
    if (rows.size() < 2) {
        statusBar()->showMessage(QStringLiteral("Select at least 2 subtitle lines to join"), 2000);
        return;
    }
    std::vector<size_t> indices;
    indices.reserve(rows.size());
    for (const int r : rows) {
        if (r >= 0) {
            indices.push_back(static_cast<size_t>(r));
        }
    }
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::joinEvents(after, indices, separator.toStdString());
    if (!res.changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Join %1 Subtitle Lines").arg(rows.size())
    ));
    selectRow(static_cast<int>(res.activeRow));
    statusBar()->showMessage(QStringLiteral("Joined %1 lines").arg(rows.size()), 2000);
}

void MainWindow::sortScriptByStartTime() {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::sortEventsByStart(after);
    if (!res.changed) {
        statusBar()->showMessage(QStringLiteral("Subtitle script is already sorted by start time"), 2000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Sort Script by Start Time")
    ));
    selectRow(0);
    statusBar()->showMessage(QStringLiteral("Sorted %1 lines chronologically").arg(m_model->rowCount()), 2000);
}

void MainWindow::assignStyleToSelected(const QString& styleName) {
    const auto rows = selectedRows();
    if (rows.empty() || styleName.trimmed().isEmpty()) {
        return;
    }
    const std::string target = styleName.trimmed().toStdString();
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool changed = false;
    for (const int r : rows) {
        if (r >= 0 && static_cast<size_t>(r) < after.eventCount()) {
            auto ev = after.eventAt(static_cast<size_t>(r));
            if (ev.style != target) {
                ev.style = target;
                after.setEvent(static_cast<size_t>(r), std::move(ev));
                changed = true;
            }
        }
    }
    if (!changed) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Assign Style \"%1\"").arg(styleName)
    ));
    statusBar()->showMessage(QStringLiteral("Assigned style \"%1\" to %2 line(s)").arg(styleName).arg(rows.size()), 2000);
}

void MainWindow::copySelectedPlainText() {
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }
    QStringList lines;
    for (const int r : rows) {
        if (const auto* ev = m_model->eventAt(r)) {
            lines.push_back(QString::fromStdString(ev->visibleText()).replace(QStringLiteral("\\N"), QStringLiteral("\n")));
        }
    }
    if (auto* cb = QApplication::clipboard()) {
        cb->setText(lines.join(QLatin1Char('\n')));
        statusBar()->showMessage(QStringLiteral("Copied %1 subtitle line(s) to clipboard").arg(lines.size()), 1800);
    }
}

void MainWindow::focusGridFilter() {
    if (m_gridDock) {
        m_gridDock->show();
        m_gridDock->raise();
    }
    if (m_gridPanel) {
        m_gridPanel->focusSearchBox();
    }
}

void MainWindow::insertLineAtPlayhead() {
    const int current = currentGridSourceRow();
    core::AssEvent ev;
    ev.start = core::AssTime(m_playheadMs);
    ev.end = ev.start + 3000;
    if (const auto* cur = m_model->eventAt(current)) {
        ev.style = cur->style;
        ev.layer = cur->layer;
    }

    // Pick lowest targeted & unlocked layer if current layer is locked
    if (m_timeline && m_timeline->canvas() && m_timeline->canvas()->isLayerLocked(ev.layer)) {
        const auto& layers = m_timeline->canvas()->laneLayout().layers;
        for (const int l : layers) {
            if (!m_timeline->canvas()->isLayerLocked(l) && m_timeline->canvas()->isLayerTargeted(l)) {
                ev.layer = l;
                break;
            }
        }
    }

    // Insert chronologically by start time so Grid and Timeline stay ordered
    int insertAt = m_model->rowCount();
    for (int i = 0; i < m_model->rowCount(); ++i) {
        if (const auto* existing = m_model->eventAt(i); existing && existing->start > ev.start) {
            insertAt = i;
            break;
        }
    }

    m_undoStack->push(new InsertEventCommand(
        m_model,
        insertAt,
        ev,
        QStringLiteral("Insert Subtitle at Playhead")
    ));
    selectRow(insertAt);
    if (m_rawAssEditor) {
        m_rawAssEditor->focusTextEditor(false);
    }
}

void MainWindow::insertLineForLoopRange() {
    if (m_loopInMs < 0 || m_loopOutMs <= m_loopInMs) {
        statusBar()->showMessage(QStringLiteral("Set Loop In (I) and Loop Out (O) first"), 2500);
        return;
    }
    const int current = currentGridSourceRow();
    core::AssEvent ev;
    ev.start = core::AssTime(m_loopInMs);
    ev.end = core::AssTime(m_loopOutMs);
    if (const auto* cur = m_model->eventAt(current)) {
        ev.style = cur->style;
        ev.layer = cur->layer;
    }
    int insertAt = m_model->rowCount();
    for (int i = 0; i < m_model->rowCount(); ++i) {
        if (const auto* existing = m_model->eventAt(i); existing && existing->start > ev.start) {
            insertAt = i;
            break;
        }
    }
    m_undoStack->push(new InsertEventCommand(
        m_model,
        insertAt,
        ev,
        QStringLiteral("Insert Subtitle for Loop Range")
    ));
    selectRow(insertAt);
}

void MainWindow::insertLineAfterSelected() {
    const int current = currentGridSourceRow();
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
    const auto rows = selectedRows();
    if (rows.empty()) {
        return;
    }

    if (rows.size() == 1) {
        const int current = rows.front();
        m_undoStack->push(new RemoveEventCommand(m_model, current));
        if (m_model->rowCount() > 0) {
            selectRow(std::min(current, m_model->rowCount() - 1));
        } else {
            deselectAllLines();
        }
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
        const size_t idx = static_cast<size_t>(*it);
        if (idx < after.eventCount()) {
            after.removeEvent(idx);
        }
    }
    const int firstDeleted = rows.front();
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Delete %1 Subtitle Lines").arg(rows.size())
    ));
    if (m_model->rowCount() > 0) {
        selectRow(std::min(firstDeleted, m_model->rowCount() - 1));
    } else {
        deselectAllLines();
    }
}

void MainWindow::onGridSelectionChanged() {
    if (!m_gridPanel) {
        return;
    }
    const auto rowsVec = selectedRows();
    std::set<int> rowSet(rowsVec.begin(), rowsVec.end());
    int primary = currentGridSourceRow();
    if (primary < 0 || !rowSet.contains(primary)) {
        primary = rowSet.empty() ? -1 : *rowSet.begin();
    }
    if (m_timeline) {
        m_timeline->setSelectedRows(rowSet, primary);
    }
    if (m_effectControls) {
        m_effectControls->setSelectedRows(rowsVec, primary);
    }
}

void MainWindow::onActiveRowChanged(int row) {
    if (m_effectControls) {
        const auto sel = selectedRows();
        m_effectControls->setSelectedRows(sel, row);
    }
    m_rawAssEditor->setActiveRow(row);
    if (m_programMonitor) {
        m_programMonitor->setVisualActiveRow(row);
    }

    if (((m_timeline && m_timeline->isKaraokeTapMode()) || m_workspace == WorkspacePreset::Karaoke) &&
        row >= 0 && row != m_karaokeTargetRow) {
        loadKaraokeRow(row, false);
    }

    if (const auto* ev = m_model->eventAt(row)) {
        m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
        if (!m_programMonitor->isMediaLoaded() && !m_updatingFromPlayhead) {
            m_playheadMs = ev->start.milliseconds();
            if (m_timeline) {
                m_timeline->setPlayheadMs(m_playheadMs);
            }
            m_programMonitor->setTimecode(QString::fromStdString(ev->start.toString()));
        }
    } else {
        m_programMonitor->setPreviewSubtitleText(QString());
        if (!m_programMonitor->isMediaLoaded() && !m_updatingFromPlayhead) {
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
    // Respect hidden track toggles (Eyeball) in live preview without mutating the document
    const auto& hidden = (m_timeline && m_timeline->canvas())
                             ? m_timeline->canvas()->hiddenLayers()
                             : std::set<int>{};
    std::string serialized;
    if (hidden.empty()) {
        serialized = m_model->document().serialize();
    } else {
        core::AssDocument previewDoc = m_model->document();
        for (size_t i = 0; i < previewDoc.eventCount(); ++i) {
            auto ev = previewDoc.eventAt(i);
            if (hidden.contains(ev.layer) && ev.type == core::AssEventType::Dialogue) {
                ev.type = core::AssEventType::Comment;
                previewDoc.setEvent(i, std::move(ev));
            }
        }
        serialized = previewDoc.serialize();
    }
    m_programMonitor->updateAssSubtitleContent(QByteArray(serialized.data(), static_cast<qsizetype>(serialized.size())));
}

void MainWindow::updateActivePanelFocus(QWidget* newFocusWidget) {
    auto containsWidget = [](QWidget* container, QWidget* w) -> bool {
        return container && w && (w == container || container->isAncestorOf(w));
    };

    if (m_effectTitleBar) {
        m_effectTitleBar->setFocused(containsWidget(m_effectDock, newFocusWidget));
    }
    if (m_gridTitleBar) {
        m_gridTitleBar->setFocused(containsWidget(m_gridDock, newFocusWidget));
    }
    if (m_rawEditorTitleBar) {
        m_rawEditorTitleBar->setFocused(containsWidget(m_rawEditorDock, newFocusWidget));
    }
    if (m_timelineTitleBar) {
        m_timelineTitleBar->setFocused(containsWidget(m_timelineDock, newFocusWidget));
    }
    if (m_karaokeTitleBar) {
        m_karaokeTitleBar->setFocused(containsWidget(m_karaokeDock, newFocusWidget));
    }
    if (m_qcTitleBar) {
        m_qcTitleBar->setFocused(containsWidget(m_qcDock, newFocusWidget));
    }
    if (m_exportTitleBar) {
        m_exportTitleBar->setFocused(containsWidget(m_exportDock, newFocusWidget));
    }
    if (m_programMonitor) {
        m_programMonitor->setPanelFocused(containsWidget(m_programMonitor, newFocusWidget));
    }
}

void MainWindow::syncScriptResolutionToOverlay() {
    if (!m_model || !m_programMonitor) {
        return;
    }
    int rx = 1920;
    int ry = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int parsed = std::atoi(sx->c_str());
        if (parsed > 0) rx = parsed;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int parsed = std::atoi(sy->c_str());
        if (parsed > 0) ry = parsed;
    }
    m_programMonitor->setScriptResolution(rx, ry);
    if (!m_programMonitor->isMediaLoaded()) {
        m_programMonitor->setResolution(rx, ry);
    }
}

void MainWindow::updateWindowTitle() {
    const QString name = m_currentFilePath.isEmpty()
                             ? QStringLiteral("Untitled.ass")
                             : QFileInfo(m_currentFilePath).fileName();
    const QString dirtyMark = hasUnsavedChanges() ? QStringLiteral("*") : QString();
    setWindowTitle(QStringLiteral("%1%2 - Takari").arg(name, dirtyMark));
}

// ---------------- Phase B Dialogs, Multi-Format I/O & Non-Destructive Karaoke FX ----------------

void MainWindow::openStyleManagerDialog() {
    StyleManagerDialog dlg(m_model->document(), this);
    if (dlg.exec() == QDialog::Accepted && dlg.hasChanges()) {
        core::AssDocument before = m_model->document();
        core::AssDocument after = dlg.resultDocument();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after), QStringLiteral("Edit Script Styles")
        ));
        if (m_effectControls) m_effectControls->refreshStyleOptions();
        if (m_gridPanel) m_gridPanel->refreshStyleOptions();
        statusBar()->showMessage(QStringLiteral("Updated [V4+ Styles]"), 2500);
    }
}

void MainWindow::openTimingToolsDialog(TimingToolsDialog::ModeTab initialTab) {
    const auto sel = selectedRows();
    TimingToolsDialog dlg(initialTab, sel.size(), m_keyframeTimesMs.size(), this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    std::vector<size_t> selIndices;
    selIndices.reserve(sel.size());
    for (const int r : sel) {
        if (r >= 0) selIndices.push_back(static_cast<size_t>(r));
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;

    if (dlg.activeTab() == TimingToolsDialog::ModeTab::ShiftTimes) {
        auto opt = dlg.shiftOptions();
        opt.selectedRows = selIndices;
        const core::FrameTimeIndex* fIdx = (m_programMonitor && m_programMonitor->videoWidget())
                                               ? &m_programMonitor->videoWidget()->frameTimeIndex()
                                               : nullptr;
        const auto res = core::applyShiftTimes(after, opt, fIdx);
        if (res.modifiedLines == 0) {
            statusBar()->showMessage(QStringLiteral("Shift Times: no lines modified"), 2000);
            return;
        }
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QStringLiteral("Shift Times (%1 lines)").arg(res.modifiedLines)
        ));
        statusBar()->showMessage(QStringLiteral("Shifted timing on %1 line(s)").arg(res.modifiedLines), 3000);
    } else {
        auto opt = dlg.postProcessOptions();
        opt.selectedRows = selIndices;
        const auto res = core::applyTimingPostProcess(after, opt, m_keyframeTimesMs);
        if (res.modifiedLines == 0) {
            statusBar()->showMessage(QStringLiteral("Timing Post-Processor: no adjustments needed"), 2500);
            return;
        }
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QStringLiteral("Timing Post-Processor (%1 lines)").arg(res.modifiedLines)
        ));
        statusBar()->showMessage(
            QStringLiteral("Timing Polish: %1 lines modified (%2 gaps closed, %3 KF snapped)")
                .arg(res.modifiedLines)
                .arg(res.gapsClosed)
                .arg(res.keyframesSnapped),
            4500
        );
    }
}

void MainWindow::openFindReplaceDialog() {
    if (!m_findReplaceDialog) {
        m_findReplaceDialog = new FindReplaceDialog(this);
        connect(m_findReplaceDialog, &FindReplaceDialog::findNextRequested, this, &MainWindow::handleFindNext);
        connect(m_findReplaceDialog, &FindReplaceDialog::replaceCurrentRequested, this, &MainWindow::handleReplaceCurrent);
        connect(m_findReplaceDialog, &FindReplaceDialog::replaceAllRequested, this, &MainWindow::handleReplaceAll);
    }
    m_findReplaceDialog->show();
    m_findReplaceDialog->raise();
    m_findReplaceDialog->activateWindow();
}

void MainWindow::handleFindNext(const FindReplaceRequest& req) {
    if (req.findText.isEmpty() || !m_model || m_model->rowCount() == 0) {
        return;
    }
    const int n = m_model->rowCount();
    const int startRow = (currentGridSourceRow() + 1) % n;
    const auto cs = req.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
    QRegularExpression regex;
    if (req.useRegex) {
        regex = QRegularExpression(req.findText, req.matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
        if (!regex.isValid()) {
            if (m_findReplaceDialog) m_findReplaceDialog->setStatusMessage(QStringLiteral("Invalid regex pattern"));
            return;
        }
    }

    auto readField = [&](const core::AssEvent& ev) -> QString {
        switch (req.field) {
            case FindField::Actor:  return QString::fromStdString(ev.actor);
            case FindField::Style:  return QString::fromStdString(ev.style);
            case FindField::Effect: return QString::fromStdString(ev.effect);
            case FindField::Text:
            default:                return QString::fromStdString(ev.text);
        }
    };

    for (int offset = 0; offset < n; ++offset) {
        const int r = (startRow + offset) % n;
        const auto* ev = m_model->eventAt(r);
        if (!ev) continue;
        const QString hay = readField(*ev);
        const bool matched = req.useRegex ? regex.match(hay).hasMatch() : hay.contains(req.findText, cs);
        if (matched) {
            selectRow(r);
            if (m_timeline) m_timeline->ensureTimeVisible(ev->start.milliseconds());
            if (m_findReplaceDialog) {
                m_findReplaceDialog->setStatusMessage(QStringLiteral("Matched on line #%1").arg(r + 1));
            }
            return;
        }
    }
    if (m_findReplaceDialog) m_findReplaceDialog->setStatusMessage(QStringLiteral("No match found"));
}

void MainWindow::handleReplaceCurrent(const FindReplaceRequest& req) {
    const int row = currentGridSourceRow();
    const auto* cur = m_model ? m_model->eventAt(row) : nullptr;
    if (!cur || req.findText.isEmpty()) {
        return;
    }
    const auto cs = req.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
    auto applyToStr = [&](QString s) -> QString {
        if (req.useRegex) {
            QRegularExpression re(req.findText, req.matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
            return re.isValid() ? s.replace(re, req.replaceText) : s;
        }
        return s.replace(req.findText, req.replaceText, cs);
    };

    core::AssEvent updated = *cur;
    switch (req.field) {
        case FindField::Actor:  updated.actor = applyToStr(QString::fromStdString(cur->actor)).toStdString(); break;
        case FindField::Style:  updated.style = applyToStr(QString::fromStdString(cur->style)).toStdString(); break;
        case FindField::Effect: updated.effect = applyToStr(QString::fromStdString(cur->effect)).toStdString(); break;
        case FindField::Text:
        default:                updated.text = applyToStr(QString::fromStdString(cur->text)).toStdString(); break;
    }
    if (updated.text != cur->text || updated.actor != cur->actor || updated.style != cur->style || updated.effect != cur->effect) {
        m_undoStack->push(new EditEventCommand(m_model, row, *cur, updated, QStringLiteral("Replace")));
    }
    handleFindNext(req);
}

void MainWindow::handleReplaceAll(const FindReplaceRequest& req) {
    if (req.findText.isEmpty() || !m_model || m_model->rowCount() == 0) {
        return;
    }
    const auto cs = req.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
    QRegularExpression regex;
    if (req.useRegex) {
        regex = QRegularExpression(req.findText, req.matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
        if (!regex.isValid()) {
            if (m_findReplaceDialog) m_findReplaceDialog->setStatusMessage(QStringLiteral("Invalid regex pattern"));
            return;
        }
    }

    const auto selVec = selectedRows();
    std::set<int> selSet(selVec.begin(), selVec.end());

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t replacedRows = 0;

    for (size_t i = 0; i < after.eventCount(); ++i) {
        if (req.selectedOnly && !selSet.contains(static_cast<int>(i))) {
            continue;
        }
        core::AssEvent ev = after.eventAt(i);
        auto replaceIn = [&](std::string& field) -> bool {
            QString s = QString::fromStdString(field);
            QString next = req.useRegex ? QString(s).replace(regex, req.replaceText)
                                        : QString(s).replace(req.findText, req.replaceText, cs);
            if (next != s) {
                field = next.toStdString();
                return true;
            }
            return false;
        };
        bool hit = false;
        switch (req.field) {
            case FindField::Actor:  hit = replaceIn(ev.actor); break;
            case FindField::Style:  hit = replaceIn(ev.style); break;
            case FindField::Effect: hit = replaceIn(ev.effect); break;
            case FindField::Text:
            default:                hit = replaceIn(ev.text); break;
        }
        if (hit) {
            after.setEvent(i, std::move(ev));
            ++replacedRows;
        }
    }

    if (replacedRows > 0) {
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QStringLiteral("Replace All (%1 lines)").arg(replacedRows)
        ));
    }
    if (m_findReplaceDialog) {
        m_findReplaceDialog->setStatusMessage(QStringLiteral("Replaced in %1 line(s)").arg(replacedRows));
    }
}

void MainWindow::openScriptPropertiesDialog() {
    ScriptPropertiesDialog dlg(m_model->document(), m_lastVideoWidth, m_lastVideoHeight, this);
    if (dlg.exec() == QDialog::Accepted && dlg.hasChanges()) {
        core::AssDocument before = m_model->document();
        core::AssDocument after = dlg.resultDocument();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after), QStringLiteral("Script Properties / Resample")
        ));
        syncScriptResolutionToOverlay();
        statusBar()->showMessage(QStringLiteral("Updated Script Properties & Resolution"), 3000);
    }
}

void MainWindow::runSafeQcCleanups() {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::applySafeQcCleanups(after, false);
    if (!res.anyChanged()) {
        statusBar()->showMessage(QStringLiteral("QC Auto-Clean: script already clean"), 2000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after), QStringLiteral("QC Auto-Clean")
    ));
    if (m_qcPanel) m_qcPanel->refreshAudit();
    if (m_exportPanel) m_exportPanel->refreshSummary();
    statusBar()->showMessage(
        QStringLiteral("QC Auto-Clean: trimmed %1 outer space(s), fixed %2 invalid duration(s)")
            .arg(res.trimmedSpaces)
            .arg(res.fixedDurations),
        3500
    );
}

void MainWindow::applyKaraokeFx(bool allKaraokeLines, const core::KaraokeFxConfig& config) {
    std::vector<size_t> targets;
    if (!allKaraokeLines) {
        const auto sel = selectedRows();
        for (const int r : sel) {
            if (r >= 0) targets.push_back(static_cast<size_t>(r));
        }
        if (targets.empty()) {
            statusBar()->showMessage(QStringLiteral("Select a timed karaoke (\\k/\\kf) line first"), 2500);
            return;
        }
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::generateKaraokeFx(after, targets, config);
    if (!res.changed) {
        statusBar()->showMessage(QStringLiteral("No timed \\k/\\kf karaoke lines found to apply FX"), 3000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after),
        QStringLiteral("Generate Karaoke Fansub FX (%1 lines)").arg(res.fxLinesGenerated)
    ));
    statusBar()->showMessage(
        QStringLiteral("Generated %1 eye-candy FX layer line(s) from %2 karaoke line(s) (original \\k preserved as Comment)")
            .arg(res.fxLinesGenerated)
            .arg(res.sourceLinesProcessed),
        4500
    );
}

void MainWindow::revertKaraokeFx() {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t reverted = core::revertKaraokeFx(after);
    if (reverted == 0) {
        statusBar()->showMessage(QStringLiteral("No generated Takari karaoke FX lines to revert"), 2500);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after), QStringLiteral("Revert Karaoke FX")
    ));
    statusBar()->showMessage(QStringLiteral("Reverted generated karaoke FX and restored original timed \\k lines"), 3500);
}

void MainWindow::importSrtFileDialog() {
    if (!maybeSaveBeforeDiscard()) return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import SubRip Subtitle (.srt)"), QString(),
        QStringLiteral("SubRip Subtitles (*.srt);;All Files (*)")
    );
    if (path.isEmpty()) return;
    std::string err;
    const auto raw = core::readUtf8TextFile(path.toStdString(), &err);
    if (!raw) {
        QMessageBox::warning(this, QStringLiteral("Import Failed"), QString::fromStdString(err));
        return;
    }
    m_model->setDocument(core::importFromSrt(*raw));
    m_undoStack->clear();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Imported %1 lines from SRT").arg(m_model->rowCount()), 4000);
}

void MainWindow::importPlainTextDialog() {
    if (!maybeSaveBeforeDiscard()) return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import Plain Text Lyrics / Script (.txt)"), QString(),
        QStringLiteral("Text Files (*.txt);;All Files (*)")
    );
    if (path.isEmpty()) return;
    std::string err;
    const auto raw = core::readUtf8TextFile(path.toStdString(), &err);
    if (!raw) {
        QMessageBox::warning(this, QStringLiteral("Import Failed"), QString::fromStdString(err));
        return;
    }
    m_model->setDocument(core::importFromPlainText(*raw, 3000, 0));
    m_undoStack->clear();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Imported %1 lines from plain text").arg(m_model->rowCount()), 4000);
}

void MainWindow::exportSrtFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export SubRip (.srt)"), QStringLiteral("subtitles.srt"),
        QStringLiteral("SubRip Subtitle (*.srt)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToSrt(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported SRT: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportVttFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export WebVTT (.vtt)"), QStringLiteral("subtitles.vtt"),
        QStringLiteral("WebVTT Subtitle (*.vtt)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToVtt(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported WebVTT: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportYttFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export YouTube Stylish Subtitles (.ytt / .srv3)"), QStringLiteral("subtitles.ytt"),
        QStringLiteral("YouTube TimedText (*.ytt *.srv3)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToYouTubeYtt(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported YouTube YTT: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::extractSubtitleFromMediaDialog() {
    if (!maybeSaveBeforeDiscard()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Extract Embedded Subtitle Track from Video"),
        m_currentMediaPath,
        QStringLiteral("Video Containers (*.mkv *.mp4 *.webm *.mov *.ts *.m2ts);;All Files (*)")
    );
    if (path.isEmpty()) {
        return;
    }
    extractSubtitleFromMedia(path);
}

bool MainWindow::extractSubtitleFromMedia(const QString& mediaPath) {
    QString err;
    const auto tracks = media::probeEmbeddedSubtitles(mediaPath, &err);
    if (tracks.isEmpty()) {
        QMessageBox::information(
            this,
            QStringLiteral("No Embedded Subtitles Found"),
            err.isEmpty()
                ? QStringLiteral("No embedded subtitle tracks were found inside %1.").arg(QFileInfo(mediaPath).fileName())
                : err
        );
        return false;
    }

    QVector<media::EmbeddedSubtitleTrackInfo> textTracks;
    for (const auto& t : tracks) {
        if (t.isTextBased) {
            textTracks.push_back(t);
        }
    }
    if (textTracks.isEmpty()) {
        QMessageBox::warning(
            this,
            QStringLiteral("Bitmap Subtitles Only"),
            QStringLiteral("Found %1 embedded subtitle track(s), but all are image/bitmap-based (e.g. PGS/VobSub) and require OCR before editing as ASS text.")
                .arg(tracks.size())
        );
        return false;
    }

    media::EmbeddedSubtitleTrackInfo chosen = textTracks.front();
    if (textTracks.size() > 1) {
        QStringList labels;
        labels.reserve(textTracks.size());
        for (const auto& t : textTracks) {
            QString desc = QStringLiteral("Track #%1 [%2]").arg(t.subtitleOrder).arg(t.codecName.toUpper());
            if (!t.language.isEmpty()) {
                desc += QStringLiteral(" (%1)").arg(t.language);
            }
            if (!t.title.isEmpty()) {
                desc += QStringLiteral(" — %1").arg(t.title);
            }
            if (t.isDefault) {
                desc += QStringLiteral(" [Default]");
            }
            labels.push_back(desc);
        }
        bool ok = false;
        const QString picked = QInputDialog::getItem(
            this,
            QStringLiteral("Select Embedded Subtitle Track"),
            QStringLiteral("Multiple text subtitle tracks found in %1:").arg(QFileInfo(mediaPath).fileName()),
            labels,
            0,
            false,
            &ok
        );
        if (!ok) {
            return false;
        }
        const qsizetype idx = labels.indexOf(picked);
        if (idx >= 0 && idx < textTracks.size()) {
            chosen = textTracks[idx];
        }
    }

    statusBar()->showMessage(QStringLiteral("Extracting subtitle track #%1 from %2...")
                                 .arg(chosen.subtitleOrder)
                                 .arg(QFileInfo(mediaPath).fileName()));
    auto extracted = media::extractSubtitleTrackToAss(mediaPath, chosen.ffStreamIndex, &err);
    if (!extracted) {
        QMessageBox::warning(
            this,
            QStringLiteral("Subtitle Extraction Failed"),
            err.isEmpty() ? QStringLiteral("Could not extract subtitle track.") : err
        );
        return false;
    }

    m_model->setDocument(std::move(*extracted));
    m_undoStack->clear();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateWindowTitle();
    scheduleLiveAssSync();

    if (m_currentMediaPath.isEmpty()) {
        openMediaFile(mediaPath);
    }

    statusBar()->showMessage(
        QStringLiteral("Extracted %1 lines (%2) from %3")
            .arg(m_model->rowCount())
            .arg(chosen.codecName.toUpper(), QFileInfo(mediaPath).fileName()),
        5000
    );
    return true;
}

void MainWindow::openVideoExportDialog() {
    int64_t durMs = 0;
    if (m_programMonitor && m_programMonitor->scrubBar()) {
        durMs = m_programMonitor->scrubBar()->durationMs();
    }
    if (durMs <= 0 && m_timeline && m_timeline->canvas()) {
        durMs = static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0));
    }
    VideoExportDialog dlg(m_model->document(), m_currentMediaPath, durMs, this);
    dlg.exec();
}

void MainWindow::exportTxtFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Plain Text Transcript (.txt)"), QStringLiteral("transcript.txt"),
        QStringLiteral("Text File (*.txt)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToPlainText(m_model->document(), false), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported Transcript: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

} // namespace aegicut::ui

#pragma once

#include "automation/LuaScriptRegistry.hpp"
#include "core/AudioSyncAnalyzer.hpp"
#include "core/FrameTimeIndex.hpp"
#include "core/KaraokeEngine.hpp"
#include "core/KaraokeFxEngine.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "media/LibassTextMetrics.hpp"
#include "ui/automation/LuaWorkerRunner.hpp"
#include "ui/automation/QtAutomationHost.hpp"
#include "ui/panels/AudioSyncWorkbenchPanel.hpp"
#include "ui/panels/EffectControlsPanel.hpp"
#include "ui/dialogs/FindReplaceDialog.hpp"
#include "ui/app/AppTool.hpp"
#include "ui/app/CommandDispatcher.hpp"
#include "ui/app/KeymapRegistry.hpp"
#include "ui/panels/LuaLibraryPanel.hpp"
#include "ui/panels/LuaStudioPanel.hpp"
#include "ui/widgets/NleWidgets.hpp"
#include "ui/panels/ExportHubPanel.hpp"
#include "ui/panels/ProgramMonitorPanel.hpp"
#include "ui/panels/QcReviewPanel.hpp"
#include "ui/panels/RawAssEditorPanel.hpp"
#include "ui/panels/SubtitleGridPanel.hpp"
#include "ui/models/SubtitleSelectionModel.hpp"
#include "ui/models/SubtitleTableModel.hpp"
#include "ui/models/TakariProjectIO.hpp"
#include "ui/panels/TimelinePanel.hpp"
#include "ui/panels/ToolsPanel.hpp"
#include "ui/dialogs/CommandPaletteDialog.hpp"
#include "ui/dialogs/TimingToolsDialog.hpp"

#include <QAction>
#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QStringList>
#include <QTableView>
#include <QTimer>
#include <QUndoStack>
#include <QUndoView>

#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace aegicut::ui {

void initUiResources();
QString loadPremiereDarkStyleSheet();

// Zero-reflow custom QDockWidget title bar painted directly with QPainter.
// Toggling focus only calls update() — never QStyle::unpolish/polish or QMainWindowLayout invalidation.
class TakariDockTitleBar : public QWidget {
    Q_OBJECT

public:
    explicit TakariDockTitleBar(const QString& title, QWidget* parent = nullptr);

    void setFocused(bool focused);
    [[nodiscard]] bool isFocused() const noexcept { return m_focused; }
    void setTitle(const QString& title);
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_title;
    bool m_focused{false};
};

struct DockEntry {
    QDockWidget* dock{nullptr};
    TakariDockTitleBar* titleBar{nullptr};
    const char* objectName{""};
    int minW{220};
    int minH{120};
    bool preMaxVisible{false};
};

enum class DocumentMode {
    Project = 0,
    DirectAss = 1
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    bool openFile(const QString& filePath);
    bool saveFile(const QString& filePath);
    bool saveProjectAsDialog();
    bool exportAssFile(const QString& filePath);
    void exportAssFileDialog();
    bool openMediaFile(const QString& filePath);
    void newDocument();

    [[nodiscard]] DocumentMode documentMode() const noexcept { return m_documentMode; }
    [[nodiscard]] QLabel* documentModeBadge() const noexcept { return m_documentModeBadge; }
    [[nodiscard]] const QString& currentMediaPath() const noexcept { return m_currentMediaPath; }
    [[nodiscard]] const QString& missingMediaPath() const noexcept { return m_missingMediaPath; }

    // Unsaved changes & crash recovery lifecycle
    [[nodiscard]] bool hasUnsavedChanges() const noexcept;
    bool maybeSaveBeforeDiscard();
    bool performAutosave();
    void clearRecoveryFiles();
    [[nodiscard]] bool hasRecoveryFile() const;
    bool restoreRecoveryFile();
    void checkCrashRecovery();
    void setRecoveryDirectoryOverride(const QString& dirPath);

    // Selection & navigation
    void selectRow(int row);
    void selectRows(const std::set<int>& rows, int primaryRow);
    void selectAllLines();
    void deselectAllLines();
    [[nodiscard]] std::vector<int> selectedRows() const;
    void selectNextSubtitle(bool keepTextFocus = false);
    void selectNextOrCreateSubtitle(bool keepTextFocus = false);
    void commitTimingAndAdvance(bool keepTextFocus = false);
    void selectPreviousSubtitle(bool keepTextFocus = false);
    void setDefaultLineDurationMs(int64_t durationMs);
    [[nodiscard]] int64_t defaultLineDurationMs() const noexcept { return m_defaultLineDurationMs; }
    void setAutoPlayNextOnCommit(bool enabled);
    [[nodiscard]] bool isAutoPlayNextOnCommit() const noexcept { return m_autoPlayNextOnCommit; }
    void setTranslationMode(bool enabled);
    [[nodiscard]] bool isTranslationMode() const noexcept;
    void setTranslationSkipCommentsAndEmpty(bool skip);
    [[nodiscard]] bool translationSkipCommentsAndEmpty() const noexcept { return m_translationSkipCommentsAndEmpty; }
    void commitTranslationAndAdvance(bool keepTextFocus = true);
    void selectNextTranslationLine(bool keepTextFocus = false);
    void selectPreviousTranslationLine(bool keepTextFocus = false);
    void insertOriginalReferenceText();
    void selectClipAtPlayhead();
    void setSelectionFollowsPlayhead(bool enabled);
    [[nodiscard]] bool isSelectionFollowsPlayhead() const noexcept { return m_selectionFollowsPlayhead; }
    void setAudioScrubbingEnabled(bool enabled);
    [[nodiscard]] bool isAudioScrubbingEnabled() const noexcept { return m_audioScrubbingEnabled; }
    void setClipCollisionMode(core::ClipCollisionMode mode);
    [[nodiscard]] core::ClipCollisionMode clipCollisionMode() const noexcept { return m_collisionMode; }

    // Line & multi-clip editing
    void insertLineAtPlayhead();
    void insertLineAfterSelected();
    void insertLineForLoopRange();
    void duplicateSelectedLines();
    void joinSelectedLines(const QString& separator = QStringLiteral("\\N"));
    void sortScriptByStartTime();
    void assignStyleToSelected(const QString& styleName);
    void copySelectedPlainText();
    void focusGridFilter();
    void deleteSelectedLine();
    void rippleDeleteSelectedLines();
    void toggleSelectedComment();
    void nudgeSelectedLines(int frameDelta);
    void changeSelectedLayer(int deltaLayer);
    void deleteTrackLayer(int assLayer);
    void deleteMarkerAtPlayhead();

    // Phase B Production Dialogs, Multi-Format I/O & Non-Destructive Karaoke FX
    void openStyleManagerDialog();
    void openTimingToolsDialog(TimingToolsDialog::ModeTab initialTab);
    void openFindReplaceDialog();
    void openScriptPropertiesDialog();
    void openLuaScriptsDialog();
    void openAutomationManagerDialog();
    void openCommandPalette();
    [[nodiscard]] std::vector<CommandPaletteItem> buildCommandPaletteItems();
    void rescanAutomationScripts();
    void runAutomationMacro(const QString& scriptId, const QString& scriptPath, const QString& macroName);
    void runLuaStudioScript(bool isPreview, bool allLines = false);
    void revertActiveLuaScriptFx(const QString& scriptId);
    void clearLuaLivePreview();
    void runSafeQcCleanups();
    void applyKaraokeFx(bool allKaraokeLines, const core::KaraokeFxConfig& config);
    void revertKaraokeFx();
    void importSrtFileDialog();
    void importAnySubtitleFileDialog();
    void importPlainTextDialog();
    void extractSubtitleFromMediaDialog();
    bool extractSubtitleFromMedia(const QString& mediaPath);
    void exportSrtFileDialog();
    void exportVttFileDialog();
    void exportSbvFileDialog();
    void exportLrcFileDialog();
    void exportTtmlFileDialog();
    void exportYttFileDialog();
    void exportTxtFileDialog();
    void openVideoExportDialog();

    // Workspace & unified tool management
    void setWorkspacePreset(WorkspacePreset preset, bool restoreSavedState = true);
    [[nodiscard]] WorkspacePreset activeWorkspace() const noexcept { return m_workspace; }
    void resetActiveWorkspaceLayout();
    void setActiveTool(AppTool tool);
    void updateToolTooltips();
    [[nodiscard]] AppTool activeTool() const noexcept { return m_activeTool; }
    [[nodiscard]] std::span<const DockEntry> allDocks() const noexcept { return m_dockEntries; }

    // Premiere <-> Aegisub UX bridge actions
    void toggleMaximizePanelUnderCursor();
    [[nodiscard]] bool isPanelMaximized() const noexcept { return m_panelMaximized; }
    void jumpVideoToLineBoundary(bool toEnd);
    void snapLineBoundaryToPlayhead(bool snapEnd);
    void snapSelectedToScene();
    void makeTimingContinuous(bool changeStart);
    void setKeymapProfile(KeymapProfile profile);
    [[nodiscard]] KeymapProfile keymapProfile() const noexcept { return m_keymap.profile(); }

    // Signature Premiere Pro Live-Cut, Marker & Karaoke Tap-to-Syllable actions
    void liveSplitAtPlayhead();
    void liveSplitAllTracksAtPlayhead();
    void liveSplitAllTracksAtTime(int64_t ms);
    void liveTrimStartAtPlayhead();
    void liveTrimEndAtPlayhead();
    void addTimelineMarker();
    void tapKaraokeSyllable();
    void handleKaraokeHoldRelease();
    void addMarkerOrTapKaraoke();
    void jumpToAdjacentMarker(int direction);
    void splitSelectedAtMarkers();
    void setKaraokeTapMode(bool enabled);
    void startKaraokeAutoSyllabify(bool forceAutoSplit = true);
    void startWordSyncSplit(bool batchSelected = false);
    void applySmartOnsetPreSplit(bool batchSelected = false);
    void changeKaraokeTagType(core::KaraokeTagType tagType);
    void clearKaraokeTaps();
    void stripKaraokeFromSelected();
    void handleKaraokeChipClicked(int syllableIndex);
    void applyKaraokeCustomSplit(const QString& delimitedText);
    void shiftKaraokeTiming(int deltaMs);
    void handleKaraokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);
    void handleKaraokeBoundaryDraggedExt(int tapIndex, int64_t newMs, bool rippleShift, bool finalCommit);
    void handleAudioLineBoundsDragged(int64_t newStartMs, int64_t newEndMs, bool finalCommit);
    void handleInlineSplitAtTime(int64_t timeMs);
    void handleInlineMergeDivider(int tapIndex);
    void handleUnitSplitAtIndex(int unitIndex);
    void handleUnitMergeWithNext(int unitIndex);
    void auditionAudioUnit(int unitIndex);
    void auditionActiveLineSlice(int sliceKind, bool loop = false);
    void snapActiveLineToKeyframe(bool snapEnd);
    void applyQuickLeadInOut(bool isLeadOut, int deltaMs);
    void closeActiveAdjacentGap();
    void snapActiveLineToSpeech();
    void openLinearDriftSyncDialog();
    void openChorusCloneDialog();
    void openKanjiTimerDialog();
    void runBuiltInKaraTemplater();
    void undoKaraokeTap();
    void finalizeKaraokeTap();
    void jumpToAdjacentKeyframe(int direction);
    void jumpToAdjacentEditPoint(int direction);
    void clearLoopRange();

    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept { return m_playheadMs; }
    [[nodiscard]] int64_t resolvePreviewSeekMs(int64_t playheadMs) const;
    void setUserPlaybackSpeed(double speed);
    [[nodiscard]] double userPlaybackSpeed() const noexcept { return m_userPlaybackSpeed; }

    [[nodiscard]] SubtitleTableModel* model() const noexcept { return m_model; }
    [[nodiscard]] SubtitleSelectionModel* selectionModel() const noexcept { return m_selectionModel; }
    [[nodiscard]] const CommandDispatcher& commandDispatcher() const noexcept { return m_commandDispatcher; }
    bool dispatchCommand(std::string_view commandId);
    [[nodiscard]] QUndoStack* undoStack() const noexcept { return m_undoStack; }
    [[nodiscard]] ProgramMonitorPanel* programMonitor() const noexcept { return m_programMonitor; }
    [[nodiscard]] EffectControlsPanel* effectControls() const noexcept { return m_effectControls; }
    [[nodiscard]] RawAssEditorPanel* rawAssEditor() const noexcept { return m_rawAssEditor; }
    [[nodiscard]] TimelinePanel* timeline() const noexcept { return m_timeline; }
    [[nodiscard]] ToolsPanel* toolsPanel() const noexcept { return m_toolsPanel; }
    [[nodiscard]] SubtitleGridPanel* gridPanel() const noexcept { return m_gridPanel; }
    [[nodiscard]] AudioSyncWorkbenchPanel* audioSyncWorkbench() const noexcept { return m_audioSyncWorkbench; }
    [[nodiscard]] QcAuditorPanel* qcPanel() const noexcept { return m_qcPanel; }
    [[nodiscard]] ExportHubPanel* exportPanel() const noexcept { return m_exportPanel; }
    [[nodiscard]] LuaLibraryPanel* luaLibraryPanel() const noexcept { return m_luaLibraryPanel; }
    [[nodiscard]] LuaStudioPanel* luaStudioPanel() const noexcept { return m_luaStudioPanel; }
    [[nodiscard]] automation::LuaScriptRegistry& luaRegistry() noexcept { return m_luaRegistry; }
    [[nodiscard]] bool hasActiveLuaPreview() const noexcept { return m_luaPreviewDoc.has_value(); }
    [[nodiscard]] WorkspaceSwitcherBar* workspaceSwitcher() const noexcept { return m_workspaceBar; }
    [[nodiscard]] QTableView* subtitleGrid() const noexcept { return m_subtitleGrid; }
    [[nodiscard]] QUndoView* historyView() const noexcept { return m_historyView; }
    [[nodiscard]] QDockWidget* historyDock() const noexcept { return m_historyDock; }
    [[nodiscard]] QPushButton* keymapProfileChip() const noexcept { return m_keymapProfileChip; }
    [[nodiscard]] const QString& currentFilePath() const noexcept { return m_currentFilePath; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void setupDockWorkspace();
    void setupMenusAndToolbar();
    void registerCoreCommands();
    void updateMenuShortcutHints();
    void initAutomationSubsystem();
    void rebuildAutomationMenu();
    void updateLuaTargetSummary();
    void scheduleLuaLivePreview();
    void saveLuaStudioScript(const QString& suggestedPath, const QString& sourceCode, bool forceSaveAs);
    void handleLuaWorkerFinished(
        quint64 requestId,
        bool isPreview,
        const core::AssDocument& resultDocument,
        const automation::LuaExecutionResult& res
    );
    [[nodiscard]] QtAutomationSnapshot captureAutomationSnapshot() const;
    [[nodiscard]] QString userLuaScriptsDir() const;
    void resetPremiereLayout();
    void applyWorkspaceLayout(WorkspacePreset preset);
    void updateEmptyWorkspaceOverlay();
    void saveWorkspaceState() const;
    bool restoreWorkspaceState(WorkspacePreset preset);
    void clampWindowToAvailableScreen();
    void loadSessionSettings();
    void saveSessionSettings() const;
    void addRecentFile(const QString& filePath);
    void rebuildRecentFilesMenu();
    void openSubtitleFileDialog();
    void openMediaFileDialog();
    void handleFindNext(const FindReplaceRequest& req);
    void handleReplaceCurrent(const FindReplaceRequest& req);
    void handleReplaceAll(const FindReplaceRequest& req);
    [[nodiscard]] int currentGridSourceRow() const;
    void updateWindowTitle();
    void syncScriptResolutionToOverlay();
    void updateActivePanelFocus(QWidget* newFocusWidget);
    void onActiveRowChanged(int row);
    void syncSelectionToPlayhead();
    void reconcileSelectionAfterModelChange();
    void scheduleLiveAssSync();
    void syncLiveAssToPlayer();
    void handleRazorSplit(int row, int64_t ms);
    void loadKaraokeRow(int row, bool forceAutoSplit);
    void refreshAudioSyncActiveLine();
    void syncKaraokeSessionToModel(const QString& undoDescription, bool updateEndTime);
    void advanceKaraokeToNextLine();
    void applyShuttleKey(int direction, bool slow = false); // -1 = J, 0 = K, +1 = L
    void stopReverseShuttle();
    void executeShortcutAction(ShortcutAction action);
    [[nodiscard]] bool isTextInputFocused() const;
    [[nodiscard]] static bool isTextInputWidget(const QWidget* widget);
    [[nodiscard]] bool isTranslationEligibleRow(int row) const noexcept;
    [[nodiscard]] bool guardTranslationLock(const QString& actionLabel);
    [[nodiscard]] int resolveTargetRowForPlayhead(bool requireSpanningForSplit = false) const;
    [[nodiscard]] int findSubtitleAtTimeMs(int64_t ms) const;
    [[nodiscard]] std::vector<int64_t> effectiveKeyframesMs() const;
    [[nodiscard]] QString recoveryDirectoryPath() const;
    [[nodiscard]] QString recoveryTakariPath() const;
    [[nodiscard]] QString recoveryAssPath() const;
    [[nodiscard]] QString recoveryMetaPath() const;
    [[nodiscard]] static bool isProjectExtension(const QString& suffixLower);
    [[nodiscard]] static bool isSubtitleExtension(const QString& suffixLower);
    [[nodiscard]] static bool isMediaExtension(const QString& suffixLower);
    [[nodiscard]] TakariProjectDocument captureProjectDocument(const QString& targetProjectPath) const;
    void applyLoadedProjectDocument(const TakariProjectDocument& projDoc, const QString& projectFilePath, bool isRecovery);
    void updateDocumentModeBadge();
    void clearProjectEnvelopeState();

    SubtitleTableModel* m_model{nullptr};
    SubtitleSelectionModel* m_selectionModel{nullptr};
    CommandDispatcher m_commandDispatcher;
    QUndoStack* m_undoStack{nullptr};
    media::AudioWaveformExtractor* m_audioExtractor{nullptr};
    QTimer* m_assSyncTimer{nullptr};
    QTimer* m_autosaveTimer{nullptr};
    QTimer* m_reverseShuttleTimer{nullptr};
    QTimer* m_scrubSeekTimer{nullptr};
    QElapsedTimer m_manualScrubClock;
    int64_t m_pendingScrubSeekMs{-1};
    core::ClipCollisionMode m_collisionMode{core::ClipCollisionMode::MoveToOtherTrack};
    KeymapRegistry m_keymap;
    QString m_currentFilePath;
    QString m_currentMediaPath;
    QString m_missingMediaPath;
    QString m_recoveryDirOverride;
    DocumentMode m_documentMode{DocumentMode::Project};
    bool m_recoveredUnsaved{false};
    bool m_projectMetadataDirty{false};
    bool m_loadingProject{false};
    QJsonObject m_preservedProjectRoot;
    std::vector<QJsonObject> m_preservedReferenceTracks;
    std::vector<core::ProjectReferenceTrack> m_projectReferenceTracks;
    core::ProjectMediaLink m_pendingVideoMediaLink;
    core::ProjectMediaLink m_audioMediaLink;
    bool m_selectionFollowsPlayhead{false};
    bool m_audioScrubbingEnabled{false};
    bool m_updatingFromPlayhead{false};
    bool m_altConsumedByShortcutOrWheel{false};
    bool m_keyKHeld{false};
    bool m_panelMaximized{false};
    QByteArray m_preMaximizeState;
    AppTool m_activeTool{AppTool::Select};
    int m_lastFollowMatchedRow{-2};
    int m_lastVideoWidth{1920};
    int m_lastVideoHeight{1080};
    WorkspacePreset m_workspace{WorkspacePreset::Subtitling};
    QStringList m_recentFiles;
    std::vector<int64_t> m_keyframeTimesMs;
    std::shared_ptr<media::AudioAnalysisData> m_audioAnalysis;
    std::vector<core::SpeechRegion> m_speechRegions;
    std::vector<int64_t> m_vocalOnsetsMs;
    std::shared_ptr<const automation::AudioFeaturesSnapshot> m_audioFeaturesSnapshot;
    std::shared_ptr<media::LibassTextMetrics> m_libassMetrics;

    int64_t m_playheadMs{0};
    int64_t m_defaultLineDurationMs{3000};
    bool m_autoPlayNextOnCommit{false};
    bool m_translationSkipCommentsAndEmpty{true};
    int64_t m_loopInMs{-1};
    int64_t m_loopOutMs{-1};
    int m_shuttleStep{0};
    double m_userPlaybackSpeed{1.0};
    double m_reverseShuttleSpeed{1.0};

    core::KaraokeTapSession m_karaokeSession;
    int m_karaokeTargetRow{-1};
    int m_punchInTargetIndex{-1};

    ProgramMonitorPanel* m_programMonitor{nullptr};
    EffectControlsPanel* m_effectControls{nullptr};
    RawAssEditorPanel* m_rawAssEditor{nullptr};
    TimelinePanel* m_timeline{nullptr};
    ToolsPanel* m_toolsPanel{nullptr};
    SubtitleGridPanel* m_gridPanel{nullptr};
    AudioSyncWorkbenchPanel* m_audioSyncWorkbench{nullptr};
    QcAuditorPanel* m_qcPanel{nullptr};
    ExportHubPanel* m_exportPanel{nullptr};
    LuaLibraryPanel* m_luaLibraryPanel{nullptr};
    LuaStudioPanel* m_luaStudioPanel{nullptr};
    FindReplaceDialog* m_findReplaceDialog{nullptr};

    automation::LuaScriptRegistry m_luaRegistry;
    automation::LuaParamMap m_luaActiveParams;
    LuaWorkerRunner* m_luaWorker{nullptr};
    QFileSystemWatcher* m_luaWatcher{nullptr};
    QTimer* m_luaPreviewTimer{nullptr};
    std::optional<core::AssDocument> m_luaPreviewDoc;
    bool m_luaPreviewBypass{false};
    WorkspaceSwitcherBar* m_workspaceBar{nullptr};
    QTableView* m_subtitleGrid{nullptr};

    QMenu* m_recentFilesMenu{nullptr};
    QMenu* m_automationMenu{nullptr};
    QAction* m_followPlayheadAction{nullptr};
    QAction* m_autoPlayNextOnCommitAct{nullptr};
    QAction* m_translationModeAct{nullptr};
    QAction* m_translationSkipCommentsAct{nullptr};
    QAction* m_audioScrubAction{nullptr};
    QAction* m_collisionMoveTrackAct{nullptr};
    QAction* m_collisionOverwriteAct{nullptr};
    QAction* m_premiereProfileAction{nullptr};
    QAction* m_aegisubProfileAction{nullptr};
    QAction* m_trimStartAct{nullptr};
    QAction* m_trimEndAct{nullptr};
    QAction* m_toggleSnapAct{nullptr};
    QAction* m_rippleDeleteAct{nullptr};
    QAction* m_hoverMaximizeAct{nullptr};
    QLabel* m_documentModeBadge{nullptr};
    QPushButton* m_keymapProfileChip{nullptr};

    QWidget* m_emptyWorkspaceWidget{nullptr};
    QUndoView* m_historyView{nullptr};
    QDockWidget* m_toolsDock{nullptr};
    QDockWidget* m_programMonitorDock{nullptr};
    QDockWidget* m_effectDock{nullptr};
    QDockWidget* m_gridDock{nullptr};
    QDockWidget* m_rawEditorDock{nullptr};
    QDockWidget* m_timelineDock{nullptr};
    QDockWidget* m_karaokeDock{nullptr};
    QDockWidget* m_qcDock{nullptr};
    QDockWidget* m_exportDock{nullptr};
    QDockWidget* m_luaLibraryDock{nullptr};
    QDockWidget* m_luaStudioDock{nullptr};
    QDockWidget* m_historyDock{nullptr};
    TakariDockTitleBar* m_toolsTitleBar{nullptr};
    TakariDockTitleBar* m_programMonitorTitleBar{nullptr};
    TakariDockTitleBar* m_effectTitleBar{nullptr};
    TakariDockTitleBar* m_gridTitleBar{nullptr};
    TakariDockTitleBar* m_rawEditorTitleBar{nullptr};
    TakariDockTitleBar* m_timelineTitleBar{nullptr};
    TakariDockTitleBar* m_karaokeTitleBar{nullptr};
    TakariDockTitleBar* m_qcTitleBar{nullptr};
    TakariDockTitleBar* m_exportTitleBar{nullptr};
    TakariDockTitleBar* m_luaLibraryTitleBar{nullptr};
    TakariDockTitleBar* m_luaStudioTitleBar{nullptr};
    TakariDockTitleBar* m_historyTitleBar{nullptr};
    std::vector<DockEntry> m_dockEntries;
};

} // namespace aegicut::ui

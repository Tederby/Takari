#pragma once

#include "core/FrameTimeIndex.hpp"
#include "core/KaraokeEngine.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/EffectControlsPanel.hpp"
#include "ui/ProgramMonitorPanel.hpp"
#include "ui/RawAssEditorPanel.hpp"
#include "ui/SubtitleTableModel.hpp"
#include "ui/TimelinePanel.hpp"

#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMainWindow>
#include <QTableView>
#include <QTimer>
#include <QUndoStack>

#include <cstdint>

namespace aegicut::ui {

void initUiResources();
QString loadPremiereDarkStyleSheet();

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    bool openFile(const QString& filePath);
    bool saveFile(const QString& filePath);
    bool openMediaFile(const QString& filePath);
    void newDocument();

    // Unsaved changes & crash recovery lifecycle
    [[nodiscard]] bool hasUnsavedChanges() const noexcept;
    bool maybeSaveBeforeDiscard();
    bool performAutosave();
    void clearRecoveryFiles();
    [[nodiscard]] bool hasRecoveryFile() const;
    bool restoreRecoveryFile();
    void checkCrashRecovery();
    void setRecoveryDirectoryOverride(const QString& dirPath);

    void selectRow(int row);
    void insertLineAfterSelected();
    void deleteSelectedLine();

    // Signature Premiere Pro Live-Cut, Marker & Karaoke Tap-to-Syllable actions
    void liveSplitAtPlayhead();
    void liveTrimStartAtPlayhead();
    void liveTrimEndAtPlayhead();
    void addMarkerOrTapKaraoke();
    void splitSelectedAtMarkers();
    void setKaraokeTapMode(bool enabled);
    void startKaraokeAutoSyllabify();
    void undoKaraokeTap();
    void finalizeKaraokeTap();
    void jumpToAdjacentKeyframe(int direction);

    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept { return m_playheadMs; }

    [[nodiscard]] SubtitleTableModel* model() const noexcept { return m_model; }
    [[nodiscard]] QUndoStack* undoStack() const noexcept { return m_undoStack; }
    [[nodiscard]] ProgramMonitorPanel* programMonitor() const noexcept { return m_programMonitor; }
    [[nodiscard]] EffectControlsPanel* effectControls() const noexcept { return m_effectControls; }
    [[nodiscard]] RawAssEditorPanel* rawAssEditor() const noexcept { return m_rawAssEditor; }
    [[nodiscard]] TimelinePanel* timeline() const noexcept { return m_timeline; }
    [[nodiscard]] QTableView* subtitleGrid() const noexcept { return m_subtitleGrid; }
    [[nodiscard]] const QString& currentFilePath() const noexcept { return m_currentFilePath; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void setupDockWorkspace();
    void setupMenusAndToolbar();
    void resetPremiereLayout();
    void updateWindowTitle();
    void onActiveRowChanged(int row);
    void scheduleLiveAssSync();
    void syncLiveAssToPlayer();
    void handleRazorSplit(int row, int64_t ms);
    void applyShuttleKey(int direction); // -1 = J, 0 = K, +1 = L
    [[nodiscard]] bool isTextInputFocused() const;
    [[nodiscard]] int resolveTargetRowForPlayhead() const;
    [[nodiscard]] QString recoveryDirectoryPath() const;
    [[nodiscard]] QString recoveryAssPath() const;
    [[nodiscard]] QString recoveryMetaPath() const;

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    media::AudioWaveformExtractor* m_audioExtractor{nullptr};
    QTimer* m_assSyncTimer{nullptr};
    QTimer* m_autosaveTimer{nullptr};
    QString m_currentFilePath;
    QString m_currentMediaPath;
    QString m_recoveryDirOverride;
    bool m_recoveredUnsaved{false};

    int64_t m_playheadMs{0};
    int64_t m_loopInMs{-1};
    int64_t m_loopOutMs{-1};
    int m_shuttleStep{0};

    core::KaraokeTapSession m_karaokeSession;
    int m_karaokeTargetRow{-1};

    ProgramMonitorPanel* m_programMonitor{nullptr};
    EffectControlsPanel* m_effectControls{nullptr};
    RawAssEditorPanel* m_rawAssEditor{nullptr};
    TimelinePanel* m_timeline{nullptr};
    QTableView* m_subtitleGrid{nullptr};

    QDockWidget* m_effectDock{nullptr};
    QDockWidget* m_gridDock{nullptr};
    QDockWidget* m_rawEditorDock{nullptr};
    QDockWidget* m_timelineDock{nullptr};
};

} // namespace aegicut::ui

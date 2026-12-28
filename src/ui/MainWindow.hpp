#pragma once

#include "ui/EffectControlsPanel.hpp"
#include "ui/ProgramMonitorPanel.hpp"
#include "ui/RawAssEditorPanel.hpp"
#include "ui/SubtitleTableModel.hpp"
#include "ui/TimelinePanel.hpp"

#include <QDockWidget>
#include <QMainWindow>
#include <QTableView>
#include <QUndoStack>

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
    void newDocument();

    void selectRow(int row);
    void insertLineAfterSelected();
    void deleteSelectedLine();

    [[nodiscard]] SubtitleTableModel* model() const noexcept { return m_model; }
    [[nodiscard]] QUndoStack* undoStack() const noexcept { return m_undoStack; }
    [[nodiscard]] EffectControlsPanel* effectControls() const noexcept { return m_effectControls; }
    [[nodiscard]] RawAssEditorPanel* rawAssEditor() const noexcept { return m_rawAssEditor; }
    [[nodiscard]] QTableView* subtitleGrid() const noexcept { return m_subtitleGrid; }
    [[nodiscard]] const QString& currentFilePath() const noexcept { return m_currentFilePath; }

private:
    void setupDockWorkspace();
    void setupMenusAndToolbar();
    void resetPremiereLayout();
    void updateWindowTitle();
    void onActiveRowChanged(int row);

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    QString m_currentFilePath;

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

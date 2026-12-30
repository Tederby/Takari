#pragma once

#include "automation/LuaScriptEngine.hpp"
#include "automation/VisualLuaRecipe.hpp"
#include "ui/panels/RawAssEditorPanel.hpp"
#include "ui/panels/VisualLuaBuilderWidget.hpp"
#include "ui/widgets/LuaCodeEditor.hpp"

#include <QCheckBox>
#include <QEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QWidget>

namespace aegicut::ui {

// Right dockable panel in WorkspacePreset::Lua hosting BOTH authoring modes:
//   - Tab 1 ("Code Mode"): Native LuaCodeEditor + Snippets/API Reference + Diagnostics Console
//   - Tab 2 ("Visual Builder"): Power Structured Pipeline Builder -> .lua
// Coordinates Non-Destructive Live Preview, Before/After bypass, Apply, Save, and Revert.
class LuaStudioPanel : public QWidget {
    Q_OBJECT

public:
    explicit LuaStudioPanel(QWidget* parent = nullptr);

    void openScriptSource(
        const QString& scriptId,
        const QString& title,
        const QString& filePath,
        const QString& sourceCode,
        bool preferVisualIfEmbedded = true,
        bool emitSourceEdited = true
    );
    void openVisualRecipe(const automation::VisualLuaRecipe& recipe, bool emitSourceEdited = false);
    void createNewScript();
    void insertParamsBoilerplate();
    void markSaved();

    void setTargetSummary(const QString& summaryText, bool hasWarning = false);
    void displayExecutionResult(const automation::LuaExecutionResult& res, bool wasPreview);
    void setRunningState(bool running, const QString& statusText = {});

    [[nodiscard]] QString currentSourceCode() const;
    [[nodiscard]] const QString& activeScriptId() const noexcept { return m_scriptId; }
    [[nodiscard]] const QString& activeFilePath() const noexcept { return m_filePath; }
    [[nodiscard]] bool isLivePreviewEnabled() const noexcept;
    [[nodiscard]] bool isPreviewBypassed() const noexcept;
    [[nodiscard]] bool isDirty() const noexcept { return m_isDirty; }
    [[nodiscard]] bool isManualCodeOwned() const noexcept { return m_manualCodeOwned; }
    [[nodiscard]] int activeModeTab() const noexcept { return m_modeTabs ? m_modeTabs->currentIndex() : 0; }

    [[nodiscard]] LuaCodeEditor* codeEditor() const noexcept { return m_codeEditor; }
    [[nodiscard]] VisualLuaBuilderWidget* visualBuilder() const noexcept { return m_visualBuilder; }
    [[nodiscard]] QPlainTextEdit* consoleEdit() const noexcept { return m_consoleEdit; }
    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(280, 180); }
    [[nodiscard]] static int extractTracebackLine(const QString& text);

    void openFindBar(bool showReplace = false);
    void closeFindBar();

signals:
    void sourceEdited(const QString& sourceCode, const QString& scriptId);
    void livePreviewToggled(bool enabled);
    void bypassPreviewToggled(bool bypassed);
    void previewRequested();
    void applyRequested(bool allLines);
    void revertScriptFxRequested(const QString& scriptId);
    void saveScriptRequested(const QString& suggestedPath, const QString& sourceCode, bool forceSaveAs);
    void cancelRunRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void insertSnippetById(int id);
    void showApiReferenceMenu();
    void handleConsoleClick();
    void appendConsoleEntry(const QString& text);
    void setConsoleExpanded(bool expanded);
    void replaceEditorTextUndoable(const QString& text);
    [[nodiscard]] bool confirmOverwriteManualCode(const QString& incomingLua);
    void findInEditor(bool backward);
    void replaceCurrentInEditor();
    void replaceAllInEditor();
    void updateFindMatchCount();

    QString m_scriptId{"custom_script"};
    QString m_filePath;
    bool m_syncingCode{false};
    bool m_isDirty{false};
    bool m_manualCodeOwned{false};
    bool m_consoleExpanded{true};
    int m_lastErrorLine{-1};

    QLabel* m_titleLabel{nullptr};
    FixedBadgeLabel* m_statusBadge{nullptr};
    QLabel* m_targetLabel{nullptr};
    QLabel* m_metricsLabel{nullptr};
    QCheckBox* m_livePreviewCheck{nullptr};
    QPushButton* m_bypassBtn{nullptr};
    QPushButton* m_cancelBtn{nullptr};
    QPushButton* m_apiRefBtn{nullptr};
    QPushButton* m_consoleToggleBtn{nullptr};

    QWidget* m_findBar{nullptr};
    QWidget* m_replaceRowWidget{nullptr};
    QLineEdit* m_findEdit{nullptr};
    QLineEdit* m_replaceEdit{nullptr};
    QPushButton* m_findCaseBtn{nullptr};
    QPushButton* m_toggleReplaceBtn{nullptr};
    QLabel* m_findMatchLabel{nullptr};

    QTabWidget* m_modeTabs{nullptr};
    LuaCodeEditor* m_codeEditor{nullptr};
    VisualLuaBuilderWidget* m_visualBuilder{nullptr};
    QPlainTextEdit* m_consoleEdit{nullptr};
    QTimer* m_editDebounceTimer{nullptr};
};

} // namespace aegicut::ui

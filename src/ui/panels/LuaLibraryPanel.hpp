#pragma once

#include "automation/LuaScriptRegistry.hpp"
#include "automation/VisualLuaRecipe.hpp"
#include "ui/widgets/LuaParamsWidget.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSet>
#include <QSplitter>
#include <QTreeWidget>
#include <QWidget>

namespace aegicut::ui {

// Left dockable panel in WorkspacePreset::Lua:
//   - Top pane: Categorized Visual Pipelines, Built-in, Autoload, and User .lua scripts
//   - Bottom pane: Always-visible Reactive Parameters auto-generated from takari.params()
class LuaLibraryPanel : public QWidget {
    Q_OBJECT

public:
    explicit LuaLibraryPanel(QWidget* parent = nullptr);

    void refreshLibrary(const automation::LuaScriptRegistry& registry);
    void setActiveScriptParams(
        const std::vector<automation::LuaParamDef>& defs,
        const automation::LuaParamMap& preservedValues = {}
    );
    void setActiveScriptParams(
        const QString& scriptId,
        const std::vector<automation::LuaParamDef>& defs,
        const automation::LuaParamMap& preservedValues = {},
        bool allowPreservedOnScriptSwitch = false
    );
    void showParametersTab();

    [[nodiscard]] LuaParamsWidget* paramsWidget() const noexcept { return m_paramsWidget; }
    [[nodiscard]] QTreeWidget* libraryTree() const noexcept { return m_tree; }
    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(200, 160); }

signals:
    void scriptSelected(const QString& scriptId, const QString& filePath);
    void visualRecipeSelected(int recipeIndex);
    void newScriptRequested();
    void loadFileRequested();
    void rescanRequested();
    void managerRequested();
    void quickApplyRequested();
    void paramsChanged(const aegicut::automation::LuaParamMap& values);
    void insertParamsSnippetRequested();

private:
    void activateTreeItem(QTreeWidgetItem* item);
    void applyFilter(const QString& query);
    void toggleFavorite(const QString& key);
    void loadFavorites();
    void saveFavorites() const;

    QSplitter* m_splitter{nullptr};
    QLineEdit* m_searchEdit{nullptr};
    QComboBox* m_categoryCombo{nullptr};
    QTreeWidget* m_tree{nullptr};
    QLabel* m_descLabel{nullptr};
    LuaParamsWidget* m_paramsWidget{nullptr};
    QSet<QString> m_favorites;
    QTreeWidgetItem* m_lastActivatedItem{nullptr};
    bool m_rebuildingTree{false};
};

} // namespace aegicut::ui

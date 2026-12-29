#pragma once

#include "automation/LuaScriptRegistry.hpp"
#include "automation/VisualLuaRecipe.hpp"
#include "ui/widgets/LuaParamsWidget.hpp"

#include <QLineEdit>
#include <QTabWidget>
#include <QTreeWidget>
#include <QWidget>

namespace aegicut::ui {

// Left dockable panel in WorkspacePreset::Lua:
//   - Tab 1 ("Library"): Categorized Built-in, Visual Recipes, Autoload, and User .lua scripts
//   - Tab 2 ("Parameters"): Reactive NLE Effect Controls auto-generated from takari.params()
class LuaLibraryPanel : public QWidget {
    Q_OBJECT

public:
    explicit LuaLibraryPanel(QWidget* parent = nullptr);

    void refreshLibrary(const automation::LuaScriptRegistry& registry);
    void setActiveScriptParams(
        const std::vector<automation::LuaParamDef>& defs,
        const automation::LuaParamMap& preservedValues = {}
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
    void paramsChanged(const aegicut::automation::LuaParamMap& values);
    void insertParamsSnippetRequested();

private:
    void applyFilter(const QString& query);

    QTabWidget* m_tabs{nullptr};
    QLineEdit* m_searchEdit{nullptr};
    QTreeWidget* m_tree{nullptr};
    LuaParamsWidget* m_paramsWidget{nullptr};
};

} // namespace aegicut::ui

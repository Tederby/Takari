#pragma once

#include "automation/VisualLuaRecipe.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdint>
#include <optional>
#include <vector>

namespace aegicut::ui {

// Mode 2 ("UI-Based Mode"): Structured Visual Pipeline / Modifier Stack Builder
// matching raw Lua coding power (Parameters, Target Filter, Nested Iterators,
// Conditions, Variables, Multi-Layer Emitters, Dual Val|fx Expressions, \t Curves,
// \p1 Vector Shapes, and Inline Custom Lua Escape Hatch) — compiling 1:1 to clean .lua.
class VisualLuaBuilderWidget : public QWidget {
    Q_OBJECT

public:
    explicit VisualLuaBuilderWidget(QWidget* parent = nullptr);

    void setRecipe(const automation::VisualLuaRecipe& recipe, bool emitCompiled = true);
    void flushPendingEdits();
    [[nodiscard]] const automation::VisualLuaRecipe& recipe() const noexcept { return m_recipe; }
    [[nodiscard]] QString compiledLua() const;

    [[nodiscard]] QTreeWidget* pipelineTree() const noexcept { return m_tree; }
    [[nodiscard]] QPlainTextEdit* liveLuaPreview() const noexcept { return m_luaPreview; }
    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(240, 160); }

signals:
    void recipeCompiled(const QString& luaSource, const QString& scriptId);
    void ejectToCodeModeRequested(const QString& luaSource);

private:
    using BlockPath = std::vector<size_t>;

    void rebuildAll();
    void rebuildParamsSection();
    void rebuildPipelineTree();
    void populateTreeChildren(QTreeWidgetItem* parentItem, const std::vector<automation::PipelineBlock>& blocks, const BlockPath& prefix);
    void rebuildBlockInspector();
    void notifyRecipeChanged();

    automation::PipelineBlock* resolveBlock(const BlockPath& path);
    std::vector<automation::PipelineBlock>* resolveParentList(const BlockPath& path, size_t& outIndex);
    BlockPath pathForItem(QTreeWidgetItem* item) const;
    void selectBlockPath(const BlockPath& path);

    void addBlockDialog(bool asChild);
    void removeSelectedBlock();
    void duplicateSelectedBlock();
    void moveSelectedBlock(int delta);
    void addParamRow();
    void syncParamTokens();
    [[nodiscard]] std::optional<size_t> findParamIndexByToken(uint64_t token) const noexcept;

    automation::VisualLuaRecipe m_recipe;
    std::vector<uint64_t> m_paramTokens;
    uint64_t m_nextParamToken{1};
    BlockPath m_selectedPath;
    bool m_syncing{false};

    QPointer<QPlainTextEdit> m_activeCustomLuaEdit;
    BlockPath m_activeCustomLuaPath;
    bool m_customLuaPendingNotify{false};
    QTimer* m_customLuaDebounceTimer{nullptr};

    QComboBox* m_presetCombo{nullptr};
    QLineEdit* m_nameEdit{nullptr};
    QComboBox* m_scopeCombo{nullptr};
    QLineEdit* m_filterPatternEdit{nullptr};
    QComboBox* m_sourceModeCombo{nullptr};
    QCheckBox* m_skipCommentsCheck{nullptr};

    QWidget* m_paramsHost{nullptr};
    QVBoxLayout* m_paramsLayout{nullptr};

    QTreeWidget* m_tree{nullptr};
    QScrollArea* m_inspectorScroll{nullptr};
    QWidget* m_inspectorContent{nullptr};
    QVBoxLayout* m_inspectorLayout{nullptr};

    QCheckBox* m_showLuaToggle{nullptr};
    QPlainTextEdit* m_luaPreview{nullptr};
};

} // namespace aegicut::ui

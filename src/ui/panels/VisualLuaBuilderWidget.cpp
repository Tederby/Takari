#include "ui/panels/VisualLuaBuilderWidget.hpp"
#include "ui/widgets/LuaCodeEditor.hpp"

#include "ui/widgets/ExprFieldWidget.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QColor>
#include <QCursor>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStringList>
#include <QToolButton>

#include <algorithm>

namespace aegicut::ui {

namespace {

QString blockKindBadge(automation::PipelineBlockKind k) {
    switch (k) {
        case automation::PipelineBlockKind::ForEachLine:      return QStringLiteral("[LINE]");
        case automation::PipelineBlockKind::ForEachSyllable:  return QStringLiteral("[FOR SYL]");
        case automation::PipelineBlockKind::ForEachWord:      return QStringLiteral("[FOR WORD]");
        case automation::PipelineBlockKind::ForEachChar:      return QStringLiteral("[FOR CHAR]");
        case automation::PipelineBlockKind::ForEachFrameStep: return QStringLiteral("[FOR FRAME]");
        case automation::PipelineBlockKind::RepeatN:          return QStringLiteral("[REPEAT]");
        case automation::PipelineBlockKind::IfCondition:      return QStringLiteral("[IF]");
        case automation::PipelineBlockKind::SetVariable:      return QStringLiteral("[VAR]");
        case automation::PipelineBlockKind::StyleUpsert:      return QStringLiteral("[STYLE]");
        case automation::PipelineBlockKind::EmitLayer:        return QStringLiteral("[LAYER]");
        case automation::PipelineBlockKind::CustomLuaCode:    return QStringLiteral("[LUA]");
    }
    return QStringLiteral("[BLOCK]");
}

QColor blockKindColor(automation::PipelineBlockKind k) {
    switch (k) {
        case automation::PipelineBlockKind::ForEachLine:
        case automation::PipelineBlockKind::ForEachSyllable:
        case automation::PipelineBlockKind::ForEachWord:
        case automation::PipelineBlockKind::ForEachChar:
        case automation::PipelineBlockKind::ForEachFrameStep:
        case automation::PipelineBlockKind::RepeatN:
            return QColor(88, 166, 255); // Steel Blue (Iterators)
        case automation::PipelineBlockKind::IfCondition:
        case automation::PipelineBlockKind::SetVariable:
            return QColor(198, 120, 221); // Soft Purple (Control / State)
        case automation::PipelineBlockKind::StyleUpsert:
            return QColor(123, 214, 162); // Mint (Styles)
        case automation::PipelineBlockKind::EmitLayer:
            return QColor(255, 178, 36); // Takari Amber (Output Layers)
        case automation::PipelineBlockKind::CustomLuaCode:
            return QColor(229, 192, 123); // Gold (Raw Lua Escape Hatch)
    }
    return QColor(220, 224, 234);
}

QString blockSummarySuffix(const automation::PipelineBlock& b) {
    switch (b.kind) {
        case automation::PipelineBlockKind::EmitLayer:
            return QStringLiteral("  (L+%1 • %2 action%3)")
                .arg(QString::fromStdString(b.layerOffset.value.empty() ? "0" : b.layerOffset.value))
                .arg(b.actions.size())
                .arg(b.actions.size() == 1 ? QString() : QStringLiteral("s"));
        case automation::PipelineBlockKind::RepeatN:
            return QStringLiteral("  (×%1)").arg(QString::fromStdString(b.countExpr.value.empty() ? "4" : b.countExpr.value));
        case automation::PipelineBlockKind::ForEachFrameStep:
            return QStringLiteral("  (%1 ms)").arg(QString::fromStdString(b.stepMsExpr.value.empty() ? "42" : b.stepMsExpr.value));
        case automation::PipelineBlockKind::SetVariable:
            return QStringLiteral("  (%1 = ...)").arg(QString::fromStdString(b.varName));
        case automation::PipelineBlockKind::StyleUpsert:
            return QStringLiteral("  (%1)").arg(QString::fromStdString(b.styleName));
        default:
            return QString();
    }
}

bool blockCanHaveChildren(automation::PipelineBlockKind k) {
    return k == automation::PipelineBlockKind::ForEachLine ||
           k == automation::PipelineBlockKind::ForEachSyllable ||
           k == automation::PipelineBlockKind::ForEachWord ||
           k == automation::PipelineBlockKind::ForEachChar ||
           k == automation::PipelineBlockKind::ForEachFrameStep ||
           k == automation::PipelineBlockKind::RepeatN ||
           k == automation::PipelineBlockKind::IfCondition;
}

QString actionKindTitle(automation::LayerActionKind k) {
    switch (k) {
        case automation::LayerActionKind::Transform:     return QStringLiteral("Transform (\\pos / \\move / \\fsc / \\fr)");
        case automation::LayerActionKind::Appearance:    return QStringLiteral("Appearance (Color / Blur / Bord / Fade)");
        case automation::LayerActionKind::AnimateT:      return QStringLiteral("Animate \\t(...) Keyframe");
        case automation::LayerActionKind::ClipVector:    return QStringLiteral("Clip / Vector Shape (\\clip / \\p1)");
        case automation::LayerActionKind::TextTransform: return QStringLiteral("Text & Regex Transform");
        case automation::LayerActionKind::RawTag:        return QStringLiteral("Raw ASS Tag Expression");
    }
    return QStringLiteral("Action");
}

automation::PipelineBlock makeDefaultBlock(automation::PipelineBlockKind kind) {
    automation::PipelineBlock b;
    b.kind = kind;
    switch (kind) {
        case automation::PipelineBlockKind::ForEachSyllable:
            b.label = "For Each Syllable";
            break;
        case automation::PipelineBlockKind::ForEachWord:
            b.label = "For Each Word";
            break;
        case automation::PipelineBlockKind::ForEachChar:
            b.label = "For Each Character";
            break;
        case automation::PipelineBlockKind::ForEachFrameStep:
            b.label = "For Each Frame Step";
            b.stepMsExpr = automation::ExprField::literal("42");
            break;
        case automation::PipelineBlockKind::RepeatN:
            b.label = "Repeat N Times";
            b.varName = "j";
            b.countExpr = automation::ExprField::literal("4");
            break;
        case automation::PipelineBlockKind::IfCondition:
            b.label = "If Condition";
            b.conditionExpr = "true";
            break;
        case automation::PipelineBlockKind::SetVariable:
            b.label = "Set Local Variable";
            b.varName = "phase";
            b.valueExpr = automation::ExprField::expr("line_i * 0.5");
            break;
        case automation::PipelineBlockKind::StyleUpsert:
            b.label = "Upsert Script Style";
            b.styleName = "Takari_Visual";
            b.styleFontName = automation::ExprField::literal("Trebuchet MS");
            b.styleFontSize = automation::ExprField::literal("54");
            b.stylePrimaryColor = automation::ExprField::literal("#FFFFFF");
            b.styleOutlineColor = automation::ExprField::literal("#141822");
            b.styleOutline = automation::ExprField::literal("2.5");
            b.styleShadow = automation::ExprField::literal("1.2");
            break;
        case automation::PipelineBlockKind::EmitLayer: {
            b.label = "Emit Output Layer";
            b.layerOffset = automation::ExprField::literal("1");
            automation::LayerAction tf;
            tf.kind = automation::LayerActionKind::Transform;
            tf.title = "Transform";
            tf.alignment = automation::ExprField::literal("5");
            b.actions.push_back(tf);
            break;
        }
        case automation::PipelineBlockKind::CustomLuaCode:
            b.label = "Custom Inline Lua";
            b.customLuaCode = "-- Full access to subs, line, P, syl_*, char_*, frame_*, j\n";
            break;
        case automation::PipelineBlockKind::ForEachLine:
            b.label = "Line Scope";
            break;
    }
    return b;
}

} // namespace

VisualLuaBuilderWidget::VisualLuaBuilderWidget(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // 1. Starter Recipe Selector (auto-loads on pick) & Eject Bar
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(4);
    m_presetCombo = new QComboBox(this);
    const auto presets = automation::builtinVisualRecipes();
    for (const auto& r : presets) {
        m_presetCombo->addItem(QString::fromStdString(r.name));
    }
    m_presetCombo->addItem(QStringLiteral("+ Blank Visual Pipeline"));

    auto* ejectBtn = new QPushButton(QStringLiteral("Open in Code Mode"), this);
    ejectBtn->setProperty("compact", true);

    topRow->addWidget(new QLabel(QStringLiteral("Starter:"), this));
    topRow->addWidget(m_presetCombo, 1);
    topRow->addWidget(ejectBtn);
    root->addLayout(topRow);

    // 2. Collapsible Recipe Settings & Target Filter (clean 2-row form, collapsed by default for maximum workspace)
    auto* settingsSec = new CollapsibleSection(QStringLiteral("RECIPE SETTINGS & TARGET"), false, this);
    auto* settingsHost = new QWidget(settingsSec);
    auto* settingsLayout = new QVBoxLayout(settingsHost);
    settingsLayout->setContentsMargins(2, 2, 2, 2);
    settingsLayout->setSpacing(4);

    auto* metaRow1 = new QHBoxLayout();
    metaRow1->setSpacing(4);
    m_nameEdit = new QLineEdit(settingsHost);
    m_nameEdit->setPlaceholderText(QStringLiteral("Recipe Name"));
    m_sourceModeCombo = new QComboBox(settingsHost);
    m_sourceModeCombo->addItems({
        QStringLiteral("Non-Destructive FX"),
        QStringLiteral("Modify In-Place"),
        QStringLiteral("Keep & Append")
    });
    metaRow1->addWidget(new QLabel(QStringLiteral("Name:"), settingsHost));
    metaRow1->addWidget(m_nameEdit, 1);
    metaRow1->addWidget(m_sourceModeCombo);
    settingsLayout->addLayout(metaRow1);

    auto* metaRow2 = new QHBoxLayout();
    metaRow2->setSpacing(4);
    m_scopeCombo = new QComboBox(settingsHost);
    m_scopeCombo->addItems({
        QStringLiteral("Selected Lines"),
        QStringLiteral("All Lines"),
        QStringLiteral("By Style"),
        QStringLiteral("By Actor"),
        QStringLiteral("By Effect"),
        QStringLiteral("By Regex")
    });
    m_filterPatternEdit = new QLineEdit(settingsHost);
    m_filterPatternEdit->setPlaceholderText(QStringLiteral("Filter match..."));
    m_skipCommentsCheck = new QCheckBox(QStringLiteral("Skip Comments"), settingsHost);
    metaRow2->addWidget(new QLabel(QStringLiteral("Target:"), settingsHost));
    metaRow2->addWidget(m_scopeCombo, 1);
    metaRow2->addWidget(m_filterPatternEdit, 1);
    metaRow2->addWidget(m_skipCommentsCheck);
    settingsLayout->addLayout(metaRow2);

    settingsSec->setContentWidget(settingsHost);
    root->addWidget(settingsSec);

    // 3. Collapsible User Parameters Section (scrollable so expanding N params never stretches QMainWindow)
    auto* paramsSec = new CollapsibleSection(QStringLiteral("USER PARAMETERS (takari.params)"), false, this);
    auto* paramsScroll = new QScrollArea(paramsSec);
    paramsScroll->setWidgetResizable(true);
    paramsScroll->setFrameShape(QFrame::NoFrame);
    paramsScroll->setMinimumHeight(54);
    paramsScroll->setMaximumHeight(125);
    m_paramsHost = new QWidget(paramsScroll);
    m_paramsLayout = new QVBoxLayout(m_paramsHost);
    m_paramsLayout->setContentsMargins(2, 2, 2, 2);
    m_paramsLayout->setSpacing(4);
    paramsScroll->setWidget(m_paramsHost);
    paramsSec->setContentWidget(paramsScroll);
    root->addWidget(paramsSec);

    // 4. Main Pipeline Tree (left) + Active Block Inspector (right)
    auto* splitter = new QSplitter(Qt::Vertical, this);

    auto* treePanel = new QWidget(splitter);
    auto* treeLayout = new QVBoxLayout(treePanel);
    treeLayout->setContentsMargins(0, 0, 0, 0);
    treeLayout->setSpacing(4);

    auto* treeBtnRow = new QHBoxLayout();
    treeBtnRow->setSpacing(3);
    auto* pipeLbl = new QLabel(QStringLiteral("PIPELINE"), treePanel);
    pipeLbl->setProperty("sectionHeader", true);
    pipeLbl->setToolTip(QStringLiteral("Nestable execution pipeline blocks"));

    auto* addBlockBtn = new QToolButton(treePanel);
    addBlockBtn->setText(QStringLiteral("+ Block"));
    addBlockBtn->setProperty("compact", true);
    addBlockBtn->setProperty("splitMenu", true);
    addBlockBtn->setPopupMode(QToolButton::MenuButtonPopup);
    addBlockBtn->setToolTip(QStringLiteral("Add a sibling pipeline block (or open menu to add a nested child block)"));
    auto* addBlockMenu = new QMenu(addBlockBtn);
    addBlockMenu->addAction(QStringLiteral("Add Sibling Block..."), this, [this]() { addBlockDialog(false); });
    addBlockMenu->addAction(QStringLiteral("Add Child Block (Nested)..."), this, [this]() { addBlockDialog(true); });
    addBlockBtn->setMenu(addBlockMenu);

    auto makeCompactIconBtn = [&](const QString& sym, const QString& tip) {
        auto* b = new QPushButton(sym, treePanel);
        b->setProperty("compact", true);
        b->setFixedWidth(24);
        b->setToolTip(tip);
        return b;
    };
    auto* upBtn = makeCompactIconBtn(QStringLiteral("↑"), QStringLiteral("Move selected block up"));
    auto* dnBtn = makeCompactIconBtn(QStringLiteral("↓"), QStringLiteral("Move selected block down"));
    auto* dupBtn = makeCompactIconBtn(QStringLiteral("⧉"), QStringLiteral("Duplicate selected block"));
    auto* delBtn = makeCompactIconBtn(QStringLiteral("✕"), QStringLiteral("Delete selected block"));

    treeBtnRow->addWidget(pipeLbl);
    treeBtnRow->addStretch();
    treeBtnRow->addWidget(addBlockBtn);
    treeBtnRow->addWidget(upBtn);
    treeBtnRow->addWidget(dnBtn);
    treeBtnRow->addWidget(dupBtn);
    treeBtnRow->addWidget(delBtn);
    treeLayout->addLayout(treeBtnRow);

    m_tree = new QTreeWidget(treePanel);
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(16);
    m_tree->setMinimumHeight(64);
    treeLayout->addWidget(m_tree, 1);

    auto* inspPanel = new QWidget(splitter);
    auto* inspOuter = new QVBoxLayout(inspPanel);
    inspOuter->setContentsMargins(0, 0, 0, 0);
    inspOuter->setSpacing(4);

    auto* inspLbl = new QLabel(QStringLiteral("BLOCK INSPECTOR (VAL | FX EXPRESSIONS)"), inspPanel);
    inspLbl->setProperty("sectionHeader", true);
    inspOuter->addWidget(inspLbl);

    m_inspectorScroll = new QScrollArea(inspPanel);
    m_inspectorScroll->setWidgetResizable(true);
    m_inspectorScroll->setFrameShape(QFrame::NoFrame);
    m_inspectorScroll->setMinimumHeight(64);
    m_inspectorContent = new QWidget(m_inspectorScroll);
    m_inspectorLayout = new QVBoxLayout(m_inspectorContent);
    m_inspectorLayout->setContentsMargins(2, 2, 2, 2);
    m_inspectorLayout->setSpacing(6);
    m_inspectorScroll->setWidget(m_inspectorContent);
    inspOuter->addWidget(m_inspectorScroll, 1);

    splitter->addWidget(treePanel);
    splitter->addWidget(inspPanel);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    root->addWidget(splitter, 1);

    // 5. Optional Live Generated Lua Drawer
    auto* luaRow = new QHBoxLayout();
    m_showLuaToggle = new QCheckBox(QStringLiteral("Show Live Generated .lua"), this);
    luaRow->addWidget(m_showLuaToggle);
    luaRow->addStretch();
    root->addLayout(luaRow);

    m_luaPreview = new QPlainTextEdit(this);
    m_luaPreview->setReadOnly(true);
    QFont mono(QStringLiteral("JetBrains Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    m_luaPreview->setFont(mono);
    m_luaPreview->setMinimumHeight(48);
    m_luaPreview->setVisible(false);
    new LuaCodeHighlighter(m_luaPreview->document());
    root->addWidget(m_luaPreview);

    m_customLuaDebounceTimer = new QTimer(this);
    m_customLuaDebounceTimer->setSingleShot(true);
    m_customLuaDebounceTimer->setInterval(250);
    connect(m_customLuaDebounceTimer, &QTimer::timeout, this, &VisualLuaBuilderWidget::flushPendingEdits);

    // Signals — picking a starter loads it immediately (zero extra click)
    connect(m_presetCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        const auto all = automation::builtinVisualRecipes();
        if (idx >= 0 && static_cast<size_t>(idx) < all.size()) {
            setRecipe(all[static_cast<size_t>(idx)], true);
        } else {
            automation::VisualLuaRecipe blank;
            blank.id = "custom_visual_fx";
            blank.name = "Custom Visual FX";
            blank.blocks.push_back(makeDefaultBlock(automation::PipelineBlockKind::EmitLayer));
            setRecipe(blank, true);
        }
    });
    connect(ejectBtn, &QPushButton::clicked, this, [this]() {
        flushPendingEdits();
        emit ejectToCodeModeRequested(compiledLua());
    });
    connect(m_nameEdit, &QLineEdit::editingFinished, this, [this]() {
        if (m_syncing) return;
        m_recipe.name = m_nameEdit->text().trimmed().toStdString();
        notifyRecipeChanged();
    });
    connect(m_scopeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (m_syncing) return;
        m_recipe.target.scope = static_cast<automation::RecipeTargetScope>(std::clamp(idx, 0, 5));
        m_filterPatternEdit->setVisible(idx >= 2);
        notifyRecipeChanged();
    });
    connect(m_filterPatternEdit, &QLineEdit::editingFinished, this, [this]() {
        if (m_syncing) return;
        m_recipe.target.matchPattern = m_filterPatternEdit->text().toStdString();
        notifyRecipeChanged();
    });
    connect(m_sourceModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (m_syncing) return;
        m_recipe.target.sourceMode = static_cast<automation::RecipeSourceMode>(std::clamp(idx, 0, 2));
        notifyRecipeChanged();
    });
    connect(m_skipCommentsCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_syncing) return;
        m_recipe.target.skipComments = checked;
        notifyRecipeChanged();
    });

    connect(addBlockBtn, &QToolButton::clicked, this, [this]() { addBlockDialog(false); });
    connect(upBtn, &QPushButton::clicked, this, [this]() { moveSelectedBlock(-1); });
    connect(dnBtn, &QPushButton::clicked, this, [this]() { moveSelectedBlock(1); });
    connect(dupBtn, &QPushButton::clicked, this, &VisualLuaBuilderWidget::duplicateSelectedBlock);
    connect(delBtn, &QPushButton::clicked, this, &VisualLuaBuilderWidget::removeSelectedBlock);

    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (m_syncing) return;
        m_selectedPath = pathForItem(cur);
        rebuildBlockInspector();
    });
    connect(m_showLuaToggle, &QCheckBox::toggled, m_luaPreview, &QWidget::setVisible);

    if (!presets.empty()) {
        setRecipe(presets.front(), false);
    }
}

void VisualLuaBuilderWidget::setRecipe(const automation::VisualLuaRecipe& recipe, bool emitCompiled) {
    if (m_customLuaDebounceTimer) {
        m_customLuaDebounceTimer->stop();
    }
    m_activeCustomLuaEdit = nullptr;
    m_activeCustomLuaPath.clear();
    m_customLuaPendingNotify = false;

    m_recipe = recipe;
    m_paramTokens.clear();
    syncParamTokens();
    m_selectedPath = m_recipe.blocks.empty() ? BlockPath{} : BlockPath{0};
    rebuildAll();
    const QString lua = compiledLua();
    m_luaPreview->setPlainText(lua);
    if (emitCompiled) {
        emit recipeCompiled(lua, QString::fromStdString(m_recipe.id));
    }
}

void VisualLuaBuilderWidget::flushPendingEdits() {
    if (m_customLuaDebounceTimer && m_customLuaDebounceTimer->isActive()) {
        m_customLuaDebounceTimer->stop();
    }
    if (m_activeCustomLuaEdit) {
        if (auto* b = resolveBlock(m_activeCustomLuaPath)) {
            const std::string curText = m_activeCustomLuaEdit->toPlainText().toStdString();
            if (b->customLuaCode != curText) {
                b->customLuaCode = curText;
                m_customLuaPendingNotify = true;
            }
        }
    }
    if (m_customLuaPendingNotify) {
        m_customLuaPendingNotify = false;
        notifyRecipeChanged();
    }
}

QString VisualLuaBuilderWidget::compiledLua() const {
    return QString::fromStdString(automation::compileVisualRecipeToLua(m_recipe, true));
}

void VisualLuaBuilderWidget::notifyRecipeChanged() {
    const QString lua = compiledLua();
    m_luaPreview->setPlainText(lua);
    emit recipeCompiled(lua, QString::fromStdString(m_recipe.id));
}

void VisualLuaBuilderWidget::rebuildAll() {
    m_syncing = true;
    m_nameEdit->setText(QString::fromStdString(m_recipe.name));
    m_scopeCombo->setCurrentIndex(static_cast<int>(m_recipe.target.scope));
    m_filterPatternEdit->setText(QString::fromStdString(m_recipe.target.matchPattern));
    m_filterPatternEdit->setVisible(static_cast<int>(m_recipe.target.scope) >= 2);
    m_sourceModeCombo->setCurrentIndex(static_cast<int>(m_recipe.target.sourceMode));
    m_skipCommentsCheck->setChecked(m_recipe.target.skipComments);
    m_syncing = false;

    rebuildParamsSection();
    rebuildPipelineTree();
    rebuildBlockInspector();
}

void VisualLuaBuilderWidget::syncParamTokens() {
    if (m_paramTokens.size() > m_recipe.params.size()) {
        m_paramTokens.resize(m_recipe.params.size());
    }
    while (m_paramTokens.size() < m_recipe.params.size()) {
        m_paramTokens.push_back(m_nextParamToken++);
    }
}

std::optional<size_t> VisualLuaBuilderWidget::findParamIndexByToken(uint64_t token) const noexcept {
    const size_t n = std::min(m_paramTokens.size(), m_recipe.params.size());
    for (size_t idx = 0; idx < n; ++idx) {
        if (m_paramTokens[idx] == token) {
            return idx;
        }
    }
    return std::nullopt;
}

void VisualLuaBuilderWidget::rebuildParamsSection() {
    syncParamTokens();
    while (QLayoutItem* item = m_paramsLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->blockSignals(true);
            for (QWidget* child : w->findChildren<QWidget*>()) {
                child->blockSignals(true);
            }
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    for (size_t i = 0; i < m_recipe.params.size(); ++i) {
        auto* rowWidget = new QWidget(m_paramsHost);
        auto* row = new QHBoxLayout(rowWidget);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(4);

        const auto& p = m_recipe.params[i];
        const uint64_t token = m_paramTokens[i];
        auto* idEdit = new QLineEdit(QString::fromStdString(p.id), rowWidget);
        idEdit->setMaximumWidth(86);
        idEdit->setToolTip(QStringLiteral("Lua variable name: P.<id>"));

        auto* lblEdit = new QLineEdit(QString::fromStdString(p.label), rowWidget);
        lblEdit->setPlaceholderText(QStringLiteral("Label"));

        auto* typeCombo = new QComboBox(rowWidget);
        typeCombo->addItems({
            QStringLiteral("Float"), QStringLiteral("Int"), QStringLiteral("Bool"),
            QStringLiteral("String"), QStringLiteral("Color"), QStringLiteral("Font"),
            QStringLiteral("Enum"), QStringLiteral("Easing"), QStringLiteral("Pos")
        });
        const int tIdx = std::clamp(static_cast<int>(p.type), 0, 8);
        typeCombo->setCurrentIndex(tIdx);

        auto* defEdit = new QLineEdit(rowWidget);
        defEdit->setMaximumWidth(80);
        if (p.type == automation::LuaParamType::Float) defEdit->setText(QString::number(p.defaultValue.floatVal));
        else if (p.type == automation::LuaParamType::Int) defEdit->setText(QString::number(p.defaultValue.intVal));
        else if (p.type == automation::LuaParamType::Bool) defEdit->setText(p.defaultValue.boolVal ? QStringLiteral("true") : QStringLiteral("false"));
        else defEdit->setText(QString::fromStdString(p.defaultValue.stringVal));

        auto* rmBtn = new QPushButton(QStringLiteral("x"), rowWidget);
        rmBtn->setProperty("compact", true);
        rmBtn->setFixedWidth(22);

        connect(idEdit, &QLineEdit::editingFinished, this, [this, token, idEdit]() {
            const auto idxOpt = findParamIndexByToken(token);
            if (!idxOpt) return;
            m_recipe.params[*idxOpt].id = idEdit->text().trimmed().toStdString();
            notifyRecipeChanged();
        });
        connect(lblEdit, &QLineEdit::editingFinished, this, [this, token, lblEdit]() {
            const auto idxOpt = findParamIndexByToken(token);
            if (!idxOpt) return;
            m_recipe.params[*idxOpt].label = lblEdit->text().toStdString();
            notifyRecipeChanged();
        });
        connect(typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, token](int idx) {
            const auto idxOpt = findParamIndexByToken(token);
            if (!idxOpt) return;
            m_recipe.params[*idxOpt].type = static_cast<automation::LuaParamType>(std::clamp(idx, 0, 8));
            m_recipe.params[*idxOpt].defaultValue.type = m_recipe.params[*idxOpt].type;
            notifyRecipeChanged();
        });
        connect(defEdit, &QLineEdit::editingFinished, this, [this, token, defEdit]() {
            const auto idxOpt = findParamIndexByToken(token);
            if (!idxOpt) return;
            auto& param = m_recipe.params[*idxOpt];
            auto& dv = param.defaultValue;
            const QString txt = defEdit->text().trimmed();
            if (param.type == automation::LuaParamType::Float) dv.floatVal = txt.toDouble();
            else if (param.type == automation::LuaParamType::Int) dv.intVal = txt.toLongLong();
            else if (param.type == automation::LuaParamType::Bool) dv.boolVal = (txt.toLower() == QLatin1String("true") || txt == QLatin1String("1"));
            else dv.stringVal = txt.toStdString();
            notifyRecipeChanged();
        });
        connect(rmBtn, &QPushButton::clicked, this, [this, token]() {
            const auto idxOpt = findParamIndexByToken(token);
            if (!idxOpt) return;
            const auto offset = static_cast<std::ptrdiff_t>(*idxOpt);
            m_recipe.params.erase(m_recipe.params.begin() + offset);
            if (*idxOpt < m_paramTokens.size()) {
                m_paramTokens.erase(m_paramTokens.begin() + offset);
            }
            rebuildParamsSection();
            notifyRecipeChanged();
        });

        row->addWidget(idEdit);
        row->addWidget(lblEdit, 1);
        row->addWidget(typeCombo);
        row->addWidget(defEdit);
        row->addWidget(rmBtn);
        m_paramsLayout->addWidget(rowWidget);
    }

    auto* addBtn = new QPushButton(QStringLiteral("+ Add Parameter (P.<id>)"), m_paramsHost);
    addBtn->setProperty("compact", true);
    connect(addBtn, &QPushButton::clicked, this, &VisualLuaBuilderWidget::addParamRow);
    m_paramsLayout->addWidget(addBtn);
}

void VisualLuaBuilderWidget::addParamRow() {
    automation::LuaParamDef p;
    p.id = "param_" + std::to_string(m_recipe.params.size() + 1);
    p.label = "Param " + std::to_string(m_recipe.params.size() + 1);
    p.type = automation::LuaParamType::Float;
    p.minVal = 0.0;
    p.maxVal = 200.0;
    p.step = 1.0;
    p.defaultValue.type = automation::LuaParamType::Float;
    p.defaultValue.floatVal = 10.0;
    m_recipe.params.push_back(std::move(p));
    m_paramTokens.push_back(m_nextParamToken++);
    rebuildParamsSection();
    notifyRecipeChanged();
}

void VisualLuaBuilderWidget::populateTreeChildren(
    QTreeWidgetItem* parentItem,
    const std::vector<automation::PipelineBlock>& blocks,
    const BlockPath& prefix
) {
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto& b = blocks[i];
        BlockPath curPath = prefix;
        curPath.push_back(i);

        QString text = QStringLiteral("%1 %2%3")
            .arg(blockKindBadge(b.kind),
                 QString::fromStdString(b.label.empty() ? "Block" : b.label),
                 blockSummarySuffix(b));
        if (!b.enabled) {
            text.prepend(QStringLiteral("(off) "));
        }
        auto* item = parentItem ? new QTreeWidgetItem(parentItem, {text})
                                : new QTreeWidgetItem(m_tree, {text});
        item->setForeground(0, b.enabled ? blockKindColor(b.kind) : QColor(115, 120, 134));

        QStringList pathParts;
        for (const size_t idx : curPath) pathParts << QString::number(idx);
        item->setData(0, Qt::UserRole, pathParts.join(QLatin1Char('/')));
        populateTreeChildren(item, b.children, curPath);
        item->setExpanded(true);
    }
}

void VisualLuaBuilderWidget::rebuildPipelineTree() {
    m_syncing = true;
    m_tree->clear();
    populateTreeChildren(nullptr, m_recipe.blocks, {});
    selectBlockPath(m_selectedPath);
    m_syncing = false;
}

VisualLuaBuilderWidget::BlockPath VisualLuaBuilderWidget::pathForItem(QTreeWidgetItem* item) const {
    BlockPath out;
    if (!item) return out;
    const QString encoded = item->data(0, Qt::UserRole).toString();
    if (encoded.isEmpty()) return out;
    for (const QString& part : encoded.split(QLatin1Char('/'))) {
        bool ok = false;
        const qulonglong v = part.toULongLong(&ok);
        if (ok) out.push_back(static_cast<size_t>(v));
    }
    return out;
}

void VisualLuaBuilderWidget::selectBlockPath(const BlockPath& path) {
    if (path.empty()) return;
    QStringList parts;
    for (const size_t idx : path) parts << QString::number(idx);
    const QString target = parts.join(QLatin1Char('/'));

    QTreeWidgetItemIterator it(m_tree);
    while (*it) {
        if ((*it)->data(0, Qt::UserRole).toString() == target) {
            m_tree->setCurrentItem(*it);
            return;
        }
        ++it;
    }
}

automation::PipelineBlock* VisualLuaBuilderWidget::resolveBlock(const BlockPath& path) {
    if (path.empty()) return nullptr;
    std::vector<automation::PipelineBlock>* list = &m_recipe.blocks;
    automation::PipelineBlock* cur = nullptr;
    for (const size_t idx : path) {
        if (!list || idx >= list->size()) return nullptr;
        cur = &(*list)[idx];
        list = &cur->children;
    }
    return cur;
}

std::vector<automation::PipelineBlock>* VisualLuaBuilderWidget::resolveParentList(
    const BlockPath& path,
    size_t& outIndex
) {
    if (path.empty()) return nullptr;
    std::vector<automation::PipelineBlock>* list = &m_recipe.blocks;
    for (size_t depth = 0; depth + 1 < path.size(); ++depth) {
        const size_t idx = path[depth];
        if (!list || idx >= list->size()) return nullptr;
        list = &(*list)[idx].children;
    }
    outIndex = path.back();
    return (list && outIndex < list->size()) ? list : nullptr;
}

void VisualLuaBuilderWidget::addBlockDialog(bool asChild) {
    flushPendingEdits();
    QMenu menu(this);
    const std::vector<std::pair<QString, automation::PipelineBlockKind>> entries = {
        {QStringLiteral("Iterator: For Each Syllable (Karaskel)"), automation::PipelineBlockKind::ForEachSyllable},
        {QStringLiteral("Iterator: For Each Character (UTF-8)"), automation::PipelineBlockKind::ForEachChar},
        {QStringLiteral("Iterator: For Each Word"), automation::PipelineBlockKind::ForEachWord},
        {QStringLiteral("Iterator: For Each Frame Step (dt ms)"), automation::PipelineBlockKind::ForEachFrameStep},
        {QStringLiteral("Iterator: Repeat N Times (Particles / Echo)"), automation::PipelineBlockKind::RepeatN},
        {QStringLiteral("Control Flow: If Condition"), automation::PipelineBlockKind::IfCondition},
        {QStringLiteral("State: Set Local Variable"), automation::PipelineBlockKind::SetVariable},
        {QStringLiteral("Style: Upsert [V4+ Styles]"), automation::PipelineBlockKind::StyleUpsert},
        {QStringLiteral("Output: Emit ASS Layer"), automation::PipelineBlockKind::EmitLayer},
        {QStringLiteral("Code Escape Hatch: Inline Custom Lua"), automation::PipelineBlockKind::CustomLuaCode}
    };

    for (const auto& [label, kind] : entries) {
        menu.addAction(label, this, [this, kind = kind, asChild]() {
            auto blk = makeDefaultBlock(kind);
            if (asChild) {
                if (auto* sel = resolveBlock(m_selectedPath); sel && blockCanHaveChildren(sel->kind)) {
                    sel->children.push_back(std::move(blk));
                    m_selectedPath.push_back(sel->children.size() - 1);
                    rebuildPipelineTree();
                    rebuildBlockInspector();
                    notifyRecipeChanged();
                    return;
                }
            }
            size_t idx = 0;
            if (auto* parentList = resolveParentList(m_selectedPath, idx)) {
                parentList->insert(parentList->begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(blk));
                m_selectedPath.back() = idx + 1;
            } else {
                m_recipe.blocks.push_back(std::move(blk));
                m_selectedPath = {m_recipe.blocks.size() - 1};
            }
            rebuildPipelineTree();
            rebuildBlockInspector();
            notifyRecipeChanged();
        });
    }
    menu.exec(QCursor::pos());
}

void VisualLuaBuilderWidget::removeSelectedBlock() {
    flushPendingEdits();
    size_t idx = 0;
    auto* list = resolveParentList(m_selectedPath, idx);
    if (!list) return;
    list->erase(list->begin() + static_cast<std::ptrdiff_t>(idx));
    if (list->empty()) {
        m_selectedPath.pop_back();
    } else {
        m_selectedPath.back() = std::min(idx, list->size() - 1);
    }
    rebuildPipelineTree();
    rebuildBlockInspector();
    notifyRecipeChanged();
}

void VisualLuaBuilderWidget::duplicateSelectedBlock() {
    flushPendingEdits();
    size_t idx = 0;
    auto* list = resolveParentList(m_selectedPath, idx);
    if (!list) return;
    auto copy = (*list)[idx];
    copy.label += " (Copy)";
    list->insert(list->begin() + static_cast<std::ptrdiff_t>(idx + 1), std::move(copy));
    m_selectedPath.back() = idx + 1;
    rebuildPipelineTree();
    rebuildBlockInspector();
    notifyRecipeChanged();
}

void VisualLuaBuilderWidget::moveSelectedBlock(int delta) {
    flushPendingEdits();
    size_t idx = 0;
    auto* list = resolveParentList(m_selectedPath, idx);
    if (!list || list->size() < 2) return;
    const int next = static_cast<int>(idx) + delta;
    if (next < 0 || static_cast<size_t>(next) >= list->size()) return;
    std::swap((*list)[idx], (*list)[static_cast<size_t>(next)]);
    m_selectedPath.back() = static_cast<size_t>(next);
    rebuildPipelineTree();
    rebuildBlockInspector();
    notifyRecipeChanged();
}

void VisualLuaBuilderWidget::rebuildBlockInspector() {
    flushPendingEdits();
    m_activeCustomLuaEdit = nullptr;
    m_activeCustomLuaPath.clear();

    while (QLayoutItem* item = m_inspectorLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->blockSignals(true);
            for (QWidget* child : w->findChildren<QWidget*>()) {
                child->blockSignals(true);
            }
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    auto* blk = resolveBlock(m_selectedPath);
    if (!blk) {
        auto* hint = new QLabel(QStringLiteral("Select a pipeline block above or click \"+ Block\" to begin."), m_inspectorContent);
        hint->setObjectName(QStringLiteral("subtleLabel"));
        m_inspectorLayout->addWidget(hint);
        m_inspectorLayout->addStretch();
        return;
    }

    const BlockPath path = m_selectedPath;

    // Header: Enabled + Label
    auto* hdrRowWidget = new QWidget(m_inspectorContent);
    auto* hdrRow = new QHBoxLayout(hdrRowWidget);
    hdrRow->setContentsMargins(0, 0, 0, 0);
    auto* enCheck = new QCheckBox(blockKindBadge(blk->kind), hdrRowWidget);
    enCheck->setChecked(blk->enabled);
    auto* lblEdit = new QLineEdit(QString::fromStdString(blk->label), hdrRowWidget);
    connect(enCheck, &QCheckBox::toggled, this, [this, path](bool c) {
        if (auto* b = resolveBlock(path)) {
            b->enabled = c;
            rebuildPipelineTree();
            notifyRecipeChanged();
        }
    });
    connect(lblEdit, &QLineEdit::editingFinished, this, [this, path, lblEdit]() {
        if (auto* b = resolveBlock(path)) {
            b->label = lblEdit->text().toStdString();
            rebuildPipelineTree();
            notifyRecipeChanged();
        }
    });
    hdrRow->addWidget(enCheck);
    hdrRow->addWidget(lblEdit, 1);
    m_inspectorLayout->addWidget(hdrRowWidget);

    switch (blk->kind) {
        case automation::PipelineBlockKind::ForEachSyllable:
        case automation::PipelineBlockKind::ForEachWord:
        case automation::PipelineBlockKind::ForEachChar:
        case automation::PipelineBlockKind::ForEachLine: {
            auto* info = new QLabel(
                QStringLiteral("Iterates child blocks with precision Karaskel/text_extents variables "
                               "(syl_x/y/start/end/dur/i, char_x/y/i/ch, word_x/y/i/word)."),
                m_inspectorContent
            );
            info->setObjectName(QStringLiteral("subtleLabel"));
            info->setWordWrap(true);
            m_inspectorLayout->addWidget(info);
            break;
        }
        case automation::PipelineBlockKind::ForEachFrameStep: {
            auto* stepW = new ExprFieldWidget(
                QStringLiteral("Step dt (ms)"), ExprFieldWidget::ValueKind::Number, blk->stepMsExpr, false, m_inspectorContent
            );
            connect(stepW, &ExprFieldWidget::fieldChanged, this, [this, path](const automation::ExprField& f) {
                if (auto* b = resolveBlock(path)) { b->stepMsExpr = f; notifyRecipeChanged(); }
            });
            m_inspectorLayout->addWidget(stepW);
            break;
        }
        case automation::PipelineBlockKind::RepeatN: {
            auto* varRowW = new QWidget(m_inspectorContent);
            auto* vr = new QHBoxLayout(varRowW);
            vr->setContentsMargins(0, 0, 0, 0);
            vr->addWidget(new QLabel(QStringLiteral("Counter Var:"), varRowW));
            auto* varEdit = new QLineEdit(QString::fromStdString(blk->varName), varRowW);
            connect(varEdit, &QLineEdit::editingFinished, this, [this, path, varEdit]() {
                if (auto* b = resolveBlock(path)) { b->varName = varEdit->text().trimmed().toStdString(); notifyRecipeChanged(); }
            });
            vr->addWidget(varEdit, 1);
            m_inspectorLayout->addWidget(varRowW);

            auto* cntW = new ExprFieldWidget(
                QStringLiteral("Repeat Count"), ExprFieldWidget::ValueKind::Number, blk->countExpr, false, m_inspectorContent
            );
            connect(cntW, &ExprFieldWidget::fieldChanged, this, [this, path](const automation::ExprField& f) {
                if (auto* b = resolveBlock(path)) { b->countExpr = f; notifyRecipeChanged(); }
            });
            m_inspectorLayout->addWidget(cntW);
            break;
        }
        case automation::PipelineBlockKind::IfCondition: {
            auto* condEdit = new QLineEdit(QString::fromStdString(blk->conditionExpr), m_inspectorContent);
            condEdit->setPlaceholderText(QStringLiteral("Lua boolean expr (e.g. syl_i % 2 == 0)"));
            connect(condEdit, &QLineEdit::editingFinished, this, [this, path, condEdit]() {
                if (auto* b = resolveBlock(path)) { b->conditionExpr = condEdit->text().toStdString(); notifyRecipeChanged(); }
            });
            m_inspectorLayout->addWidget(new QLabel(QStringLiteral("Condition (Lua):"), m_inspectorContent));
            m_inspectorLayout->addWidget(condEdit);
            break;
        }
        case automation::PipelineBlockKind::SetVariable: {
            auto* varEdit = new QLineEdit(QString::fromStdString(blk->varName), m_inspectorContent);
            connect(varEdit, &QLineEdit::editingFinished, this, [this, path, varEdit]() {
                if (auto* b = resolveBlock(path)) { b->varName = varEdit->text().trimmed().toStdString(); notifyRecipeChanged(); }
            });
            m_inspectorLayout->addWidget(new QLabel(QStringLiteral("Local Variable Name:"), m_inspectorContent));
            m_inspectorLayout->addWidget(varEdit);

            auto* valW = new ExprFieldWidget(
                QStringLiteral("Value"), ExprFieldWidget::ValueKind::Number, blk->valueExpr, false, m_inspectorContent
            );
            connect(valW, &ExprFieldWidget::fieldChanged, this, [this, path](const automation::ExprField& f) {
                if (auto* b = resolveBlock(path)) { b->valueExpr = f; notifyRecipeChanged(); }
            });
            m_inspectorLayout->addWidget(valW);
            break;
        }
        case automation::PipelineBlockKind::StyleUpsert: {
            auto* snEdit = new QLineEdit(QString::fromStdString(blk->styleName), m_inspectorContent);
            connect(snEdit, &QLineEdit::editingFinished, this, [this, path, snEdit]() {
                if (auto* b = resolveBlock(path)) { b->styleName = snEdit->text().trimmed().toStdString(); notifyRecipeChanged(); }
            });
            m_inspectorLayout->addWidget(new QLabel(QStringLiteral("Style Name:"), m_inspectorContent));
            m_inspectorLayout->addWidget(snEdit);

            auto addEF = [&](const QString& lbl, ExprFieldWidget::ValueKind k, automation::ExprField automation::PipelineBlock::* mem) {
                auto* w = new ExprFieldWidget(lbl, k, blk->*mem, false, m_inspectorContent);
                connect(w, &ExprFieldWidget::fieldChanged, this, [this, path, mem](const automation::ExprField& f) {
                    if (auto* b = resolveBlock(path)) { b->*mem = f; notifyRecipeChanged(); }
                });
                m_inspectorLayout->addWidget(w);
            };
            addEF(QStringLiteral("Font Name"), ExprFieldWidget::ValueKind::String, &automation::PipelineBlock::styleFontName);
            addEF(QStringLiteral("Font Size"), ExprFieldWidget::ValueKind::Number, &automation::PipelineBlock::styleFontSize);
            addEF(QStringLiteral("Primary"), ExprFieldWidget::ValueKind::Color, &automation::PipelineBlock::stylePrimaryColor);
            addEF(QStringLiteral("Outline Col"), ExprFieldWidget::ValueKind::Color, &automation::PipelineBlock::styleOutlineColor);
            addEF(QStringLiteral("Outline px"), ExprFieldWidget::ValueKind::Number, &automation::PipelineBlock::styleOutline);
            addEF(QStringLiteral("Shadow px"), ExprFieldWidget::ValueKind::Number, &automation::PipelineBlock::styleShadow);
            break;
        }
        case automation::PipelineBlockKind::CustomLuaCode: {
            auto* codeEdit = new QPlainTextEdit(QString::fromStdString(blk->customLuaCode), m_inspectorContent);
            QFont mono(QStringLiteral("JetBrains Mono"));
            mono.setStyleHint(QFont::Monospace);
            mono.setPointSize(9);
            codeEdit->setFont(mono);
            codeEdit->setMinimumHeight(110);
            new LuaCodeHighlighter(codeEdit->document());
            m_activeCustomLuaEdit = codeEdit;
            m_activeCustomLuaPath = path;

            connect(codeEdit, &QPlainTextEdit::textChanged, this, [this, path, codeEdit]() {
                if (m_syncing) return;
                if (auto* b = resolveBlock(path)) {
                    const std::string nextCode = codeEdit->toPlainText().toStdString();
                    if (b->customLuaCode != nextCode) {
                        b->customLuaCode = nextCode;
                        m_customLuaPendingNotify = true;
                        if (m_customLuaDebounceTimer) {
                            m_customLuaDebounceTimer->start();
                        }
                    }
                }
            });

            auto* applyCodeBtn = new QPushButton(QStringLiteral("Apply Custom Lua Block"), m_inspectorContent);
            applyCodeBtn->setProperty("compact", true);
            connect(applyCodeBtn, &QPushButton::clicked, this, [this, path, codeEdit]() {
                if (m_customLuaDebounceTimer && m_customLuaDebounceTimer->isActive()) {
                    m_customLuaDebounceTimer->stop();
                }
                if (auto* b = resolveBlock(path)) {
                    b->customLuaCode = codeEdit->toPlainText().toStdString();
                    m_customLuaPendingNotify = false;
                    notifyRecipeChanged();
                }
            });
            m_inspectorLayout->addWidget(codeEdit);
            m_inspectorLayout->addWidget(applyCodeBtn);
            break;
        }
        case automation::PipelineBlockKind::EmitLayer: {
            auto addLayerEF = [&](const QString& lbl, ExprFieldWidget::ValueKind k, automation::ExprField automation::PipelineBlock::* mem, bool checkable) {
                auto* w = new ExprFieldWidget(lbl, k, blk->*mem, checkable, m_inspectorContent);
                connect(w, &ExprFieldWidget::fieldChanged, this, [this, path, mem](const automation::ExprField& f) {
                    if (auto* b = resolveBlock(path)) { b->*mem = f; notifyRecipeChanged(); }
                });
                m_inspectorLayout->addWidget(w);
            };
            addLayerEF(QStringLiteral("Layer Offset"), ExprFieldWidget::ValueKind::Number, &automation::PipelineBlock::layerOffset, false);
            addLayerEF(QStringLiteral("Start (ms)"), ExprFieldWidget::ValueKind::Number, &automation::PipelineBlock::startTimeExpr, true);
            addLayerEF(QStringLiteral("End (ms)"), ExprFieldWidget::ValueKind::Number, &automation::PipelineBlock::endTimeExpr, true);
            addLayerEF(QStringLiteral("Override Text"), ExprFieldWidget::ValueKind::String, &automation::PipelineBlock::textExpr, true);

            // Render each LayerAction card
            for (size_t ai = 0; ai < blk->actions.size(); ++ai) {
                const auto& act = blk->actions[ai];
                const QString cardTitle = QStringLiteral("%1: %2")
                    .arg(ai + 1)
                    .arg(act.title.empty() ? actionKindTitle(act.kind) : QString::fromStdString(act.title));
                auto* card = new CollapsibleSection(cardTitle, true, m_inspectorContent);
                auto* body = new QWidget(card);
                auto* bl = new QVBoxLayout(body);
                bl->setContentsMargins(4, 2, 4, 4);
                bl->setSpacing(4);

                auto addActEF = [&](const QString& lbl, ExprFieldWidget::ValueKind k, automation::ExprField automation::LayerAction::* mem) {
                    auto* w = new ExprFieldWidget(lbl, k, act.*mem, true, body);
                    connect(w, &ExprFieldWidget::fieldChanged, this, [this, path, ai, mem](const automation::ExprField& f) {
                        if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                            b->actions[ai].*mem = f;
                            notifyRecipeChanged();
                        }
                    });
                    bl->addWidget(w);
                };

                if (act.kind == automation::LayerActionKind::Transform) {
                    addActEF(QStringLiteral("Align \\an"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::alignment);
                    addActEF(QStringLiteral("Pos X"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::posX);
                    addActEF(QStringLiteral("Pos Y"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::posY);
                    auto* moveCb = new QCheckBox(QStringLiteral("Animate with \\move(x1,y1,x2,y2)"), body);
                    moveCb->setChecked(act.useMove);
                    connect(moveCb, &QCheckBox::toggled, this, [this, path, ai](bool c) {
                        if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                            b->actions[ai].useMove = c;
                            rebuildBlockInspector();
                            notifyRecipeChanged();
                        }
                    });
                    bl->addWidget(moveCb);
                    if (act.useMove) {
                        addActEF(QStringLiteral("Move X2"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::moveX2);
                        addActEF(QStringLiteral("Move Y2"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::moveY2);
                        addActEF(QStringLiteral("Move t1"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::moveT1);
                        addActEF(QStringLiteral("Move t2"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::moveT2);
                    }
                    addActEF(QStringLiteral("Scale X"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::scaleX);
                    addActEF(QStringLiteral("Scale Y"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::scaleY);
                    addActEF(QStringLiteral("Rot Z"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::rotZ);
                } else if (act.kind == automation::LayerActionKind::Appearance) {
                    addActEF(QStringLiteral("Primary \\1c"), ExprFieldWidget::ValueKind::Color, &automation::LayerAction::primaryColor);
                    addActEF(QStringLiteral("Outline \\3c"), ExprFieldWidget::ValueKind::Color, &automation::LayerAction::outlineColor);
                    addActEF(QStringLiteral("Alpha (0..255)"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::alpha);
                    addActEF(QStringLiteral("Border"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::border);
                    addActEF(QStringLiteral("Shadow"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::shadow);
                    addActEF(QStringLiteral("Blur"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::blur);
                    addActEF(QStringLiteral("Fade In"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::fadeIn);
                    addActEF(QStringLiteral("Fade Out"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::fadeOut);
                } else if (act.kind == automation::LayerActionKind::AnimateT) {
                    addActEF(QStringLiteral("Start t1"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::t1);
                    addActEF(QStringLiteral("End t2"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::t2);
                    addActEF(QStringLiteral("Accel"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::accel);
                    addActEF(QStringLiteral("Target \\1c"), ExprFieldWidget::ValueKind::Color, &automation::LayerAction::primaryColor);
                    addActEF(QStringLiteral("Target ScaleX"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::scaleX);
                    addActEF(QStringLiteral("Target ScaleY"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::scaleY);
                    addActEF(QStringLiteral("Target Blur"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::blur);
                    addActEF(QStringLiteral("Extra Tags"), ExprFieldWidget::ValueKind::String, &automation::LayerAction::animTagsExpr);
                } else if (act.kind == automation::LayerActionKind::ClipVector) {
                    auto* vecCb = new QCheckBox(QStringLiteral("Emit \\p1 Vector Shape (Particle)"), body);
                    vecCb->setChecked(act.isVectorShape);
                    connect(vecCb, &QCheckBox::toggled, this, [this, path, ai](bool c) {
                        if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                            b->actions[ai].isVectorShape = c;
                            rebuildBlockInspector();
                            notifyRecipeChanged();
                        }
                    });
                    bl->addWidget(vecCb);
                    if (act.isVectorShape) {
                        auto* shapeCombo = new QComboBox(body);
                        shapeCombo->addItems({
                            QStringLiteral("sparkle"), QStringLiteral("circle"), QStringLiteral("star"),
                            QStringLiteral("diamond"), QStringLiteral("petal"), QStringLiteral("heart"),
                            QStringLiteral("square"), QStringLiteral("custom")
                        });
                        shapeCombo->setCurrentText(QString::fromStdString(act.vectorShapeKind));
                        connect(shapeCombo, &QComboBox::currentTextChanged, this, [this, path, ai](const QString& s) {
                            if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                                b->actions[ai].vectorShapeKind = s.toStdString();
                                notifyRecipeChanged();
                            }
                        });
                        bl->addWidget(shapeCombo);
                        addActEF(QStringLiteral("Radius (px)"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::vectorRadius);
                        addActEF(QStringLiteral("Custom Path"), ExprFieldWidget::ValueKind::String, &automation::LayerAction::vectorCustomPath);
                    } else {
                        addActEF(QStringLiteral("Clip X1"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::clipX1);
                        addActEF(QStringLiteral("Clip Y1"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::clipY1);
                        addActEF(QStringLiteral("Clip X2"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::clipX2);
                        addActEF(QStringLiteral("Clip Y2"), ExprFieldWidget::ValueKind::Number, &automation::LayerAction::clipY2);
                    }
                } else if (act.kind == automation::LayerActionKind::RawTag) {
                    addActEF(QStringLiteral("Raw Tag"), ExprFieldWidget::ValueKind::String, &automation::LayerAction::rawTagExpr);
                } else if (act.kind == automation::LayerActionKind::TextTransform) {
                    auto* patEdit = new QLineEdit(QString::fromStdString(act.regexPattern), body);
                    patEdit->setPlaceholderText(QStringLiteral("Regex pattern"));
                    auto* repEdit = new QLineEdit(QString::fromStdString(act.regexReplacement), body);
                    repEdit->setPlaceholderText(QStringLiteral("Replacement"));
                    connect(patEdit, &QLineEdit::editingFinished, this, [this, path, ai, patEdit]() {
                        if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                            b->actions[ai].regexPattern = patEdit->text().toStdString();
                            notifyRecipeChanged();
                        }
                    });
                    connect(repEdit, &QLineEdit::editingFinished, this, [this, path, ai, repEdit]() {
                        if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                            b->actions[ai].regexReplacement = repEdit->text().toStdString();
                            notifyRecipeChanged();
                        }
                    });
                    bl->addWidget(patEdit);
                    bl->addWidget(repEdit);
                }

                auto* actFooter = new QHBoxLayout();
                actFooter->setSpacing(4);
                auto* actUpBtn = new QPushButton(QStringLiteral("Up"), body);
                actUpBtn->setProperty("compact", true);
                actUpBtn->setEnabled(ai > 0);
                auto* actDnBtn = new QPushButton(QStringLiteral("Down"), body);
                actDnBtn->setProperty("compact", true);
                actDnBtn->setEnabled(ai + 1 < blk->actions.size());
                auto* rmActBtn = new QPushButton(QStringLiteral("Remove Action"), body);
                rmActBtn->setProperty("compact", true);
                connect(actUpBtn, &QPushButton::clicked, this, [this, path, ai]() {
                    if (auto* b = resolveBlock(path); b && ai > 0 && ai < b->actions.size()) {
                        std::swap(b->actions[ai], b->actions[ai - 1]);
                        rebuildBlockInspector();
                        notifyRecipeChanged();
                    }
                });
                connect(actDnBtn, &QPushButton::clicked, this, [this, path, ai]() {
                    if (auto* b = resolveBlock(path); b && ai + 1 < b->actions.size()) {
                        std::swap(b->actions[ai], b->actions[ai + 1]);
                        rebuildBlockInspector();
                        notifyRecipeChanged();
                    }
                });
                connect(rmActBtn, &QPushButton::clicked, this, [this, path, ai]() {
                    if (auto* b = resolveBlock(path); b && ai < b->actions.size()) {
                        b->actions.erase(b->actions.begin() + static_cast<std::ptrdiff_t>(ai));
                        rebuildPipelineTree();
                        rebuildBlockInspector();
                        notifyRecipeChanged();
                    }
                });
                actFooter->addWidget(actUpBtn);
                actFooter->addWidget(actDnBtn);
                actFooter->addStretch();
                actFooter->addWidget(rmActBtn);
                bl->addLayout(actFooter);
                card->setContentWidget(body);
                m_inspectorLayout->addWidget(card);
            }

            auto* addActBtn = new QPushButton(QStringLiteral("+ Add Layer Action..."), m_inspectorContent);
            addActBtn->setProperty("compact", true);
            connect(addActBtn, &QPushButton::clicked, this, [this, path]() {
                QMenu m(this);
                const std::vector<automation::LayerActionKind> kinds = {
                    automation::LayerActionKind::Transform,
                    automation::LayerActionKind::Appearance,
                    automation::LayerActionKind::AnimateT,
                    automation::LayerActionKind::ClipVector,
                    automation::LayerActionKind::TextTransform,
                    automation::LayerActionKind::RawTag
                };
                for (const auto k : kinds) {
                    m.addAction(actionKindTitle(k), this, [this, path, k]() {
                        if (auto* b = resolveBlock(path)) {
                            automation::LayerAction act;
                            act.kind = k;
                            act.title = actionKindTitle(k).toStdString();
                            b->actions.push_back(std::move(act));
                            rebuildBlockInspector();
                            notifyRecipeChanged();
                        }
                    });
                }
                m.exec(QCursor::pos());
            });
            m_inspectorLayout->addWidget(addActBtn);
            break;
        }
    }

    m_inspectorLayout->addStretch();
}

} // namespace aegicut::ui

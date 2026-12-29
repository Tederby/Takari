#include "ui/panels/LuaLibraryPanel.hpp"

#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

namespace aegicut::ui {

namespace {

constexpr int kRoleKind = Qt::UserRole + 1;   // 1 = registry script, 2 = built-in visual recipe
constexpr int kRoleId = Qt::UserRole + 2;     // scriptId or recipe index
constexpr int kRolePath = Qt::UserRole + 3;   // filePath (empty for built-in)

} // namespace

LuaLibraryPanel::LuaLibraryPanel(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_tabs = new QTabWidget(this);

    // Tab 1: Script Library
    auto* libPage = new QWidget(m_tabs);
    auto* libLayout = new QVBoxLayout(libPage);
    libLayout->setContentsMargins(6, 6, 6, 6);
    libLayout->setSpacing(5);

    m_searchEdit = new QLineEdit(libPage);
    m_searchEdit->setPlaceholderText(QStringLiteral("Filter Lua scripts & recipes..."));
    m_searchEdit->setClearButtonEnabled(true);
    libLayout->addWidget(m_searchEdit);

    m_tree = new QTreeWidget(libPage);
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(14);
    libLayout->addWidget(m_tree, 1);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(4);
    auto* newBtn = new QPushButton(QStringLiteral("New"), libPage);
    newBtn->setProperty("compact", true);
    auto* openBtn = new QPushButton(QStringLiteral("Open..."), libPage);
    openBtn->setProperty("compact", true);
    auto* rescanBtn = new QPushButton(QStringLiteral("Rescan"), libPage);
    rescanBtn->setProperty("compact", true);
    auto* mgrBtn = new QPushButton(QStringLiteral("Manager"), libPage);
    mgrBtn->setProperty("compact", true);

    btnRow->addWidget(newBtn);
    btnRow->addWidget(openBtn);
    btnRow->addWidget(rescanBtn);
    btnRow->addWidget(mgrBtn);
    libLayout->addLayout(btnRow);

    // Tab 2: Reactive Parameters
    m_paramsWidget = new LuaParamsWidget(m_tabs);

    m_tabs->addTab(libPage, QStringLiteral("Library"));
    m_tabs->addTab(m_paramsWidget, QStringLiteral("Parameters"));
    root->addWidget(m_tabs, 1);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &LuaLibraryPanel::applyFilter);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const int kind = item->data(0, kRoleKind).toInt();
        if (kind == 1) {
            emit scriptSelected(item->data(0, kRoleId).toString(), item->data(0, kRolePath).toString());
        } else if (kind == 2) {
            emit visualRecipeSelected(item->data(0, kRoleId).toInt());
        }
    });
    connect(newBtn, &QPushButton::clicked, this, &LuaLibraryPanel::newScriptRequested);
    connect(openBtn, &QPushButton::clicked, this, &LuaLibraryPanel::loadFileRequested);
    connect(rescanBtn, &QPushButton::clicked, this, &LuaLibraryPanel::rescanRequested);
    connect(mgrBtn, &QPushButton::clicked, this, &LuaLibraryPanel::managerRequested);
    connect(m_paramsWidget, &LuaParamsWidget::paramsChanged, this, &LuaLibraryPanel::paramsChanged);
    connect(m_paramsWidget, &LuaParamsWidget::insertParamsSnippetRequested,
            this, &LuaLibraryPanel::insertParamsSnippetRequested);
}

void LuaLibraryPanel::refreshLibrary(const automation::LuaScriptRegistry& registry) {
    m_tree->clear();

    auto* visualRoot = new QTreeWidgetItem(m_tree, {QStringLiteral("Visual Pipelines (No-Code -> .lua)")});
    auto* builtinRoot = new QTreeWidgetItem(m_tree, {QStringLiteral("Built-in Lua Scripts")});
    auto* autoloadRoot = new QTreeWidgetItem(m_tree, {QStringLiteral("Autoload Scripts")});
    auto* userRoot = new QTreeWidgetItem(m_tree, {QStringLiteral("User Scripts")});

    const auto recipes = automation::builtinVisualRecipes();
    for (size_t i = 0; i < recipes.size(); ++i) {
        auto* it = new QTreeWidgetItem(visualRoot, {QString::fromStdString(recipes[i].name)});
        it->setData(0, kRoleKind, 2);
        it->setData(0, kRoleId, static_cast<int>(i));
        it->setToolTip(0, QString::fromStdString(recipes[i].description));
    }

    for (const auto& s : registry.scripts()) {
        QTreeWidgetItem* parent = builtinRoot;
        if (s.origin == automation::ScriptOrigin::Autoload) parent = autoloadRoot;
        else if (s.origin == automation::ScriptOrigin::UserScript || s.origin == automation::ScriptOrigin::DocumentLocal) parent = userRoot;

        const QString title = QString::fromStdString(s.metadata.scriptName.empty() ? s.id : s.metadata.scriptName);
        const QString label = s.metadata.ok ? title : QStringLiteral("[ERR] %1").arg(title);
        auto* it = new QTreeWidgetItem(parent, {label});
        it->setData(0, kRoleKind, 1);
        it->setData(0, kRoleId, QString::fromStdString(s.id));
        it->setData(0, kRolePath, QString::fromStdString(s.filePath));
        it->setToolTip(0, QString::fromStdString(
            s.metadata.ok ? s.metadata.scriptDescription : s.metadata.errorMessage
        ));
    }

    visualRoot->setExpanded(true);
    builtinRoot->setExpanded(true);
    autoloadRoot->setExpanded(autoloadRoot->childCount() > 0);
    userRoot->setExpanded(userRoot->childCount() > 0);
    applyFilter(m_searchEdit->text());
}

void LuaLibraryPanel::setActiveScriptParams(
    const std::vector<automation::LuaParamDef>& defs,
    const automation::LuaParamMap& preservedValues
) {
    m_paramsWidget->setParameterDefs(defs, preservedValues);
    const QString tabTitle = defs.empty()
        ? QStringLiteral("Parameters")
        : QStringLiteral("Parameters (%1)").arg(defs.size());
    m_tabs->setTabText(1, tabTitle);
}

void LuaLibraryPanel::showParametersTab() {
    m_tabs->setCurrentIndex(1);
}

void LuaLibraryPanel::applyFilter(const QString& query) {
    const QString needle = query.trimmed().toLower();
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = m_tree->topLevelItem(g);
        bool anyVisible = false;
        for (int c = 0; c < group->childCount(); ++c) {
            QTreeWidgetItem* child = group->child(c);
            const bool match = needle.isEmpty() || child->text(0).toLower().contains(needle);
            child->setHidden(!match);
            if (match) anyVisible = true;
        }
        group->setHidden(!needle.isEmpty() && !anyVisible);
    }
}

} // namespace aegicut::ui

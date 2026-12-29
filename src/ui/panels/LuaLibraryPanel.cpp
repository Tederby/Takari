#include "ui/panels/LuaLibraryPanel.hpp"

#include <QColor>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

namespace aegicut::ui {

namespace {

constexpr int kRoleKind = Qt::UserRole + 1;   // 1 = registry script, 2 = built-in visual recipe
constexpr int kRoleId = Qt::UserRole + 2;     // scriptId or recipe index
constexpr int kRolePath = Qt::UserRole + 3;   // filePath (empty for built-in)
constexpr int kRoleDesc = Qt::UserRole + 4;   // human description

} // namespace

LuaLibraryPanel::LuaLibraryPanel(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_splitter = new QSplitter(Qt::Vertical, this);

    // Top Pane: Searchable Library Tree + 1-line description + action strip
    auto* libPage = new QWidget(m_splitter);
    auto* libLayout = new QVBoxLayout(libPage);
    libLayout->setContentsMargins(6, 6, 6, 4);
    libLayout->setSpacing(5);

    auto* libHdr = new QLabel(QStringLiteral("SCRIPTS & VISUAL RECIPES"), libPage);
    libHdr->setProperty("sectionHeader", true);
    libLayout->addWidget(libHdr);

    m_searchEdit = new QLineEdit(libPage);
    m_searchEdit->setPlaceholderText(QStringLiteral("Filter scripts & recipes..."));
    m_searchEdit->setClearButtonEnabled(true);
    libLayout->addWidget(m_searchEdit);

    m_tree = new QTreeWidget(libPage);
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(14);
    m_tree->setMinimumHeight(72);
    libLayout->addWidget(m_tree, 1);

    m_descLabel = new QLabel(QStringLiteral("Click any script or visual recipe to load."), libPage);
    m_descLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_descLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_descLabel->setFixedHeight(18);
    libLayout->addWidget(m_descLabel);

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

    // Bottom Pane: Always-visible Reactive Parameters (zero tab switching!)
    m_paramsWidget = new LuaParamsWidget(m_splitter);
    m_paramsWidget->setMinimumHeight(72);

    m_splitter->addWidget(libPage);
    m_splitter->addWidget(m_paramsWidget);
    m_splitter->setStretchFactor(0, 3);
    m_splitter->setStretchFactor(1, 2);
    root->addWidget(m_splitter, 1);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &LuaLibraryPanel::applyFilter);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const QString desc = item->data(0, kRoleDesc).toString();
        if (!desc.isEmpty()) {
            m_descLabel->setText(desc);
            m_descLabel->setToolTip(desc);
        }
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

    auto makeGroup = [&](const QString& title, const QColor& accent) {
        auto* grp = new QTreeWidgetItem(m_tree, {title});
        grp->setForeground(0, accent);
        QFont f = grp->font(0);
        f.setWeight(QFont::DemiBold);
        grp->setFont(0, f);
        return grp;
    };

    auto* visualRoot = makeGroup(QStringLiteral("Visual Pipelines (No-Code -> .lua)"), QColor(255, 178, 36));
    auto* builtinRoot = makeGroup(QStringLiteral("Built-in Lua Scripts"), QColor(97, 175, 239));
    auto* autoloadRoot = makeGroup(QStringLiteral("Autoload Scripts"), QColor(123, 214, 162));
    auto* userRoot = makeGroup(QStringLiteral("User Scripts"), QColor(198, 120, 221));

    const auto recipes = automation::builtinVisualRecipes();
    for (size_t i = 0; i < recipes.size(); ++i) {
        auto* it = new QTreeWidgetItem(visualRoot, {QString::fromStdString(recipes[i].name)});
        const QString desc = QString::fromStdString(recipes[i].description);
        it->setData(0, kRoleKind, 2);
        it->setData(0, kRoleId, static_cast<int>(i));
        it->setData(0, kRoleDesc, desc);
        it->setToolTip(0, desc);
    }

    for (const auto& s : registry.scripts()) {
        QTreeWidgetItem* parent = builtinRoot;
        if (s.origin == automation::ScriptOrigin::Autoload) parent = autoloadRoot;
        else if (s.origin == automation::ScriptOrigin::UserScript || s.origin == automation::ScriptOrigin::DocumentLocal) parent = userRoot;

        const QString title = QString::fromStdString(s.metadata.scriptName.empty() ? s.id : s.metadata.scriptName);
        const QString label = s.metadata.ok ? title : QStringLiteral("[ERR] %1").arg(title);
        const QString desc = QString::fromStdString(
            s.metadata.ok ? s.metadata.scriptDescription : s.metadata.errorMessage
        );
        auto* it = new QTreeWidgetItem(parent, {label});
        it->setData(0, kRoleKind, 1);
        it->setData(0, kRoleId, QString::fromStdString(s.id));
        it->setData(0, kRolePath, QString::fromStdString(s.filePath));
        it->setData(0, kRoleDesc, desc);
        it->setToolTip(0, desc);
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
}

void LuaLibraryPanel::showParametersTab() {
    if (m_paramsWidget) {
        m_paramsWidget->setFocus();
    }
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

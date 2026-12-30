#include "ui/panels/LuaLibraryPanel.hpp"

#include <QColor>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace aegicut::ui {

namespace {

constexpr int kRoleKind = Qt::UserRole + 1;     // 1 = registry script, 2 = built-in visual recipe
constexpr int kRoleId = Qt::UserRole + 2;       // scriptId or recipe index
constexpr int kRolePath = Qt::UserRole + 3;     // filePath (empty for built-in)
constexpr int kRoleDesc = Qt::UserRole + 4;     // human description
constexpr int kRoleCategory = Qt::UserRole + 5; // script category
constexpr int kRoleFavKey = Qt::UserRole + 6;   // unique favorite key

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

    loadFavorites();

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(4);
    m_searchEdit = new QLineEdit(libPage);
    m_searchEdit->setPlaceholderText(QStringLiteral("Filter scripts & recipes..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_categoryCombo = new QComboBox(libPage);
    m_categoryCombo->setFixedWidth(92);
    m_categoryCombo->addItem(QStringLiteral("All"), QStringLiteral("all"));
    m_categoryCombo->addItem(QStringLiteral("★ Favs"), QStringLiteral("favorites"));
    m_categoryCombo->addItem(QStringLiteral("Visual"), QStringLiteral("visual"));
    m_categoryCombo->addItem(QStringLiteral("Word FX"), QStringLiteral("word-fx"));
    m_categoryCombo->addItem(QStringLiteral("Karaoke"), QStringLiteral("karaoke"));
    m_categoryCombo->addItem(QStringLiteral("Utility"), QStringLiteral("utility"));
    filterRow->addWidget(m_searchEdit, 1);
    filterRow->addWidget(m_categoryCombo);
    libLayout->addLayout(filterRow);

    m_tree = new QTreeWidget(libPage);
    m_tree->setHeaderHidden(true);
    m_tree->setIndentation(14);
    m_tree->setMinimumHeight(72);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    libLayout->addWidget(m_tree, 1);

    m_descLabel = new QLabel(QStringLiteral("Click any script or visual recipe to load."), libPage);
    m_descLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_descLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_descLabel->setFixedHeight(18);
    libLayout->addWidget(m_descLabel);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(4);
    auto* applyBtn = new QPushButton(QStringLiteral("Apply"), libPage);
    applyBtn->setProperty("compact", true);
    applyBtn->setProperty("primary", true);
    applyBtn->setToolTip(QStringLiteral("Apply the active script/preset to selected subtitles"));

    auto* scriptsBtn = new QToolButton(libPage);
    scriptsBtn->setText(QStringLiteral("Scripts ▾"));
    scriptsBtn->setProperty("compact", true);
    scriptsBtn->setPopupMode(QToolButton::InstantPopup);
    scriptsBtn->setToolTip(QStringLiteral("Create, open, rescan, or manage Lua scripts"));
    auto* scriptsMenu = new QMenu(scriptsBtn);
    scriptsMenu->addAction(QStringLiteral("New Script..."), this, [this]() {
        m_lastActivatedItem = nullptr;
        emit newScriptRequested();
    });
    scriptsMenu->addAction(QStringLiteral("Open .lua File..."), this, [this]() {
        m_lastActivatedItem = nullptr;
        emit loadFileRequested();
    });
    scriptsMenu->addSeparator();
    scriptsMenu->addAction(QStringLiteral("Rescan Script Folders"), this, &LuaLibraryPanel::rescanRequested);
    scriptsMenu->addAction(QStringLiteral("Script Manager..."), this, &LuaLibraryPanel::managerRequested);
    scriptsBtn->setMenu(scriptsMenu);

    btnRow->addWidget(applyBtn, 1);
    btnRow->addWidget(scriptsBtn);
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
    connect(m_categoryCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        applyFilter(m_searchEdit->text());
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = m_tree->itemAt(pos);
        if (!item || item->data(0, kRoleKind).toInt() == 0) return;
        const QString favKey = item->data(0, kRoleFavKey).toString();
        if (favKey.isEmpty()) return;
        QMenu menu(this);
        const bool isFav = m_favorites.contains(favKey);
        QAction* favAct = menu.addAction(isFav ? QStringLiteral("Remove from Favorites") : QStringLiteral("Add to Favorites ★"));
        QAction* applyAct = menu.addAction(QStringLiteral("Apply to Selected"));
        QAction* chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
        if (chosen == favAct) {
            toggleFavorite(favKey);
            const QString baseText = item->text(0).startsWith(QStringLiteral("★ ")) ? item->text(0).mid(2) : item->text(0);
            item->setText(0, m_favorites.contains(favKey) ? QStringLiteral("★ %1").arg(baseText) : baseText);
            applyFilter(m_searchEdit->text());
        } else if (chosen == applyAct) {
            emit quickApplyRequested();
        }
    });
    connect(applyBtn, &QPushButton::clicked, this, &LuaLibraryPanel::quickApplyRequested);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* current, QTreeWidgetItem*) {
        if (m_rebuildingTree || !current || current == m_lastActivatedItem) return;
        activateTreeItem(current);
    });
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (m_rebuildingTree || !item || item == m_lastActivatedItem) return;
        activateTreeItem(item);
    });
    connect(m_paramsWidget, &LuaParamsWidget::paramsChanged, this, &LuaLibraryPanel::paramsChanged);
    connect(m_paramsWidget, &LuaParamsWidget::insertParamsSnippetRequested,
            this, &LuaLibraryPanel::insertParamsSnippetRequested);
}

void LuaLibraryPanel::activateTreeItem(QTreeWidgetItem* item) {
    if (!item) return;
    const QString desc = item->data(0, kRoleDesc).toString();
    if (!desc.isEmpty()) {
        m_descLabel->setText(desc);
        m_descLabel->setToolTip(desc);
    }
    const int kind = item->data(0, kRoleKind).toInt();
    if (kind == 1) {
        m_lastActivatedItem = item;
        emit scriptSelected(item->data(0, kRoleId).toString(), item->data(0, kRolePath).toString());
    } else if (kind == 2) {
        m_lastActivatedItem = item;
        emit visualRecipeSelected(item->data(0, kRoleId).toInt());
    }
}

void LuaLibraryPanel::refreshLibrary(const automation::LuaScriptRegistry& registry) {
    m_rebuildingTree = true;
    m_lastActivatedItem = nullptr;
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
        const QString favKey = QStringLiteral("recipe:%1").arg(QString::fromStdString(recipes[i].id));
        const QString baseTitle = QString::fromStdString(recipes[i].name);
        const QString label = m_favorites.contains(favKey) ? QStringLiteral("★ %1").arg(baseTitle) : baseTitle;
        auto* it = new QTreeWidgetItem(visualRoot, {label});
        const QString desc = QString::fromStdString(recipes[i].description);
        it->setData(0, kRoleKind, 2);
        it->setData(0, kRoleId, static_cast<int>(i));
        it->setData(0, kRoleDesc, desc);
        it->setData(0, kRoleCategory, QStringLiteral("visual"));
        it->setData(0, kRoleFavKey, favKey);
        it->setToolTip(0, desc);
    }

    for (const auto& s : registry.scripts()) {
        QTreeWidgetItem* parent = builtinRoot;
        if (s.origin == automation::ScriptOrigin::Autoload) parent = autoloadRoot;
        else if (s.origin == automation::ScriptOrigin::UserScript || s.origin == automation::ScriptOrigin::DocumentLocal) parent = userRoot;

        const QString favKey = QStringLiteral("script:%1").arg(QString::fromStdString(s.id));
        const QString title = QString::fromStdString(s.metadata.scriptName.empty() ? s.id : s.metadata.scriptName);
        const QString rawLabel = s.metadata.ok ? title : QStringLiteral("[ERR] %1").arg(title);
        const QString label = m_favorites.contains(favKey) ? QStringLiteral("★ %1").arg(rawLabel) : rawLabel;
        const QString desc = QString::fromStdString(
            s.metadata.ok ? s.metadata.scriptDescription : s.metadata.errorMessage
        );
        const QString cat = QString::fromStdString(s.metadata.scriptCategory).trimmed().toLower();
        auto* it = new QTreeWidgetItem(parent, {label});
        it->setData(0, kRoleKind, 1);
        it->setData(0, kRoleId, QString::fromStdString(s.id));
        it->setData(0, kRolePath, QString::fromStdString(s.filePath));
        it->setData(0, kRoleDesc, desc);
        it->setData(0, kRoleCategory, cat.isEmpty() ? QStringLiteral("utility") : cat);
        it->setData(0, kRoleFavKey, favKey);
        it->setToolTip(0, desc);
    }

    visualRoot->setExpanded(true);
    builtinRoot->setExpanded(true);
    autoloadRoot->setExpanded(autoloadRoot->childCount() > 0);
    userRoot->setExpanded(userRoot->childCount() > 0);
    applyFilter(m_searchEdit->text());
    m_rebuildingTree = false;
}

void LuaLibraryPanel::setActiveScriptParams(
    const std::vector<automation::LuaParamDef>& defs,
    const automation::LuaParamMap& preservedValues
) {
    m_paramsWidget->setParameterDefs(defs, preservedValues);
}

void LuaLibraryPanel::setActiveScriptParams(
    const QString& scriptId,
    const std::vector<automation::LuaParamDef>& defs,
    const automation::LuaParamMap& preservedValues,
    bool allowPreservedOnScriptSwitch
) {
    m_paramsWidget->setParameterDefs(scriptId, defs, preservedValues, allowPreservedOnScriptSwitch);
}

void LuaLibraryPanel::showParametersTab() {
    if (m_paramsWidget) {
        m_paramsWidget->setFocus();
    }
}

void LuaLibraryPanel::toggleFavorite(const QString& key) {
    if (m_favorites.contains(key)) {
        m_favorites.remove(key);
    } else {
        m_favorites.insert(key);
    }
    saveFavorites();
}

void LuaLibraryPanel::loadFavorites() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    const QStringList list = settings.value(QStringLiteral("lua/favorites")).toStringList();
    m_favorites = QSet<QString>(list.begin(), list.end());
}

void LuaLibraryPanel::saveFavorites() const {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    settings.setValue(QStringLiteral("lua/favorites"), QStringList(m_favorites.begin(), m_favorites.end()));
}

void LuaLibraryPanel::applyFilter(const QString& query) {
    const QString needle = query.trimmed().toLower();
    const QString catFilter = m_categoryCombo ? m_categoryCombo->currentData().toString() : QStringLiteral("all");
    const bool filtering = !needle.isEmpty() || catFilter != QLatin1String("all");

    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = m_tree->topLevelItem(g);
        bool anyVisible = false;
        for (int c = 0; c < group->childCount(); ++c) {
            QTreeWidgetItem* child = group->child(c);
            const bool textMatch = needle.isEmpty()
                || child->text(0).toLower().contains(needle)
                || child->data(0, kRoleDesc).toString().toLower().contains(needle);
            bool catMatch = true;
            if (catFilter == QLatin1String("favorites")) {
                catMatch = m_favorites.contains(child->data(0, kRoleFavKey).toString());
            } else if (catFilter != QLatin1String("all")) {
                catMatch = child->data(0, kRoleCategory).toString().contains(catFilter);
            }
            const bool match = textMatch && catMatch;
            child->setHidden(!match);
            if (match) anyVisible = true;
        }
        group->setHidden(filtering && !anyVisible);
    }
}

} // namespace aegicut::ui

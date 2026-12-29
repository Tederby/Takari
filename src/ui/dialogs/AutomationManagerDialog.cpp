#include "ui/dialogs/AutomationManagerDialog.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

namespace aegicut::ui {

namespace {

QString originLabel(automation::ScriptOrigin origin) {
    switch (origin) {
        case automation::ScriptOrigin::BuiltIn:       return QStringLiteral("Built-in");
        case automation::ScriptOrigin::Autoload:      return QStringLiteral("Autoload");
        case automation::ScriptOrigin::UserScript:    return QStringLiteral("User");
        case automation::ScriptOrigin::DocumentLocal: return QStringLiteral("Document");
    }
    return QStringLiteral("Script");
}

} // namespace

AutomationManagerDialog::AutomationManagerDialog(
    automation::LuaScriptRegistry* registry,
    const QString& scriptsDirPath,
    QWidget* parent
)
    : QDialog(parent),
      m_registry(registry),
      m_scriptsDirPath(scriptsDirPath) {
    setWindowTitle(QStringLiteral("Automation Manager (LuaJIT / Automation 4)"));
    resize(780, 480);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* hint = new QLabel(
        QStringLiteral("Autoload & User Scripts Folder: %1").arg(QDir::toNativeSeparators(m_scriptsDirPath)),
        this
    );
    hint->setObjectName(QStringLiteral("subtleLabel"));
    hint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(hint);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels({
        QStringLiteral("Script Name"),
        QStringLiteral("Origin"),
        QStringLiteral("Macros"),
        QStringLiteral("Filters"),
        QStringLiteral("Status")
    });
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    root->addWidget(m_table, 3);

    auto* detLbl = new QLabel(QStringLiteral("SCRIPT METADATA & DIAGNOSTICS"), this);
    detLbl->setProperty("sectionHeader", true);
    root->addWidget(detLbl);

    m_detailsEdit = new QPlainTextEdit(this);
    m_detailsEdit->setReadOnly(true);
    m_detailsEdit->setMaximumHeight(110);
    root->addWidget(m_detailsEdit, 1);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);
    auto* addBtn = new QPushButton(QStringLiteral("Load .lua..."), this);
    m_reloadBtn = new QPushButton(QStringLiteral("Reload"), this);
    m_unloadBtn = new QPushButton(QStringLiteral("Unload"), this);
    auto* rescanBtn = new QPushButton(QStringLiteral("Rescan Autoload"), this);
    auto* folderBtn = new QPushButton(QStringLiteral("Open Folder"), this);
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), this);

    btnRow->addWidget(addBtn);
    btnRow->addWidget(m_reloadBtn);
    btnRow->addWidget(m_unloadBtn);
    btnRow->addWidget(rescanBtn);
    btnRow->addWidget(folderBtn);
    btnRow->addStretch();
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int curRow, int, int, int) {
        updateDetailsForRow(curRow);
    });
    connect(addBtn, &QPushButton::clicked, this, &AutomationManagerDialog::loadExternalScript);
    connect(m_reloadBtn, &QPushButton::clicked, this, &AutomationManagerDialog::reloadSelectedScript);
    connect(m_unloadBtn, &QPushButton::clicked, this, &AutomationManagerDialog::unloadSelectedScript);
    connect(rescanBtn, &QPushButton::clicked, this, &AutomationManagerDialog::rescanAutoload);
    connect(folderBtn, &QPushButton::clicked, this, &AutomationManagerDialog::openScriptsFolder);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    populateTable();
}

void AutomationManagerDialog::populateTable() {
    m_table->setRowCount(0);
    if (!m_registry) return;

    const auto& scripts = m_registry->scripts();
    m_table->setRowCount(static_cast<int>(scripts.size()));
    for (size_t i = 0; i < scripts.size(); ++i) {
        const auto& s = scripts[i];
        const int row = static_cast<int>(i);
        const QString name = QString::fromStdString(s.metadata.scriptName.empty() ? s.id : s.metadata.scriptName);
        const QString status = s.metadata.ok ? QStringLiteral("Loaded OK") : QStringLiteral("Error");

        m_table->setItem(row, 0, new QTableWidgetItem(name));
        m_table->setItem(row, 1, new QTableWidgetItem(originLabel(s.origin)));
        m_table->setItem(row, 2, new QTableWidgetItem(QString::number(s.metadata.macros.size())));
        m_table->setItem(row, 3, new QTableWidgetItem(QString::number(s.metadata.filters.size())));
        m_table->setItem(row, 4, new QTableWidgetItem(status));
    }

    if (!scripts.empty()) {
        m_table->selectRow(0);
        updateDetailsForRow(0);
    } else {
        updateDetailsForRow(-1);
    }
}

void AutomationManagerDialog::updateDetailsForRow(int row) {
    if (!m_registry || row < 0 || static_cast<size_t>(row) >= m_registry->scripts().size()) {
        m_detailsEdit->clear();
        m_reloadBtn->setEnabled(false);
        m_unloadBtn->setEnabled(false);
        return;
    }
    const auto& s = m_registry->scripts()[static_cast<size_t>(row)];
    const bool isDisk = !s.filePath.empty();
    m_reloadBtn->setEnabled(isDisk);
    m_unloadBtn->setEnabled(isDisk);

    QStringList lines;
    lines << QStringLiteral("Name: %1").arg(QString::fromStdString(s.metadata.scriptName));
    if (!s.metadata.scriptAuthor.empty() || !s.metadata.scriptVersion.empty()) {
        lines << QStringLiteral("Author: %1   Version: %2")
                     .arg(QString::fromStdString(s.metadata.scriptAuthor),
                          QString::fromStdString(s.metadata.scriptVersion));
    }
    if (!s.metadata.scriptDescription.empty()) {
        lines << QStringLiteral("Description: %1").arg(QString::fromStdString(s.metadata.scriptDescription));
    }
    if (!s.filePath.empty()) {
        lines << QStringLiteral("Path: %1").arg(QString::fromStdString(s.filePath));
    }
    if (!s.metadata.macros.empty()) {
        QStringList mNames;
        for (const auto& m : s.metadata.macros) mNames << QString::fromStdString(m.name);
        lines << QStringLiteral("Macros: %1").arg(mNames.join(QStringLiteral(", ")));
    }
    if (!s.metadata.params.empty()) {
        lines << QStringLiteral("Reactive Parameters: %1 declared via takari.params()")
                     .arg(s.metadata.params.size());
    }
    if (!s.metadata.ok) {
        lines << QStringLiteral("[ERROR] %1").arg(QString::fromStdString(s.metadata.errorMessage));
    }
    m_detailsEdit->setPlainText(lines.join(QLatin1Char('\n')));
}

void AutomationManagerDialog::loadExternalScript() {
    if (!m_registry) return;
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Load Lua Automation Script"),
        m_scriptsDirPath,
        QStringLiteral("Lua Script (*.lua);;All Files (*.*)")
    );
    if (path.isEmpty()) return;
    (void)m_registry->loadOrReloadFile(path.toStdString(), automation::ScriptOrigin::UserScript);
    populateTable();
    if (m_onChanged) m_onChanged();
}

void AutomationManagerDialog::reloadSelectedScript() {
    const int row = m_table->currentRow();
    if (!m_registry || row < 0 || static_cast<size_t>(row) >= m_registry->scripts().size()) return;
    const auto s = m_registry->scripts()[static_cast<size_t>(row)];
    if (s.filePath.empty()) return;
    (void)m_registry->loadOrReloadFile(s.filePath, s.origin);
    populateTable();
    m_table->selectRow(row);
    if (m_onChanged) m_onChanged();
}

void AutomationManagerDialog::unloadSelectedScript() {
    const int row = m_table->currentRow();
    if (!m_registry || row < 0 || static_cast<size_t>(row) >= m_registry->scripts().size()) return;
    const auto s = m_registry->scripts()[static_cast<size_t>(row)];
    if (s.filePath.empty()) return;
    if (m_registry->unloadScriptByPath(s.filePath)) {
        populateTable();
        if (m_onChanged) m_onChanged();
    }
}

void AutomationManagerDialog::rescanAutoload() {
    if (!m_registry) return;
    m_registry->rescanAll();
    populateTable();
    if (m_onChanged) m_onChanged();
}

void AutomationManagerDialog::openScriptsFolder() {
    QDir().mkpath(m_scriptsDirPath);
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_scriptsDirPath));
}

} // namespace aegicut::ui

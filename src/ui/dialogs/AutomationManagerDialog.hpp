#pragma once

#include "automation/LuaScriptRegistry.hpp"

#include <QDialog>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QString>
#include <QTableWidget>

#include <functional>

namespace aegicut::ui {

// Aegisub-style Automation Manager dialog for inspecting, loading, reloading,
// enabling/disabling, and rescanning autoload & user `.lua` scripts.
class AutomationManagerDialog : public QDialog {
    Q_OBJECT

public:
    explicit AutomationManagerDialog(
        automation::LuaScriptRegistry* registry,
        const QString& scriptsDirPath,
        QWidget* parent = nullptr
    );

    void setOnRegistryChanged(std::function<void()> cb) { m_onChanged = std::move(cb); }

private:
    void populateTable();
    void updateDetailsForRow(int row);
    void loadExternalScript();
    void reloadSelectedScript();
    void unloadSelectedScript();
    void rescanAutoload();
    void openScriptsFolder();

    automation::LuaScriptRegistry* m_registry{nullptr};
    QString m_scriptsDirPath;
    std::function<void()> m_onChanged;

    QTableWidget* m_table{nullptr};
    QPlainTextEdit* m_detailsEdit{nullptr};
    QPushButton* m_reloadBtn{nullptr};
    QPushButton* m_unloadBtn{nullptr};
};

} // namespace aegicut::ui

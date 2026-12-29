#pragma once

#include "automation/LuaScriptEngine.hpp"
#include "core/AssDocument.hpp"

#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>

#include <cstddef>
#include <vector>

namespace aegicut::ui {

class LuaSyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    explicit LuaSyntaxHighlighter(QTextDocument* parent = nullptr);

protected:
    void highlightBlock(const QString& text) override;
};

class LuaScriptsDialog : public QDialog {
    Q_OBJECT

public:
    LuaScriptsDialog(
        core::AssDocument document,
        std::vector<size_t> selectedRows,
        int activeRow,
        QWidget* parent = nullptr
    );

    [[nodiscard]] const core::AssDocument& resultDocument() const noexcept { return m_doc; }
    [[nodiscard]] bool hasChanges() const noexcept { return m_changed; }
    [[nodiscard]] const QString& undoDescription() const noexcept { return m_undoDesc; }

private:
    void loadTemplateAt(int index);
    void loadLuaFileFromDisk();
    void saveLuaFileToDisk();
    void runCurrentScript();

    core::AssDocument m_doc;
    std::vector<size_t> m_selectedRows;
    int m_activeRow{-1};
    bool m_changed{false};
    QString m_undoDesc{QStringLiteral("Run Lua Style / FX Script")};
    std::vector<automation::LuaScriptTemplate> m_templates;

    QListWidget* m_templateList{nullptr};
    QLabel* m_templateDescLabel{nullptr};
    QPlainTextEdit* m_codeEdit{nullptr};
    QPlainTextEdit* m_consoleEdit{nullptr};
    LuaSyntaxHighlighter* m_highlighter{nullptr};
};

} // namespace aegicut::ui

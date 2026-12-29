#include "ui/dialogs/LuaScriptsDialog.hpp"

#include <QColor>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTextCharFormat>
#include <QVBoxLayout>

namespace aegicut::ui {

// ---------------- LuaSyntaxHighlighter ----------------

LuaSyntaxHighlighter::LuaSyntaxHighlighter(QTextDocument* parent)
    : QSyntaxHighlighter(parent) {}

void LuaSyntaxHighlighter::highlightBlock(const QString& text) {
    QTextCharFormat kwFmt;
    kwFmt.setForeground(QColor(198, 120, 221));
    kwFmt.setFontWeight(QFont::Bold);

    QTextCharFormat apiFmt;
    apiFmt.setForeground(QColor(97, 175, 239));

    QTextCharFormat strFmt;
    strFmt.setForeground(QColor(152, 195, 121));

    QTextCharFormat numFmt;
    numFmt.setForeground(QColor(229, 192, 123));

    QTextCharFormat commentFmt;
    commentFmt.setForeground(QColor(110, 118, 138));
    commentFmt.setFontItalic(true);

    static const QRegularExpression kwRe(QStringLiteral(
        R"(\b(and|break|do|else|elseif|end|false|for|function|if|in|local|nil|not|or|repeat|return|then|true|until|while)\b)"
    ));
    for (auto it = kwRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), kwFmt);
    }

    static const QRegularExpression apiRe(QStringLiteral(
        R"(\b(aegisub|takari|subtitles|styles|selected_lines|active_line|play_res_x|play_res_y|math|string|table|ipairs|pairs|tostring|tonumber|print)\b)"
    ));
    for (auto it = apiRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), apiFmt);
    }

    static const QRegularExpression numRe(QStringLiteral(R"(\b\d+(\.\d+)?\b)"));
    for (auto it = numRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), numFmt);
    }

    static const QRegularExpression strRe(QStringLiteral(R"("([^"\\]|\\.)*"|'([^'\\]|\\.)*')"));
    for (auto it = strRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), strFmt);
    }

    const qsizetype commentIdx = text.indexOf(QStringLiteral("--"));
    if (commentIdx >= 0) {
        setFormat(static_cast<int>(commentIdx), static_cast<int>(text.size() - commentIdx), commentFmt);
    }
}

// ---------------- LuaScriptsDialog ----------------

LuaScriptsDialog::LuaScriptsDialog(
    core::AssDocument document,
    std::vector<size_t> selectedRows,
    int activeRow,
    QWidget* parent
)
    : QDialog(parent),
      m_doc(std::move(document)),
      m_selectedRows(std::move(selectedRows)),
      m_activeRow(activeRow),
      m_templates(automation::builtinLuaScriptTemplates()) {
    setWindowTitle(QStringLiteral("LuaJIT Style & FX Scripts (Automation 4)"));
    resize(880, 600);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto* apiHint = new QLabel(
        QStringLiteral("LuaJIT 5.1 Sandbox  •  Globals: subtitles[], styles[], selected_lines[], play_res_x, play_res_y, aegisub.register_macro(), takari.color(r,g,b), takari.style_color(r,g,b,a), takari.easing(curve,t)"),
        this
    );
    apiHint->setObjectName(QStringLiteral("subtleLabel"));
    apiHint->setWordWrap(true);
    root->addWidget(apiHint);

    auto* splitter = new QSplitter(Qt::Horizontal, this);

    // Left panel: built-in templates + file load/save
    auto* leftPanel = new QWidget(splitter);
    auto* leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(5);

    auto* tplHdr = new QLabel(QStringLiteral("LUA STYLE & FX TEMPLATES"), leftPanel);
    tplHdr->setProperty("sectionHeader", true);
    leftLayout->addWidget(tplHdr);

    m_templateList = new QListWidget(leftPanel);
    for (const auto& tpl : m_templates) {
        m_templateList->addItem(
            QStringLiteral("[%1] %2")
                .arg(QString::fromStdString(tpl.category), QString::fromStdString(tpl.name))
        );
    }
    leftLayout->addWidget(m_templateList, 1);

    m_templateDescLabel = new QLabel(leftPanel);
    m_templateDescLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_templateDescLabel->setWordWrap(true);
    leftLayout->addWidget(m_templateDescLabel);

    auto* fileBtnRow = new QHBoxLayout();
    fileBtnRow->setSpacing(4);
    auto* loadBtn = new QPushButton(QStringLiteral("Load .lua..."), leftPanel);
    loadBtn->setProperty("compact", true);
    auto* saveBtn = new QPushButton(QStringLiteral("Save .lua..."), leftPanel);
    saveBtn->setProperty("compact", true);
    fileBtnRow->addWidget(loadBtn, 1);
    fileBtnRow->addWidget(saveBtn, 1);
    leftLayout->addLayout(fileBtnRow);

    // Right panel: syntax-highlighted Lua editor + console output
    auto* rightPanel = new QWidget(splitter);
    auto* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(5);

    QFont monoFont(QStringLiteral("JetBrains Mono"));
    monoFont.setStyleHint(QFont::Monospace);
    monoFont.setPointSize(10);

    m_codeEdit = new QPlainTextEdit(rightPanel);
    m_codeEdit->setFont(monoFont);
    m_codeEdit->setTabStopDistance(28.0);
    m_highlighter = new LuaSyntaxHighlighter(m_codeEdit->document());
    rightLayout->addWidget(m_codeEdit, 3);

    auto* consoleHdr = new QLabel(QStringLiteral("SCRIPT OUTPUT & DIAGNOSTICS"), rightPanel);
    consoleHdr->setProperty("sectionHeader", true);
    rightLayout->addWidget(consoleHdr);

    m_consoleEdit = new QPlainTextEdit(rightPanel);
    m_consoleEdit->setReadOnly(true);
    m_consoleEdit->setFont(monoFont);
    m_consoleEdit->setMaximumHeight(115);
    m_consoleEdit->setPlaceholderText(QStringLiteral("Click \"Run Script\" to execute on the active document (undoable via Ctrl+Z)."));
    rightLayout->addWidget(m_consoleEdit, 1);

    splitter->addWidget(leftPanel);
    splitter->addWidget(rightPanel);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 3);
    root->addWidget(splitter, 1);

    // Footer action bar
    auto* footer = new QHBoxLayout();
    footer->setSpacing(6);
    auto* runBtn = new QPushButton(QStringLiteral("Run Script"), this);
    auto* applyCloseBtn = new QPushButton(QStringLiteral("Apply && Close"), this);
    auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    footer->addWidget(runBtn);
    footer->addStretch();
    footer->addWidget(applyCloseBtn);
    footer->addWidget(cancelBtn);
    root->addLayout(footer);

    connect(m_templateList, &QListWidget::currentRowChanged, this, &LuaScriptsDialog::loadTemplateAt);
    connect(loadBtn, &QPushButton::clicked, this, &LuaScriptsDialog::loadLuaFileFromDisk);
    connect(saveBtn, &QPushButton::clicked, this, &LuaScriptsDialog::saveLuaFileToDisk);
    connect(runBtn, &QPushButton::clicked, this, &LuaScriptsDialog::runCurrentScript);
    connect(applyCloseBtn, &QPushButton::clicked, this, [this]() {
        if (!m_changed) {
            runCurrentScript();
        }
        if (m_changed) {
            accept();
        }
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    if (!m_templates.empty()) {
        m_templateList->setCurrentRow(0);
    }
}

void LuaScriptsDialog::loadTemplateAt(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_templates.size()) {
        return;
    }
    const auto& tpl = m_templates[static_cast<size_t>(index)];
    m_templateDescLabel->setText(QString::fromStdString(tpl.description));
    m_codeEdit->setPlainText(QString::fromStdString(tpl.sourceCode));
}

void LuaScriptsDialog::loadLuaFileFromDisk() {
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Open Lua Style / FX Script"), QString(),
        QStringLiteral("Lua Script (*.lua);;All Files (*.*)")
    );
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_codeEdit->setPlainText(QString::fromUtf8(f.readAll()));
        m_consoleEdit->setPlainText(QStringLiteral("Loaded: %1").arg(path));
    }
}

void LuaScriptsDialog::saveLuaFileToDisk() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Save Lua Style / FX Script"), QStringLiteral("takari_style.lua"),
        QStringLiteral("Lua Script (*.lua)")
    );
    if (path.isEmpty()) return;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        f.write(m_codeEdit->toPlainText().toUtf8());
        m_consoleEdit->setPlainText(QStringLiteral("Saved: %1").arg(path));
    }
}

void LuaScriptsDialog::runCurrentScript() {
    const std::string src = m_codeEdit->toPlainText().toStdString();
    core::AssDocument working = m_doc;
    const auto res = automation::runLuaScript(working, m_selectedRows, m_activeRow, src);

    QString logText = QString::fromStdString(res.outputLog);
    if (!res.ok) {
        if (!logText.isEmpty()) logText += QLatin1Char('\n');
        logText += QStringLiteral("[ERROR] %1").arg(QString::fromStdString(res.errorMessage));
        m_consoleEdit->setPlainText(logText);
        return;
    }

    if (res.changed) {
        m_doc = std::move(working);
        m_changed = true;
        m_undoDesc = QString::fromStdString(res.undoDescription);
    }

    if (!logText.isEmpty()) logText += QLatin1Char('\n');
    logText += QStringLiteral("[OK] %1  (styles modified: %2, lines modified: %3)")
                   .arg(res.changed ? QStringLiteral("Changes staged — click Apply & Close to commit")
                                    : QStringLiteral("Ran cleanly with no document changes"))
                   .arg(res.stylesModified)
                   .arg(res.linesModified);
    m_consoleEdit->setPlainText(logText);
}

} // namespace aegicut::ui

#include "ui/panels/LuaStudioPanel.hpp"

#include <QFont>
#include <QHBoxLayout>
#include <QSplitter>
#include <QVBoxLayout>

namespace aegicut::ui {

LuaStudioPanel::LuaStudioPanel(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(5);

    // Top action & Live Preview bar
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(4);

    m_titleLabel = new QLabel(QStringLiteral("Untitled.lua"), this);
    m_titleLabel->setProperty("sectionHeader", true);
    m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_titleLabel->setMinimumWidth(64);

    m_livePreviewCheck = new QCheckBox(QStringLiteral("Live Preview"), this);
    m_livePreviewCheck->setChecked(true);
    m_livePreviewCheck->setToolTip(QStringLiteral("Non-destructively preview script output on Program Monitor while editing"));

    m_bypassBtn = new QPushButton(QStringLiteral("Before/After"), this);
    m_bypassBtn->setProperty("compact", true);
    m_bypassBtn->setCheckable(true);
    m_bypassBtn->setToolTip(QStringLiteral("Temporarily bypass preview to compare original vs script output"));

    auto* runPrevBtn = new QPushButton(QStringLiteral("Preview"), this);
    runPrevBtn->setProperty("compact", true);

    auto* applySelBtn = new QPushButton(QStringLiteral("Apply Sel"), this);
    applySelBtn->setProperty("compact", true);

    auto* applyAllBtn = new QPushButton(QStringLiteral("Apply All"), this);
    applyAllBtn->setProperty("compact", true);

    auto* revertBtn = new QPushButton(QStringLiteral("Revert FX"), this);
    revertBtn->setProperty("compact", true);

    auto* saveBtn = new QPushButton(QStringLiteral("Save .lua"), this);
    saveBtn->setProperty("compact", true);

    m_cancelBtn = new QPushButton(QStringLiteral("Stop"), this);
    m_cancelBtn->setProperty("compact", true);
    m_cancelBtn->setVisible(false);

    topRow->addWidget(m_titleLabel, 1);
    topRow->addWidget(m_livePreviewCheck);
    topRow->addWidget(m_bypassBtn);
    topRow->addWidget(runPrevBtn);
    topRow->addWidget(applySelBtn);
    topRow->addWidget(applyAllBtn);
    topRow->addWidget(revertBtn);
    topRow->addWidget(saveBtn);
    topRow->addWidget(m_cancelBtn);
    root->addLayout(topRow);

    // Main 2-Mode Tab Widget + Shared Console Splitter
    auto* splitter = new QSplitter(Qt::Vertical, this);

    m_modeTabs = new QTabWidget(splitter);

    // Tab 1: Code Mode (Native Lua IDE)
    auto* codePage = new QWidget(m_modeTabs);
    auto* codeLayout = new QVBoxLayout(codePage);
    codeLayout->setContentsMargins(0, 4, 0, 0);
    codeLayout->setSpacing(4);

    auto* snippetRow = new QHBoxLayout();
    snippetRow->setSpacing(3);
    auto* snipLbl = new QLabel(QStringLiteral("Snippets:"), codePage);
    snipLbl->setObjectName(QStringLiteral("subtleLabel"));
    snippetRow->addWidget(snipLbl);

    const std::vector<std::pair<QString, int>> snippets = {
        {QStringLiteral("takari.params"), 0},
        {QStringLiteral("karaskel"), 1},
        {QStringLiteral("for syl"), 2},
        {QStringLiteral("\\t(...)"), 3},
        {QStringLiteral("\\p1 shape"), 4},
        {QStringLiteral("dialog"), 5},
        {QStringLiteral("emit_fx"), 6}
    };
    for (const auto& [label, id] : snippets) {
        auto* btn = new QPushButton(label, codePage);
        btn->setProperty("compact", true);
        connect(btn, &QPushButton::clicked, this, [this, id = id]() { insertSnippetById(id); });
        snippetRow->addWidget(btn);
    }
    snippetRow->addStretch();
    codeLayout->addLayout(snippetRow);

    m_codeEditor = new LuaCodeEditor(codePage);
    m_codeEditor->setMinimumHeight(64);
    codeLayout->addWidget(m_codeEditor, 1);

    // Tab 2: Power Visual Pipeline Builder
    m_visualBuilder = new VisualLuaBuilderWidget(m_modeTabs);

    m_modeTabs->addTab(codePage, QStringLiteral("Code Mode (.lua)"));
    m_modeTabs->addTab(m_visualBuilder, QStringLiteral("Visual Builder (UI)"));

    // Bottom Console & Diagnostics Drawer
    auto* consolePanel = new QWidget(splitter);
    auto* consoleLayout = new QVBoxLayout(consolePanel);
    consoleLayout->setContentsMargins(0, 2, 0, 0);
    consoleLayout->setSpacing(3);

    auto* consHdrRow = new QHBoxLayout();
    auto* consHdr = new QLabel(QStringLiteral("CONSOLE & DIAGNOSTICS"), consolePanel);
    consHdr->setProperty("sectionHeader", true);
    m_metricsLabel = new QLabel(QStringLiteral("Ready"), consolePanel);
    m_metricsLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_metricsLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto* jumpErrBtn = new QPushButton(QStringLiteral("Jump to Error"), consolePanel);
    jumpErrBtn->setProperty("compact", true);
    auto* clearConsBtn = new QPushButton(QStringLiteral("Clear"), consolePanel);
    clearConsBtn->setProperty("compact", true);

    consHdrRow->addWidget(consHdr);
    consHdrRow->addSpacing(8);
    consHdrRow->addWidget(m_metricsLabel, 1);
    consHdrRow->addWidget(jumpErrBtn);
    consHdrRow->addWidget(clearConsBtn);
    consoleLayout->addLayout(consHdrRow);

    m_consoleEdit = new QPlainTextEdit(consolePanel);
    m_consoleEdit->setReadOnly(true);
    QFont mono(QStringLiteral("JetBrains Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    m_consoleEdit->setFont(mono);
    m_consoleEdit->setMinimumHeight(44);
    m_consoleEdit->setMaximumHeight(110);
    m_consoleEdit->setPlaceholderText(QStringLiteral("Lua print()/aegisub.debug.out() logs, timing, diff summary, and errors appear here."));
    consoleLayout->addWidget(m_consoleEdit, 1);

    splitter->addWidget(m_modeTabs);
    splitter->addWidget(consolePanel);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 1);
    root->addWidget(splitter, 1);

    m_editDebounceTimer = new QTimer(this);
    m_editDebounceTimer->setSingleShot(true);
    m_editDebounceTimer->setInterval(180);
    connect(m_editDebounceTimer, &QTimer::timeout, this, [this]() {
        emit sourceEdited(currentSourceCode(), m_scriptId);
    });

    connect(m_codeEditor, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_syncingCode) return;
        m_codeEditor->clearErrorLine();
        m_editDebounceTimer->start();
    });

    connect(m_visualBuilder, &VisualLuaBuilderWidget::recipeCompiled, this, [this](const QString& lua, const QString& id) {
        m_scriptId = id.isEmpty() ? QStringLiteral("visual_fx") : id;
        m_syncingCode = true;
        m_codeEditor->setPlainText(lua);
        m_syncingCode = false;
        m_titleLabel->setText(QStringLiteral("%1 (Visual -> .lua)").arg(QString::fromStdString(m_visualBuilder->recipe().name)));
        m_editDebounceTimer->start();
    });

    connect(m_visualBuilder, &VisualLuaBuilderWidget::ejectToCodeModeRequested, this, [this](const QString& lua) {
        m_syncingCode = true;
        m_codeEditor->setPlainText(lua);
        m_syncingCode = false;
        m_modeTabs->setCurrentIndex(0);
        m_codeEditor->setFocus();
    });

    connect(m_livePreviewCheck, &QCheckBox::toggled, this, &LuaStudioPanel::livePreviewToggled);
    connect(m_bypassBtn, &QPushButton::toggled, this, &LuaStudioPanel::bypassPreviewToggled);
    connect(runPrevBtn, &QPushButton::clicked, this, &LuaStudioPanel::previewRequested);
    connect(applySelBtn, &QPushButton::clicked, this, [this]() { emit applyRequested(false); });
    connect(applyAllBtn, &QPushButton::clicked, this, [this]() { emit applyRequested(true); });
    connect(revertBtn, &QPushButton::clicked, this, [this]() { emit revertScriptFxRequested(m_scriptId); });
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        emit saveScriptRequested(m_filePath, currentSourceCode());
    });
    connect(m_cancelBtn, &QPushButton::clicked, this, &LuaStudioPanel::cancelRunRequested);
    connect(jumpErrBtn, &QPushButton::clicked, this, &LuaStudioPanel::handleConsoleClick);
    connect(clearConsBtn, &QPushButton::clicked, m_consoleEdit, &QPlainTextEdit::clear);
}

void LuaStudioPanel::openScriptSource(
    const QString& scriptId,
    const QString& title,
    const QString& filePath,
    const QString& sourceCode,
    bool preferVisualIfEmbedded
) {
    m_scriptId = scriptId.isEmpty() ? QStringLiteral("custom_script") : scriptId;
    m_filePath = filePath;
    m_lastErrorLine = -1;
    m_codeEditor->clearErrorLine();

    m_syncingCode = true;
    m_codeEditor->setPlainText(sourceCode);
    m_syncingCode = false;

    // Detect embedded VisualLuaRecipe metadata for lossless round-trip into Visual Mode
    const auto extracted = automation::extractVisualRecipeFromLua(sourceCode.toStdString());
    if (preferVisualIfEmbedded && extracted.recipe.has_value() && !extracted.codeModifiedManually) {
        m_visualBuilder->setRecipe(*extracted.recipe, false);
        m_modeTabs->setCurrentIndex(1);
        m_titleLabel->setText(QStringLiteral("%1 (Visual Recipe)").arg(title));
    } else {
        m_modeTabs->setCurrentIndex(0);
        m_titleLabel->setText(title);
        if (extracted.embeddedMetadataFound && extracted.codeModifiedManually) {
            m_consoleEdit->setPlainText(QStringLiteral(
                "[INFO] File contains an embedded Takari Visual Recipe, but the Lua code was edited manually — opened in Code Mode to preserve your edits."
            ));
        }
    }

    emit sourceEdited(sourceCode, m_scriptId);
}

void LuaStudioPanel::openVisualRecipe(const automation::VisualLuaRecipe& recipe) {
    m_filePath.clear();
    m_scriptId = QString::fromStdString(recipe.id);
    m_modeTabs->setCurrentIndex(1);
    m_visualBuilder->setRecipe(recipe, true);
}

void LuaStudioPanel::createNewScript() {
    const QString starter = QStringLiteral(
        "script_name = \"New Takari Script\"\n"
        "script_description = \"Custom Automation 4 Lua macro\"\n"
        "script_author = \"User\"\n"
        "script_version = \"1.0\"\n\n"
        "include(\"utils.lua\")\n\n"
        "local P = takari.params({\n"
        "    { id = \"blur\", type = \"float\", label = \"Blur\", min = 0, max = 20, step = 0.2, default = 1.2 },\n"
        "})\n\n"
        "local function run_macro(subs, sel)\n"
        "    for _, i in ipairs(sel) do\n"
        "        local line = subs[i]\n"
        "        if line and line.class == \"dialogue\" and not line.comment then\n"
        "            line.text = string.format(\"{\\\\blur%.1f}%s\", P.blur, line.plain_text)\n"
        "            subs[i] = line\n"
        "        end\n"
        "    end\n"
        "    aegisub.set_undo_point(\"Lua: New Takari Script\")\n"
        "    return sel\n"
        "end\n\n"
        "aegisub.register_macro(script_name, script_description, run_macro)\n"
    );
    openScriptSource(QStringLiteral("new_script"), QStringLiteral("New Script.lua"), QString(), starter, false);
}

void LuaStudioPanel::insertParamsBoilerplate() {
    m_modeTabs->setCurrentIndex(0);
    insertSnippetById(0);
}

void LuaStudioPanel::displayExecutionResult(const automation::LuaExecutionResult& res, bool wasPreview) {
    setRunningState(false);
    QString log = QString::fromStdString(res.outputLog);
    if (!res.ok) {
        m_lastErrorLine = res.errorLine;
        if (res.errorLine > 0) {
            m_codeEditor->setErrorLine(res.errorLine);
        }
        if (!log.isEmpty()) log += QLatin1Char('\n');
        log += QStringLiteral("[ERROR] %1").arg(QString::fromStdString(res.errorMessage));
        m_consoleEdit->setPlainText(log);
        m_metricsLabel->setText(QStringLiteral("Error (line %1) • %2 ms")
                                    .arg(res.errorLine > 0 ? QString::number(res.errorLine) : QStringLiteral("?"))
                                    .arg(res.elapsedMs, 0, 'f', 1));
        return;
    }

    m_lastErrorLine = -1;
    m_codeEditor->clearErrorLine();
    if (res.cancelled) {
        m_metricsLabel->setText(QStringLiteral("Cancelled • %1 ms").arg(res.elapsedMs, 0, 'f', 1));
        return;
    }

    const QString modeStr = wasPreview ? QStringLiteral("Preview OK") : QStringLiteral("Applied");
    m_metricsLabel->setText(QStringLiteral("%1 • %2 ms • %3 line(s), %4 style(s)")
                                .arg(modeStr)
                                .arg(res.elapsedMs, 0, 'f', 1)
                                .arg(res.linesModified)
                                .arg(res.stylesModified));
    if (!log.isEmpty()) log += QLatin1Char('\n');
    log += QStringLiteral("[%1] %2  (%3 ms)")
               .arg(modeStr, QString::fromStdString(res.undoDescription), QString::number(res.elapsedMs, 'f', 1));
    m_consoleEdit->setPlainText(log);
}

void LuaStudioPanel::setRunningState(bool running, const QString& statusText) {
    m_cancelBtn->setVisible(running);
    if (!statusText.isEmpty()) {
        m_metricsLabel->setText(statusText);
    }
}

QString LuaStudioPanel::currentSourceCode() const {
    return m_codeEditor->toPlainText();
}

bool LuaStudioPanel::isLivePreviewEnabled() const noexcept {
    return m_livePreviewCheck && m_livePreviewCheck->isChecked();
}

bool LuaStudioPanel::isPreviewBypassed() const noexcept {
    return m_bypassBtn && m_bypassBtn->isChecked();
}

void LuaStudioPanel::insertSnippetById(int id) {
    QString snip;
    switch (id) {
        case 0:
            snip = QStringLiteral(
                "local P = takari.params({\n"
                "    { id = \"accent\", type = \"color\", label = \"Accent Color\", default = \"#FFB224\" },\n"
                "    { id = \"blur\",   type = \"float\", label = \"Glow Blur\", min = 0, max = 20, step = 0.5, default = 3.5 },\n"
                "})\n"
            );
            break;
        case 1:
            snip = QStringLiteral(
                "include(\"karaskel.lua\")\n"
                "local meta, styles = karaskel.collect_head(subs, false)\n"
                "karaskel.preproc_line(subs, meta, styles, line)\n"
            );
            break;
        case 2:
            snip = QStringLiteral(
                "for k = 1, line.kara.n do\n"
                "    local syl = line.kara[k]\n"
                "    local sx, sy = line.left + syl.center, line.middle\n"
                "end\n"
            );
            break;
        case 3:
            snip = QStringLiteral("\"\\\\t(%d,%d,0.5,\\\\fscx120\\\\fscy120\\\\blur3)\"");
            break;
        case 4:
            snip = QStringLiteral("local shape = takari.vector_shape(\"sparkle\", 8)\n");
            break;
        case 5:
            snip = QStringLiteral(
                "local btn, res = aegisub.dialog.display({\n"
                "    { class = \"label\", label = \"Value:\", x = 0, y = 0, width = 1, height = 1 },\n"
                "    { class = \"floatedit\", name = \"val\", value = 1.0, x = 1, y = 0, width = 2, height = 1 },\n"
                "})\n"
                "if not btn then aegisub.cancel() end\n"
            );
            break;
        case 6:
            snip = QStringLiteral(
                "takari.cleanup_fx(subs, \"my_fx\")\n"
                "takari.archive_source(line, \"my_fx\")\n"
                "takari.emit_fx(out_line, \"my_fx\")\n"
            );
            break;
        default:
            break;
    }
    if (!snip.isEmpty()) {
        m_codeEditor->insertSnippet(snip);
    }
}

void LuaStudioPanel::handleConsoleClick() {
    if (m_lastErrorLine > 0) {
        m_modeTabs->setCurrentIndex(0);
        m_codeEditor->jumpToLine(m_lastErrorLine);
    }
}

} // namespace aegicut::ui

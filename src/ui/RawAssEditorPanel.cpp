#include "ui/RawAssEditorPanel.hpp"

#include "core/OverrideTag.hpp"
#include "ui/UndoCommands.hpp"

#include <QColor>
#include <QHBoxLayout>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextCharFormat>
#include <QVBoxLayout>

#include <algorithm>

namespace aegicut::ui {

AssSyntaxHighlighter::AssSyntaxHighlighter(QTextDocument* parent)
    : QSyntaxHighlighter(parent) {}

void AssSyntaxHighlighter::highlightBlock(const QString& text) {
    QTextCharFormat braceFmt;
    braceFmt.setForeground(QColor(135, 195, 255));
    braceFmt.setFontWeight(QFont::Bold);

    QTextCharFormat tagFmt;
    tagFmt.setForeground(QColor(77, 166, 255));

    QTextCharFormat escapeFmt;
    escapeFmt.setForeground(QColor(198, 120, 221));
    escapeFmt.setFontWeight(QFont::Bold);

    QTextCharFormat errorFmt;
    errorFmt.setForeground(QColor(235, 95, 95));
    errorFmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);

    // Highlight \N, \n, \h escapes
    static const QRegularExpression escapeRe(QStringLiteral(R"(\\[Nnh])"));
    auto escIt = escapeRe.globalMatch(text);
    while (escIt.hasNext()) {
        const auto m = escIt.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), escapeFmt);
    }

    // Highlight {...} blocks
    int pos = 0;
    while (pos < text.size()) {
        const int open = static_cast<int>(text.indexOf(QLatin1Char('{'), pos));
        if (open < 0) {
            break;
        }
        const int close = static_cast<int>(text.indexOf(QLatin1Char('}'), open + 1));
        if (close < 0) {
            setFormat(open, static_cast<int>(text.size()) - open, errorFmt);
            break;
        }
        setFormat(open, 1, braceFmt);
        setFormat(open + 1, close - open - 1, tagFmt);
        setFormat(close, 1, braceFmt);
        pos = close + 1;
    }
}

RawAssEditorPanel::RawAssEditorPanel(
    SubtitleTableModel* model,
    QUndoStack* undoStack,
    QWidget* parent
)
    : QWidget(parent), m_model(model), m_undoStack(undoStack) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Metadata / timing bar + Text / Raw ASS mode toggle
    auto* metaBar = new QHBoxLayout();
    metaBar->setSpacing(6);

    auto* modeGroup = new QButtonGroup(this);
    modeGroup->setExclusive(true);

    m_cleanModeBtn = new QPushButton(QStringLiteral("Text"), this);
    m_cleanModeBtn->setProperty("modeToggle", true);
    m_cleanModeBtn->setCheckable(true);
    m_cleanModeBtn->setChecked(true);
    m_cleanModeBtn->setToolTip(QStringLiteral("Clean Dialogue Editor — edit spoken text without {\\override} clutter (preserves leading style tags)"));

    m_rawModeBtn = new QPushButton(QStringLiteral("Raw ASS"), this);
    m_rawModeBtn->setProperty("modeToggle", true);
    m_rawModeBtn->setCheckable(true);
    m_rawModeBtn->setToolTip(QStringLiteral("Raw ASS Markup Editor — full syntax-highlighted {\\override} tag editing"));

    modeGroup->addButton(m_cleanModeBtn);
    modeGroup->addButton(m_rawModeBtn);

    m_commentCheck = new QCheckBox(QStringLiteral("Comment"), this);

    m_layerSpin = new QSpinBox(this);
    m_layerSpin->setRange(0, 999);
    m_layerSpin->setPrefix(QStringLiteral("L:"));
    m_layerSpin->setFixedWidth(64);

    m_startEdit = new QLineEdit(this);
    m_startEdit->setPlaceholderText(QStringLiteral("0:00:00.00"));
    m_startEdit->setFixedWidth(92);

    m_endEdit = new QLineEdit(this);
    m_endEdit->setPlaceholderText(QStringLiteral("0:00:05.00"));
    m_endEdit->setFixedWidth(92);

    m_styleEdit = new QLineEdit(this);
    m_styleEdit->setPlaceholderText(QStringLiteral("Style"));
    m_styleEdit->setFixedWidth(96);

    m_actorEdit = new QLineEdit(this);
    m_actorEdit->setPlaceholderText(QStringLiteral("Actor"));
    m_actorEdit->setFixedWidth(92);

    m_cpsLabel = new QLabel(QStringLiteral("0.0 CPS"), this);
    m_cpsLabel->setProperty("badge", QStringLiteral("ok"));

    m_validationLabel = new QLabel(QStringLiteral("Tags OK"), this);
    m_validationLabel->setProperty("badge", QStringLiteral("ok"));

    metaBar->addWidget(m_cleanModeBtn);
    metaBar->addWidget(m_rawModeBtn);
    metaBar->addSpacing(4);
    metaBar->addWidget(m_commentCheck);
    metaBar->addWidget(m_layerSpin);
    metaBar->addWidget(m_startEdit);
    metaBar->addWidget(m_endEdit);
    metaBar->addWidget(m_styleEdit);
    metaBar->addWidget(m_actorEdit);
    metaBar->addStretch();
    metaBar->addWidget(m_validationLabel);
    metaBar->addWidget(m_cpsLabel);

    root->addLayout(metaBar);

    // Stacked editor: Page 0 = Clean Dialogue Text, Page 1 = Raw ASS Syntax Editor
    m_editorStack = new QStackedWidget(this);

    m_cleanTextEdit = new QPlainTextEdit(m_editorStack);
    m_cleanTextEdit->setPlaceholderText(QStringLiteral("Type clean subtitle dialogue... (Shift+Enter/Enter = \\N • Tab: Next Line • Esc: Timeline)"));
    m_cleanTextEdit->setMinimumHeight(64);
    m_cleanTextEdit->setMaximumHeight(120);
    m_cleanTextEdit->setUndoRedoEnabled(false);

    m_textEdit = new QPlainTextEdit(m_editorStack);
    m_textEdit->setPlaceholderText(QStringLiteral("Enter raw ASS dialogue and {\\override} tags... (Tab: Next Line • Esc: Timeline)"));
    m_textEdit->setMinimumHeight(64);
    m_textEdit->setMaximumHeight(120);
    // Let application QUndoStack own Undo/Redo so Ctrl+Z / Ctrl+Shift+Z stay 100% consistent
    m_textEdit->setUndoRedoEnabled(false);
    m_highlighter = new AssSyntaxHighlighter(m_textEdit->document());

    m_editorStack->addWidget(m_cleanTextEdit);
    m_editorStack->addWidget(m_textEdit);
    m_editorStack->setCurrentIndex(0);

    root->addWidget(m_editorStack, 1);

    connect(m_cleanModeBtn, &QPushButton::clicked, this, [this]() { setEditorMode(SubtitleEditorMode::CleanText); });
    connect(m_rawModeBtn, &QPushButton::clicked, this, [this]() { setEditorMode(SubtitleEditorMode::RawAss); });
    connect(m_cleanTextEdit, &QPlainTextEdit::textChanged, this, &RawAssEditorPanel::commitCleanTextChange);
    connect(m_textEdit, &QPlainTextEdit::textChanged, this, &RawAssEditorPanel::commitTextChange);
    connect(m_commentCheck, &QCheckBox::toggled, this, [this](bool) { commitMetadataChange(); });
    connect(m_layerSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { commitMetadataChange(); });
    connect(m_startEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);
    connect(m_endEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);
    connect(m_styleEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);
    connect(m_actorEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);

    if (m_model) {
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
            if (row == m_activeRow) {
                refreshFromModel();
            }
        });
        connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
            refreshFromModel();
        });
    }
}

void RawAssEditorPanel::setActiveRow(int row) {
    m_activeRow = row;
    refreshFromModel();
}

void RawAssEditorPanel::setEditorMode(SubtitleEditorMode mode) {
    m_mode = mode;
    if (m_cleanModeBtn && m_rawModeBtn) {
        const QSignalBlocker b1(m_cleanModeBtn);
        const QSignalBlocker b2(m_rawModeBtn);
        m_cleanModeBtn->setChecked(mode == SubtitleEditorMode::CleanText);
        m_rawModeBtn->setChecked(mode == SubtitleEditorMode::RawAss);
    }
    if (m_editorStack) {
        m_editorStack->setCurrentIndex(mode == SubtitleEditorMode::CleanText ? 0 : 1);
    }
}

void RawAssEditorPanel::focusTextEditor(bool selectAll) {
    QPlainTextEdit* editor = activeTextEdit();
    if (!editor || !isEnabled()) {
        return;
    }
    editor->setFocus(Qt::ShortcutFocusReason);
    if (selectAll) {
        editor->selectAll();
    } else {
        auto c = editor->textCursor();
        c.movePosition(QTextCursor::End);
        editor->setTextCursor(c);
    }
}

void RawAssEditorPanel::refreshFromModel() {
    m_syncing = true;
    const QSignalBlocker b1(m_commentCheck);
    const QSignalBlocker b2(m_layerSpin);
    const QSignalBlocker b3(m_startEdit);
    const QSignalBlocker b4(m_endEdit);
    const QSignalBlocker b5(m_styleEdit);
    const QSignalBlocker b6(m_actorEdit);
    const QSignalBlocker b7(m_textEdit);
    const QSignalBlocker b8(m_cleanTextEdit);

    const auto* ev = m_model ? m_model->eventAt(m_activeRow) : nullptr;
    setEnabled(ev != nullptr);
    if (!ev) {
        m_textEdit->clear();
        m_cleanTextEdit->clear();
        m_syncing = false;
        return;
    }

    m_commentCheck->setChecked(ev->type == core::AssEventType::Comment);
    m_layerSpin->setValue(ev->layer);
    m_startEdit->setText(QString::fromStdString(ev->start.toString()));
    m_endEdit->setText(QString::fromStdString(ev->end.toString()));
    m_styleEdit->setText(QString::fromStdString(ev->style));
    m_actorEdit->setText(QString::fromStdString(ev->actor));

    const QString newRaw = QString::fromStdString(ev->text);
    if (m_textEdit->toPlainText() != newRaw) {
        const int oldCursor = m_textEdit->textCursor().position();
        m_textEdit->setPlainText(newRaw);
        auto cursor = m_textEdit->textCursor();
        cursor.setPosition(std::min(oldCursor, static_cast<int>(newRaw.size())));
        m_textEdit->setTextCursor(cursor);
    }

    // Clean text view displays visible dialogue (converts \N to real line breaks for natural editing)
    QString newClean = QString::fromStdString(ev->visibleText());
    newClean.replace(QStringLiteral("\\N"), QStringLiteral("\n"));
    if (m_cleanTextEdit->toPlainText() != newClean) {
        const int oldCursor = m_cleanTextEdit->textCursor().position();
        m_cleanTextEdit->setPlainText(newClean);
        auto cursor = m_cleanTextEdit->textCursor();
        cursor.setPosition(std::min(oldCursor, static_cast<int>(newClean.size())));
        m_cleanTextEdit->setTextCursor(cursor);
    }

    updateStatusIndicators(*ev);
    m_syncing = false;
}

void RawAssEditorPanel::commitCleanTextChange() {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const auto* current = m_model->eventAt(m_activeRow);
    if (!current) {
        return;
    }

    QString clean = m_cleanTextEdit->toPlainText();
    clean.replace(QStringLiteral("\r\n"), QStringLiteral("\\N"));
    clean.replace(QLatin1Char('\n'), QStringLiteral("\\N"));
    clean.replace(QLatin1Char('\r'), QStringLiteral("\\N"));

    // Preserve the leading override block (e.g. {\an8\pos(960,100)\fs64}) cleanly
    std::string leadingBlock;
    const auto rt = current->richText();
    if (!rt.segments().empty() && rt.segments().front().isOverrideBlock) {
        leadingBlock = rt.segments().front().serialize();
    }

    core::AssEvent updated = *current;
    updated.text = leadingBlock + clean.toStdString();
    if (updated.text == current->text) {
        return;
    }

    updateStatusIndicators(updated);
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_activeRow,
        *current,
        updated,
        QStringLiteral("Edit Subtitle Text"),
        EditMergeGroup::RawText
    ));
}

void RawAssEditorPanel::commitTextChange() {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const auto* current = m_model->eventAt(m_activeRow);
    if (!current) {
        return;
    }

    // ASS events are single-line; normalize any accidental newline to \N while preserving exact cursor
    QString raw = m_textEdit->toPlainText();
    const bool hadNewline = raw.contains(QLatin1Char('\n')) || raw.contains(QLatin1Char('\r'));
    const int cursorPos = m_textEdit->textCursor().position();
    if (hadNewline) {
        QString normalized;
        normalized.reserve(raw.size() + 4);
        int adjustedCursor = cursorPos;
        for (int i = 0; i < raw.size(); ++i) {
            if (raw[i] == QLatin1Char('\r') && i + 1 < raw.size() && raw[i + 1] == QLatin1Char('\n')) {
                normalized.append(QStringLiteral("\\N"));
                if (i == cursorPos - 1) {
                    ++adjustedCursor;
                }
                ++i;
            } else if (raw[i] == QLatin1Char('\n') || raw[i] == QLatin1Char('\r')) {
                normalized.append(QStringLiteral("\\N"));
                if (i < cursorPos) {
                    ++adjustedCursor;
                }
            } else {
                normalized.append(raw[i]);
            }
        }
        raw = std::move(normalized);
        m_syncing = true;
        const QSignalBlocker b(m_textEdit);
        m_textEdit->setPlainText(raw);
        auto c = m_textEdit->textCursor();
        c.setPosition(std::clamp(adjustedCursor, 0, static_cast<int>(raw.size())));
        m_textEdit->setTextCursor(c);
        m_syncing = false;
    }

    core::AssEvent updated = *current;
    updated.text = raw.toStdString();
    if (updated.text == current->text) {
        return;
    }

    updateStatusIndicators(updated);
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_activeRow,
        *current,
        updated,
        QStringLiteral("Edit Subtitle Text"),
        EditMergeGroup::RawText
    ));
}

void RawAssEditorPanel::commitMetadataChange() {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const auto* current = m_model->eventAt(m_activeRow);
    if (!current) {
        return;
    }

    core::AssEvent updated = *current;
    updated.type = m_commentCheck->isChecked() ? core::AssEventType::Comment : core::AssEventType::Dialogue;
    updated.layer = m_layerSpin->value();
    bool startInvalid = false;
    bool endInvalid = false;
    if (const auto s = core::AssTime::parseFlexible(m_startEdit->text().toStdString())) {
        updated.start = *s;
    } else {
        startInvalid = true;
    }
    if (const auto e = core::AssTime::parseFlexible(m_endEdit->text().toStdString())) {
        updated.end = *e;
    } else {
        endInvalid = true;
    }
    if (updated.end < updated.start) {
        updated.end = updated.start;
    }
    updated.style = m_styleEdit->text().toStdString();
    updated.actor = m_actorEdit->text().toStdString();

    // Revert malformed or clamped timestamps in the line edits immediately
    if (startInvalid || endInvalid ||
        m_endEdit->text() != QString::fromStdString(updated.end.toString())) {
        m_syncing = true;
        const QSignalBlocker b1(m_startEdit);
        const QSignalBlocker b2(m_endEdit);
        m_startEdit->setText(QString::fromStdString(updated.start.toString()));
        m_endEdit->setText(QString::fromStdString(updated.end.toString()));
        m_syncing = false;
    }

    if (updated.type == current->type &&
        updated.layer == current->layer &&
        updated.start == current->start &&
        updated.end == current->end &&
        updated.style == current->style &&
        updated.actor == current->actor) {
        return;
    }

    updateStatusIndicators(updated);
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_activeRow,
        *current,
        updated,
        QStringLiteral("Edit Line Metadata"),
        EditMergeGroup::Metadata
    ));
}

void RawAssEditorPanel::updateStatusIndicators(const core::AssEvent& ev) {
    auto applyBadge = [](QLabel* lbl, const char* level) {
        if (!lbl) return;
        const QString val = QString::fromLatin1(level);
        if (lbl->property("badge").toString() != val) {
            lbl->setProperty("badge", val);
            if (auto* st = lbl->style()) {
                st->unpolish(lbl);
                st->polish(lbl);
            }
        }
    };

    const double cps = ev.charactersPerSecond();
    m_cpsLabel->setText(QStringLiteral("%1 CPS").arg(cps, 0, 'f', 1));
    if (cps > 20.0) {
        applyBadge(m_cpsLabel, "error");
    } else if (cps > 15.0) {
        applyBadge(m_cpsLabel, "warn");
    } else {
        applyBadge(m_cpsLabel, "ok");
    }

    const auto rt = ev.richText();
    if (rt.hasUnclosedBraces()) {
        m_validationLabel->setText(QStringLiteral("Unclosed '{'"));
        applyBadge(m_validationLabel, "error");
    } else {
        m_validationLabel->setText(QStringLiteral("Tags OK"));
        applyBadge(m_validationLabel, "ok");
    }
}

} // namespace aegicut::ui

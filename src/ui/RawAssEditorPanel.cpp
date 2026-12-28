#include "ui/RawAssEditorPanel.hpp"

#include "core/OverrideTag.hpp"
#include "ui/UndoCommands.hpp"

#include <QColor>
#include <QHBoxLayout>
#include <QRegularExpression>
#include <QSignalBlocker>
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

    // Metadata / timing bar
    auto* metaBar = new QHBoxLayout();
    metaBar->setSpacing(6);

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
    m_styleEdit->setFixedWidth(100);

    m_actorEdit = new QLineEdit(this);
    m_actorEdit->setPlaceholderText(QStringLiteral("Actor"));
    m_actorEdit->setFixedWidth(100);

    m_cpsLabel = new QLabel(QStringLiteral("0.0 CPS"), this);
    m_cpsLabel->setStyleSheet(QStringLiteral("font-weight: 600; padding: 2px 6px; border-radius: 3px; background: #262626;"));

    m_validationLabel = new QLabel(QStringLiteral("Tags OK"), this);
    m_validationLabel->setStyleSheet(QStringLiteral("color: #73C882; font-size: 11px;"));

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

    m_textEdit = new QPlainTextEdit(this);
    m_textEdit->setPlaceholderText(QStringLiteral("Enter ASS dialogue text and {\\override} tags... (Tab: Next Line | Esc: Exit Text)"));
    m_textEdit->setMinimumHeight(64);
    m_textEdit->setMaximumHeight(120);
    // Let application QUndoStack own Undo/Redo so Ctrl+Z / Ctrl+Shift+Z stay 100% consistent
    m_textEdit->setUndoRedoEnabled(false);
    m_highlighter = new AssSyntaxHighlighter(m_textEdit->document());

    root->addWidget(m_textEdit, 1);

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

void RawAssEditorPanel::focusTextEditor(bool selectAll) {
    if (!m_textEdit || !isEnabled()) {
        return;
    }
    m_textEdit->setFocus(Qt::ShortcutFocusReason);
    if (selectAll) {
        m_textEdit->selectAll();
    } else {
        auto c = m_textEdit->textCursor();
        c.movePosition(QTextCursor::End);
        m_textEdit->setTextCursor(c);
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

    const auto* ev = m_model ? m_model->eventAt(m_activeRow) : nullptr;
    setEnabled(ev != nullptr);
    if (!ev) {
        m_textEdit->clear();
        m_syncing = false;
        return;
    }

    m_commentCheck->setChecked(ev->type == core::AssEventType::Comment);
    m_layerSpin->setValue(ev->layer);
    m_startEdit->setText(QString::fromStdString(ev->start.toString()));
    m_endEdit->setText(QString::fromStdString(ev->end.toString()));
    m_styleEdit->setText(QString::fromStdString(ev->style));
    m_actorEdit->setText(QString::fromStdString(ev->actor));

    const QString newText = QString::fromStdString(ev->text);
    if (m_textEdit->toPlainText() != newText) {
        const int oldCursor = m_textEdit->textCursor().position();
        m_textEdit->setPlainText(newText);
        auto cursor = m_textEdit->textCursor();
        cursor.setPosition(std::min(oldCursor, static_cast<int>(newText.size())));
        m_textEdit->setTextCursor(cursor);
    }

    updateStatusIndicators(*ev);
    m_syncing = false;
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
    if (const auto s = core::AssTime::parse(m_startEdit->text().toStdString())) {
        updated.start = *s;
    } else {
        startInvalid = true;
    }
    if (const auto e = core::AssTime::parse(m_endEdit->text().toStdString())) {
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
    const double cps = ev.charactersPerSecond();
    m_cpsLabel->setText(QStringLiteral("%1 CPS").arg(cps, 0, 'f', 1));
    if (cps > 20.0) {
        m_cpsLabel->setStyleSheet(QStringLiteral("color: #EB5F5F; font-weight: 700; padding: 2px 6px; border-radius: 3px; background: #331B1B;"));
    } else if (cps > 15.0) {
        m_cpsLabel->setStyleSheet(QStringLiteral("color: #EBB955; font-weight: 700; padding: 2px 6px; border-radius: 3px; background: #332B1A;"));
    } else {
        m_cpsLabel->setStyleSheet(QStringLiteral("color: #73C882; font-weight: 600; padding: 2px 6px; border-radius: 3px; background: #1B2E1F;"));
    }

    const auto rt = ev.richText();
    if (rt.hasUnclosedBraces()) {
        m_validationLabel->setText(QStringLiteral("Unclosed '{'"));
        m_validationLabel->setStyleSheet(QStringLiteral("color: #EB5F5F; font-weight: 600; font-size: 11px;"));
    } else {
        m_validationLabel->setText(QStringLiteral("Tags OK"));
        m_validationLabel->setStyleSheet(QStringLiteral("color: #73C882; font-size: 11px;"));
    }
}

} // namespace aegicut::ui

#include "ui/widgets/LuaCodeEditor.hpp"

#include <QAbstractItemView>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStringListModel>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

namespace {

class LuaLineNumberArea final : public QWidget {
public:
    explicit LuaLineNumberArea(LuaCodeEditor* editor)
        : QWidget(editor), m_editor(editor) {}

    [[nodiscard]] QSize sizeHint() const override {
        return QSize(m_editor ? m_editor->lineNumberAreaWidth() : 32, 0);
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        if (m_editor) m_editor->paintLineNumberArea(event);
    }

private:
    LuaCodeEditor* m_editor{nullptr};
};

QStringList buildLuaCompletionWords() {
    return {
        QStringLiteral("aegisub.register_macro"),
        QStringLiteral("aegisub.register_filter"),
        QStringLiteral("aegisub.text_extents"),
        QStringLiteral("aegisub.dialog.display"),
        QStringLiteral("aegisub.progress.set"),
        QStringLiteral("aegisub.progress.task"),
        QStringLiteral("aegisub.progress.title"),
        QStringLiteral("aegisub.progress.is_cancelled"),
        QStringLiteral("aegisub.debug.out"),
        QStringLiteral("aegisub.log"),
        QStringLiteral("aegisub.set_undo_point"),
        QStringLiteral("aegisub.cancel"),
        QStringLiteral("aegisub.parse_karaoke_data"),
        QStringLiteral("aegisub.frame_from_ms"),
        QStringLiteral("aegisub.ms_from_frame"),
        QStringLiteral("aegisub.video_size"),
        QStringLiteral("aegisub.keyframes"),
        QStringLiteral("aegisub.project_properties"),
        QStringLiteral("aegisub.file_name"),
        QStringLiteral("aegisub.decode_path"),
        QStringLiteral("aegisub.gettext"),
        QStringLiteral("takari.params"),
        QStringLiteral("takari.param"),
        QStringLiteral("takari.color"),
        QStringLiteral("takari.style_color"),
        QStringLiteral("takari.easing"),
        QStringLiteral("takari.parse_karaoke"),
        QStringLiteral("takari.vector_shape"),
        QStringLiteral("takari.emit_fx"),
        QStringLiteral("takari.archive_source"),
        QStringLiteral("takari.cleanup_fx"),
        QStringLiteral("takari.audio.rms"),
        QStringLiteral("takari.audio.peak"),
        QStringLiteral("takari.audio.band"),
        QStringLiteral("takari.audio.onsets"),
        QStringLiteral("takari.audio.bpm"),
        QStringLiteral("takari.audio.duration"),
        QStringLiteral("karaskel.collect_head"),
        QStringLiteral("karaskel.preproc_line"),
        QStringLiteral("karaskel.preproc_line_text"),
        QStringLiteral("karaskel.preproc_line_size"),
        QStringLiteral("karaskel.preproc_line_pos"),
        QStringLiteral("subs.append"),
        QStringLiteral("subs.insert"),
        QStringLiteral("subs.delete"),
        QStringLiteral("subs.deleterange"),
        QStringLiteral("subs.script_resolution"),
        QStringLiteral("include(\"karaskel.lua\")"),
        QStringLiteral("include(\"utils.lua\")"),
        QStringLiteral("include(\"unicode.lua\")"),
        QStringLiteral("include(\"cleantags.lua\")"),
        QStringLiteral("require(\"aegisub.re\")"),
        QStringLiteral("require(\"aegisub.util\")"),
        QStringLiteral("require(\"aegisub.unicode\")"),
        QStringLiteral("require(\"aegisub.clipboard\")"),
        QStringLiteral("table.copy"),
        QStringLiteral("table.copy_deep"),
        QStringLiteral("table.concat"),
        QStringLiteral("table.insert"),
        QStringLiteral("table.remove"),
        QStringLiteral("string.format"),
        QStringLiteral("string.gsub"),
        QStringLiteral("string.match"),
        QStringLiteral("string.gmatch"),
        QStringLiteral("math.sin"),
        QStringLiteral("math.cos"),
        QStringLiteral("math.floor"),
        QStringLiteral("math.ceil"),
        QStringLiteral("math.max"),
        QStringLiteral("math.min"),
        QStringLiteral("math.abs"),
        QStringLiteral("math.pi"),
        QStringLiteral("interpolate"),
        QStringLiteral("interpolate_color"),
        QStringLiteral("ass_color"),
        QStringLiteral("ass_alpha"),
        QStringLiteral("ass_style_color"),
        QStringLiteral("extract_color"),
        QStringLiteral("play_res_x"),
        QStringLiteral("play_res_y"),
        QStringLiteral("script_name"),
        QStringLiteral("script_description"),
        QStringLiteral("script_author"),
        QStringLiteral("script_version")
    };
}

} // namespace

// ---------------- LuaCodeHighlighter ----------------

LuaCodeHighlighter::LuaCodeHighlighter(QTextDocument* parent)
    : QSyntaxHighlighter(parent) {}

void LuaCodeHighlighter::highlightBlock(const QString& text) {
    QTextCharFormat kwFmt;
    kwFmt.setForeground(QColor(198, 120, 221));
    kwFmt.setFontWeight(QFont::Bold);

    QTextCharFormat apiFmt;
    apiFmt.setForeground(QColor(97, 175, 239));

    QTextCharFormat strFmt;
    strFmt.setForeground(QColor(152, 195, 121));

    QTextCharFormat assTagFmt;
    assTagFmt.setForeground(QColor(255, 178, 36));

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
        R"(\b(aegisub|takari|karaskel|subs|subtitles|styles|selected_lines|active_line|play_res_x|play_res_y|math|string|table|bit|unicode|re|util|include|require|ipairs|pairs|tostring|tonumber|print)\b)"
    ));
    for (auto it = apiRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), apiFmt);
    }

    static const QRegularExpression numRe(QStringLiteral(R"(\b0x[0-9a-fA-F]+\b|\b\d+(\.\d+)?\b)"));
    for (auto it = numRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), numFmt);
    }

    static const QRegularExpression strRe(QStringLiteral(R"("([^"\\]|\\.)*"|'([^'\\]|\\.)*')"));
    for (auto it = strRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), strFmt);
    }

    // Highlight ASS override tags embedded inside Lua strings (e.g. \\pos, \\fscx, \\t)
    static const QRegularExpression assRe(QStringLiteral(R"(\\\\([1-4]?[ca]|an|pos|move|org|clip|iclip|fsc[xy]|fr[xyz]|fa[xy]|bord|shad|blur|be|fad|fade|fs|fn|k[fo]?|t|p\d)\b)"));
    for (auto it = assRe.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), assTagFmt);
    }

    // Multi-line comment state (--[[ ... ]])
    setCurrentBlockState(0);
    qsizetype startIdx = 0;
    if (previousBlockState() != 1) {
        startIdx = text.indexOf(QStringLiteral("--[["));
    }
    while (startIdx >= 0) {
        const qsizetype endIdx = text.indexOf(QStringLiteral("]]"), startIdx + (previousBlockState() == 1 ? 0 : 4));
        qsizetype commentLen = 0;
        if (endIdx < 0) {
            setCurrentBlockState(1);
            commentLen = text.size() - startIdx;
        } else {
            commentLen = endIdx - startIdx + 2;
        }
        setFormat(static_cast<int>(startIdx), static_cast<int>(commentLen), commentFmt);
        if (endIdx < 0) break;
        startIdx = text.indexOf(QStringLiteral("--[["), endIdx + 2);
    }

    // Single-line -- comment (outside multi-line state and outside string literals)
    if (currentBlockState() != 1) {
        QChar activeQuote;
        bool escaped = false;
        for (qsizetype i = 0; i + 1 < text.size(); ++i) {
            const QChar ch = text[i];
            if (!activeQuote.isNull()) {
                if (escaped) {
                    escaped = false;
                } else if (ch == QLatin1Char('\\')) {
                    escaped = true;
                } else if (ch == activeQuote) {
                    activeQuote = QChar();
                }
                continue;
            }
            if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
                activeQuote = ch;
                continue;
            }
            if (ch == QLatin1Char('-') && text[i + 1] == QLatin1Char('-')) {
                if (text.mid(i, 4) != QStringLiteral("--[[")) {
                    setFormat(static_cast<int>(i), static_cast<int>(text.size() - i), commentFmt);
                }
                break;
            }
        }
    }
}

// ---------------- LuaCodeEditor ----------------

LuaCodeEditor::LuaCodeEditor(QWidget* parent)
    : QPlainTextEdit(parent) {
    QFont monoFont(QStringLiteral("JetBrains Mono"));
    monoFont.setStyleHint(QFont::Monospace);
    monoFont.setPointSize(10);
    setFont(monoFont);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4.0);

    m_lineNumberArea = new LuaLineNumberArea(this);
    m_highlighter = new LuaCodeHighlighter(document());

    m_completer = new QCompleter(this);
    m_completer->setModel(new QStringListModel(buildLuaCompletionWords(), m_completer));
    m_completer->setWidget(this);
    m_completer->setCompletionMode(QCompleter::PopupCompletion);
    m_completer->setCaseSensitivity(Qt::CaseInsensitive);
    connect(m_completer, QOverload<const QString&>::of(&QCompleter::activated),
            this, &LuaCodeEditor::insertCompletion);

    connect(this, &QPlainTextEdit::blockCountChanged, this, &LuaCodeEditor::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest, this, &LuaCodeEditor::updateLineNumberArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &LuaCodeEditor::highlightExtraSelections);

    updateLineNumberAreaWidth(0);
    highlightExtraSelections();
}

int LuaCodeEditor::lineNumberAreaWidth() const {
    int digits = 2;
    int maxNum = std::max(1, blockCount());
    while (maxNum >= 10) {
        maxNum /= 10;
        ++digits;
    }
    return 14 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}

void LuaCodeEditor::updateLineNumberAreaWidth(int /*newBlockCount*/) {
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void LuaCodeEditor::updateLineNumberArea(const QRect& rect, int dy) {
    if (dy != 0) {
        m_lineNumberArea->scroll(0, dy);
    } else {
        m_lineNumberArea->update(0, rect.y(), m_lineNumberArea->width(), rect.height());
    }
    if (rect.contains(viewport()->rect())) {
        updateLineNumberAreaWidth(0);
    }
}

void LuaCodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    const QRect cr = contentsRect();
    m_lineNumberArea->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void LuaCodeEditor::paintLineNumberArea(QPaintEvent* event) {
    QPainter p(m_lineNumberArea);
    p.fillRect(event->rect(), QColor(20, 22, 28));
    p.setPen(QColor(38, 41, 50));
    p.drawLine(m_lineNumberArea->width() - 1, event->rect().top(),
               m_lineNumberArea->width() - 1, event->rect().bottom());

    QTextBlock block = firstVisibleBlock();
    int blockNum = block.blockNumber();
    int top = static_cast<int>(std::lround(blockBoundingGeometry(block).translated(contentOffset()).top()));
    int bottom = top + static_cast<int>(std::lround(blockBoundingRect(block).height()));
    const int curBlock = textCursor().blockNumber();

    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const int oneBased = blockNum + 1;
            const QString numStr = QString::number(oneBased);
            if (oneBased == m_errorLine) {
                p.fillRect(0, top, m_lineNumberArea->width() - 1, fontMetrics().height(), QColor(140, 36, 44, 150));
                p.setPen(QColor(255, 130, 130));
            } else if (blockNum == curBlock) {
                p.setPen(QColor(255, 178, 36));
            } else {
                p.setPen(QColor(102, 108, 124));
            }
            p.drawText(0, top, m_lineNumberArea->width() - 6, fontMetrics().height(), Qt::AlignRight, numStr);
        }
        block = block.next();
        top = bottom;
        bottom = top + static_cast<int>(std::lround(blockBoundingRect(block).height()));
        ++blockNum;
    }
}

void LuaCodeEditor::setErrorLine(int oneBasedLine) {
    m_errorLine = oneBasedLine;
    highlightExtraSelections();
    m_lineNumberArea->update();
}

void LuaCodeEditor::clearErrorLine() {
    if (m_errorLine < 0) return;
    m_errorLine = -1;
    highlightExtraSelections();
    m_lineNumberArea->update();
}

void LuaCodeEditor::jumpToLine(int oneBasedLine) {
    if (oneBasedLine <= 0) return;
    QTextBlock blk = document()->findBlockByNumber(std::min(oneBasedLine - 1, std::max(0, blockCount() - 1)));
    if (!blk.isValid()) return;
    QTextCursor tc(blk);
    setTextCursor(tc);
    centerCursor();
    setFocus();
}

void LuaCodeEditor::insertSnippet(const QString& snippet) {
    QTextCursor tc = textCursor();
    tc.insertText(snippet);
    setTextCursor(tc);
    setFocus();
}

void LuaCodeEditor::highlightExtraSelections() {
    QList<QTextEdit::ExtraSelection> extra;
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection curSel;
        curSel.format.setBackground(QColor(34, 38, 48));
        curSel.format.setProperty(QTextFormat::FullWidthSelection, true);
        curSel.cursor = textCursor();
        curSel.cursor.clearSelection();
        extra.append(curSel);
    }
    if (m_errorLine > 0) {
        const QTextBlock errBlk = document()->findBlockByNumber(m_errorLine - 1);
        if (errBlk.isValid()) {
            QTextEdit::ExtraSelection errSel;
            errSel.format.setBackground(QColor(120, 28, 36, 95));
            errSel.format.setProperty(QTextFormat::FullWidthSelection, true);
            errSel.cursor = QTextCursor(errBlk);
            errSel.cursor.clearSelection();
            extra.append(errSel);
        }
    }
    setExtraSelections(extra);
}

void LuaCodeEditor::toggleLineComments() {
    QTextCursor tc = textCursor();
    const int startPos = tc.selectionStart();
    const int endPos = tc.selectionEnd();
    QTextBlock bStart = document()->findBlock(startPos);
    QTextBlock bEnd = document()->findBlock(endPos);

    bool allCommented = true;
    for (QTextBlock b = bStart; b.isValid(); b = b.next()) {
        const QString trimmed = b.text().trimmed();
        if (!trimmed.isEmpty() && !trimmed.startsWith(QStringLiteral("--"))) {
            allCommented = false;
            break;
        }
        if (b == bEnd) break;
    }

    tc.beginEditBlock();
    for (QTextBlock b = bStart; b.isValid(); b = b.next()) {
        QTextCursor lc(b);
        const QString txt = b.text();
        if (allCommented) {
            const qsizetype idx = txt.indexOf(QStringLiteral("--"));
            if (idx >= 0) {
                lc.setPosition(b.position() + static_cast<int>(idx));
                const int removeLen = (idx + 2 < txt.size() && txt[idx + 2] == QLatin1Char(' ')) ? 3 : 2;
                lc.setPosition(b.position() + static_cast<int>(idx) + removeLen, QTextCursor::KeepAnchor);
                lc.removeSelectedText();
            }
        } else {
            lc.setPosition(b.position());
            lc.insertText(QStringLiteral("-- "));
        }
        if (b == bEnd) break;
    }
    tc.endEditBlock();
}

void LuaCodeEditor::indentSelection(bool unindent) {
    QTextCursor tc = textCursor();
    if (!tc.hasSelection() && !unindent) {
        tc.insertText(QStringLiteral("    "));
        return;
    }
    QTextBlock bStart = document()->findBlock(tc.selectionStart());
    QTextBlock bEnd = document()->findBlock(tc.selectionEnd());
    tc.beginEditBlock();
    for (QTextBlock b = bStart; b.isValid(); b = b.next()) {
        QTextCursor lc(b);
        if (unindent) {
            const QString txt = b.text();
            int spaces = 0;
            while (spaces < 4 && spaces < txt.size() && txt[spaces] == QLatin1Char(' ')) {
                ++spaces;
            }
            if (spaces > 0) {
                lc.setPosition(b.position());
                lc.setPosition(b.position() + spaces, QTextCursor::KeepAnchor);
                lc.removeSelectedText();
            }
        } else {
            lc.setPosition(b.position());
            lc.insertText(QStringLiteral("    "));
        }
        if (b == bEnd) break;
    }
    tc.endEditBlock();
}

QString LuaCodeEditor::textUnderCursor() const {
    QTextCursor tc = textCursor();
    const QString line = tc.block().text();
    const int col = tc.positionInBlock();
    int start = col;
    while (start > 0) {
        const QChar ch = line[start - 1];
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('.')) {
            --start;
        } else {
            break;
        }
    }
    return line.mid(start, col - start);
}

void LuaCodeEditor::insertCompletion(const QString& completion) {
    if (!m_completer) return;
    QTextCursor tc = textCursor();
    const QString prefix = m_completer->completionPrefix();
    if (!prefix.isEmpty()) {
        tc.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, static_cast<int>(prefix.size()));
    }
    tc.insertText(completion);
    setTextCursor(tc);
}

void LuaCodeEditor::keyPressEvent(QKeyEvent* event) {
    if (m_completer && m_completer->popup()->isVisible()) {
        switch (event->key()) {
            case Qt::Key_Enter:
            case Qt::Key_Return:
            case Qt::Key_Escape:
            case Qt::Key_Tab:
            case Qt::Key_Backtab:
                event->ignore();
                return;
            default:
                break;
        }
    }

    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Slash) {
        toggleLineComments();
        return;
    }

    if (event->key() == Qt::Key_F5) {
        emit previewShortcutRequested();
        return;
    }

    if ((event->modifiers() & Qt::ControlModifier) &&
        (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        emit applyShortcutRequested();
        return;
    }

    if ((event->modifiers() & Qt::ControlModifier) && event->key() == Qt::Key_Space) {
        if (!m_completer) return;
        const QString prefix = textUnderCursor();
        m_completer->setCompletionPrefix(prefix);
        QRect cr = cursorRect();
        cr.setWidth(m_completer->popup()->sizeHintForColumn(0) +
                    m_completer->popup()->verticalScrollBar()->sizeHint().width() + 24);
        m_completer->complete(cr);
        return;
    }

    if (event->key() == Qt::Key_Tab) {
        indentSelection(false);
        return;
    }
    if (event->key() == Qt::Key_Backtab) {
        indentSelection(true);
        return;
    }

    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        // Auto-indent matching current line (+4 spaces after then/do/function/else)
        const QString curLine = textCursor().block().text();
        QString indent;
        for (const QChar c : curLine) {
            if (c == QLatin1Char(' ') || c == QLatin1Char('\t')) indent.append(c);
            else break;
        }
        const QString trimmed = curLine.trimmed();
        if (trimmed.endsWith(QStringLiteral("then")) ||
            trimmed.endsWith(QStringLiteral("do")) ||
            trimmed.endsWith(QStringLiteral("else")) ||
            trimmed.startsWith(QStringLiteral("function")) ||
            trimmed.endsWith(QLatin1Char('{'))) {
            indent.append(QStringLiteral("    "));
        }
        QPlainTextEdit::keyPressEvent(event);
        textCursor().insertText(indent);
        return;
    }

    QPlainTextEdit::keyPressEvent(event);

    // Auto-popup completion on "." or 3+ character identifier prefix
    const QString prefix = textUnderCursor();
    if (m_completer && (prefix.contains(QLatin1Char('.')) || prefix.size() >= 3)) {
        if (prefix != m_completer->completionPrefix()) {
            m_completer->setCompletionPrefix(prefix);
            m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(0, 0));
        }
        if (m_completer->completionCount() > 0) {
            QRect cr = cursorRect();
            cr.setWidth(m_completer->popup()->sizeHintForColumn(0) +
                        m_completer->popup()->verticalScrollBar()->sizeHint().width() + 24);
            m_completer->complete(cr);
        } else {
            m_completer->popup()->hide();
        }
    } else if (m_completer) {
        m_completer->popup()->hide();
    }
}

} // namespace aegicut::ui

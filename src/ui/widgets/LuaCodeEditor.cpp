#include "ui/widgets/LuaCodeEditor.hpp"

#include <QAbstractItemView>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QKeySequence>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QStringListModel>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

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
        QStringLiteral("takari.audio.available"),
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

constexpr int kStateNormal = 0;
constexpr int kStateLongCommentBase = 1000;
constexpr int kStateLongStringBase = 2000;
constexpr int kMaxBracketLevel = 64;

bool matchLongBracketOpen(const QString& text, qsizetype pos, int& outLevel, qsizetype& outEndPos) {
    const qsizetype len = text.size();
    if (pos >= len || text[pos] != QLatin1Char('[')) {
        return false;
    }
    qsizetype p = pos + 1;
    int level = 0;
    while (p < len && text[p] == QLatin1Char('=')) {
        ++p;
        ++level;
    }
    if (p < len && text[p] == QLatin1Char('[')) {
        outLevel = std::min(level, kMaxBracketLevel);
        outEndPos = p + 1;
        return true;
    }
    return false;
}

qsizetype findLongBracketClose(const QString& text, qsizetype fromPos, int level) {
    const qsizetype len = text.size();
    const int clamped = std::clamp(level, 0, kMaxBracketLevel);
    qsizetype p = fromPos;
    while (p < len) {
        const qsizetype idx = text.indexOf(QLatin1Char(']'), p);
        if (idx < 0) {
            return -1;
        }
        qsizetype q = idx + 1;
        int eqCount = 0;
        while (q < len && text[q] == QLatin1Char('=') && eqCount < clamped) {
            ++q;
            ++eqCount;
        }
        if (eqCount == clamped && q < len && text[q] == QLatin1Char(']')) {
            return idx;
        }
        p = idx + 1;
    }
    return -1;
}

bool isHexDigit(QChar ch) {
    const char16_t u = ch.unicode();
    return (u >= u'0' && u <= u'9') || (u >= u'a' && u <= u'f') || (u >= u'A' && u <= u'F');
}

bool isOpenBracket(QChar ch) {
    return ch == QLatin1Char('(') || ch == QLatin1Char('{') || ch == QLatin1Char('[');
}

bool isCloseBracket(QChar ch) {
    return ch == QLatin1Char(')') || ch == QLatin1Char('}') || ch == QLatin1Char(']');
}

QChar matchingBracketFor(QChar openCh) {
    if (openCh == QLatin1Char('(')) return QLatin1Char(')');
    if (openCh == QLatin1Char('{')) return QLatin1Char('}');
    if (openCh == QLatin1Char('[')) return QLatin1Char(']');
    return QChar();
}

const QSet<QString>& luaKeywords() {
    static const QSet<QString> kws = {
        QStringLiteral("and"), QStringLiteral("break"), QStringLiteral("do"),
        QStringLiteral("else"), QStringLiteral("elseif"), QStringLiteral("end"),
        QStringLiteral("false"), QStringLiteral("for"), QStringLiteral("function"),
        QStringLiteral("if"), QStringLiteral("in"), QStringLiteral("local"),
        QStringLiteral("nil"), QStringLiteral("not"), QStringLiteral("or"),
        QStringLiteral("repeat"), QStringLiteral("return"), QStringLiteral("then"),
        QStringLiteral("true"), QStringLiteral("until"), QStringLiteral("while")
    };
    return kws;
}

const QSet<QString>& luaApiGlobals() {
    static const QSet<QString> apis = {
        QStringLiteral("aegisub"), QStringLiteral("takari"), QStringLiteral("karaskel"),
        QStringLiteral("subs"), QStringLiteral("subtitles"), QStringLiteral("styles"),
        QStringLiteral("selected_lines"), QStringLiteral("active_line"),
        QStringLiteral("play_res_x"), QStringLiteral("play_res_y"),
        QStringLiteral("math"), QStringLiteral("string"), QStringLiteral("table"),
        QStringLiteral("bit"), QStringLiteral("unicode"), QStringLiteral("re"),
        QStringLiteral("util"), QStringLiteral("include"), QStringLiteral("require"),
        QStringLiteral("ipairs"), QStringLiteral("pairs"), QStringLiteral("tostring"),
        QStringLiteral("tonumber"), QStringLiteral("print")
    };
    return apis;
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

    // Highlight ASS override tags strictly inside Lua string literals
    static const QRegularExpression assQuotedRe(QStringLiteral(
        R"(\\\\([1-4]?[ca]|an|pos|move|org|clip|iclip|fsc[xy]|fr[xyz]|fa[xy]|bord|shad|blur|be|fad|fade|fs|fn|k[fo]?|t|p\d)\b)"
    ));
    static const QRegularExpression assLongRe(QStringLiteral(
        R"(\\{1,2}([1-4]?[ca]|an|pos|move|org|clip|iclip|fsc[xy]|fr[xyz]|fa[xy]|bord|shad|blur|be|fad|fade|fs|fn|k[fo]?|t|p\d)\b)"
    ));
    auto highlightAssInStringRange = [&](qsizetype start, qsizetype length, bool isLongString) {
        if (length <= 0) return;
        const QString slice = text.mid(start, length);
        const QRegularExpression& re = isLongString ? assLongRe : assQuotedRe;
        for (auto it = re.globalMatch(slice); it.hasNext();) {
            const auto m = it.next();
            setFormat(
                static_cast<int>(start + m.capturedStart()),
                static_cast<int>(m.capturedLength()),
                assTagFmt
            );
        }
    };

    const qsizetype len = text.size();
    qsizetype i = 0;
    int state = previousBlockState();
    if (state < 0) {
        state = kStateNormal;
    }

    // Resume multi-line long comment (--[=[ ... ]=]) or long string ([=[ ... ]=])
    if (state >= kStateLongCommentBase && state < kStateLongStringBase) {
        const int level = state - kStateLongCommentBase;
        const qsizetype closeIdx = findLongBracketClose(text, 0, level);
        if (closeIdx < 0) {
            setFormat(0, static_cast<int>(len), commentFmt);
            setCurrentBlockState(state);
            return;
        }
        const qsizetype closeEnd = closeIdx + 2 + level;
        setFormat(0, static_cast<int>(closeEnd), commentFmt);
        i = closeEnd;
        state = kStateNormal;
    } else if (state >= kStateLongStringBase) {
        const int level = state - kStateLongStringBase;
        const qsizetype closeIdx = findLongBracketClose(text, 0, level);
        if (closeIdx < 0) {
            setFormat(0, static_cast<int>(len), strFmt);
            highlightAssInStringRange(0, len, true);
            setCurrentBlockState(state);
            return;
        }
        const qsizetype closeEnd = closeIdx + 2 + level;
        setFormat(0, static_cast<int>(closeEnd), strFmt);
        highlightAssInStringRange(0, closeIdx, true);
        i = closeEnd;
        state = kStateNormal;
    }

    const auto& keywords = luaKeywords();
    const auto& apis = luaApiGlobals();

    // Single-pass Lua lexer
    while (i < len) {
        const QChar ch = text[i];

        // 1. Comments: --[=[...]=] or single-line --
        if (ch == QLatin1Char('-') && i + 1 < len && text[i + 1] == QLatin1Char('-')) {
            int level = 0;
            qsizetype openEnd = 0;
            if (matchLongBracketOpen(text, i + 2, level, openEnd)) {
                const qsizetype closeIdx = findLongBracketClose(text, openEnd, level);
                if (closeIdx < 0) {
                    setFormat(static_cast<int>(i), static_cast<int>(len - i), commentFmt);
                    setCurrentBlockState(kStateLongCommentBase + level);
                    return;
                }
                const qsizetype closeEnd = closeIdx + 2 + level;
                setFormat(static_cast<int>(i), static_cast<int>(closeEnd - i), commentFmt);
                i = closeEnd;
                continue;
            }
            setFormat(static_cast<int>(i), static_cast<int>(len - i), commentFmt);
            break;
        }

        // 2. Long string literal: [[...]] or [=[...]=]
        if (ch == QLatin1Char('[')) {
            int level = 0;
            qsizetype openEnd = 0;
            if (matchLongBracketOpen(text, i, level, openEnd)) {
                const qsizetype closeIdx = findLongBracketClose(text, openEnd, level);
                if (closeIdx < 0) {
                    setFormat(static_cast<int>(i), static_cast<int>(len - i), strFmt);
                    highlightAssInStringRange(openEnd, len - openEnd, true);
                    setCurrentBlockState(kStateLongStringBase + level);
                    return;
                }
                const qsizetype closeEnd = closeIdx + 2 + level;
                setFormat(static_cast<int>(i), static_cast<int>(closeEnd - i), strFmt);
                highlightAssInStringRange(openEnd, closeIdx - openEnd, true);
                i = closeEnd;
                continue;
            }
            ++i;
            continue;
        }

        // 3. Quoted string literal: "..." or '...'
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            const qsizetype start = i;
            ++i;
            while (i < len) {
                if (text[i] == QLatin1Char('\\')) {
                    i = std::min(len, i + 2);
                } else if (text[i] == ch) {
                    ++i;
                    break;
                } else {
                    ++i;
                }
            }
            setFormat(static_cast<int>(start), static_cast<int>(i - start), strFmt);
            highlightAssInStringRange(start, i - start, false);
            continue;
        }

        // 4. Identifiers, keywords, and built-in/Takari API globals
        if (ch.isLetter() || ch == QLatin1Char('_')) {
            const qsizetype start = i;
            ++i;
            while (i < len && (text[i].isLetterOrNumber() || text[i] == QLatin1Char('_'))) {
                ++i;
            }
            const QString word = text.mid(start, i - start);
            if (keywords.contains(word)) {
                setFormat(static_cast<int>(start), static_cast<int>(i - start), kwFmt);
            } else if (apis.contains(word)) {
                setFormat(static_cast<int>(start), static_cast<int>(i - start), apiFmt);
            }
            continue;
        }

        // 5. Numeric literals (hex 0x... or decimal/float, avoiding Lua's '..' concat operator)
        if (ch.isDigit() || (ch == QLatin1Char('.') && i + 1 < len && text[i + 1].isDigit())) {
            const qsizetype start = i;
            if (ch == QLatin1Char('0') && i + 1 < len &&
                (text[i + 1] == QLatin1Char('x') || text[i + 1] == QLatin1Char('X'))) {
                i += 2;
                while (i < len && isHexDigit(text[i])) {
                    ++i;
                }
            } else {
                while (i < len && text[i].isDigit()) {
                    ++i;
                }
                if (i < len && text[i] == QLatin1Char('.') &&
                    (i + 1 < len && text[i + 1] != QLatin1Char('.'))) {
                    ++i;
                    while (i < len && text[i].isDigit()) {
                        ++i;
                    }
                }
                if (i < len && (text[i] == QLatin1Char('e') || text[i] == QLatin1Char('E'))) {
                    qsizetype expPos = i + 1;
                    if (expPos < len && (text[expPos] == QLatin1Char('+') || text[expPos] == QLatin1Char('-'))) {
                        ++expPos;
                    }
                    if (expPos < len && text[expPos].isDigit()) {
                        i = expPos + 1;
                        while (i < len && text[i].isDigit()) {
                            ++i;
                        }
                    }
                }
            }
            setFormat(static_cast<int>(start), static_cast<int>(i - start), numFmt);
            continue;
        }

        ++i;
    }

    setCurrentBlockState(kStateNormal);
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

    // Real bracket/brace matching for (), {}, [] (skipping Lua strings & comments)
    const QTextDocument* doc = document();
    const int curPos = textCursor().position();
    const int docLen = std::max(0, doc->characterCount() - 1);
    int targetPos = -1;
    const QChar charBefore = (curPos > 0) ? doc->characterAt(curPos - 1) : QChar();
    const QChar charAt = (curPos < docLen) ? doc->characterAt(curPos) : QChar();
    if (isCloseBracket(charBefore)) {
        targetPos = curPos - 1;
    } else if (isOpenBracket(charAt)) {
        targetPos = curPos;
    } else if (isOpenBracket(charBefore)) {
        targetPos = curPos - 1;
    } else if (isCloseBracket(charAt)) {
        targetPos = curPos;
    }

    if (targetPos >= 0) {
        const int curBlockNum = textCursor().blockNumber();
        const int firstBlockNum = std::max(0, curBlockNum - 250);
        const int lastBlockNum = std::min(std::max(0, blockCount() - 1), curBlockNum + 250);

        QTextBlock blk = doc->findBlockByNumber(firstBlockNum);
        int state = (blk.isValid() && blk.previous().isValid()) ? blk.previous().userState() : kStateNormal;
        if (state < 0) state = kStateNormal;

        std::vector<std::pair<QChar, int>> stack;
        stack.reserve(64);
        bool targetIsCodeBracket = false;
        int matchedPos = -1;

        while (blk.isValid() && blk.blockNumber() <= lastBlockNum) {
            const QString txt = blk.text();
            const qsizetype len = txt.size();
            const int blkBase = blk.position();
            qsizetype i = 0;

            if (state >= kStateLongCommentBase && state < kStateLongStringBase) {
                const int level = state - kStateLongCommentBase;
                const qsizetype closeIdx = findLongBracketClose(txt, 0, level);
                if (closeIdx < 0) {
                    blk = blk.next();
                    continue;
                }
                i = closeIdx + 2 + level;
                state = kStateNormal;
            } else if (state >= kStateLongStringBase) {
                const int level = state - kStateLongStringBase;
                const qsizetype closeIdx = findLongBracketClose(txt, 0, level);
                if (closeIdx < 0) {
                    blk = blk.next();
                    continue;
                }
                i = closeIdx + 2 + level;
                state = kStateNormal;
            }

            while (i < len) {
                const QChar ch = txt[i];
                if (ch == QLatin1Char('-') && i + 1 < len && txt[i + 1] == QLatin1Char('-')) {
                    int level = 0;
                    qsizetype openEnd = 0;
                    if (matchLongBracketOpen(txt, i + 2, level, openEnd)) {
                        const qsizetype closeIdx = findLongBracketClose(txt, openEnd, level);
                        if (closeIdx < 0) {
                            state = kStateLongCommentBase + level;
                            break;
                        }
                        i = closeIdx + 2 + level;
                        continue;
                    }
                    break;
                }
                if (ch == QLatin1Char('[')) {
                    int level = 0;
                    qsizetype openEnd = 0;
                    if (matchLongBracketOpen(txt, i, level, openEnd)) {
                        const qsizetype closeIdx = findLongBracketClose(txt, openEnd, level);
                        if (closeIdx < 0) {
                            state = kStateLongStringBase + level;
                            break;
                        }
                        i = closeIdx + 2 + level;
                        continue;
                    }
                }
                if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
                    ++i;
                    while (i < len) {
                        if (txt[i] == QLatin1Char('\\')) {
                            i = std::min(len, i + 2);
                        } else if (txt[i] == ch) {
                            ++i;
                            break;
                        } else {
                            ++i;
                        }
                    }
                    continue;
                }

                const int absPos = blkBase + static_cast<int>(i);
                if (isOpenBracket(ch)) {
                    if (absPos == targetPos) {
                        targetIsCodeBracket = true;
                    }
                    stack.emplace_back(ch, absPos);
                } else if (isCloseBracket(ch)) {
                    if (absPos == targetPos) {
                        targetIsCodeBracket = true;
                    }
                    if (!stack.empty() && matchingBracketFor(stack.back().first) == ch) {
                        const int openPos = stack.back().second;
                        stack.pop_back();
                        if (openPos == targetPos) {
                            matchedPos = absPos;
                        } else if (absPos == targetPos) {
                            matchedPos = openPos;
                        }
                    }
                }
                ++i;
            }
            blk = blk.next();
        }

        if (targetIsCodeBracket) {
            auto addBracketSel = [&](int pos, bool matched) {
                QTextEdit::ExtraSelection sel;
                sel.cursor = QTextCursor(document());
                sel.cursor.setPosition(pos);
                sel.cursor.setPosition(pos + 1, QTextCursor::KeepAnchor);
                sel.format.setFontWeight(QFont::Bold);
                if (matched) {
                    sel.format.setBackground(QColor(42, 148, 138, 82));
                    sel.format.setForeground(QColor(255, 206, 102));
                } else {
                    sel.format.setBackground(QColor(186, 48, 58, 130));
                    sel.format.setForeground(QColor(255, 178, 184));
                }
                extra.append(sel);
            };
            if (matchedPos >= 0) {
                addBracketSel(targetPos, true);
                addBracketSel(matchedPos, true);
            } else {
                addBracketSel(targetPos, false);
            }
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

bool LuaCodeEditor::event(QEvent* e) {
    if (e && e->type() == QEvent::ShortcutOverride) {
        const auto* ke = static_cast<QKeyEvent*>(e);
        if (ke->matches(QKeySequence::Find) ||
            ((ke->modifiers() == Qt::ControlModifier) &&
             (ke->key() == Qt::Key_F || ke->key() == Qt::Key_H))) {
            e->accept();
            return true;
        }
    }
    return QPlainTextEdit::event(e);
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

    if (event->matches(QKeySequence::Find) ||
        (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_F)) {
        emit findShortcutRequested();
        return;
    }

    if (event->modifiers() == Qt::ControlModifier && event->key() == Qt::Key_H) {
        emit replaceShortcutRequested();
        return;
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
        m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(0, 0));
        if (m_completer->completionCount() > 0) {
            QRect cr = cursorRect();
            cr.setWidth(m_completer->popup()->sizeHintForColumn(0) +
                        m_completer->popup()->verticalScrollBar()->sizeHint().width() + 24);
            m_completer->complete(cr);
        } else {
            m_completer->popup()->hide();
        }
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

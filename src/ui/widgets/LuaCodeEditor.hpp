#pragma once

#include <QCompleter>
#include <QEvent>
#include <QPaintEvent>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QWidget>

namespace aegicut::ui {

class LuaCodeHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    explicit LuaCodeHighlighter(QTextDocument* parent = nullptr);

protected:
    void highlightBlock(const QString& text) override;
};

// Lightweight native Qt Lua IDE editor (zero WebView/Chromium overhead):
//   - Line number gutter + red error-line marker
//   - Current-line subtle highlight + bracket/brace matching
//   - Auto-indent, Tab/Shift+Tab block indent, Ctrl+/ comment toggle
//   - Context-aware QCompleter for aegisub.*, takari.*, karaskel.*, subs.*, and ASS tags
class LuaCodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit LuaCodeEditor(QWidget* parent = nullptr);

    [[nodiscard]] int lineNumberAreaWidth() const;
    void paintLineNumberArea(QPaintEvent* event);

    void setErrorLine(int oneBasedLine);
    void clearErrorLine();
    void jumpToLine(int oneBasedLine);
    void insertSnippet(const QString& snippet);

signals:
    void previewShortcutRequested();
    void applyShortcutRequested();
    void findShortcutRequested();
    void replaceShortcutRequested();

protected:
    bool event(QEvent* e) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void updateLineNumberAreaWidth(int newBlockCount);
    void updateLineNumberArea(const QRect& rect, int dy);
    void highlightExtraSelections();
    void toggleLineComments();
    void indentSelection(bool unindent);
    [[nodiscard]] QString textUnderCursor() const;
    void insertCompletion(const QString& completion);

    QWidget* m_lineNumberArea{nullptr};
    LuaCodeHighlighter* m_highlighter{nullptr};
    QCompleter* m_completer{nullptr};
    int m_errorLine{-1};
};

} // namespace aegicut::ui

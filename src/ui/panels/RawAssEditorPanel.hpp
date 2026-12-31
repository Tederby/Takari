#pragma once

#include "ui/models/SubtitleSelectionModel.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QToolButton>
#include <QUndoStack>
#include <QWidget>

namespace aegicut::ui {

enum class SubtitleEditorMode {
    CleanText,
    RawAss
};

enum class BadgeLevel {
    Ok,
    Warn,
    Error,
    Info
};

// DPI-safe QPainter-drawn status pill inheriting QLabel:
// Size is derived once from worst-case sample font metrics; changing text or color level
// calls ONLY update() — zero unpolish/polish, zero layout reflow.
class FixedBadgeLabel : public QLabel {
    Q_OBJECT

public:
    FixedBadgeLabel(const QString& text, int fixedW, int fixedH, QWidget* parent = nullptr);
    FixedBadgeLabel(const QString& text, const QString& sampleText, QWidget* parent = nullptr);

    void setBadge(const QString& text, BadgeLevel level);
    [[nodiscard]] BadgeLevel badgeLevel() const noexcept { return m_level; }
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    [[nodiscard]] QFont badgeFont() const;
    void recomputeSizeHint();

    QString m_sampleText;
    int m_minW{0};
    int m_minH{0};
    QSize m_cachedSize;
    BadgeLevel m_level{BadgeLevel::Ok};
};

class AssSyntaxHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    explicit AssSyntaxHighlighter(QTextDocument* parent = nullptr);

protected:
    void highlightBlock(const QString& text) override;
};

class RawAssEditorPanel : public QWidget {
    Q_OBJECT

public:
    RawAssEditorPanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setSelectionModel(SubtitleSelectionModel* selectionModel);
    void setActiveRow(int row);
    [[nodiscard]] int activeRow() const noexcept { return m_selectionModel ? m_selectionModel->activeRow() : -1; }
    void refreshFromModel();
    void refreshStyleOptions();
    void focusTextEditor(bool selectAll = false);
    void setEditorMode(SubtitleEditorMode mode);
    [[nodiscard]] SubtitleEditorMode editorMode() const noexcept { return m_mode; }
    void setTranslationReferenceVisible(bool visible);
    [[nodiscard]] bool isTranslationReferenceVisible() const noexcept { return m_showRef; }
    void setSkipCommentsAndEmpty(bool skip);
    [[nodiscard]] bool skipCommentsAndEmpty() const noexcept { return m_skipCommentsAndEmpty; }
    void insertLineBreak();
    [[nodiscard]] bool isMainTextEditor(const QWidget* widget) const noexcept;
    [[nodiscard]] bool hasActiveTextPreedit() const;

signals:
    void styleManagerRequested();
    void editingActiveRowChanged(int sourceRow);
    void skipCommentsAndEmptyChanged(bool skip);
    void insertOriginalRequested();

public:
    // Accessors for headless Qt widget tests
    [[nodiscard]] QPlainTextEdit* textEdit() const noexcept { return m_textEdit; }
    [[nodiscard]] QPlainTextEdit* cleanTextEdit() const noexcept { return m_cleanTextEdit; }
    [[nodiscard]] QPlainTextEdit* activeTextEdit() const noexcept {
        return (m_mode == SubtitleEditorMode::CleanText && m_cleanTextEdit) ? m_cleanTextEdit : m_textEdit;
    }
    [[nodiscard]] QWidget* translationReferencePanel() const noexcept { return m_translationRefPanel; }
    [[nodiscard]] QPlainTextEdit* originalReferenceEdit() const noexcept { return m_originalRefEdit; }
    [[nodiscard]] QLabel* translationReferenceHeader() const noexcept { return m_translationRefHeader; }
    [[nodiscard]] QCheckBox* skipCommentsEmptyCheck() const noexcept { return m_skipCommentsEmptyCheck; }
    [[nodiscard]] QPushButton* insertOriginalButton() const noexcept { return m_insertOriginalBtn; }
    [[nodiscard]] QLineEdit* startEdit() const noexcept { return m_startEdit; }
    [[nodiscard]] QLineEdit* endEdit() const noexcept { return m_endEdit; }
    [[nodiscard]] QComboBox* styleCombo() const noexcept { return m_styleCombo; }
    [[nodiscard]] QLineEdit* styleEdit() const noexcept { return m_styleCombo ? m_styleCombo->lineEdit() : nullptr; }
    [[nodiscard]] QLineEdit* actorEdit() const noexcept { return m_actorEdit; }
    [[nodiscard]] QSpinBox* layerSpin() const noexcept { return m_layerSpin; }
    [[nodiscard]] QCheckBox* commentCheck() const noexcept { return m_commentCheck; }
    [[nodiscard]] QLabel* cpsLabel() const noexcept { return m_cpsLabel; }
    [[nodiscard]] QLabel* validationLabel() const noexcept { return m_validationLabel; }
    [[nodiscard]] QWidget* tagChipBar() const noexcept { return m_tagChipBar; }
    [[nodiscard]] QToolButton* addTagButton() const noexcept { return m_addTagBtn; }
    [[nodiscard]] QStringList tagChipLabels() const;
    bool removeLeadingTag(const QString& tagName, int occurrenceIndex = 0);
    void insertQuickTag(const QString& tagName, const QString& tagValue);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class ActiveCommitSource {
        None = 0,
        RawEdit,
        CleanEdit
    };

    void updateEditingPinState();
    void commitTextChange();
    void commitCleanTextChange();
    void commitMetadataChange();
    void updateStatusIndicators(const core::AssEvent& ev);
    void updateContextStrip();
    void updateTranslationUi();
    void rebuildTagChips(const core::AssEvent* ev);

    SubtitleTableModel* m_model{nullptr};
    SubtitleSelectionModel* m_selectionModel{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int m_pinnedEditingRow{-1};
    bool m_syncing{false};
    ActiveCommitSource m_commitSource{ActiveCommitSource::None};
    bool m_showRef{false};
    bool m_skipCommentsAndEmpty{true};
    SubtitleEditorMode m_mode{SubtitleEditorMode::CleanText};
    QString m_guardNotice;
    QString m_prevLineText;

    QPushButton* m_cleanModeBtn{nullptr};
    QPushButton* m_rawModeBtn{nullptr};
    QPushButton* m_refToggleBtn{nullptr};
    QStackedWidget* m_editorStack{nullptr};
    QCheckBox* m_commentCheck{nullptr};
    QSpinBox* m_layerSpin{nullptr};
    QLineEdit* m_startEdit{nullptr};
    QLineEdit* m_endEdit{nullptr};
    QLabel* m_durationLabel{nullptr};
    QComboBox* m_styleCombo{nullptr};
    QPushButton* m_editStyleBtn{nullptr};
    QLineEdit* m_actorEdit{nullptr};
    QLabel* m_contextStripLabel{nullptr};
    QWidget* m_translationRefPanel{nullptr};
    QLabel* m_translationRefHeader{nullptr};
    QCheckBox* m_skipCommentsEmptyCheck{nullptr};
    QPushButton* m_insertOriginalBtn{nullptr};
    QPlainTextEdit* m_originalRefEdit{nullptr};
    QWidget* m_tagChipBar{nullptr};
    QWidget* m_tagChipContainer{nullptr};
    QHBoxLayout* m_tagChipLayout{nullptr};
    QToolButton* m_addTagBtn{nullptr};
    FixedBadgeLabel* m_cpsLabel{nullptr};
    FixedBadgeLabel* m_cplLabel{nullptr};
    FixedBadgeLabel* m_validationLabel{nullptr};
    QPlainTextEdit* m_cleanTextEdit{nullptr};
    QPlainTextEdit* m_textEdit{nullptr};
    AssSyntaxHighlighter* m_highlighter{nullptr};
};

} // namespace aegicut::ui

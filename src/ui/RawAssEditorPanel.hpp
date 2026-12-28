#pragma once

#include "ui/SubtitleTableModel.hpp"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QSyntaxHighlighter>
#include <QUndoStack>
#include <QWidget>

namespace aegicut::ui {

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

    void setActiveRow(int row);
    void refreshFromModel();
    void focusTextEditor(bool selectAll = false);

    // Accessors for headless Qt widget tests
    [[nodiscard]] QPlainTextEdit* textEdit() const noexcept { return m_textEdit; }
    [[nodiscard]] QLineEdit* startEdit() const noexcept { return m_startEdit; }
    [[nodiscard]] QLineEdit* endEdit() const noexcept { return m_endEdit; }
    [[nodiscard]] QLineEdit* styleEdit() const noexcept { return m_styleEdit; }
    [[nodiscard]] QLineEdit* actorEdit() const noexcept { return m_actorEdit; }
    [[nodiscard]] QSpinBox* layerSpin() const noexcept { return m_layerSpin; }
    [[nodiscard]] QCheckBox* commentCheck() const noexcept { return m_commentCheck; }
    [[nodiscard]] QLabel* cpsLabel() const noexcept { return m_cpsLabel; }
    [[nodiscard]] QLabel* validationLabel() const noexcept { return m_validationLabel; }

private:
    void commitTextChange();
    void commitMetadataChange();
    void updateStatusIndicators(const core::AssEvent& ev);

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int m_activeRow{-1};
    bool m_syncing{false};

    QCheckBox* m_commentCheck{nullptr};
    QSpinBox* m_layerSpin{nullptr};
    QLineEdit* m_startEdit{nullptr};
    QLineEdit* m_endEdit{nullptr};
    QLineEdit* m_styleEdit{nullptr};
    QLineEdit* m_actorEdit{nullptr};
    QLabel* m_cpsLabel{nullptr};
    QLabel* m_validationLabel{nullptr};
    QPlainTextEdit* m_textEdit{nullptr};
    AssSyntaxHighlighter* m_highlighter{nullptr};
};

} // namespace aegicut::ui

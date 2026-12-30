#pragma once

#include "core/AssDocument.hpp"
#include "core/SelectAndSort.hpp"

#include <QDialog>
#include <QString>

#include <vector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTreeWidget;

namespace aegicut::ui {

// 1. Select Lines Dialog (backed by core::applySelectionQuery)
class SelectLinesDialog : public QDialog {
    Q_OBJECT

public:
    explicit SelectLinesDialog(
        const core::AssDocument& doc,
        const std::vector<size_t>& currentSelection,
        QWidget* parent = nullptr
    );

    [[nodiscard]] core::SelectionQuery query() const;
    [[nodiscard]] std::vector<size_t> matchedRows() const;

private:
    const core::AssDocument& m_doc;
    std::vector<size_t> m_currentSelection;
    QComboBox* m_fieldCombo{nullptr};
    QComboBox* m_modeCombo{nullptr};
    QLineEdit* m_patternEdit{nullptr};
    QCheckBox* m_caseCheck{nullptr};
    QCheckBox* m_invertCheck{nullptr};
    QComboBox* m_lineTypeCombo{nullptr};
    QComboBox* m_setOpCombo{nullptr};
};

// 2. Paste Over Dialog (selective field mask)
struct PasteOverFieldMask {
    bool layer{false};
    bool start{false};
    bool end{false};
    bool style{false};
    bool actor{false};
    bool margins{false};
    bool effect{false};
    bool text{true};
};

class PasteOverDialog : public QDialog {
    Q_OBJECT

public:
    explicit PasteOverDialog(QWidget* parent = nullptr);

    [[nodiscard]] PasteOverFieldMask fieldMask() const;

private:
    QCheckBox* m_layerCheck{nullptr};
    QCheckBox* m_startCheck{nullptr};
    QCheckBox* m_endCheck{nullptr};
    QCheckBox* m_styleCheck{nullptr};
    QCheckBox* m_actorCheck{nullptr};
    QCheckBox* m_marginsCheck{nullptr};
    QCheckBox* m_effectCheck{nullptr};
    QCheckBox* m_textCheck{nullptr};
};

// 3. Fonts Collector Dialog (scans [V4+ Styles] and \fn override tags)
class FontsCollectorDialog : public QDialog {
    Q_OBJECT

public:
    explicit FontsCollectorDialog(const core::AssDocument& doc, QWidget* parent = nullptr);

private:
    QTreeWidget* m_fontTree{nullptr};
};

// 4. Attachments Dialog (inspects [Fonts] / [Graphics] sections in AssDocument)
class AttachmentsDialog : public QDialog {
    Q_OBJECT

public:
    explicit AttachmentsDialog(const core::AssDocument& doc, QWidget* parent = nullptr);

private:
    QTreeWidget* m_tree{nullptr};
};

// 5. Source View Dialog (read-only raw .ass inspector + Copy button)
class SourceViewDialog : public QDialog {
    Q_OBJECT

public:
    explicit SourceViewDialog(const core::AssDocument& doc, QWidget* parent = nullptr);

private:
    QPlainTextEdit* m_editor{nullptr};
};

// 6. Statistics Dialog (line counts, styles, total duration, CPS/WPM summary)
class StatisticsDialog : public QDialog {
    Q_OBJECT

public:
    explicit StatisticsDialog(const core::AssDocument& doc, QWidget* parent = nullptr);
};

} // namespace aegicut::ui

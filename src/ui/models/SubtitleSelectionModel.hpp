#pragma once

#include "ui/models/SubtitleTableModel.hpp"

#include <QObject>

#include <set>
#include <vector>

namespace aegicut::ui {

// Single source of truth for subtitle row selection and active row across all panels.
// All views (Grid, Timeline, RawAssEditor, EffectControls, VideoOverlay) read from and write
// to this model instead of maintaining private synchronized selection copies.
class SubtitleSelectionModel : public QObject {
    Q_OBJECT

public:
    explicit SubtitleSelectionModel(SubtitleTableModel* model, QObject* parent = nullptr);

    [[nodiscard]] const std::set<int>& selectedRows() const noexcept { return m_selectedRows; }
    [[nodiscard]] std::vector<int> selectedRowsVector() const;
    [[nodiscard]] int activeRow() const noexcept { return m_activeRow; }
    [[nodiscard]] bool isSelected(int row) const noexcept { return m_selectedRows.contains(row); }
    [[nodiscard]] bool hasSelection() const noexcept { return !m_selectedRows.empty(); }
    [[nodiscard]] bool isExplicitlyDeselected() const noexcept { return m_explicitlyDeselected; }

    void selectRow(int row);
    void setSelection(const std::set<int>& rows, int activeRow = -1);
    void selectAll();
    void clearSelection();
    void reconcileAfterModelChange();

signals:
    void selectionChanged(const std::set<int>& selectedRows, int activeRow);
    void activeRowChanged(int activeRow);

private:
    void applyState(std::set<int> rows, int activeRow, bool explicitlyDeselected);

    SubtitleTableModel* m_model{nullptr};
    std::set<int> m_selectedRows;
    int m_activeRow{-1};
    int m_lastValidActiveRow{0};
    bool m_explicitlyDeselected{false};
};

} // namespace aegicut::ui

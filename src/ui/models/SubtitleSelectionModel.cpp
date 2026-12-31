#include "ui/models/SubtitleSelectionModel.hpp"

#include <algorithm>

namespace aegicut::ui {

SubtitleSelectionModel::SubtitleSelectionModel(SubtitleTableModel* model, QObject* parent)
    : QObject(parent), m_model(model) {
    if (m_model) {
        connect(m_model, &SubtitleTableModel::documentReset, this, &SubtitleSelectionModel::reconcileAfterModelChange);
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, &SubtitleSelectionModel::reconcileAfterModelChange);
    }
}

std::vector<int> SubtitleSelectionModel::selectedRowsVector() const {
    return std::vector<int>(m_selectedRows.begin(), m_selectedRows.end());
}

void SubtitleSelectionModel::selectRow(int row) {
    const int n = m_model ? m_model->rowCount() : 0;
    if (row < 0 || row >= n) {
        clearSelection();
        return;
    }
    applyState({row}, row, false);
}

void SubtitleSelectionModel::setSelection(const std::set<int>& rows, int activeRow) {
    const int n = m_model ? m_model->rowCount() : 0;
    std::set<int> valid;
    for (const int r : rows) {
        if (r >= 0 && r < n) {
            valid.insert(r);
        }
    }

    int resolvedActive = (activeRow >= 0 && activeRow < n) ? activeRow : -1;
    if (resolvedActive >= 0) {
        valid.insert(resolvedActive);
    } else if (!valid.empty()) {
        resolvedActive = *valid.begin();
    }

    applyState(std::move(valid), resolvedActive, valid.empty());
}

void SubtitleSelectionModel::selectAll() {
    const int n = m_model ? m_model->rowCount() : 0;
    if (n <= 0) {
        clearSelection();
        return;
    }
    std::set<int> all;
    for (int i = 0; i < n; ++i) {
        all.insert(i);
    }
    const int nextActive = (m_activeRow >= 0 && m_activeRow < n) ? m_activeRow : 0;
    applyState(std::move(all), nextActive, false);
}

void SubtitleSelectionModel::clearSelection() {
    applyState({}, -1, true);
}

void SubtitleSelectionModel::reconcileAfterModelChange() {
    const int n = m_model ? m_model->rowCount() : 0;
    if (n <= 0) {
        applyState({}, -1, m_explicitlyDeselected);
        return;
    }

    std::set<int> valid;
    for (const int r : m_selectedRows) {
        if (r >= 0 && r < n) {
            valid.insert(r);
        }
    }

    if (!valid.empty()) {
        const int nextActive = (m_activeRow >= 0 && m_activeRow < n && valid.contains(m_activeRow))
                                   ? m_activeRow
                                   : *valid.begin();
        applyState(std::move(valid), nextActive, false);
        return;
    }

    if (!m_explicitlyDeselected) {
        const int fallback = std::clamp(m_lastValidActiveRow, 0, n - 1);
        applyState({fallback}, fallback, false);
    } else {
        applyState({}, -1, true);
    }
}

void SubtitleSelectionModel::applyState(std::set<int> rows, int activeRow, bool explicitlyDeselected) {
    const bool rowsChanged = (rows != m_selectedRows);
    const bool activeChanged = (activeRow != m_activeRow);

    m_explicitlyDeselected = explicitlyDeselected;
    if (!rowsChanged && !activeChanged) {
        return;
    }

    m_selectedRows = std::move(rows);
    m_activeRow = activeRow;
    if (m_activeRow >= 0) {
        m_lastValidActiveRow = m_activeRow;
    }

    emit selectionChanged(m_selectedRows, m_activeRow);
    if (activeChanged) {
        emit activeRowChanged(m_activeRow);
    }
}

} // namespace aegicut::ui

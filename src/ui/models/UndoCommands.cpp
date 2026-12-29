#include "ui/models/UndoCommands.hpp"

namespace aegicut::ui {

EditEventCommand::EditEventCommand(
    SubtitleTableModel* model,
    int row,
    core::AssEvent before,
    core::AssEvent after,
    const QString& description,
    EditMergeGroup mergeGroup,
    QUndoCommand* parent
)
    : QUndoCommand(description, parent),
      m_model(model),
      m_row(row),
      m_before(std::move(before)),
      m_after(std::move(after)),
      m_mergeGroup(mergeGroup) {}

void EditEventCommand::undo() {
    if (m_model) {
        m_model->replaceEvent(m_row, m_before);
    }
}

void EditEventCommand::redo() {
    if (m_model) {
        m_model->replaceEvent(m_row, m_after);
    }
}

int EditEventCommand::id() const {
    return (m_mergeGroup == EditMergeGroup::None) ? -1 : static_cast<int>(m_mergeGroup);
}

bool EditEventCommand::mergeWith(const QUndoCommand* other) {
    if (m_mergeGroup == EditMergeGroup::None || !other || other->id() != id()) {
        return false;
    }
    const auto* otherEdit = dynamic_cast<const EditEventCommand*>(other);
    if (!otherEdit || otherEdit->m_model != m_model || otherEdit->m_row != m_row) {
        return false;
    }
    m_after = otherEdit->m_after;
    return true;
}

BatchEditEventsCommand::BatchEditEventsCommand(
    SubtitleTableModel* model,
    std::vector<RowChange> changes,
    const QString& description,
    EditMergeGroup mergeGroup,
    QUndoCommand* parent
)
    : QUndoCommand(description, parent),
      m_model(model),
      m_changes(std::move(changes)),
      m_mergeGroup(mergeGroup) {}

void BatchEditEventsCommand::undo() {
    if (!m_model) {
        return;
    }
    for (auto it = m_changes.rbegin(); it != m_changes.rend(); ++it) {
        m_model->replaceEvent(it->row, it->before);
    }
}

void BatchEditEventsCommand::redo() {
    if (!m_model) {
        return;
    }
    for (const auto& ch : m_changes) {
        m_model->replaceEvent(ch.row, ch.after);
    }
}

int BatchEditEventsCommand::id() const {
    if (m_mergeGroup == EditMergeGroup::None) {
        return -1;
    }
    return 1000 + static_cast<int>(m_mergeGroup);
}

bool BatchEditEventsCommand::mergeWith(const QUndoCommand* other) {
    if (m_mergeGroup == EditMergeGroup::None || !other || other->id() != id()) {
        return false;
    }
    const auto* otherBatch = dynamic_cast<const BatchEditEventsCommand*>(other);
    if (!otherBatch || otherBatch->m_model != m_model || otherBatch->m_changes.size() != m_changes.size()) {
        return false;
    }
    for (size_t i = 0; i < m_changes.size(); ++i) {
        if (m_changes[i].row != otherBatch->m_changes[i].row) {
            return false;
        }
    }
    for (size_t i = 0; i < m_changes.size(); ++i) {
        m_changes[i].after = otherBatch->m_changes[i].after;
    }
    return true;
}

InsertEventCommand::InsertEventCommand(
    SubtitleTableModel* model,
    int row,
    core::AssEvent event,
    const QString& description,
    QUndoCommand* parent
)
    : QUndoCommand(description, parent),
      m_model(model),
      m_row(row),
      m_event(std::move(event)) {}

void InsertEventCommand::undo() {
    if (m_model) {
        m_model->removeEvent(m_row);
    }
}

void InsertEventCommand::redo() {
    if (m_model) {
        m_model->insertEvent(m_row, m_event);
    }
}

RemoveEventCommand::RemoveEventCommand(
    SubtitleTableModel* model,
    int row,
    const QString& description,
    QUndoCommand* parent
)
    : QUndoCommand(description, parent),
      m_model(model),
      m_row(row) {
    if (m_model) {
        if (const auto* ev = m_model->eventAt(row)) {
            m_removedEvent = *ev;
            m_valid = true;
        }
    }
}

void RemoveEventCommand::undo() {
    if (m_model && m_valid) {
        m_model->insertEvent(m_row, m_removedEvent);
    }
}

void RemoveEventCommand::redo() {
    if (m_model && m_valid) {
        m_model->removeEvent(m_row);
    }
}

DocumentSnapshotCommand::DocumentSnapshotCommand(
    SubtitleTableModel* model,
    core::AssDocument beforeDoc,
    core::AssDocument afterDoc,
    const QString& description,
    QUndoCommand* parent
)
    : QUndoCommand(description, parent),
      m_model(model),
      m_beforeDoc(std::move(beforeDoc)),
      m_afterDoc(std::move(afterDoc)) {}

void DocumentSnapshotCommand::undo() {
    if (m_model) {
        m_model->setDocument(m_beforeDoc);
    }
}

void DocumentSnapshotCommand::redo() {
    if (m_model) {
        m_model->setDocument(m_afterDoc);
    }
}

} // namespace aegicut::ui

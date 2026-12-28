#include "ui/UndoCommands.hpp"

namespace aegicut::ui {

EditEventCommand::EditEventCommand(
    SubtitleTableModel* model,
    int row,
    core::AssEvent before,
    core::AssEvent after,
    const QString& description,
    QUndoCommand* parent
)
    : QUndoCommand(description, parent),
      m_model(model),
      m_row(row),
      m_before(std::move(before)),
      m_after(std::move(after)) {}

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

} // namespace aegicut::ui

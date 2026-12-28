#pragma once

#include "core/AssEvent.hpp"
#include "ui/SubtitleTableModel.hpp"

#include <QString>
#include <QUndoCommand>

namespace aegicut::ui {

class EditEventCommand : public QUndoCommand {
public:
    EditEventCommand(
        SubtitleTableModel* model,
        int row,
        core::AssEvent before,
        core::AssEvent after,
        const QString& description,
        QUndoCommand* parent = nullptr
    );

    void undo() override;
    void redo() override;

private:
    SubtitleTableModel* m_model;
    int m_row;
    core::AssEvent m_before;
    core::AssEvent m_after;
};

class InsertEventCommand : public QUndoCommand {
public:
    InsertEventCommand(
        SubtitleTableModel* model,
        int row,
        core::AssEvent event,
        const QString& description = QStringLiteral("Insert Subtitle Line"),
        QUndoCommand* parent = nullptr
    );

    void undo() override;
    void redo() override;

private:
    SubtitleTableModel* m_model;
    int m_row;
    core::AssEvent m_event;
};

class RemoveEventCommand : public QUndoCommand {
public:
    RemoveEventCommand(
        SubtitleTableModel* model,
        int row,
        const QString& description = QStringLiteral("Delete Subtitle Line"),
        QUndoCommand* parent = nullptr
    );

    void undo() override;
    void redo() override;

private:
    SubtitleTableModel* m_model;
    int m_row;
    core::AssEvent m_removedEvent;
    bool m_valid{false};
};

} // namespace aegicut::ui

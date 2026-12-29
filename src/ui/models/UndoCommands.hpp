#pragma once

#include "core/AssDocument.hpp"
#include "core/AssEvent.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QString>
#include <QUndoCommand>

#include <vector>

namespace aegicut::ui {

enum class EditMergeGroup : int {
    None = 0,
    RawText = 101,
    Metadata = 102,
    Pos = 103,
    ScaleX = 104,
    ScaleY = 105,
    RotationZ = 106,
    FontSize = 107,
    Border = 108,
    Shadow = 109,
    Alignment = 110,
    TimelineDrag = 111,
    FontFamily = 112,
    Spacing = 113,
    Blur = 114,
    Opacity = 115,
    Fade = 116,
    RotationX = 117,
    RotationY = 118,
    Color = 119,
    KaraokeTap = 120,
    Keyframes = 121
};

class EditEventCommand : public QUndoCommand {
public:
    EditEventCommand(
        SubtitleTableModel* model,
        int row,
        core::AssEvent before,
        core::AssEvent after,
        const QString& description,
        EditMergeGroup mergeGroup = EditMergeGroup::None,
        QUndoCommand* parent = nullptr
    );

    void undo() override;
    void redo() override;
    [[nodiscard]] int id() const override;
    bool mergeWith(const QUndoCommand* other) override;

private:
    SubtitleTableModel* m_model;
    int m_row;
    core::AssEvent m_before;
    core::AssEvent m_after;
    EditMergeGroup m_mergeGroup;
};

// In-place multi-row edit command that updates each row via replaceEvent() without resetting
// the QAbstractTableModel — keeps multi-selection 100% persistent across multi-clip typesetting/FX!
class BatchEditEventsCommand : public QUndoCommand {
public:
    struct RowChange {
        int row{-1};
        core::AssEvent before;
        core::AssEvent after;
    };

    BatchEditEventsCommand(
        SubtitleTableModel* model,
        std::vector<RowChange> changes,
        const QString& description,
        EditMergeGroup mergeGroup = EditMergeGroup::None,
        QUndoCommand* parent = nullptr
    );

    void undo() override;
    void redo() override;
    [[nodiscard]] int id() const override;
    bool mergeWith(const QUndoCommand* other) override;

private:
    SubtitleTableModel* m_model;
    std::vector<RowChange> m_changes;
    EditMergeGroup m_mergeGroup;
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

// Atomic multi-line document command for live cuts ([ / Ctrl+K), split-at-markers, etc.
class DocumentSnapshotCommand : public QUndoCommand {
public:
    DocumentSnapshotCommand(
        SubtitleTableModel* model,
        core::AssDocument beforeDoc,
        core::AssDocument afterDoc,
        const QString& description,
        QUndoCommand* parent = nullptr
    );

    void undo() override;
    void redo() override;

private:
    SubtitleTableModel* m_model;
    core::AssDocument m_beforeDoc;
    core::AssDocument m_afterDoc;
};

} // namespace aegicut::ui

#pragma once

#include "core/AssDocument.hpp"

#include <QAbstractTableModel>
#include <QUndoStack>

namespace aegicut::ui {

inline constexpr double kCpsWarnThreshold = 15.0;
inline constexpr double kCpsErrorThreshold = 20.0;

enum class GridTagDisplayMode {
    Clean = 0, // Hide all {...} override blocks (readable dialogue, karaoke looks clean)
    Icon,      // Aegisub-style: replace {...} with compact ◆ glyph
    Raw        // Full raw ASS markup
};

class SubtitleTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        ColIndex = 0,
        ColLayer,
        ColStart,
        ColEnd,
        ColDuration,
        ColStyle,
        ColActor,
        ColCps,
        ColText,
        ColCount
    };

    explicit SubtitleTableModel(QObject* parent = nullptr);

    void setUndoStack(QUndoStack* undoStack) noexcept { m_undoStack = undoStack; }
    void setTagDisplayMode(GridTagDisplayMode mode);
    [[nodiscard]] GridTagDisplayMode tagDisplayMode() const noexcept { return m_tagDisplayMode; }
    void setDocument(core::AssDocument document);
    [[nodiscard]] const core::AssDocument& document() const noexcept { return m_document; }

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    // Document mutation API (used by QUndoCommand)
    [[nodiscard]] const core::AssEvent* eventAt(int row) const noexcept;
    void replaceEvent(int row, const core::AssEvent& event);
    void insertEvent(int row, const core::AssEvent& event);
    void removeEvent(int row);

signals:
    void eventModified(int row);
    void documentReset();

private:
    struct RowDisplayCache {
        QString cleanText;
        QString iconText;
        double cps{0.0};
        bool invalidTiming{false};
        bool unclosedBrace{false};
        bool valid{false};
    };

    const RowDisplayCache& rowCache(int row) const;
    void invalidateRowCache(int row);

    core::AssDocument m_document;
    mutable std::vector<RowDisplayCache> m_rowCache;
    QUndoStack* m_undoStack{nullptr};
    GridTagDisplayMode m_tagDisplayMode{GridTagDisplayMode::Clean};
};

} // namespace aegicut::ui

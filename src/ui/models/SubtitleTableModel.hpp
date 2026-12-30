#pragma once

#include "core/AssDocument.hpp"

#include <QAbstractTableModel>
#include <QUndoStack>

#include <cstdint>
#include <memory>
#include <vector>

namespace aegicut::ui {

inline constexpr double kCpsWarnThreshold = 15.0;
inline constexpr double kCpsErrorThreshold = 20.0;
inline constexpr double kWpmWarnThreshold = 180.0;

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
        ColOriginal,
        ColCount
    };

    explicit SubtitleTableModel(QObject* parent = nullptr);

    void setUndoStack(QUndoStack* undoStack) noexcept { m_undoStack = undoStack; }
    void setTagDisplayMode(GridTagDisplayMode mode);
    [[nodiscard]] GridTagDisplayMode tagDisplayMode() const noexcept { return m_tagDisplayMode; }
    void setDocument(core::AssDocument document);
    [[nodiscard]] const core::AssDocument& document() const noexcept { return m_document; }

    // Translator Side-by-Side Mode & Reference Document
    void setReferenceDocument(std::shared_ptr<const core::AssDocument> refDoc);
    [[nodiscard]] std::shared_ptr<const core::AssDocument> referenceDocument() const noexcept { return m_refDoc; }
    void setTranslatorMode(bool enabled);
    [[nodiscard]] bool isTranslatorMode() const noexcept { return m_translatorMode; }
    void setEditOriginalEnabled(bool enabled);
    [[nodiscard]] bool isEditOriginalEnabled() const noexcept { return m_editOriginalEnabled; }

    // Playhead visibility tinting
    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept { return m_playheadMs; }

    [[nodiscard]] bool isRowOverlapping(int row) const;
    [[nodiscard]] double rowWpm(int row) const;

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
    void translatorModeChanged(bool enabled);

private:
    struct RowDisplayCache {
        QString cleanText;
        QString iconText;
        double cps{0.0};
        double wpm{0.0};
        bool invalidTiming{false};
        bool unclosedBrace{false};
        bool valid{false};
    };

    const RowDisplayCache& rowCache(int row) const;
    void invalidateRowCache(int row);
    void ensureOverlapCache() const;

    core::AssDocument m_document;
    std::shared_ptr<const core::AssDocument> m_refDoc;
    mutable std::vector<RowDisplayCache> m_rowCache;
    mutable std::vector<bool> m_overlapRows;
    mutable bool m_overlapCacheValid{false};
    QUndoStack* m_undoStack{nullptr};
    GridTagDisplayMode m_tagDisplayMode{GridTagDisplayMode::Clean};
    bool m_translatorMode{false};
    bool m_editOriginalEnabled{false};
    int64_t m_playheadMs{-1};
};

} // namespace aegicut::ui

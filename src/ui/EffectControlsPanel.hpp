#pragma once

#include "ui/SubtitleTableModel.hpp"
#include "ui/UndoCommands.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QUndoStack>
#include <QWidget>

#include <array>
#include <functional>
#include <vector>

namespace aegicut::ui {

class EffectControlsPanel : public QWidget {
    Q_OBJECT

public:
    EffectControlsPanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setActiveRow(int row);
    void setSelectedRows(const std::vector<int>& rows, int primaryRow);
    void refreshFromModel();

    // Accessors for headless Qt widget tests
    [[nodiscard]] QLabel* multiClipBanner() const noexcept { return m_multiClipBanner; }
    [[nodiscard]] QCheckBox* posEnabledCheck() const noexcept { return m_posEnabled; }
    [[nodiscard]] QDoubleSpinBox* posXSpin() const noexcept { return m_posX; }
    [[nodiscard]] QDoubleSpinBox* posYSpin() const noexcept { return m_posY; }
    [[nodiscard]] QDoubleSpinBox* scaleXSpin() const noexcept { return m_scaleX; }
    [[nodiscard]] QDoubleSpinBox* scaleYSpin() const noexcept { return m_scaleY; }
    [[nodiscard]] QDoubleSpinBox* rotationZSpin() const noexcept { return m_rotZ; }
    [[nodiscard]] QDoubleSpinBox* fontSizeSpin() const noexcept { return m_fontSize; }
    [[nodiscard]] QDoubleSpinBox* borderSpin() const noexcept { return m_border; }
    [[nodiscard]] QDoubleSpinBox* shadowSpin() const noexcept { return m_shadow; }
    [[nodiscard]] QPushButton* alignmentButton(int an) const noexcept;

private:
    void applyPositionChange();
    void applyScaleXChange();
    void applyScaleYChange();
    void applyRotationChange();
    void applyFontSizeChange();
    void applyBorderChange();
    void applyShadowChange();
    void applyAlignmentChange(int an);
    void commitRichTextMutation(
        const std::function<void(core::AssRichText&)>& mutator,
        const QString& description,
        EditMergeGroup mergeGroup
    );

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int m_activeRow{-1};
    std::vector<int> m_selectedRows;
    bool m_syncing{false};

    QLabel* m_multiClipBanner{nullptr};
    QCheckBox* m_posEnabled{nullptr};
    QDoubleSpinBox* m_posX{nullptr};
    QDoubleSpinBox* m_posY{nullptr};
    QDoubleSpinBox* m_scaleX{nullptr};
    QDoubleSpinBox* m_scaleY{nullptr};
    QDoubleSpinBox* m_rotZ{nullptr};

    QDoubleSpinBox* m_fontSize{nullptr};
    QDoubleSpinBox* m_border{nullptr};
    QDoubleSpinBox* m_shadow{nullptr};

    QButtonGroup* m_alignGroup{nullptr};
    std::array<QPushButton*, 9> m_alignButtons{};
};

} // namespace aegicut::ui

#pragma once

#include "core/AssColor.hpp"
#include "ui/widgets/NleWidgets.hpp"
#include "ui/models/SubtitleTableModel.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWidget>

#include <array>
#include <functional>
#include <vector>

namespace aegicut::ui {

// Clean painted color swatch button (no inline QSS needed; supports mixed multi-clip indicator).
class ColorSwatchButton : public QPushButton {
    Q_OBJECT

public:
    explicit ColorSwatchButton(const QString& label, QWidget* parent = nullptr);

    void setSwatchColor(const QColor& color, bool mixed = false);
    [[nodiscard]] QColor swatchColor() const noexcept { return m_color; }
    [[nodiscard]] bool isMixed() const noexcept { return m_mixed; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_label;
    QColor m_color{Qt::white};
    bool m_mixed{false};
};

class EffectControlsPanel : public QWidget {
    Q_OBJECT

public:
    EffectControlsPanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setActiveRow(int row);
    void setSelectedRows(const std::vector<int>& rows, int primaryRow);
    void refreshFromModel();
    void refreshStyleOptions();

signals:
    void styleManagerRequested();

public:
    // Accessors for headless Qt widget tests
    [[nodiscard]] QLabel* multiClipBanner() const noexcept { return m_multiClipBanner; }
    [[nodiscard]] QComboBox* styleCombo() const noexcept { return m_styleCombo; }
    [[nodiscard]] QFontComboBox* fontCombo() const noexcept { return m_fontCombo; }
    [[nodiscard]] QDoubleSpinBox* fontSizeSpin() const noexcept { return m_fontSize; }
    [[nodiscard]] QPushButton* boldButton() const noexcept { return m_boldBtn; }
    [[nodiscard]] QPushButton* italicButton() const noexcept { return m_italicBtn; }
    [[nodiscard]] QPushButton* underlineButton() const noexcept { return m_underlineBtn; }
    [[nodiscard]] QPushButton* strikeoutButton() const noexcept { return m_strikeBtn; }
    [[nodiscard]] QDoubleSpinBox* spacingSpin() const noexcept { return m_spacing; }
    [[nodiscard]] ColorSwatchButton* primaryColorButton() const noexcept { return m_primaryColorBtn; }
    [[nodiscard]] ColorSwatchButton* secondaryColorButton() const noexcept { return m_secondaryColorBtn; }
    [[nodiscard]] ColorSwatchButton* outlineColorButton() const noexcept { return m_outlineColorBtn; }
    [[nodiscard]] ColorSwatchButton* shadowColorButton() const noexcept { return m_shadowColorBtn; }
    [[nodiscard]] QSpinBox* opacitySpin() const noexcept { return m_opacitySpin; }
    [[nodiscard]] QDoubleSpinBox* borderSpin() const noexcept { return m_border; }
    [[nodiscard]] QDoubleSpinBox* shadowSpin() const noexcept { return m_shadow; }
    [[nodiscard]] QDoubleSpinBox* blurSpin() const noexcept { return m_blur; }
    [[nodiscard]] QSpinBox* fadeInSpin() const noexcept { return m_fadeInSpin; }
    [[nodiscard]] QSpinBox* fadeOutSpin() const noexcept { return m_fadeOutSpin; }
    [[nodiscard]] QCheckBox* posEnabledCheck() const noexcept { return m_posEnabled; }
    [[nodiscard]] QDoubleSpinBox* posXSpin() const noexcept { return m_posX; }
    [[nodiscard]] QDoubleSpinBox* posYSpin() const noexcept { return m_posY; }
    [[nodiscard]] QDoubleSpinBox* scaleXSpin() const noexcept { return m_scaleX; }
    [[nodiscard]] QDoubleSpinBox* scaleYSpin() const noexcept { return m_scaleY; }
    [[nodiscard]] QPushButton* uniformScaleButton() const noexcept { return m_uniformScaleBtn; }
    [[nodiscard]] QDoubleSpinBox* rotationZSpin() const noexcept { return m_rotZ; }
    [[nodiscard]] QDoubleSpinBox* rotationXSpin() const noexcept { return m_rotX; }
    [[nodiscard]] QDoubleSpinBox* rotationYSpin() const noexcept { return m_rotY; }
    [[nodiscard]] QPushButton* alignmentButton(int an) const noexcept;

private:
    void buildTypographySection(QWidget* container, QVBoxLayout* root);
    void buildAppearanceSection(QWidget* container, QVBoxLayout* root);
    void buildTransformSection(QWidget* container, QVBoxLayout* root);
    void buildMotionFadeSection(QWidget* container, QVBoxLayout* root);

    void applyAssignedStyleChange(const QString& styleName);
    void saveCurrentLookAsStyle();
    void applySelectedAnimationPreset();
    void applyFontFamilyChange(const QFont& font);
    void applyFontSizeChange();
    void applyBoldChange(bool checked);
    void applyItalicChange(bool checked);
    void applyUnderlineChange(bool checked);
    void applyStrikeoutChange(bool checked);
    void applySpacingChange();
    void pickAndApplyColor(int channel); // 1=Primary, 2=Secondary, 3=Outline, 4=Shadow
    void applyOpacityChange(int opacityPercent);
    void applyBorderChange();
    void applyShadowChange();
    void applyBlurChange();
    void applyFadeChange(bool updateIn, bool updateOut);
    void applyPositionChange(bool updateX, bool updateY, bool toggleEnabled);
    void applyScaleXChange();
    void applyScaleYChange();
    void applyRotationChange();
    void applyRotationXChange();
    void applyRotationYChange();
    void applyAlignmentChange(int an);
    void resetAllOverrides();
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
    QComboBox* m_styleCombo{nullptr};
    QComboBox* m_animPresetCombo{nullptr};

    CollapsibleSection* m_typoSection{nullptr};
    CollapsibleSection* m_appearanceSection{nullptr};
    CollapsibleSection* m_transformSection{nullptr};
    CollapsibleSection* m_motionFadeSection{nullptr};

    // Typography
    QFontComboBox* m_fontCombo{nullptr};
    QDoubleSpinBox* m_fontSize{nullptr};
    QPushButton* m_boldBtn{nullptr};
    QPushButton* m_italicBtn{nullptr};
    QPushButton* m_underlineBtn{nullptr};
    QPushButton* m_strikeBtn{nullptr};
    QDoubleSpinBox* m_spacing{nullptr};

    // Colors, Opacity & Appearance
    ColorSwatchButton* m_primaryColorBtn{nullptr};
    ColorSwatchButton* m_secondaryColorBtn{nullptr};
    ColorSwatchButton* m_outlineColorBtn{nullptr};
    ColorSwatchButton* m_shadowColorBtn{nullptr};
    QSlider* m_opacitySlider{nullptr};
    QSpinBox* m_opacitySpin{nullptr};
    QDoubleSpinBox* m_border{nullptr};
    QDoubleSpinBox* m_shadow{nullptr};
    QDoubleSpinBox* m_blur{nullptr};

    // Fade Transition
    QSpinBox* m_fadeInSpin{nullptr};
    QSpinBox* m_fadeOutSpin{nullptr};

    // Transform
    QCheckBox* m_posEnabled{nullptr};
    QDoubleSpinBox* m_posX{nullptr};
    QDoubleSpinBox* m_posY{nullptr};
    QDoubleSpinBox* m_scaleX{nullptr};
    QDoubleSpinBox* m_scaleY{nullptr};
    QPushButton* m_uniformScaleBtn{nullptr};
    QDoubleSpinBox* m_rotZ{nullptr};
    QDoubleSpinBox* m_rotX{nullptr};
    QDoubleSpinBox* m_rotY{nullptr};

    // Alignment
    QButtonGroup* m_alignGroup{nullptr};
    std::array<QPushButton*, 9> m_alignButtons{};
};

} // namespace aegicut::ui

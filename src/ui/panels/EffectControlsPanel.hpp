#pragma once

#include "core/AssColor.hpp"
#include "core/KeyframeEngine.hpp"
#include "ui/widgets/NleWidgets.hpp"
#include "ui/models/SubtitleSelectionModel.hpp"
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
#include <initializer_list>
#include <vector>

namespace aegicut::ui {

enum class KeyframeButtonState {
    Inactive = 0, // No keyframe track on this property
    Animated,     // Keyframe track exists; playhead is between keyframes
    AtKeyframe    // Playhead is positioned directly on a keyframe
};

// 3-state custom-painted keyframe diamond stopwatch button (Premiere / After Effects style).
class KeyframeStopwatchButton : public QPushButton {
    Q_OBJECT

public:
    explicit KeyframeStopwatchButton(QWidget* parent = nullptr);

    void setStopwatchState(KeyframeButtonState state);
    [[nodiscard]] KeyframeButtonState stopwatchState() const noexcept { return m_state; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    KeyframeButtonState m_state{KeyframeButtonState::Inactive};
    bool m_hovered{false};
};

// Interactive mini keyframe diamond strip for active clip [0 .. durationMs]
class KeyframeTrackStrip : public QWidget {
    Q_OBJECT

public:
    explicit KeyframeTrackStrip(QWidget* parent = nullptr);

    void setTrackData(const std::vector<core::KeyframePoint>& points, int64_t durationMs, int selectedIdx);
    void setRelativePlayheadMs(int64_t relMs);

signals:
    void keyframeSelected(int index);
    void keyframeMoved(int index, int64_t newTimeMs, bool finalCommit);
    void keyframeAddRequested(int64_t timeMs);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] int msToX(int64_t ms) const noexcept;
    [[nodiscard]] int64_t xToMs(int x) const noexcept;
    [[nodiscard]] int hitTestPoint(const QPoint& pos) const noexcept;

    std::vector<core::KeyframePoint> m_points;
    int64_t m_durationMs{3000};
    int64_t m_relPlayheadMs{0};
    int m_selectedIdx{-1};
    int m_dragIdx{-1};
    int64_t m_dragPreviewMs{0};
};

// Live easing/interpolation curve preview widget
class KeyframeCurvePreview : public QWidget {
    Q_OBJECT

public:
    explicit KeyframeCurvePreview(QWidget* parent = nullptr);

    void setCurve(core::KeyframeEasing easing, double accel);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    core::KeyframeEasing m_easing{core::KeyframeEasing::Linear};
    double m_accel{1.0};
};

class EffectControlsPanel : public QWidget {
    Q_OBJECT

public:
    EffectControlsPanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setSelectionModel(SubtitleSelectionModel* selectionModel);
    void setActiveRow(int row);
    void setSelectedRows(const std::vector<int>& rows, int primaryRow);
    [[nodiscard]] int activeRow() const noexcept { return m_selectionModel ? m_selectionModel->activeRow() : -1; }
    [[nodiscard]] std::vector<int> selectedRows() const {
        return m_selectionModel ? m_selectionModel->selectedRowsVector() : std::vector<int>{};
    }
    void setPlayheadMs(int64_t ms);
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
    [[nodiscard]] QComboBox* keyframePropertyCombo() const noexcept { return m_kfPropCombo; }
    [[nodiscard]] QComboBox* keyframeEasingCombo() const noexcept { return m_kfEasingCombo; }
    [[nodiscard]] KeyframeStopwatchButton* positionKeyframeButton() const noexcept { return m_kfPosStopwatch; }
    [[nodiscard]] KeyframeStopwatchButton* scaleKeyframeButton() const noexcept { return m_kfScaleStopwatch; }
    [[nodiscard]] KeyframeStopwatchButton* rotationKeyframeButton() const noexcept { return m_kfRotStopwatch; }
    [[nodiscard]] KeyframeStopwatchButton* opacityKeyframeButton() const noexcept { return m_kfOpacityStopwatch; }

private:
    void buildTypographySection(QWidget* container, QVBoxLayout* root);
    void buildAppearanceSection(QWidget* container, QVBoxLayout* root);
    void buildTransformSection(QWidget* container, QVBoxLayout* root);
    void buildMotionFadeSection(QWidget* container, QVBoxLayout* root);
    void buildKeyframesSection(QWidget* container, QVBoxLayout* root);

    void refreshKeyframeUi();
    void updateKeyframeStopwatchStates();
    void bakePositionKeyframesToEvents();
    void commitKeyframeTracks(
        const QString& description,
        const std::vector<core::KeyframeProperty>& syncedProps = {}
    );
    void addKeyframeAtPlayhead(int64_t explicitRelMs = -1);
    void removeSelectedKeyframe();
    void clearSelectedTrackKeyframes();
    void applySelectedKeyframeEdits();
    [[nodiscard]] double defaultValueForKeyframeProperty(core::KeyframeProperty prop) const;
    [[nodiscard]] core::KeyframeTrack* findTrack(core::KeyframeProperty prop);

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
    void applyOriginChange(bool updateX, bool updateY, bool toggleEnabled);
    void triggerStopwatchForProperty(core::KeyframeProperty prop, bool pairPositionXY = false);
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
    SubtitleSelectionModel* m_selectionModel{nullptr};
    QUndoStack* m_undoStack{nullptr};
    bool m_syncing{false};

    QLabel* m_multiClipBanner{nullptr};
    QComboBox* m_styleCombo{nullptr};
    QComboBox* m_animPresetCombo{nullptr};

    CollapsibleSection* m_typoSection{nullptr};
    CollapsibleSection* m_appearanceSection{nullptr};
    CollapsibleSection* m_transformSection{nullptr};
    CollapsibleSection* m_motionFadeSection{nullptr};
    CollapsibleSection* m_keyframesSection{nullptr};

    // Keyframes & Interpolation
    int64_t m_playheadMs{0};
    std::vector<core::KeyframeTrack> m_kfTracks;
    int m_selectedKfIndex{-1};
    QComboBox* m_kfPropCombo{nullptr};
    KeyframeTrackStrip* m_kfStrip{nullptr};
    QWidget* m_kfCompatBar{nullptr};
    QLabel* m_kfCompatLabel{nullptr};
    QPushButton* m_kfBakeBtn{nullptr};
    KeyframeCurvePreview* m_kfCurvePreview{nullptr};
    QComboBox* m_kfEasingCombo{nullptr};
    ScrubDoubleSpinBox* m_kfAccelSpin{nullptr};
    ScrubSpinBox* m_kfTimeSpin{nullptr};
    ScrubDoubleSpinBox* m_kfValueSpin{nullptr};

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

    // Transform & Pivot (\org)
    QCheckBox* m_posEnabled{nullptr};
    QDoubleSpinBox* m_posX{nullptr};
    QDoubleSpinBox* m_posY{nullptr};
    QCheckBox* m_orgEnabled{nullptr};
    QDoubleSpinBox* m_orgX{nullptr};
    QDoubleSpinBox* m_orgY{nullptr};
    QDoubleSpinBox* m_scaleX{nullptr};
    QDoubleSpinBox* m_scaleY{nullptr};
    QPushButton* m_uniformScaleBtn{nullptr};
    QDoubleSpinBox* m_rotZ{nullptr};
    QDoubleSpinBox* m_rotX{nullptr};
    QDoubleSpinBox* m_rotY{nullptr};
    KeyframeStopwatchButton* m_kfPosStopwatch{nullptr};
    KeyframeStopwatchButton* m_kfScaleStopwatch{nullptr};
    KeyframeStopwatchButton* m_kfRotStopwatch{nullptr};
    KeyframeStopwatchButton* m_kfOpacityStopwatch{nullptr};

    // Alignment
    QButtonGroup* m_alignGroup{nullptr};
    std::array<QPushButton*, 9> m_alignButtons{};
};

} // namespace aegicut::ui

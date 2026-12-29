#pragma once

#include "core/TimingProcessor.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QSlider>
#include <QTabWidget>

namespace aegicut::ui {

class TimingToolsDialog : public QDialog {
    Q_OBJECT

public:
    enum class ModeTab {
        ShiftTimes = 0,
        PostProcessor = 1
    };

    TimingToolsDialog(
        ModeTab initialTab,
        size_t selectedCount,
        size_t keyframeCount,
        QWidget* parent = nullptr
    );

    [[nodiscard]] ModeTab activeTab() const noexcept;
    [[nodiscard]] core::ShiftTimesOptions shiftOptions() const;
    [[nodiscard]] core::TimingPostProcessOptions postProcessOptions() const;

private:
    QTabWidget* m_tabs{nullptr};

    // Shift Times
    QComboBox* m_shiftUnitCombo{nullptr};
    ScrubSpinBox* m_shiftAmountSpin{nullptr};
    QComboBox* m_shiftScopeCombo{nullptr};
    QComboBox* m_shiftTargetCombo{nullptr};

    // Post-Processor
    QCheckBox* m_leadInCheck{nullptr};
    ScrubSpinBox* m_leadInSpin{nullptr};
    QCheckBox* m_leadOutCheck{nullptr};
    ScrubSpinBox* m_leadOutSpin{nullptr};
    QCheckBox* m_adjCheck{nullptr};
    ScrubSpinBox* m_adjThreshSpin{nullptr};
    QSlider* m_adjBiasSlider{nullptr};
    QLabel* m_adjBiasLabel{nullptr};
    QCheckBox* m_kfCheck{nullptr};
    ScrubSpinBox* m_kfStartBeforeSpin{nullptr};
    ScrubSpinBox* m_kfStartAfterSpin{nullptr};
    ScrubSpinBox* m_kfEndBeforeSpin{nullptr};
    ScrubSpinBox* m_kfEndAfterSpin{nullptr};
    QCheckBox* m_ppSelectedOnlyCheck{nullptr};
};

} // namespace aegicut::ui

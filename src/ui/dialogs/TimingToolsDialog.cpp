#include "ui/dialogs/TimingToolsDialog.hpp"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

namespace aegicut::ui {

TimingToolsDialog::TimingToolsDialog(
    ModeTab initialTab,
    size_t selectedCount,
    size_t keyframeCount,
    QWidget* parent
)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Timing Tools — Shift Times & Post-Processor"));
    resize(480, 400);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    m_tabs = new QTabWidget(this);

    // ===== TAB 1: SHIFT TIMES =====
    auto* shiftPage = new QWidget(m_tabs);
    auto* shiftForm = new QFormLayout(shiftPage);
    shiftForm->setContentsMargins(12, 12, 12, 12);
    shiftForm->setSpacing(8);

    m_shiftUnitCombo = new QComboBox(shiftPage);
    m_shiftUnitCombo->addItem(QStringLiteral("Milliseconds (ms)"), false);
    m_shiftUnitCombo->addItem(QStringLiteral("Video Frames"), true);

    m_shiftAmountSpin = new ScrubSpinBox(shiftPage);
    m_shiftAmountSpin->setRange(-3600000, 3600000);
    m_shiftAmountSpin->setSingleStep(100);
    m_shiftAmountSpin->setValue(0);
    m_shiftAmountSpin->setSuffix(QStringLiteral(" ms"));
    connect(m_shiftUnitCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        const bool byFrames = m_shiftUnitCombo->currentData().toBool();
        m_shiftAmountSpin->setSuffix(byFrames ? QStringLiteral(" f") : QStringLiteral(" ms"));
        m_shiftAmountSpin->setSingleStep(byFrames ? 1 : 100);
    });

    m_shiftScopeCombo = new QComboBox(shiftPage);
    m_shiftScopeCombo->addItem(QStringLiteral("All Lines"), static_cast<int>(core::ShiftScope::AllRows));
    m_shiftScopeCombo->addItem(QStringLiteral("Selected Lines (%1)").arg(selectedCount), static_cast<int>(core::ShiftScope::SelectedRows));
    m_shiftScopeCombo->addItem(QStringLiteral("Selection Onward"), static_cast<int>(core::ShiftScope::SelectionOnward));

    m_shiftTargetCombo = new QComboBox(shiftPage);
    m_shiftTargetCombo->addItem(QStringLiteral("Start and End Times"), static_cast<int>(core::ShiftTarget::Both));
    m_shiftTargetCombo->addItem(QStringLiteral("Start Time Only"), static_cast<int>(core::ShiftTarget::StartOnly));
    m_shiftTargetCombo->addItem(QStringLiteral("End Time Only"), static_cast<int>(core::ShiftTarget::EndOnly));

    shiftForm->addRow(QStringLiteral("Unit"), m_shiftUnitCombo);
    shiftForm->addRow(QStringLiteral("Offset (+/-)"), m_shiftAmountSpin);
    shiftForm->addRow(QStringLiteral("Affect"), m_shiftScopeCombo);
    shiftForm->addRow(QStringLiteral("Times"), m_shiftTargetCombo);

    // ===== TAB 2: 3-STAGE TIMING POST-PROCESSOR =====
    auto* ppPage = new QWidget(m_tabs);
    auto* ppRoot = new QVBoxLayout(ppPage);
    ppRoot->setContentsMargins(12, 10, 12, 10);
    ppRoot->setSpacing(8);

    // Quick 1-click Presets
    auto* presetRow = new QHBoxLayout();
    presetRow->setSpacing(5);
    auto* animePresetBtn = new QPushButton(QStringLiteral("Anime Dialogue Polish"), ppPage);
    animePresetBtn->setProperty("compact", true);
    auto* kfOnlyBtn = new QPushButton(QStringLiteral("Keyframe Snap Only"), ppPage);
    kfOnlyBtn->setProperty("compact", true);
    auto* gapsOnlyBtn = new QPushButton(QStringLiteral("Close Short Gaps"), ppPage);
    gapsOnlyBtn->setProperty("compact", true);
    presetRow->addWidget(animePresetBtn);
    presetRow->addWidget(kfOnlyBtn);
    presetRow->addWidget(gapsOnlyBtn);
    presetRow->addStretch();
    ppRoot->addLayout(presetRow);

    auto* ppForm = new QFormLayout();
    ppForm->setSpacing(6);

    auto* leadRow = new QHBoxLayout();
    m_leadInCheck = new QCheckBox(QStringLiteral("Lead-in"), ppPage);
    m_leadInCheck->setChecked(true);
    m_leadInSpin = new ScrubSpinBox(ppPage);
    m_leadInSpin->setRange(0, 1000);
    m_leadInSpin->setValue(80);
    m_leadInSpin->setSuffix(QStringLiteral(" ms"));
    m_leadOutCheck = new QCheckBox(QStringLiteral("Lead-out"), ppPage);
    m_leadOutCheck->setChecked(true);
    m_leadOutSpin = new ScrubSpinBox(ppPage);
    m_leadOutSpin->setRange(0, 1000);
    m_leadOutSpin->setValue(120);
    m_leadOutSpin->setSuffix(QStringLiteral(" ms"));
    leadRow->addWidget(m_leadInCheck);
    leadRow->addWidget(m_leadInSpin);
    leadRow->addSpacing(8);
    leadRow->addWidget(m_leadOutCheck);
    leadRow->addWidget(m_leadOutSpin);
    ppForm->addRow(QStringLiteral("1. Lead"), leadRow);

    auto* adjRow = new QHBoxLayout();
    m_adjCheck = new QCheckBox(QStringLiteral("Close gaps <="), ppPage);
    m_adjCheck->setChecked(true);
    m_adjThreshSpin = new ScrubSpinBox(ppPage);
    m_adjThreshSpin->setRange(0, 2000);
    m_adjThreshSpin->setValue(300);
    m_adjThreshSpin->setSuffix(QStringLiteral(" ms"));
    adjRow->addWidget(m_adjCheck);
    adjRow->addWidget(m_adjThreshSpin);
    adjRow->addStretch();
    ppForm->addRow(QStringLiteral("2. Adjacent"), adjRow);

    auto* biasRow = new QHBoxLayout();
    m_adjBiasSlider = new QSlider(Qt::Horizontal, ppPage);
    m_adjBiasSlider->setRange(0, 100);
    m_adjBiasSlider->setValue(80);
    m_adjBiasLabel = new QLabel(QStringLiteral("80%"), ppPage);
    m_adjBiasLabel->setFixedWidth(36);
    connect(m_adjBiasSlider, &QSlider::valueChanged, this, [this](int v) {
        m_adjBiasLabel->setText(QStringLiteral("%1%").arg(v));
    });
    biasRow->addWidget(m_adjBiasSlider, 1);
    biasRow->addWidget(m_adjBiasLabel);
    ppForm->addRow(QStringLiteral("Bias"), biasRow);

    m_kfCheck = new QCheckBox(
        QStringLiteral("Snap to video keyframes (%1 loaded)").arg(keyframeCount),
        ppPage
    );
    m_kfCheck->setChecked(keyframeCount > 0);
    m_kfCheck->setEnabled(keyframeCount > 0);
    ppForm->addRow(QStringLiteral("3. Keyframes"), m_kfCheck);

    auto* kfRow1 = new QHBoxLayout();
    m_kfStartBeforeSpin = new ScrubSpinBox(ppPage);
    m_kfStartBeforeSpin->setRange(0, 1000);
    m_kfStartBeforeSpin->setValue(150);
    m_kfStartBeforeSpin->setPrefix(QStringLiteral("Start -"));
    m_kfStartBeforeSpin->setSuffix(QStringLiteral(" ms"));
    m_kfStartAfterSpin = new ScrubSpinBox(ppPage);
    m_kfStartAfterSpin->setRange(0, 1000);
    m_kfStartAfterSpin->setValue(150);
    m_kfStartAfterSpin->setPrefix(QStringLiteral("Start +"));
    m_kfStartAfterSpin->setSuffix(QStringLiteral(" ms"));
    kfRow1->addWidget(m_kfStartBeforeSpin, 1);
    kfRow1->addWidget(m_kfStartAfterSpin, 1);
    ppForm->addRow(QStringLiteral("KF Start"), kfRow1);

    auto* kfRow2 = new QHBoxLayout();
    m_kfEndBeforeSpin = new ScrubSpinBox(ppPage);
    m_kfEndBeforeSpin->setRange(0, 1000);
    m_kfEndBeforeSpin->setValue(250);
    m_kfEndBeforeSpin->setPrefix(QStringLiteral("End -"));
    m_kfEndBeforeSpin->setSuffix(QStringLiteral(" ms"));
    m_kfEndAfterSpin = new ScrubSpinBox(ppPage);
    m_kfEndAfterSpin->setRange(0, 1000);
    m_kfEndAfterSpin->setValue(200);
    m_kfEndAfterSpin->setPrefix(QStringLiteral("End +"));
    m_kfEndAfterSpin->setSuffix(QStringLiteral(" ms"));
    kfRow2->addWidget(m_kfEndBeforeSpin, 1);
    kfRow2->addWidget(m_kfEndAfterSpin, 1);
    ppForm->addRow(QStringLiteral("KF End"), kfRow2);

    m_ppSelectedOnlyCheck = new QCheckBox(QStringLiteral("Apply only to selected lines (%1)").arg(selectedCount), ppPage);
    m_ppSelectedOnlyCheck->setChecked(false);
    ppForm->addRow(QString(), m_ppSelectedOnlyCheck);

    ppRoot->addLayout(ppForm);
    ppRoot->addStretch();

    connect(animePresetBtn, &QPushButton::clicked, this, [this, keyframeCount]() {
        m_leadInCheck->setChecked(true); m_leadInSpin->setValue(80);
        m_leadOutCheck->setChecked(true); m_leadOutSpin->setValue(120);
        m_adjCheck->setChecked(true); m_adjThreshSpin->setValue(300); m_adjBiasSlider->setValue(80);
        m_kfCheck->setChecked(keyframeCount > 0);
    });
    connect(kfOnlyBtn, &QPushButton::clicked, this, [this, keyframeCount]() {
        m_leadInCheck->setChecked(false); m_leadOutCheck->setChecked(false);
        m_adjCheck->setChecked(false);
        m_kfCheck->setChecked(keyframeCount > 0);
    });
    connect(gapsOnlyBtn, &QPushButton::clicked, this, [this]() {
        m_leadInCheck->setChecked(false); m_leadOutCheck->setChecked(false);
        m_adjCheck->setChecked(true); m_adjThreshSpin->setValue(350); m_adjBiasSlider->setValue(80);
        m_kfCheck->setChecked(false);
    });

    m_tabs->addTab(shiftPage, QStringLiteral("Shift Times"));
    m_tabs->addTab(ppPage, QStringLiteral("Timing Post-Processor"));
    m_tabs->setCurrentIndex(static_cast<int>(initialTab));

    root->addWidget(m_tabs, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

TimingToolsDialog::ModeTab TimingToolsDialog::activeTab() const noexcept {
    return (m_tabs && m_tabs->currentIndex() == 1) ? ModeTab::PostProcessor : ModeTab::ShiftTimes;
}

core::ShiftTimesOptions TimingToolsDialog::shiftOptions() const {
    core::ShiftTimesOptions opt;
    opt.byFrames = m_shiftUnitCombo->currentData().toBool();
    if (opt.byFrames) {
        opt.frameDelta = m_shiftAmountSpin->value();
    } else {
        opt.deltaMs = m_shiftAmountSpin->value();
    }
    opt.scope = static_cast<core::ShiftScope>(m_shiftScopeCombo->currentData().toInt());
    opt.target = static_cast<core::ShiftTarget>(m_shiftTargetCombo->currentData().toInt());
    return opt;
}

core::TimingPostProcessOptions TimingToolsDialog::postProcessOptions() const {
    core::TimingPostProcessOptions opt;
    opt.enableLeadIn = m_leadInCheck->isChecked();
    opt.leadInMs = m_leadInSpin->value();
    opt.enableLeadOut = m_leadOutCheck->isChecked();
    opt.leadOutMs = m_leadOutSpin->value();
    opt.enableAdjacentBias = m_adjCheck->isChecked();
    opt.adjacentThresholdMs = m_adjThreshSpin->value();
    opt.adjacentBias = static_cast<double>(m_adjBiasSlider->value()) / 100.0;
    opt.enableKeyframeSnap = m_kfCheck->isChecked();
    opt.kfStartsBeforeMs = m_kfStartBeforeSpin->value();
    opt.kfStartsAfterMs = m_kfStartAfterSpin->value();
    opt.kfEndsBeforeMs = m_kfEndBeforeSpin->value();
    opt.kfEndsAfterMs = m_kfEndAfterSpin->value();
    opt.selectedOnly = m_ppSelectedOnlyCheck->isChecked();
    return opt;
}

} // namespace aegicut::ui

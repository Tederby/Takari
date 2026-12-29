#include "ui/panels/EffectControlsPanel.hpp"

#include "core/KaraokeFxEngine.hpp"

#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QSizePolicy>
#include <QVBoxLayout>

namespace aegicut::ui {

void EffectControlsPanel::buildTypographySection(QWidget* container, QVBoxLayout* root) {
    // 1. Typography Section (Collapsible NLE disclosure)
    m_typoSection = new CollapsibleSection(QStringLiteral("Typography"), true, container);
    auto* typoBody = new QWidget(m_typoSection);
    auto* typoForm = new QFormLayout(typoBody);
    typoForm->setContentsMargins(8, 6, 8, 8);
    typoForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    typoForm->setHorizontalSpacing(8);
    typoForm->setVerticalSpacing(5);

    m_fontCombo = new QFontComboBox(typoBody);
    m_fontCombo->setEditable(true);
    m_fontCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_fontCombo->setMinimumContentsLength(10);
    m_fontCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    installWheelScrollGuard(m_fontCombo);
    typoForm->addRow(QStringLiteral("Font"), m_fontCombo);

    auto* sizeStyleRow = new QHBoxLayout();
    sizeStyleRow->setSpacing(3);
    auto* fontSizeScrub = new ScrubDoubleSpinBox(typoBody);
    fontSizeScrub->setScrubSensitivity(0.4);
    m_fontSize = fontSizeScrub;
    m_fontSize->setRange(4.0, 400.0);
    m_fontSize->setDecimals(1);
    m_fontSize->setValue(48.0);
    m_fontSize->setToolTip(QStringLiteral("Font Size (\\fs) — drag horizontally to scrub, click to type"));

    auto makeFmtBtn = [&](const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, typoBody);
        b->setCheckable(true);
        b->setProperty("compact", true);
        b->setFixedSize(24, 22);
        b->setToolTip(tip);
        return b;
    };
    m_boldBtn = makeFmtBtn(QStringLiteral("B"), QStringLiteral("Bold (\\b1 / \\b0)"));
    m_italicBtn = makeFmtBtn(QStringLiteral("I"), QStringLiteral("Italic (\\i1 / \\i0)"));
    m_underlineBtn = makeFmtBtn(QStringLiteral("U"), QStringLiteral("Underline (\\u1 / \\u0)"));
    m_strikeBtn = makeFmtBtn(QStringLiteral("S"), QStringLiteral("Strikeout (\\s1 / \\s0)"));

    sizeStyleRow->addWidget(m_fontSize, 1);
    sizeStyleRow->addWidget(m_boldBtn);
    sizeStyleRow->addWidget(m_italicBtn);
    sizeStyleRow->addWidget(m_underlineBtn);
    sizeStyleRow->addWidget(m_strikeBtn);
    typoForm->addRow(QStringLiteral("Size"), sizeStyleRow);

    auto* spacingScrub = new ScrubDoubleSpinBox(typoBody);
    spacingScrub->setScrubSensitivity(0.2);
    m_spacing = spacingScrub;
    m_spacing->setRange(-20.0, 100.0);
    m_spacing->setDecimals(1);
    m_spacing->setSuffix(QStringLiteral(" px"));
    m_spacing->setValue(0.0);
    m_spacing->setToolTip(QStringLiteral("Letter Tracking / Spacing (\\fsp) — drag to scrub"));
    typoForm->addRow(QStringLiteral("Track"), m_spacing);

    m_typoSection->setContentWidget(typoBody);
    root->addWidget(m_typoSection);
}

void EffectControlsPanel::buildAppearanceSection(QWidget* container, QVBoxLayout* root) {
    // 2. Appearance, Colors & Opacity Section
    m_appearanceSection = new CollapsibleSection(QStringLiteral("Appearance"), true, container);
    auto* appBody = new QWidget(m_appearanceSection);
    auto* appVBox = new QVBoxLayout(appBody);
    appVBox->setContentsMargins(8, 6, 8, 8);
    appVBox->setSpacing(6);

    auto* colorGrid = new QGridLayout();
    colorGrid->setSpacing(4);

    m_primaryColorBtn = new ColorSwatchButton(QStringLiteral("Fill"), appBody);
    m_primaryColorBtn->setToolTip(QStringLiteral("Primary / Fill Color (\\1c)"));
    m_secondaryColorBtn = new ColorSwatchButton(QStringLiteral("Karaoke"), appBody);
    m_secondaryColorBtn->setToolTip(QStringLiteral("Secondary / Karaoke Fill Color (\\2c)"));
    m_outlineColorBtn = new ColorSwatchButton(QStringLiteral("Stroke"), appBody);
    m_outlineColorBtn->setToolTip(QStringLiteral("Outline / Border Color (\\3c)"));
    m_shadowColorBtn = new ColorSwatchButton(QStringLiteral("Shadow"), appBody);
    m_shadowColorBtn->setToolTip(QStringLiteral("Shadow Color (\\4c)"));

    colorGrid->addWidget(m_primaryColorBtn, 0, 0);
    colorGrid->addWidget(m_secondaryColorBtn, 0, 1);
    colorGrid->addWidget(m_outlineColorBtn, 1, 0);
    colorGrid->addWidget(m_shadowColorBtn, 1, 1);
    appVBox->addLayout(colorGrid);

    auto* appearanceForm = new QFormLayout();
    appearanceForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    appearanceForm->setHorizontalSpacing(8);
    appearanceForm->setVerticalSpacing(5);

    auto* opacityRow = new QHBoxLayout();
    opacityRow->setSpacing(5);
    m_opacitySlider = new QSlider(Qt::Horizontal, appBody);
    m_opacitySlider->setRange(0, 100);
    m_opacitySlider->setValue(100);
    installWheelScrollGuard(m_opacitySlider);
    auto* opacityScrub = new ScrubSpinBox(appBody);
    opacityScrub->setScrubSensitivity(0.5);
    m_opacitySpin = opacityScrub;
    m_opacitySpin->setRange(0, 100);
    m_opacitySpin->setSuffix(QStringLiteral("%"));
    m_opacitySpin->setValue(100);
    m_opacitySpin->setFixedWidth(54);
    m_opacitySpin->setToolTip(QStringLiteral("Overall Opacity mapped to ASS \\alpha"));
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacitySpin);
    appearanceForm->addRow(QStringLiteral("Opacity"), opacityRow);

    auto* strokeShadowRow = new QHBoxLayout();
    strokeShadowRow->setSpacing(4);
    auto* borderScrub = new ScrubDoubleSpinBox(appBody);
    borderScrub->setScrubSensitivity(0.1);
    m_border = borderScrub;
    m_border->setRange(0.0, 50.0);
    m_border->setDecimals(2);
    m_border->setPrefix(QStringLiteral("B "));
    m_border->setValue(2.0);
    m_border->setToolTip(QStringLiteral("Outline / Stroke Width (\\bord) — drag to scrub"));

    auto* shadowScrub = new ScrubDoubleSpinBox(appBody);
    shadowScrub->setScrubSensitivity(0.1);
    m_shadow = shadowScrub;
    m_shadow->setRange(0.0, 50.0);
    m_shadow->setDecimals(2);
    m_shadow->setPrefix(QStringLiteral("S "));
    m_shadow->setValue(2.0);
    m_shadow->setToolTip(QStringLiteral("Drop Shadow Depth (\\shad) — drag to scrub"));
    strokeShadowRow->addWidget(m_border);
    strokeShadowRow->addWidget(m_shadow);
    appearanceForm->addRow(QStringLiteral("Edge"), strokeShadowRow);

    auto* blurScrub = new ScrubDoubleSpinBox(appBody);
    blurScrub->setScrubSensitivity(0.1);
    m_blur = blurScrub;
    m_blur->setRange(0.0, 30.0);
    m_blur->setDecimals(2);
    m_blur->setSingleStep(0.5);
    m_blur->setValue(0.0);
    m_blur->setToolTip(QStringLiteral("Gaussian Edge Blur (\\blur) — drag to scrub"));
    appearanceForm->addRow(QStringLiteral("Blur"), m_blur);

    appVBox->addLayout(appearanceForm);
    m_appearanceSection->setContentWidget(appBody);
    root->addWidget(m_appearanceSection);
}

void EffectControlsPanel::buildTransformSection(QWidget* container, QVBoxLayout* root) {
    // 3. Transform & Alignment Section
    m_transformSection = new CollapsibleSection(QStringLiteral("Transform & Anchor"), true, container);
    auto* transformBody = new QWidget(m_transformSection);
    auto* transformVBox = new QVBoxLayout(transformBody);
    transformVBox->setContentsMargins(8, 6, 8, 8);
    transformVBox->setSpacing(6);

    auto* transformForm = new QFormLayout();
    transformForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    transformForm->setHorizontalSpacing(8);
    transformForm->setVerticalSpacing(5);

    m_posEnabled = new QCheckBox(QStringLiteral("Override \\pos"), transformBody);
    transformForm->addRow(QString(), m_posEnabled);

    auto* posRow = new QHBoxLayout();
    posRow->setSpacing(4);
    auto* posXScrub = new ScrubDoubleSpinBox(transformBody);
    posXScrub->setScrubSensitivity(1.0);
    m_posX = posXScrub;
    m_posX->setRange(-4096.0, 8192.0);
    m_posX->setDecimals(1);
    m_posX->setPrefix(QStringLiteral("X "));

    auto* posYScrub = new ScrubDoubleSpinBox(transformBody);
    posYScrub->setScrubSensitivity(1.0);
    m_posY = posYScrub;
    m_posY->setRange(-4096.0, 8192.0);
    m_posY->setDecimals(1);
    m_posY->setPrefix(QStringLiteral("Y "));
    posRow->addWidget(m_posX);
    posRow->addWidget(m_posY);
    transformForm->addRow(QStringLiteral("Position"), posRow);

    auto* scaleRow = new QHBoxLayout();
    scaleRow->setSpacing(4);
    auto* scaleXScrub = new ScrubDoubleSpinBox(transformBody);
    scaleXScrub->setScrubSensitivity(0.5);
    m_scaleX = scaleXScrub;
    m_scaleX->setRange(1.0, 1000.0);
    m_scaleX->setDecimals(1);
    m_scaleX->setSuffix(QStringLiteral("%"));
    m_scaleX->setValue(100.0);

    auto* scaleYScrub = new ScrubDoubleSpinBox(transformBody);
    scaleYScrub->setScrubSensitivity(0.5);
    m_scaleY = scaleYScrub;
    m_scaleY->setRange(1.0, 1000.0);
    m_scaleY->setDecimals(1);
    m_scaleY->setSuffix(QStringLiteral("%"));
    m_scaleY->setValue(100.0);

    m_uniformScaleBtn = new QPushButton(QStringLiteral("Link"), transformBody);
    m_uniformScaleBtn->setCheckable(true);
    m_uniformScaleBtn->setChecked(false);
    m_uniformScaleBtn->setProperty("compact", true);
    m_uniformScaleBtn->setToolTip(QStringLiteral("Uniform Scale — lock Scale X & Y together"));

    scaleRow->addWidget(m_scaleX, 1);
    scaleRow->addWidget(m_scaleY, 1);
    scaleRow->addWidget(m_uniformScaleBtn);
    transformForm->addRow(QStringLiteral("Scale"), scaleRow);

    auto* rotZScrub = new ScrubDoubleSpinBox(transformBody);
    rotZScrub->setScrubSensitivity(0.5);
    m_rotZ = rotZScrub;
    m_rotZ->setRange(-360.0, 360.0);
    m_rotZ->setDecimals(1);
    m_rotZ->setSuffix(QStringLiteral("°"));
    transformForm->addRow(QStringLiteral("Rotate Z"), m_rotZ);

    transformVBox->addLayout(transformForm);

    // Compact 3x3 Alignment (\an1 .. \an9)
    auto* alignWrap = new QHBoxLayout();
    auto* alignLbl = new QLabel(QStringLiteral("Anchor"), transformBody);
    alignLbl->setObjectName(QStringLiteral("subtleLabel"));
    auto* alignGrid = new QGridLayout();
    alignGrid->setSpacing(2);
    m_alignGroup = new QButtonGroup(this);
    m_alignGroup->setExclusive(true);

    constexpr int numpad[3][3] = {
        {7, 8, 9},
        {4, 5, 6},
        {1, 2, 3}
    };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const int an = numpad[r][c];
            auto* btn = new QPushButton(QString::number(an), transformBody);
            btn->setProperty("alignCell", true);
            btn->setCheckable(true);
            btn->setFixedSize(28, 22);
            m_alignGroup->addButton(btn, an);
            m_alignButtons[static_cast<size_t>(an - 1)] = btn;
            alignGrid->addWidget(btn, r, c);
        }
    }
    alignWrap->addWidget(alignLbl);
    alignWrap->addSpacing(8);
    alignWrap->addLayout(alignGrid);
    alignWrap->addStretch();
    transformVBox->addLayout(alignWrap);

    m_transformSection->setContentWidget(transformBody);
    root->addWidget(m_transformSection);
}

void EffectControlsPanel::buildMotionFadeSection(QWidget* container, QVBoxLayout* root) {
    // 4. Motion FX, Fade & 3D Tilt Section (Collapsed by default — shows Amber indicator dot when active)
    m_motionFadeSection = new CollapsibleSection(QStringLiteral("Animation, Fade & 3D"), false, container);
    auto* mfBody = new QWidget(m_motionFadeSection);
    auto* mfForm = new QFormLayout(mfBody);
    mfForm->setContentsMargins(8, 6, 8, 8);
    mfForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    mfForm->setHorizontalSpacing(8);
    mfForm->setVerticalSpacing(5);

    auto* animRow = new QHBoxLayout();
    animRow->setSpacing(4);
    m_animPresetCombo = new QComboBox(mfBody);
    m_animPresetCombo->addItem(QStringLiteral("Smooth Fade"), static_cast<int>(core::SignAnimationPreset::SmoothFade));
    m_animPresetCombo->addItem(QStringLiteral("Pop-In Bounce"), static_cast<int>(core::SignAnimationPreset::PopIn));
    m_animPresetCombo->addItem(QStringLiteral("Slide Up + Fade"), static_cast<int>(core::SignAnimationPreset::SlideUpFade));
    m_animPresetCombo->addItem(QStringLiteral("Blur Focus Reveal"), static_cast<int>(core::SignAnimationPreset::BlurReveal));
    m_animPresetCombo->addItem(QStringLiteral("Glow Pulse"), static_cast<int>(core::SignAnimationPreset::GlowPulse));
    m_animPresetCombo->addItem(QStringLiteral("Cinematic Zoom"), static_cast<int>(core::SignAnimationPreset::ZoomBreath));
    installWheelScrollGuard(m_animPresetCombo);

    auto* applyAnimBtn = new QPushButton(QStringLiteral("Apply"), mfBody);
    applyAnimBtn->setProperty("compact", true);
    applyAnimBtn->setToolTip(QStringLiteral("Generate real ASS \\t(...) / \\move / \\fad animation tags on selected clip(s)"));
    connect(applyAnimBtn, &QPushButton::clicked, this, &EffectControlsPanel::applySelectedAnimationPreset);

    animRow->addWidget(m_animPresetCombo, 1);
    animRow->addWidget(applyAnimBtn);
    mfForm->addRow(QStringLiteral("FX Preset"), animRow);

    auto* fadeRow = new QHBoxLayout();
    fadeRow->setSpacing(4);
    auto* fadeInScrub = new ScrubSpinBox(mfBody);
    fadeInScrub->setScrubSensitivity(5.0);
    m_fadeInSpin = fadeInScrub;
    m_fadeInSpin->setRange(0, 10000);
    m_fadeInSpin->setSingleStep(50);
    m_fadeInSpin->setPrefix(QStringLiteral("In "));
    m_fadeInSpin->setSuffix(QStringLiteral(" ms"));

    auto* fadeOutScrub = new ScrubSpinBox(mfBody);
    fadeOutScrub->setScrubSensitivity(5.0);
    m_fadeOutSpin = fadeOutScrub;
    m_fadeOutSpin->setRange(0, 10000);
    m_fadeOutSpin->setSingleStep(50);
    m_fadeOutSpin->setPrefix(QStringLiteral("Out "));
    m_fadeOutSpin->setSuffix(QStringLiteral(" ms"));
    fadeRow->addWidget(m_fadeInSpin);
    fadeRow->addWidget(m_fadeOutSpin);
    mfForm->addRow(QStringLiteral("Fade"), fadeRow);

    auto* tiltRow = new QHBoxLayout();
    tiltRow->setSpacing(4);
    auto* rotXScrub = new ScrubDoubleSpinBox(mfBody);
    rotXScrub->setScrubSensitivity(0.5);
    m_rotX = rotXScrub;
    m_rotX->setRange(-180.0, 180.0);
    m_rotX->setDecimals(1);
    m_rotX->setPrefix(QStringLiteral("X "));
    m_rotX->setSuffix(QStringLiteral("°"));
    m_rotX->setToolTip(QStringLiteral("3D Perspective Tilt X (\\frx)"));

    auto* rotYScrub = new ScrubDoubleSpinBox(mfBody);
    rotYScrub->setScrubSensitivity(0.5);
    m_rotY = rotYScrub;
    m_rotY->setRange(-180.0, 180.0);
    m_rotY->setDecimals(1);
    m_rotY->setPrefix(QStringLiteral("Y "));
    m_rotY->setSuffix(QStringLiteral("°"));
    m_rotY->setToolTip(QStringLiteral("3D Perspective Tilt Y (\\fry)"));
    tiltRow->addWidget(m_rotX);
    tiltRow->addWidget(m_rotY);
    mfForm->addRow(QStringLiteral("3D Tilt"), tiltRow);

    m_motionFadeSection->setContentWidget(mfBody);
    root->addWidget(m_motionFadeSection);
}

} // namespace aegicut::ui

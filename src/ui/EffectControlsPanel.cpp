#include "ui/EffectControlsPanel.hpp"

#include "core/OverrideTag.hpp"
#include "ui/UndoCommands.hpp"

#include <QColorDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

namespace {

QColor assColorToQColor(const core::AssColor& c) noexcept {
    return QColor(static_cast<int>(c.r), static_cast<int>(c.g), static_cast<int>(c.b));
}

core::AssColor qColorToAssColor(const QColor& c) noexcept {
    core::AssColor out;
    out.r = static_cast<uint8_t>(std::clamp(c.red(), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(c.green(), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(c.blue(), 0, 255));
    out.a = 0;
    return out;
}

} // namespace

// ---------------- ColorSwatchButton ----------------

ColorSwatchButton::ColorSwatchButton(const QString& label, QWidget* parent)
    : QPushButton(parent), m_label(label) {
    setFixedHeight(26);
    setCursor(Qt::PointingHandCursor);
    setProperty("compact", true);
}

void ColorSwatchButton::setSwatchColor(const QColor& color, bool mixed) {
    m_color = color;
    m_mixed = mixed;
    update();
}

void ColorSwatchButton::paintEvent(QPaintEvent* event) {
    QPushButton::paintEvent(event);

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect swatchRect(6, 5, 16, height() - 10);
    if (m_mixed) {
        p.setPen(QColor(120, 126, 148));
        p.setBrush(QColor(42, 46, 60));
        p.drawRoundedRect(swatchRect, 2.0, 2.0);
        p.drawLine(swatchRect.bottomLeft(), swatchRect.topRight());
    } else {
        p.setPen(QColor(72, 78, 102));
        p.setBrush(m_color);
        p.drawRoundedRect(swatchRect, 2.0, 2.0);
    }

    p.setPen(isEnabled() ? QColor(224, 227, 238) : QColor(98, 104, 126));
    p.drawText(rect().adjusted(28, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, m_label);
}

// ---------------- EffectControlsPanel ----------------

EffectControlsPanel::EffectControlsPanel(
    SubtitleTableModel* model,
    QUndoStack* undoStack,
    QWidget* parent
)
    : QWidget(parent), m_model(model), m_undoStack(undoStack) {
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);

    auto* container = new QWidget(scrollArea);
    auto* root = new QVBoxLayout(container);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    m_multiClipBanner = new QLabel(QString(), container);
    m_multiClipBanner->setProperty("badge", QStringLiteral("accent"));
    m_multiClipBanner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_multiClipBanner->setVisible(false);
    root->addWidget(m_multiClipBanner);

    auto addSectionHeader = [&](const QString& title) {
        auto* hdr = new QLabel(title.toUpper(), container);
        hdr->setProperty("sectionHeader", true);
        root->addWidget(hdr);
        auto* line = new QFrame(container);
        line->setObjectName(QStringLiteral("sectionDivider"));
        line->setFrameShape(QFrame::HLine);
        root->addWidget(line);
    };

    // 1. Typography Section
    addSectionHeader(QStringLiteral("Typography"));
    auto* typoForm = new QFormLayout();
    typoForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    typoForm->setHorizontalSpacing(10);
    typoForm->setVerticalSpacing(6);

    m_fontCombo = new QFontComboBox(container);
    m_fontCombo->setEditable(true);
    m_fontCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_fontCombo->setMinimumContentsLength(10);
    m_fontCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    typoForm->addRow(QStringLiteral("Font"), m_fontCombo);

    auto* sizeStyleRow = new QHBoxLayout();
    sizeStyleRow->setSpacing(4);
    m_fontSize = new QDoubleSpinBox(container);
    m_fontSize->setRange(4.0, 400.0);
    m_fontSize->setDecimals(1);
    m_fontSize->setValue(48.0);
    m_fontSize->setToolTip(QStringLiteral("Font Size (\\fs)"));

    auto makeFmtBtn = [&](const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, container);
        b->setCheckable(true);
        b->setProperty("compact", true);
        b->setFixedSize(26, 24);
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
    typoForm->addRow(QStringLiteral("Size / Style"), sizeStyleRow);

    m_spacing = new QDoubleSpinBox(container);
    m_spacing->setRange(-20.0, 100.0);
    m_spacing->setDecimals(1);
    m_spacing->setSuffix(QStringLiteral(" px"));
    m_spacing->setValue(0.0);
    m_spacing->setToolTip(QStringLiteral("Letter Tracking / Spacing (\\fsp)"));
    typoForm->addRow(QStringLiteral("Tracking"), m_spacing);

    root->addLayout(typoForm);

    // 2. Appearance, Colors & Opacity Section
    addSectionHeader(QStringLiteral("Appearance & Colors"));
    auto* colorGrid = new QGridLayout();
    colorGrid->setSpacing(5);

    m_primaryColorBtn = new ColorSwatchButton(QStringLiteral("Fill (\\1c)"), container);
    m_secondaryColorBtn = new ColorSwatchButton(QStringLiteral("Karaoke (\\2c)"), container);
    m_outlineColorBtn = new ColorSwatchButton(QStringLiteral("Stroke (\\3c)"), container);
    m_shadowColorBtn = new ColorSwatchButton(QStringLiteral("Shadow (\\4c)"), container);

    colorGrid->addWidget(m_primaryColorBtn, 0, 0);
    colorGrid->addWidget(m_secondaryColorBtn, 0, 1);
    colorGrid->addWidget(m_outlineColorBtn, 1, 0);
    colorGrid->addWidget(m_shadowColorBtn, 1, 1);
    root->addLayout(colorGrid);

    auto* appearanceForm = new QFormLayout();
    appearanceForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    appearanceForm->setHorizontalSpacing(10);
    appearanceForm->setVerticalSpacing(6);

    auto* opacityRow = new QHBoxLayout();
    opacityRow->setSpacing(6);
    m_opacitySlider = new QSlider(Qt::Horizontal, container);
    m_opacitySlider->setRange(0, 100);
    m_opacitySlider->setValue(100);
    m_opacitySpin = new QSpinBox(container);
    m_opacitySpin->setRange(0, 100);
    m_opacitySpin->setSuffix(QStringLiteral("%"));
    m_opacitySpin->setValue(100);
    m_opacitySpin->setFixedWidth(64);
    m_opacitySpin->setToolTip(QStringLiteral("Overall Opacity mapped to ASS \\alpha"));
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacitySpin);
    appearanceForm->addRow(QStringLiteral("Opacity"), opacityRow);

    auto* strokeShadowRow = new QHBoxLayout();
    strokeShadowRow->setSpacing(6);
    m_border = new QDoubleSpinBox(container);
    m_border->setRange(0.0, 50.0);
    m_border->setDecimals(2);
    m_border->setPrefix(QStringLiteral("B "));
    m_border->setValue(2.0);
    m_border->setToolTip(QStringLiteral("Outline / Stroke Width (\\bord)"));

    m_shadow = new QDoubleSpinBox(container);
    m_shadow->setRange(0.0, 50.0);
    m_shadow->setDecimals(2);
    m_shadow->setPrefix(QStringLiteral("S "));
    m_shadow->setValue(2.0);
    m_shadow->setToolTip(QStringLiteral("Drop Shadow Depth (\\shad)"));
    strokeShadowRow->addWidget(m_border);
    strokeShadowRow->addWidget(m_shadow);
    appearanceForm->addRow(QStringLiteral("Stroke / Shad"), strokeShadowRow);

    m_blur = new QDoubleSpinBox(container);
    m_blur->setRange(0.0, 30.0);
    m_blur->setDecimals(2);
    m_blur->setSingleStep(0.5);
    m_blur->setValue(0.0);
    m_blur->setToolTip(QStringLiteral("Gaussian Edge Blur (\\blur)"));
    appearanceForm->addRow(QStringLiteral("Blur"), m_blur);

    root->addLayout(appearanceForm);

    // 3. Fade Transition Section (\fad)
    addSectionHeader(QStringLiteral("Fade Transition (\\fad)"));
    auto* fadeForm = new QFormLayout();
    fadeForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    fadeForm->setHorizontalSpacing(10);
    fadeForm->setVerticalSpacing(6);

    auto* fadeRow = new QHBoxLayout();
    fadeRow->setSpacing(6);
    m_fadeInSpin = new QSpinBox(container);
    m_fadeInSpin->setRange(0, 10000);
    m_fadeInSpin->setSingleStep(50);
    m_fadeInSpin->setPrefix(QStringLiteral("In "));
    m_fadeInSpin->setSuffix(QStringLiteral(" ms"));

    m_fadeOutSpin = new QSpinBox(container);
    m_fadeOutSpin->setRange(0, 10000);
    m_fadeOutSpin->setSingleStep(50);
    m_fadeOutSpin->setPrefix(QStringLiteral("Out "));
    m_fadeOutSpin->setSuffix(QStringLiteral(" ms"));
    fadeRow->addWidget(m_fadeInSpin);
    fadeRow->addWidget(m_fadeOutSpin);
    fadeForm->addRow(QStringLiteral("Fade"), fadeRow);
    root->addLayout(fadeForm);

    // 4. Transform Section
    addSectionHeader(QStringLiteral("Transform"));
    auto* transformForm = new QFormLayout();
    transformForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    transformForm->setHorizontalSpacing(10);
    transformForm->setVerticalSpacing(6);

    m_posEnabled = new QCheckBox(QStringLiteral("Override \\pos"), container);
    transformForm->addRow(QString(), m_posEnabled);

    auto* posRow = new QHBoxLayout();
    posRow->setSpacing(6);
    m_posX = new QDoubleSpinBox(container);
    m_posX->setRange(-4096.0, 8192.0);
    m_posX->setDecimals(1);
    m_posX->setPrefix(QStringLiteral("X "));

    m_posY = new QDoubleSpinBox(container);
    m_posY->setRange(-4096.0, 8192.0);
    m_posY->setDecimals(1);
    m_posY->setPrefix(QStringLiteral("Y "));
    posRow->addWidget(m_posX);
    posRow->addWidget(m_posY);
    transformForm->addRow(QStringLiteral("Position"), posRow);

    auto* scaleRow = new QHBoxLayout();
    scaleRow->setSpacing(4);
    m_scaleX = new QDoubleSpinBox(container);
    m_scaleX->setRange(1.0, 1000.0);
    m_scaleX->setDecimals(1);
    m_scaleX->setSuffix(QStringLiteral("%"));
    m_scaleX->setValue(100.0);

    m_scaleY = new QDoubleSpinBox(container);
    m_scaleY->setRange(1.0, 1000.0);
    m_scaleY->setDecimals(1);
    m_scaleY->setSuffix(QStringLiteral("%"));
    m_scaleY->setValue(100.0);

    m_uniformScaleBtn = new QPushButton(QStringLiteral("Link"), container);
    m_uniformScaleBtn->setCheckable(true);
    m_uniformScaleBtn->setChecked(false);
    m_uniformScaleBtn->setProperty("compact", true);
    m_uniformScaleBtn->setToolTip(QStringLiteral("Uniform Scale — lock Scale X & Y together like Premiere Pro"));

    scaleRow->addWidget(m_scaleX, 1);
    scaleRow->addWidget(m_scaleY, 1);
    scaleRow->addWidget(m_uniformScaleBtn);
    transformForm->addRow(QStringLiteral("Scale X / Y"), scaleRow);

    m_rotZ = new QDoubleSpinBox(container);
    m_rotZ->setRange(-360.0, 360.0);
    m_rotZ->setDecimals(1);
    m_rotZ->setSuffix(QStringLiteral("°"));
    transformForm->addRow(QStringLiteral("Rotation Z"), m_rotZ);

    auto* tiltRow = new QHBoxLayout();
    tiltRow->setSpacing(6);
    m_rotX = new QDoubleSpinBox(container);
    m_rotX->setRange(-180.0, 180.0);
    m_rotX->setDecimals(1);
    m_rotX->setPrefix(QStringLiteral("X "));
    m_rotX->setSuffix(QStringLiteral("°"));
    m_rotX->setToolTip(QStringLiteral("3D Perspective Tilt X (\\frx)"));

    m_rotY = new QDoubleSpinBox(container);
    m_rotY->setRange(-180.0, 180.0);
    m_rotY->setDecimals(1);
    m_rotY->setPrefix(QStringLiteral("Y "));
    m_rotY->setSuffix(QStringLiteral("°"));
    m_rotY->setToolTip(QStringLiteral("3D Perspective Tilt Y (\\fry)"));
    tiltRow->addWidget(m_rotX);
    tiltRow->addWidget(m_rotY);
    transformForm->addRow(QStringLiteral("3D Tilt X / Y"), tiltRow);

    root->addLayout(transformForm);

    // 5. Compact 3x3 Alignment (\an1 .. \an9) + Reset Overrides
    addSectionHeader(QStringLiteral("Alignment (\\an1–9)"));
    auto* alignWrap = new QHBoxLayout();
    auto* alignGrid = new QGridLayout();
    alignGrid->setSpacing(4);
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
            auto* btn = new QPushButton(QString::number(an), container);
            btn->setProperty("alignCell", true);
            btn->setCheckable(true);
            btn->setFixedSize(32, 26);
            m_alignGroup->addButton(btn, an);
            m_alignButtons[static_cast<size_t>(an - 1)] = btn;
            alignGrid->addWidget(btn, r, c);
        }
    }
    alignWrap->addStretch();
    alignWrap->addLayout(alignGrid);
    alignWrap->addStretch();
    root->addLayout(alignWrap);

    auto* resetBtn = new QPushButton(QStringLiteral("Reset Style Overrides"), container);
    resetBtn->setProperty("compact", true);
    resetBtn->setToolTip(QStringLiteral("Clear leading transform/color/typography overrides back to the assigned ASS Style (preserves karaoke \\k tags)"));
    root->addWidget(resetBtn);
    root->addStretch();

    scrollArea->setWidget(container);
    outerLayout->addWidget(scrollArea);

    // Signal connections
    connect(m_fontCombo, &QFontComboBox::currentFontChanged, this, &EffectControlsPanel::applyFontFamilyChange);
    connect(m_fontSize, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyFontSizeChange(); });
    connect(m_boldBtn, &QPushButton::toggled, this, &EffectControlsPanel::applyBoldChange);
    connect(m_italicBtn, &QPushButton::toggled, this, &EffectControlsPanel::applyItalicChange);
    connect(m_underlineBtn, &QPushButton::toggled, this, &EffectControlsPanel::applyUnderlineChange);
    connect(m_strikeBtn, &QPushButton::toggled, this, &EffectControlsPanel::applyStrikeoutChange);
    connect(m_spacing, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applySpacingChange(); });

    connect(m_primaryColorBtn, &QPushButton::clicked, this, [this]() { pickAndApplyColor(1); });
    connect(m_secondaryColorBtn, &QPushButton::clicked, this, [this]() { pickAndApplyColor(2); });
    connect(m_outlineColorBtn, &QPushButton::clicked, this, [this]() { pickAndApplyColor(3); });
    connect(m_shadowColorBtn, &QPushButton::clicked, this, [this]() { pickAndApplyColor(4); });

    connect(m_opacitySlider, &QSlider::valueChanged, this, [this](int val) {
        if (!m_syncing) {
            const QSignalBlocker b(m_opacitySpin);
            m_opacitySpin->setValue(val);
            applyOpacityChange(val);
        }
    });
    connect(m_opacitySpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int val) {
        if (!m_syncing) {
            const QSignalBlocker b(m_opacitySlider);
            m_opacitySlider->setValue(val);
            applyOpacityChange(val);
        }
    });

    connect(m_border, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyBorderChange(); });
    connect(m_shadow, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyShadowChange(); });
    connect(m_blur, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyBlurChange(); });
    connect(m_fadeInSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { applyFadeChange(true, false); });
    connect(m_fadeOutSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { applyFadeChange(false, true); });

    connect(m_posEnabled, &QCheckBox::toggled, this, [this](bool) { applyPositionChange(); });
    connect(m_posX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
        if (!m_syncing && !m_posEnabled->isChecked()) {
            const QSignalBlocker b(m_posEnabled);
            m_posEnabled->setChecked(true);
        }
        applyPositionChange();
    });
    connect(m_posY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
        if (!m_syncing && !m_posEnabled->isChecked()) {
            const QSignalBlocker b(m_posEnabled);
            m_posEnabled->setChecked(true);
        }
        applyPositionChange();
    });
    connect(m_scaleX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyScaleXChange(); });
    connect(m_scaleY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyScaleYChange(); });
    connect(m_rotZ, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyRotationChange(); });
    connect(m_rotX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyRotationXChange(); });
    connect(m_rotY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyRotationYChange(); });
    connect(m_alignGroup, &QButtonGroup::idClicked, this, [this](int an) { applyAlignmentChange(an); });
    connect(resetBtn, &QPushButton::clicked, this, &EffectControlsPanel::resetAllOverrides);

    if (m_model) {
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
            if (row == m_activeRow ||
                std::find(m_selectedRows.begin(), m_selectedRows.end(), row) != m_selectedRows.end()) {
                refreshFromModel();
            }
        });
        connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
            refreshFromModel();
        });
    }
}

void EffectControlsPanel::setActiveRow(int row) {
    m_activeRow = row;
    m_selectedRows.clear();
    if (row >= 0) {
        m_selectedRows.push_back(row);
    }
    refreshFromModel();
}

void EffectControlsPanel::setSelectedRows(const std::vector<int>& rows, int primaryRow) {
    m_selectedRows = rows;
    m_activeRow = primaryRow;
    if (m_activeRow < 0 && !m_selectedRows.empty()) {
        m_activeRow = m_selectedRows.front();
    }
    refreshFromModel();
}

QPushButton* EffectControlsPanel::alignmentButton(int an) const noexcept {
    if (an < 1 || an > 9) {
        return nullptr;
    }
    return m_alignButtons[static_cast<size_t>(an - 1)];
}

void EffectControlsPanel::refreshFromModel() {
    m_syncing = true;
    const QSignalBlocker bFont(m_fontCombo);
    const QSignalBlocker bBold(m_boldBtn);
    const QSignalBlocker bItalic(m_italicBtn);
    const QSignalBlocker bUnder(m_underlineBtn);
    const QSignalBlocker bStrike(m_strikeBtn);
    const QSignalBlocker bSpace(m_spacing);
    const QSignalBlocker bOpSl(m_opacitySlider);
    const QSignalBlocker bOpSp(m_opacitySpin);
    const QSignalBlocker bBlur(m_blur);
    const QSignalBlocker bFadIn(m_fadeInSpin);
    const QSignalBlocker bFadOut(m_fadeOutSpin);
    const QSignalBlocker b1(m_posEnabled);
    const QSignalBlocker b2(m_posX);
    const QSignalBlocker b3(m_posY);
    const QSignalBlocker b4(m_scaleX);
    const QSignalBlocker b5(m_scaleY);
    const QSignalBlocker b6(m_rotZ);
    const QSignalBlocker bRotX(m_rotX);
    const QSignalBlocker bRotY(m_rotY);
    const QSignalBlocker b7(m_fontSize);
    const QSignalBlocker b8(m_border);
    const QSignalBlocker b9(m_shadow);
    const QSignalBlocker b10(m_alignGroup);

    std::vector<int> targets;
    if (m_model) {
        for (const int r : m_selectedRows) {
            if (m_model->eventAt(r) != nullptr) {
                targets.push_back(r);
            }
        }
        if (targets.empty() && m_model->eventAt(m_activeRow) != nullptr) {
            targets.push_back(m_activeRow);
        }
    }

    setEnabled(!targets.empty());
    if (m_multiClipBanner) {
        if (targets.size() > 1) {
            m_multiClipBanner->setText(QStringLiteral("Multi-Clip Properties • %1 clips selected").arg(targets.size()));
            m_multiClipBanner->setVisible(true);
        } else {
            m_multiClipBanner->setVisible(false);
        }
    }

    if (targets.empty()) {
        m_syncing = false;
        return;
    }

    auto setDoubleOrMixed = [](QDoubleSpinBox* spin, double firstVal, bool mixed) {
        if (mixed) {
            spin->setSpecialValueText(QStringLiteral("—"));
            spin->setValue(spin->minimum());
        } else {
            spin->setSpecialValueText(QString());
            spin->setValue(firstVal);
        }
    };
    auto setIntOrMixed = [](QSpinBox* spin, int firstVal, bool mixed) {
        if (mixed) {
            spin->setSpecialValueText(QStringLiteral("—"));
            spin->setValue(spin->minimum());
        } else {
            spin->setSpecialValueText(QString());
            spin->setValue(firstVal);
        }
    };

    bool firstInit = false;
    QString fontFirst;
    bool fontMixed = false;
    bool boldFirst = false, italicFirst = false, underFirst = false, strikeFirst = false;
    double spacingFirst = 0.0, blurFirst = 0.0;
    bool spacingMixed = false, blurMixed = false;
    int opacityFirst = 100, fadInFirst = 0, fadOutFirst = 0;
    bool opacityMixed = false, fadInMixed = false, fadOutMixed = false;
    QColor c1First(Qt::white), c2First(Qt::red), c3First(Qt::black), c4First(Qt::black);
    bool c1Mixed = false, c2Mixed = false, c3Mixed = false, c4Mixed = false;

    bool posEnabledFirst = false, posEnabledMixed = false;
    double posXFirst = 960.0, posYFirst = 540.0;
    bool posXMixed = false, posYMixed = false;
    double scaleXFirst = 100.0, scaleYFirst = 100.0;
    bool scaleXMixed = false, scaleYMixed = false;
    double rotZFirst = 0.0, rotXFirst = 0.0, rotYFirst = 0.0;
    bool rotZMixed = false, rotXMixed = false, rotYMixed = false;
    double fsFirst = 48.0, bordFirst = 2.0, shadFirst = 2.0;
    bool fsMixed = false, bordMixed = false, shadMixed = false;
    int anFirst = 2;
    bool anMixed = false;

    for (const int r : targets) {
        const auto* ev = m_model->eventAt(r);
        if (!ev) continue;
        const auto* style = m_model->document().findStyle(ev->style);
        const auto rt = ev->richText();

        const QString fn = QString::fromStdString(rt.fontName().value_or(style ? style->fontName : std::string("Arial")));
        const bool bVal = rt.bold().value_or(style ? style->bold : false);
        const bool iVal = rt.italic().value_or(style ? style->italic : false);
        const bool uVal = rt.underline().value_or(style ? style->underline : false);
        const bool sVal = rt.strikeout().value_or(style ? style->strikeOut : false);
        const double sp = rt.spacing().value_or(style ? style->spacing : 0.0);
        const double bl = rt.blur().value_or(0.0);

        const uint8_t alphaByte = rt.overallAlpha().value_or(style ? style->primaryColor.a : uint8_t{0});
        const int opPct = std::clamp(static_cast<int>(std::lround((1.0 - static_cast<double>(alphaByte) / 255.0) * 100.0)), 0, 100);

        const auto fad = rt.fade();
        const int fIn = fad ? fad->first : 0;
        const int fOut = fad ? fad->second : 0;

        const QColor c1 = assColorToQColor(rt.primaryColor().value_or(style ? style->primaryColor : core::AssColor{255, 255, 255, 0}));
        const QColor c2 = assColorToQColor(rt.secondaryColor().value_or(style ? style->secondaryColor : core::AssColor{255, 0, 0, 0}));
        const QColor c3 = assColorToQColor(rt.outlineColor().value_or(style ? style->outlineColor : core::AssColor{0, 0, 0, 0}));
        const QColor c4 = assColorToQColor(rt.shadowColor().value_or(style ? style->backColor : core::AssColor{0, 0, 0, 0}));

        const auto pos = rt.pos();
        const bool pEn = pos.has_value();
        const double px = pEn ? pos->first : 960.0;
        const double py = pEn ? pos->second : 540.0;
        const double sx = rt.scaleX().value_or(style ? style->scaleX : 100.0);
        const double sy = rt.scaleY().value_or(style ? style->scaleY : 100.0);
        const double rz = rt.rotationZ().value_or(style ? style->angle : 0.0);
        const double rx = rt.rotationX().value_or(0.0);
        const double ry = rt.rotationY().value_or(0.0);
        const double fs = rt.fontSize().value_or(style ? style->fontSize : 48.0);
        const double bd = rt.border().value_or(style ? style->outline : 2.0);
        const double sh = rt.shadow().value_or(style ? style->shadow : 2.0);
        const int an = rt.alignment().value_or(style ? style->alignment : 2);

        if (!firstInit) {
            fontFirst = fn;
            boldFirst = bVal; italicFirst = iVal; underFirst = uVal; strikeFirst = sVal;
            spacingFirst = sp; blurFirst = bl;
            opacityFirst = opPct; fadInFirst = fIn; fadOutFirst = fOut;
            c1First = c1; c2First = c2; c3First = c3; c4First = c4;
            posEnabledFirst = pEn; posXFirst = px; posYFirst = py;
            scaleXFirst = sx; scaleYFirst = sy;
            rotZFirst = rz; rotXFirst = rx; rotYFirst = ry;
            fsFirst = fs; bordFirst = bd; shadFirst = sh; anFirst = an;
            firstInit = true;
        } else {
            if (fn != fontFirst) fontMixed = true;
            if (std::abs(sp - spacingFirst) > 0.05) spacingMixed = true;
            if (std::abs(bl - blurFirst) > 0.01) blurMixed = true;
            if (opPct != opacityFirst) opacityMixed = true;
            if (fIn != fadInFirst) fadInMixed = true;
            if (fOut != fadOutFirst) fadOutMixed = true;
            if (c1 != c1First) c1Mixed = true;
            if (c2 != c2First) c2Mixed = true;
            if (c3 != c3First) c3Mixed = true;
            if (c4 != c4First) c4Mixed = true;
            if (pEn != posEnabledFirst) posEnabledMixed = true;
            if (std::abs(px - posXFirst) > 0.05) posXMixed = true;
            if (std::abs(py - posYFirst) > 0.05) posYMixed = true;
            if (std::abs(sx - scaleXFirst) > 0.05) scaleXMixed = true;
            if (std::abs(sy - scaleYFirst) > 0.05) scaleYMixed = true;
            if (std::abs(rz - rotZFirst) > 0.05) rotZMixed = true;
            if (std::abs(rx - rotXFirst) > 0.05) rotXMixed = true;
            if (std::abs(ry - rotYFirst) > 0.05) rotYMixed = true;
            if (std::abs(fs - fsFirst) > 0.05) fsMixed = true;
            if (std::abs(bd - bordFirst) > 0.01) bordMixed = true;
            if (std::abs(sh - shadFirst) > 0.01) shadMixed = true;
            if (an != anFirst) anMixed = true;
        }
    }

    if (fontMixed) {
        m_fontCombo->setEditText(QStringLiteral("—"));
    } else {
        m_fontCombo->setCurrentFont(QFont(fontFirst));
        if (m_fontCombo->currentFont().family().compare(fontFirst, Qt::CaseInsensitive) != 0) {
            // Preserve custom/MKV-embedded font names not installed on OS
            m_fontCombo->setEditText(fontFirst);
        }
    }
    m_boldBtn->setChecked(boldFirst);
    m_italicBtn->setChecked(italicFirst);
    m_underlineBtn->setChecked(underFirst);
    m_strikeBtn->setChecked(strikeFirst);
    setDoubleOrMixed(m_spacing, spacingFirst, spacingMixed);

    m_primaryColorBtn->setSwatchColor(c1First, c1Mixed);
    m_secondaryColorBtn->setSwatchColor(c2First, c2Mixed);
    m_outlineColorBtn->setSwatchColor(c3First, c3Mixed);
    m_shadowColorBtn->setSwatchColor(c4First, c4Mixed);

    m_opacitySlider->setValue(opacityFirst);
    setIntOrMixed(m_opacitySpin, opacityFirst, opacityMixed);
    setDoubleOrMixed(m_blur, blurFirst, blurMixed);
    setIntOrMixed(m_fadeInSpin, fadInFirst, fadInMixed);
    setIntOrMixed(m_fadeOutSpin, fadOutFirst, fadOutMixed);

    if (posEnabledMixed) {
        m_posEnabled->setTristate(true);
        m_posEnabled->setCheckState(Qt::PartiallyChecked);
    } else {
        m_posEnabled->setTristate(false);
        m_posEnabled->setChecked(posEnabledFirst);
    }

    setDoubleOrMixed(m_posX, posXFirst, posXMixed);
    setDoubleOrMixed(m_posY, posYFirst, posYMixed);
    setDoubleOrMixed(m_scaleX, scaleXFirst, scaleXMixed);
    setDoubleOrMixed(m_scaleY, scaleYFirst, scaleYMixed);
    setDoubleOrMixed(m_rotZ, rotZFirst, rotZMixed);
    setDoubleOrMixed(m_rotX, rotXFirst, rotXMixed);
    setDoubleOrMixed(m_rotY, rotYFirst, rotYMixed);
    setDoubleOrMixed(m_fontSize, fsFirst, fsMixed);
    setDoubleOrMixed(m_border, bordFirst, bordMixed);
    setDoubleOrMixed(m_shadow, shadFirst, shadMixed);

    if (anMixed) {
        m_alignGroup->setExclusive(false);
        for (auto* btn : m_alignButtons) {
            if (btn) btn->setChecked(false);
        }
        m_alignGroup->setExclusive(true);
    } else if (auto* btn = alignmentButton(anFirst)) {
        btn->setChecked(true);
    }

    m_syncing = false;
}

void EffectControlsPanel::commitRichTextMutation(
    const std::function<void(core::AssRichText&)>& mutator,
    const QString& description,
    EditMergeGroup mergeGroup
) {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }

    std::vector<int> targets;
    for (const int r : m_selectedRows) {
        if (m_model->eventAt(r) != nullptr) {
            targets.push_back(r);
        }
    }
    if (targets.empty() && m_model->eventAt(m_activeRow) != nullptr) {
        targets.push_back(m_activeRow);
    }
    if (targets.empty()) {
        return;
    }

    if (targets.size() == 1) {
        const int r = targets.front();
        const auto* current = m_model->eventAt(r);
        if (!current) {
            return;
        }

        core::AssEvent updated = *current;
        auto rt = updated.richText();
        mutator(rt);
        updated.text = rt.serialize();

        if (updated.text == current->text) {
            return;
        }

        m_undoStack->push(new EditEventCommand(m_model, r, *current, updated, description, mergeGroup));
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    bool anyChanged = false;
    for (const int r : targets) {
        if (r < 0 || static_cast<size_t>(r) >= after.eventCount()) {
            continue;
        }
        core::AssEvent updated = after.eventAt(static_cast<size_t>(r));
        auto rt = updated.richText();
        mutator(rt);
        const std::string nextText = rt.serialize();
        if (nextText != updated.text) {
            updated.text = nextText;
            after.setEvent(static_cast<size_t>(r), std::move(updated));
            anyChanged = true;
        }
    }
    if (!anyChanged) {
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("%1 (%2 clips)").arg(description).arg(targets.size())
    ));
}

void EffectControlsPanel::applyFontFamilyChange(const QFont& font) {
    const QString fam = font.family().trimmed();
    if (fam.isEmpty() || fam == QLatin1String("—")) {
        return;
    }
    commitRichTextMutation([fam](core::AssRichText& rt) {
        rt.setFontName(fam.toStdString());
    }, QStringLiteral("Change Font Family"), EditMergeGroup::FontFamily);
}

void EffectControlsPanel::applyFontSizeChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setFontSize(m_fontSize->value());
    }, QStringLiteral("Change Font Size"), EditMergeGroup::FontSize);
}

void EffectControlsPanel::applyBoldChange(bool checked) {
    commitRichTextMutation([checked](core::AssRichText& rt) {
        rt.setBold(checked);
    }, QStringLiteral("Toggle Bold"), EditMergeGroup::None);
}

void EffectControlsPanel::applyItalicChange(bool checked) {
    commitRichTextMutation([checked](core::AssRichText& rt) {
        rt.setItalic(checked);
    }, QStringLiteral("Toggle Italic"), EditMergeGroup::None);
}

void EffectControlsPanel::applyUnderlineChange(bool checked) {
    commitRichTextMutation([checked](core::AssRichText& rt) {
        rt.setUnderline(checked);
    }, QStringLiteral("Toggle Underline"), EditMergeGroup::None);
}

void EffectControlsPanel::applyStrikeoutChange(bool checked) {
    commitRichTextMutation([checked](core::AssRichText& rt) {
        rt.setStrikeout(checked);
    }, QStringLiteral("Toggle Strikeout"), EditMergeGroup::None);
}

void EffectControlsPanel::applySpacingChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setSpacing(m_spacing->value());
    }, QStringLiteral("Change Letter Spacing"), EditMergeGroup::Spacing);
}

void EffectControlsPanel::pickAndApplyColor(int channel) {
    QColor initial = Qt::white;
    QString title = QStringLiteral("Pick Color");
    switch (channel) {
        case 1: initial = m_primaryColorBtn->swatchColor(); title = QStringLiteral("Primary / Fill Color (\\1c)"); break;
        case 2: initial = m_secondaryColorBtn->swatchColor(); title = QStringLiteral("Secondary / Karaoke Color (\\2c)"); break;
        case 3: initial = m_outlineColorBtn->swatchColor(); title = QStringLiteral("Outline / Stroke Color (\\3c)"); break;
        case 4: initial = m_shadowColorBtn->swatchColor(); title = QStringLiteral("Shadow Color (\\4c)"); break;
        default: break;
    }
    const QColor chosen = QColorDialog::getColor(initial, this, title);
    if (!chosen.isValid()) {
        return;
    }
    const core::AssColor assCol = qColorToAssColor(chosen);
    commitRichTextMutation([channel, assCol](core::AssRichText& rt) {
        switch (channel) {
            case 1: rt.setPrimaryColor(assCol); break;
            case 2: rt.setSecondaryColor(assCol); break;
            case 3: rt.setOutlineColor(assCol); break;
            case 4: rt.setShadowColor(assCol); break;
            default: break;
        }
    }, title, EditMergeGroup::Color);
}

void EffectControlsPanel::applyOpacityChange(int opacityPercent) {
    const int clamped = std::clamp(opacityPercent, 0, 100);
    const uint8_t alphaByte = static_cast<uint8_t>(std::lround((1.0 - static_cast<double>(clamped) / 100.0) * 255.0));
    commitRichTextMutation([alphaByte](core::AssRichText& rt) {
        rt.setOverallAlpha(alphaByte);
    }, QStringLiteral("Change Opacity"), EditMergeGroup::Opacity);
}

void EffectControlsPanel::applyBorderChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setBorder(m_border->value());
    }, QStringLiteral("Change Border"), EditMergeGroup::Border);
}

void EffectControlsPanel::applyShadowChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setShadow(m_shadow->value());
    }, QStringLiteral("Change Shadow"), EditMergeGroup::Shadow);
}

void EffectControlsPanel::applyBlurChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setBlur(m_blur->value());
    }, QStringLiteral("Change Blur"), EditMergeGroup::Blur);
}

void EffectControlsPanel::applyFadeChange(bool updateIn, bool updateOut) {
    const int fadeIn = m_fadeInSpin->value();
    const int fadeOut = m_fadeOutSpin->value();
    const bool inMixed = !m_fadeInSpin->specialValueText().isEmpty();
    const bool outMixed = !m_fadeOutSpin->specialValueText().isEmpty();
    commitRichTextMutation([fadeIn, fadeOut, updateIn, updateOut, inMixed, outMixed](core::AssRichText& rt) {
        const auto cur = rt.fade().value_or(std::make_pair(0, 0));
        const int nextIn = (updateIn || !inMixed) ? fadeIn : cur.first;
        const int nextOut = (updateOut || !outMixed) ? fadeOut : cur.second;
        rt.setFade(nextIn, nextOut);
    }, QStringLiteral("Change Fade Transition"), EditMergeGroup::Fade);
}

void EffectControlsPanel::applyPositionChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        if (m_posEnabled->isChecked()) {
            rt.setPos(m_posX->value(), m_posY->value());
        } else {
            rt.clearPos();
        }
    }, QStringLiteral("Change Position"), EditMergeGroup::Pos);
}

void EffectControlsPanel::applyScaleXChange() {
    const double val = m_scaleX->value();
    const bool uniform = m_uniformScaleBtn && m_uniformScaleBtn->isChecked();
    if (uniform && !m_syncing) {
        const QSignalBlocker b(m_scaleY);
        m_scaleY->setValue(val);
    }
    commitRichTextMutation([val, uniform](core::AssRichText& rt) {
        rt.setScaleX(val);
        if (uniform) {
            rt.setScaleY(val);
        }
    }, QStringLiteral("Change Scale X"), EditMergeGroup::ScaleX);
}

void EffectControlsPanel::applyScaleYChange() {
    const double val = m_scaleY->value();
    const bool uniform = m_uniformScaleBtn && m_uniformScaleBtn->isChecked();
    if (uniform && !m_syncing) {
        const QSignalBlocker b(m_scaleX);
        m_scaleX->setValue(val);
    }
    commitRichTextMutation([val, uniform](core::AssRichText& rt) {
        rt.setScaleY(val);
        if (uniform) {
            rt.setScaleX(val);
        }
    }, QStringLiteral("Change Scale Y"), EditMergeGroup::ScaleY);
}

void EffectControlsPanel::applyRotationChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setRotationZ(m_rotZ->value());
    }, QStringLiteral("Change Rotation"), EditMergeGroup::RotationZ);
}

void EffectControlsPanel::applyRotationXChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setRotationX(m_rotX->value());
    }, QStringLiteral("Change 3D Tilt X"), EditMergeGroup::RotationX);
}

void EffectControlsPanel::applyRotationYChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setRotationY(m_rotY->value());
    }, QStringLiteral("Change 3D Tilt Y"), EditMergeGroup::RotationY);
}

void EffectControlsPanel::applyAlignmentChange(int an) {
    commitRichTextMutation([an](core::AssRichText& rt) {
        rt.setAlignment(an);
    }, QStringLiteral("Change Alignment"), EditMergeGroup::Alignment);
}

void EffectControlsPanel::resetAllOverrides() {
    commitRichTextMutation([](core::AssRichText& rt) {
        rt.clearLeadingStyleOverrides();
    }, QStringLiteral("Reset Style Overrides"), EditMergeGroup::None);
}

} // namespace aegicut::ui

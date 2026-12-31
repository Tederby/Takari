#include "ui/panels/EffectControlsPanel.hpp"

#include "core/KaraokeFxEngine.hpp"
#include "core/OverrideTag.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QColorDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace aegicut::ui {

namespace {

QColor assColorToQColor(const core::AssColor& c) noexcept {
    return QColor(
        static_cast<int>(c.r),
        static_cast<int>(c.g),
        static_cast<int>(c.b),
        255 - static_cast<int>(c.a)
    );
}

core::AssColor qColorToAssColor(const QColor& c) noexcept {
    core::AssColor out;
    out.r = static_cast<uint8_t>(std::clamp(c.red(), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(c.green(), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(c.blue(), 0, 255));
    out.a = static_cast<uint8_t>(std::clamp(255 - c.alpha(), 0, 255));
    return out;
}

std::optional<uint8_t> parseAssAlphaTag(const std::optional<std::string>& raw) {
    if (!raw || raw->empty()) {
        return std::nullopt;
    }
    std::string_view sv(*raw);
    if (sv.size() >= 2 && sv[0] == '&' && (sv[1] == 'H' || sv[1] == 'h')) {
        sv.remove_prefix(2);
    }
    if (!sv.empty() && sv.back() == '&') {
        sv.remove_suffix(1);
    }
    if (sv.empty()) {
        return std::nullopt;
    }
    std::string tmp(sv);
    char* endPtr = nullptr;
    const unsigned long parsed = std::strtoul(tmp.c_str(), &endPtr, 16);
    if (endPtr == tmp.c_str()) {
        return std::nullopt;
    }
    return static_cast<uint8_t>(parsed > 255ul ? 255ul : parsed);
}

std::string_view alphaTagForChannel(int channel) noexcept {
    switch (channel) {
        case 1: return "1a";
        case 2: return "2a";
        case 3: return "3a";
        case 4: return "4a";
        default: return "1a";
    }
}

} // namespace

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
    root->setContentsMargins(0, 0, 0, 8);
    root->setSpacing(0);

    // Top Style Assignment Bar (separates Style choice from per-line overrides)
    auto* topArea = new QWidget(container);
    auto* topLayout = new QVBoxLayout(topArea);
    topLayout->setContentsMargins(8, 6, 8, 6);
    topLayout->setSpacing(5);

    m_multiClipBanner = new QLabel(QString(), topArea);
    m_multiClipBanner->setProperty("badge", QStringLiteral("accent"));
    m_multiClipBanner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_multiClipBanner->setVisible(false);
    topLayout->addWidget(m_multiClipBanner);

    auto* styleRow = new QHBoxLayout();
    styleRow->setSpacing(4);
    auto* styleLbl = new QLabel(QStringLiteral("Style"), topArea);
    styleLbl->setObjectName(QStringLiteral("subtleLabel"));
    m_styleCombo = new QComboBox(topArea);
    m_styleCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_styleCombo->setMinimumContentsLength(6);
    m_styleCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_styleCombo->setToolTip(QStringLiteral("Assigned [V4+ Styles] definition for selected clip(s)"));
    installWheelScrollGuard(m_styleCombo);

    auto* editStyleBtn = new QPushButton(QStringLiteral("Edit"), topArea);
    editStyleBtn->setProperty("compact", true);
    editStyleBtn->setFixedWidth(40);
    editStyleBtn->setToolTip(QStringLiteral("Open Style Manager"));

    auto* moreStyleBtn = new QToolButton(topArea);
    moreStyleBtn->setText(QStringLiteral("⋯"));
    moreStyleBtn->setProperty("compact", true);
    moreStyleBtn->setFixedSize(26, 22);
    moreStyleBtn->setPopupMode(QToolButton::InstantPopup);
    moreStyleBtn->setToolTip(QStringLiteral("Style Actions — Save Look as Style or Reset Line Overrides"));
    auto* styleActionsMenu = new QMenu(moreStyleBtn);
    styleActionsMenu->addAction(QStringLiteral("Save Look as Style..."), this, &EffectControlsPanel::saveCurrentLookAsStyle);
    styleActionsMenu->addAction(QStringLiteral("Reset Line Overrides"), this, &EffectControlsPanel::resetAllOverrides);
    moreStyleBtn->setMenu(styleActionsMenu);

    styleRow->addWidget(styleLbl);
    styleRow->addWidget(m_styleCombo, 1);
    styleRow->addWidget(editStyleBtn);
    styleRow->addWidget(moreStyleBtn);
    topLayout->addLayout(styleRow);
    root->addWidget(topArea);

    connect(editStyleBtn, &QPushButton::clicked, this, &EffectControlsPanel::styleManagerRequested);

    buildTypographySection(container, root);
    buildAppearanceSection(container, root);
    buildTransformSection(container, root);
    buildMotionFadeSection(container, root);
    buildKeyframesSection(container, root);

    root->addStretch();

    scrollArea->setWidget(container);
    outerLayout->addWidget(scrollArea);

    refreshStyleOptions();

    // Signal connections
    connect(m_styleCombo, &QComboBox::currentTextChanged, this, [this](const QString& text) {
        if (!m_syncing && !text.isEmpty() && text != QLatin1String("—")) {
            applyAssignedStyleChange(text);
        }
    });
    connect(m_fontCombo, &QFontComboBox::currentFontChanged, this, &EffectControlsPanel::applyFontFamilyChange);
    if (m_fontCombo->lineEdit()) {
        connect(m_fontCombo->lineEdit(), &QLineEdit::returnPressed, this, [this]() {
            if (!m_syncing) {
                const QString fam = m_fontCombo->currentText().trimmed();
                if (!fam.isEmpty() && fam != QLatin1String("—")) {
                    applyFontFamilyChange(QFont(fam));
                }
            }
        });
    }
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

    connect(m_posEnabled, &QCheckBox::clicked, this, [this](bool) {
        if (m_posEnabled->isTristate()) {
            const QSignalBlocker b(m_posEnabled);
            m_posEnabled->setTristate(false);
            m_posEnabled->setChecked(true);
        }
        applyPositionChange(false, false, true);
    });
    connect(m_posX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
        applyPositionChange(true, false, false);
    });
    connect(m_posY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
        applyPositionChange(false, true, false);
    });
    connect(m_orgEnabled, &QCheckBox::clicked, this, [this](bool) {
        if (m_orgEnabled->isTristate()) {
            const QSignalBlocker b(m_orgEnabled);
            m_orgEnabled->setTristate(false);
            m_orgEnabled->setChecked(true);
        }
        applyOriginChange(false, false, true);
    });
    connect(m_orgX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
        if (!m_syncing && !m_orgEnabled->isChecked()) {
            const QSignalBlocker b(m_orgEnabled);
            m_orgEnabled->setTristate(false);
            m_orgEnabled->setChecked(true);
        }
        applyOriginChange(true, false, false);
    });
    connect(m_orgY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
        if (!m_syncing && !m_orgEnabled->isChecked()) {
            const QSignalBlocker b(m_orgEnabled);
            m_orgEnabled->setTristate(false);
            m_orgEnabled->setChecked(true);
        }
        applyOriginChange(false, true, false);
    });
    connect(m_scaleX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyScaleXChange(); });
    connect(m_scaleY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyScaleYChange(); });
    connect(m_rotZ, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyRotationChange(); });
    connect(m_rotX, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyRotationXChange(); });
    connect(m_rotY, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyRotationYChange(); });
    connect(m_alignGroup, &QButtonGroup::idClicked, this, [this](int an) { applyAlignmentChange(an); });

    if (m_model) {
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
            if (row == activeRow() || (m_selectionModel && m_selectionModel->isSelected(row))) {
                refreshFromModel();
            }
        });
        connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
            refreshStyleOptions();
            refreshFromModel();
        });
    }
}

void EffectControlsPanel::setSelectionModel(SubtitleSelectionModel* selectionModel) {
    if (m_selectionModel == selectionModel) {
        return;
    }
    if (m_selectionModel) {
        disconnect(m_selectionModel, nullptr, this, nullptr);
    }
    m_selectionModel = selectionModel;
    if (m_selectionModel) {
        connect(m_selectionModel, &SubtitleSelectionModel::selectionChanged, this,
                [this](const std::set<int>&, int) { refreshFromModel(); });
    }
    refreshFromModel();
}

void EffectControlsPanel::refreshStyleOptions() {
    if (!m_styleCombo || !m_model) {
        return;
    }
    const QSignalBlocker b(m_styleCombo);
    m_styleCombo->clear();
    for (const auto& s : m_model->document().styles()) {
        m_styleCombo->addItem(QString::fromStdString(s.name));
    }
    if (m_styleCombo->count() == 0) {
        m_styleCombo->addItem(QStringLiteral("Default"));
    }
}

void EffectControlsPanel::applyAssignedStyleChange(const QString& styleName) {
    if (m_syncing || !m_model || !m_undoStack || styleName.trimmed().isEmpty()) {
        return;
    }
    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) {
            targets.push_back(r);
        }
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) {
        return;
    }
    const std::string targetStyle = styleName.trimmed().toStdString();
    if (targets.size() == 1) {
        const int r = targets.front();
        const auto* cur = m_model->eventAt(r);
        if (!cur || cur->style == targetStyle) {
            return;
        }
        core::AssEvent updated = *cur;
        updated.style = targetStyle;
        m_undoStack->push(new EditEventCommand(
            m_model, r, *cur, updated, QStringLiteral("Assign Style"), EditMergeGroup::Metadata
        ));
        return;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur || cur->style == targetStyle) continue;
        core::AssEvent updated = *cur;
        updated.style = targetStyle;
        changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
    }
    if (!changes.empty()) {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model,
            std::move(changes),
            QStringLiteral("Assign Style \"%1\" (%2 clips)").arg(styleName).arg(targets.size()),
            EditMergeGroup::Metadata
        ));
    }
}

void EffectControlsPanel::setActiveRow(int row) {
    if (m_selectionModel) {
        m_selectionModel->selectRow(row);
    } else {
        refreshFromModel();
    }
}

void EffectControlsPanel::setSelectedRows(const std::vector<int>& rows, int primaryRow) {
    if (m_selectionModel) {
        std::set<int> rowSet(rows.begin(), rows.end());
        if (rowSet.empty() && primaryRow < 0) {
            m_selectionModel->clearSelection();
        } else {
            m_selectionModel->setSelection(rowSet, primaryRow);
        }
    } else {
        refreshFromModel();
    }
}

void EffectControlsPanel::setPlayheadMs(int64_t ms) {
    m_playheadMs = std::max<int64_t>(0, ms);
    if (m_kfStrip && m_model) {
        if (const auto* ev = m_model->eventAt(activeRow())) {
            m_kfStrip->setRelativePlayheadMs(m_playheadMs - ev->start.milliseconds());
        }
    }
    updateKeyframeStopwatchStates();
}

QPushButton* EffectControlsPanel::alignmentButton(int an) const noexcept {
    if (an < 1 || an > 9) {
        return nullptr;
    }
    return m_alignButtons[static_cast<size_t>(an - 1)];
}

void EffectControlsPanel::refreshFromModel() {
    m_syncing = true;
    const QSignalBlocker bStyle(m_styleCombo);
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
    const QSignalBlocker bOrgEn(m_orgEnabled);
    const QSignalBlocker bOrgX(m_orgX);
    const QSignalBlocker bOrgY(m_orgY);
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
    const int curActive = activeRow();
    const auto curSelected = selectedRows();
    if (m_model) {
        if (curActive >= 0 && m_model->eventAt(curActive) != nullptr &&
            (curSelected.empty() ||
             std::find(curSelected.begin(), curSelected.end(), curActive) != curSelected.end())) {
            targets.push_back(curActive);
        }
        for (const int r : curSelected) {
            if (r != curActive && m_model->eventAt(r) != nullptr) {
                targets.push_back(r);
            }
        }
        if (targets.empty() && m_model->eventAt(curActive) != nullptr) {
            targets.push_back(curActive);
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
        m_kfTracks.clear();
        if (m_kfCompatBar) {
            m_kfCompatBar->setVisible(false);
        }
        updateKeyframeStopwatchStates();
        m_syncing = false;
        return;
    }

    auto setDoubleOrMixed = [](QDoubleSpinBox* spin, double firstVal, bool mixed) {
        if (auto* scrub = qobject_cast<ScrubDoubleSpinBox*>(spin)) {
            scrub->setMixedScrubBaseValue(mixed ? std::optional<double>(firstVal) : std::nullopt);
        }
        if (mixed) {
            spin->setSpecialValueText(QStringLiteral("—"));
            spin->setValue(spin->minimum());
        } else {
            spin->setSpecialValueText(QString());
            spin->setValue(firstVal);
        }
    };
    auto setIntOrMixed = [](QSpinBox* spin, int firstVal, bool mixed) {
        if (auto* scrub = qobject_cast<ScrubSpinBox*>(spin)) {
            scrub->setMixedScrubBaseValue(mixed ? std::optional<int>(firstVal) : std::nullopt);
        }
        if (mixed) {
            spin->setSpecialValueText(QStringLiteral("—"));
            spin->setValue(spin->minimum());
        } else {
            spin->setSpecialValueText(QString());
            spin->setValue(firstVal);
        }
    };

    bool firstInit = false;
    QString styleFirst;
    bool styleMixed = false;
    bool hasTypoOv = false;
    bool hasAppOv = false;
    bool hasTransOv = false;
    bool hasMfOv = false;
    QString fontFirst;
    bool fontMixed = false;
    bool boldFirst = false, italicFirst = false, underFirst = false, strikeFirst = false;
    bool boldMixed = false, italicMixed = false, underMixed = false, strikeMixed = false;
    double spacingFirst = 0.0, blurFirst = 0.0;
    bool spacingMixed = false, blurMixed = false;
    int opacityFirst = 100, fadInFirst = 0, fadOutFirst = 0;
    bool opacityMixed = false, fadInMixed = false, fadOutMixed = false;
    QColor c1First(Qt::white), c2First(Qt::red), c3First(Qt::black), c4First(Qt::black);
    bool c1Mixed = false, c2Mixed = false, c3Mixed = false, c4Mixed = false;

    int resX = 1920;
    int resY = 1080;
    if (m_model) {
        if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
            const int v = std::atoi(sx->c_str());
            if (v > 0) resX = v;
        }
        if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
            const int v = std::atoi(sy->c_str());
            if (v > 0) resY = v;
        }
    }

    bool posEnabledFirst = false, posEnabledMixed = false;
    bool hasMove = false;
    std::optional<core::AssMove> firstMove;
    double posXFirst = static_cast<double>(resX) * 0.5;
    double posYFirst = static_cast<double>(resY) * 0.5;
    bool posXMixed = false, posYMixed = false;
    bool orgEnabledFirst = false, orgEnabledMixed = false;
    double orgXFirst = static_cast<double>(resX) * 0.5;
    double orgYFirst = static_cast<double>(resY) * 0.5;
    bool orgXMixed = false, orgYMixed = false;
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

        if (rt.fontName() || rt.fontSize() || rt.bold() || rt.italic() || rt.underline() || rt.strikeout() || rt.spacing()) {
            hasTypoOv = true;
        }
        if (rt.primaryColor() || rt.secondaryColor() || rt.outlineColor() || rt.shadowColor() ||
            rt.findTagValue("1a") || rt.findTagValue("2a") || rt.findTagValue("3a") || rt.findTagValue("4a") ||
            rt.overallAlpha() || rt.border() || rt.shadow() || rt.blur()) {
            hasAppOv = true;
        }
        if (rt.pos() || rt.move() || rt.origin() || rt.scaleX() || rt.scaleY() || rt.rotationZ() || rt.alignment()) {
            hasTransOv = true;
        }
        if (rt.fade() || rt.rotationX() || rt.rotationY() || rt.move() || !rt.findAllTagValues("t").empty()) {
            hasMfOv = true;
        }

        const QString evStyleName = QString::fromStdString(ev->style);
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

        auto resolveChannelColor = [&](const std::optional<core::AssColor>& ovColor,
                                       std::string_view alphaTag,
                                       const core::AssColor& fallback) {
            core::AssColor col = ovColor.value_or(fallback);
            if (const auto ovAlpha = parseAssAlphaTag(rt.findTagValue(alphaTag))) {
                col.a = *ovAlpha;
            } else if (ovColor.has_value()) {
                col.a = fallback.a;
            }
            return assColorToQColor(col);
        };
        const QColor c1 = resolveChannelColor(rt.primaryColor(), "1a", style ? style->primaryColor : core::AssColor{255, 255, 255, 0});
        const QColor c2 = resolveChannelColor(rt.secondaryColor(), "2a", style ? style->secondaryColor : core::AssColor{255, 0, 0, 0});
        const QColor c3 = resolveChannelColor(rt.outlineColor(), "3a", style ? style->outlineColor : core::AssColor{0, 0, 0, 0});
        const QColor c4 = resolveChannelColor(rt.shadowColor(), "4a", style ? style->backColor : core::AssColor{0, 0, 0, 0});

        const auto pos = rt.pos();
        const auto mv = rt.move();
        const bool pEn = pos.has_value();
        const bool mEn = !pEn && mv.has_value();
        if (mEn) {
            hasMove = true;
            if (!firstMove.has_value()) {
                firstMove = mv;
            }
        }
        const int an = rt.alignment().value_or(style ? style->alignment : 2);
        const auto [defAx, defAy] = core::defaultAnchorPosition(
            an, resX, resY,
            ev->marginL > 0 ? ev->marginL : (style ? style->marginL : 10),
            ev->marginR > 0 ? ev->marginR : (style ? style->marginR : 10),
            ev->marginV > 0 ? ev->marginV : (style ? style->marginV : 10)
        );
        const double px = pEn ? pos->first : (mEn ? mv->x1 : defAx);
        const double py = pEn ? pos->second : (mEn ? mv->y1 : defAy);
        const auto org = rt.origin();
        const bool oEn = org.has_value();
        const double ox = oEn ? org->first : px;
        const double oy = oEn ? org->second : py;
        const double sx = rt.scaleX().value_or(style ? style->scaleX : 100.0);
        const double sy = rt.scaleY().value_or(style ? style->scaleY : 100.0);
        const double rz = rt.rotationZ().value_or(style ? style->angle : 0.0);
        const double rx = rt.rotationX().value_or(0.0);
        const double ry = rt.rotationY().value_or(0.0);
        const double fs = rt.fontSize().value_or(style ? style->fontSize : 48.0);
        const double bd = rt.border().value_or(style ? style->outline : 2.0);
        const double sh = rt.shadow().value_or(style ? style->shadow : 2.0);

        if (!firstInit) {
            styleFirst = evStyleName;
            fontFirst = fn;
            boldFirst = bVal; italicFirst = iVal; underFirst = uVal; strikeFirst = sVal;
            spacingFirst = sp; blurFirst = bl;
            opacityFirst = opPct; fadInFirst = fIn; fadOutFirst = fOut;
            c1First = c1; c2First = c2; c3First = c3; c4First = c4;
            posEnabledFirst = pEn; posXFirst = px; posYFirst = py;
            orgEnabledFirst = oEn; orgXFirst = ox; orgYFirst = oy;
            scaleXFirst = sx; scaleYFirst = sy;
            rotZFirst = rz; rotXFirst = rx; rotYFirst = ry;
            fsFirst = fs; bordFirst = bd; shadFirst = sh; anFirst = an;
            firstInit = true;
        } else {
            if (evStyleName != styleFirst) styleMixed = true;
            if (fn != fontFirst) fontMixed = true;
            if (bVal != boldFirst) boldMixed = true;
            if (iVal != italicFirst) italicMixed = true;
            if (uVal != underFirst) underMixed = true;
            if (sVal != strikeFirst) strikeMixed = true;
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
            if (oEn != orgEnabledFirst) orgEnabledMixed = true;
            if (std::abs(ox - orgXFirst) > 0.05) orgXMixed = true;
            if (std::abs(oy - orgYFirst) > 0.05) orgYMixed = true;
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

    if (m_styleCombo) {
        if (styleMixed) {
            if (m_styleCombo->findText(QStringLiteral("—")) < 0) {
                m_styleCombo->addItem(QStringLiteral("—"));
            }
            m_styleCombo->setCurrentText(QStringLiteral("—"));
        } else {
            const int dashIdx = m_styleCombo->findText(QStringLiteral("—"));
            if (dashIdx >= 0) {
                m_styleCombo->removeItem(dashIdx);
            }
            if (!styleFirst.isEmpty() && m_styleCombo->findText(styleFirst) < 0) {
                m_styleCombo->addItem(styleFirst);
            }
            m_styleCombo->setCurrentText(styleFirst);
        }
    }
    if (m_typoSection) m_typoSection->setActiveIndicator(hasTypoOv);
    if (m_appearanceSection) m_appearanceSection->setActiveIndicator(hasAppOv);
    if (m_transformSection) m_transformSection->setActiveIndicator(hasTransOv);
    if (m_motionFadeSection) m_motionFadeSection->setActiveIndicator(hasMfOv);

    if (fontMixed) {
        m_fontCombo->setEditText(QStringLiteral("—"));
    } else {
        m_fontCombo->setCurrentFont(QFont(fontFirst));
        if (m_fontCombo->currentFont().family().compare(fontFirst, Qt::CaseInsensitive) != 0) {
            // Preserve custom/MKV-embedded font names not installed on OS
            m_fontCombo->setEditText(fontFirst);
        }
    }
    auto applyToggleState = [](QPushButton* btn, bool checked, bool mixed) {
        btn->setChecked(!mixed && checked);
        if (btn->property("mixed").toBool() != mixed) {
            btn->setProperty("mixed", mixed);
            if (btn->style()) {
                btn->style()->unpolish(btn);
                btn->style()->polish(btn);
            }
        }
    };
    applyToggleState(m_boldBtn, boldFirst, boldMixed);
    applyToggleState(m_italicBtn, italicFirst, italicMixed);
    applyToggleState(m_underlineBtn, underFirst, underMixed);
    applyToggleState(m_strikeBtn, strikeFirst, strikeMixed);
    setDoubleOrMixed(m_spacing, spacingFirst, spacingMixed);

    m_primaryColorBtn->setSwatchColor(c1First, c1Mixed);
    m_secondaryColorBtn->setSwatchColor(c2First, c2Mixed);
    m_outlineColorBtn->setSwatchColor(c3First, c3Mixed);
    m_shadowColorBtn->setSwatchColor(c4First, c4Mixed);

    m_opacitySlider->setValue(opacityMixed ? 50 : opacityFirst);
    m_opacitySlider->setToolTip(opacityMixed
                                    ? QStringLiteral("Opacity: Mixed values across selected clips — drag to apply uniformly")
                                    : QStringLiteral("Overall Opacity mapped to ASS \\alpha"));
    setIntOrMixed(m_opacitySpin, opacityFirst, opacityMixed);
    setDoubleOrMixed(m_blur, blurFirst, blurMixed);
    setIntOrMixed(m_fadeInSpin, fadInFirst, fadInMixed);
    setIntOrMixed(m_fadeOutSpin, fadOutFirst, fadOutMixed);

    m_posEnabled->setText(hasMove ? QStringLiteral("Override \\pos (\\move)") : QStringLiteral("Override \\pos"));
    if (hasMove && firstMove.has_value()) {
        const QString moveTip = QStringLiteral("Animated \\move(%1, %2 → %3, %4) active — X/Y show start coordinates; editing X/Y adjusts move start without overwriting \\move")
                                    .arg(firstMove->x1, 0, 'f', 1)
                                    .arg(firstMove->y1, 0, 'f', 1)
                                    .arg(firstMove->x2, 0, 'f', 1)
                                    .arg(firstMove->y2, 0, 'f', 1);
        m_posEnabled->setToolTip(moveTip);
        m_posX->setToolTip(moveTip);
        m_posY->setToolTip(moveTip);
    } else {
        m_posEnabled->setToolTip(QStringLiteral("Override static clip position (\\pos)"));
        m_posX->setToolTip(QStringLiteral("Position X (PlayRes px) — drag to scrub, click to type"));
        m_posY->setToolTip(QStringLiteral("Position Y (PlayRes px) — drag to scrub, click to type"));
    }
    if (posEnabledMixed) {
        m_posEnabled->setTristate(true);
        m_posEnabled->setCheckState(Qt::PartiallyChecked);
    } else {
        m_posEnabled->setTristate(false);
        m_posEnabled->setChecked(posEnabledFirst);
    }

    setDoubleOrMixed(m_posX, posXFirst, posXMixed);
    setDoubleOrMixed(m_posY, posYFirst, posYMixed);
    if (m_orgEnabled && m_orgX && m_orgY) {
        m_orgEnabled->setTristate(orgEnabledMixed);
        m_orgEnabled->setCheckState(orgEnabledMixed ? Qt::PartiallyChecked : (orgEnabledFirst ? Qt::Checked : Qt::Unchecked));
        m_orgX->setEnabled(orgEnabledFirst || orgEnabledMixed);
        m_orgY->setEnabled(orgEnabledFirst || orgEnabledMixed);
        setDoubleOrMixed(m_orgX, orgXFirst, orgXMixed);
        setDoubleOrMixed(m_orgY, orgYFirst, orgYMixed);
    }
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

    if (const auto* activeEv = m_model->eventAt(activeRow() >= 0 ? activeRow() : targets.front())) {
        m_kfTracks = core::extractKeyframeTracksFromEvent(*activeEv);
    } else {
        m_kfTracks.clear();
    }
    if (m_keyframesSection) {
        m_keyframesSection->setActiveIndicator(!m_kfTracks.empty());
    }
    refreshKeyframeUi();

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
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) {
            targets.push_back(r);
        }
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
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

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* current = m_model->eventAt(r);
        if (!current) continue;
        core::AssEvent updated = *current;
        auto rt = updated.richText();
        mutator(rt);
        const std::string nextText = rt.serialize();
        if (nextText != current->text) {
            updated.text = nextText;
            changes.push_back(BatchEditEventsCommand::RowChange{r, *current, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    m_undoStack->push(new BatchEditEventsCommand(
        m_model,
        std::move(changes),
        QStringLiteral("%1 (%2 clips)").arg(description).arg(targets.size()),
        mergeGroup
    ));
}

void EffectControlsPanel::saveCurrentLookAsStyle() {
    if (!m_model || !m_undoStack) {
        return;
    }
    const auto* ev = m_model->eventAt(activeRow());
    if (!ev) {
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(
        this,
        QStringLiteral("Save Look as Style"),
        QStringLiteral("New ASS Style name:"),
        QLineEdit::Normal,
        QStringLiteral("CustomStyle"),
        &ok
    ).trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;

    // Resolve actual style + overrides from active event so mixed multi-select spinbox minimums never corrupt the new style!
    core::AssStyle newStyle;
    if (const auto* base = after.findStyle(ev->style)) {
        newStyle = *base;
    }
    const auto rt = ev->richText();
    newStyle.name = name.toStdString();
    if (const auto fn = rt.fontName(); fn && !fn->empty()) newStyle.fontName = *fn;
    if (const auto fs = rt.fontSize()) newStyle.fontSize = *fs;
    if (const auto b = rt.bold()) newStyle.bold = *b;
    if (const auto it = rt.italic()) newStyle.italic = *it;
    if (const auto u = rt.underline()) newStyle.underline = *u;
    if (const auto s = rt.strikeout()) newStyle.strikeOut = *s;
    if (const auto sp = rt.spacing()) newStyle.spacing = *sp;
    if (const auto c1 = rt.primaryColor()) {
        newStyle.primaryColor.r = c1->r;
        newStyle.primaryColor.g = c1->g;
        newStyle.primaryColor.b = c1->b;
    }
    if (const auto c2 = rt.secondaryColor()) {
        newStyle.secondaryColor.r = c2->r;
        newStyle.secondaryColor.g = c2->g;
        newStyle.secondaryColor.b = c2->b;
    }
    if (const auto c3 = rt.outlineColor()) {
        newStyle.outlineColor.r = c3->r;
        newStyle.outlineColor.g = c3->g;
        newStyle.outlineColor.b = c3->b;
    }
    if (const auto c4 = rt.shadowColor()) {
        newStyle.backColor.r = c4->r;
        newStyle.backColor.g = c4->g;
        newStyle.backColor.b = c4->b;
    }
    if (const auto a1 = parseAssAlphaTag(rt.findTagValue("1a"))) newStyle.primaryColor.a = *a1;
    if (const auto a2 = parseAssAlphaTag(rt.findTagValue("2a"))) newStyle.secondaryColor.a = *a2;
    if (const auto a3 = parseAssAlphaTag(rt.findTagValue("3a"))) newStyle.outlineColor.a = *a3;
    if (const auto a4 = parseAssAlphaTag(rt.findTagValue("4a"))) newStyle.backColor.a = *a4;
    if (const auto al = rt.overallAlpha()) {
        newStyle.primaryColor.a = *al;
        newStyle.secondaryColor.a = *al;
        newStyle.outlineColor.a = *al;
        newStyle.backColor.a = *al;
    }
    if (const auto bd = rt.border()) newStyle.outline = *bd;
    if (const auto sh = rt.shadow()) newStyle.shadow = *sh;
    if (const auto sx = rt.scaleX()) newStyle.scaleX = *sx;
    if (const auto sy = rt.scaleY()) newStyle.scaleY = *sy;
    if (const auto rz = rt.rotationZ()) newStyle.angle = *rz;
    if (const auto an = rt.alignment()) newStyle.alignment = *an;

    const int existingIdx = after.findStyleIndex(newStyle.name);
    if (existingIdx >= 0) {
        after.setStyle(static_cast<size_t>(existingIdx), newStyle);
    } else {
        after.addStyle(newStyle);
    }

    // Assign the newly saved style to all selected clips
    std::vector<int> targets = selectedRows();
    if (targets.empty() && activeRow() >= 0) {
        targets.push_back(activeRow());
    }
    for (const int r : targets) {
        if (r >= 0 && static_cast<size_t>(r) < after.eventCount()) {
            core::AssEvent updated = after.eventAt(static_cast<size_t>(r));
            updated.style = newStyle.name;
            after.setEvent(static_cast<size_t>(r), std::move(updated));
        }
    }

    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Save Style \"%1\"").arg(name)
    ));
}

void EffectControlsPanel::applySelectedAnimationPreset() {
    if (!m_model || !m_undoStack || !m_animPresetCombo) {
        return;
    }
    const auto preset = static_cast<core::SignAnimationPreset>(m_animPresetCombo->currentData().toInt());
    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) targets.push_back(r);
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) {
        return;
    }

    int rx = 1920;
    int ry = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int v = std::atoi(sx->c_str());
        if (v > 0) rx = v;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int v = std::atoi(sy->c_str());
        if (v > 0) ry = v;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* orig = m_model->eventAt(r);
        if (!orig) continue;
        core::AssEvent updated = *orig;
        if (core::applySignAnimationPreset(updated, preset, rx, ry) && updated.text != orig->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *orig, std::move(updated)});
        }
    }
    if (!changes.empty()) {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model,
            std::move(changes),
            QStringLiteral("Apply Animation FX (%1)").arg(m_animPresetCombo->currentText())
        ));
    }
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
    bool wasMixed = false;
    QString title = QStringLiteral("Pick Color");
    switch (channel) {
        case 1:
            initial = m_primaryColorBtn->swatchColor();
            wasMixed = m_primaryColorBtn->isMixed();
            title = QStringLiteral("Primary / Fill Color (\\1c)");
            break;
        case 2:
            initial = m_secondaryColorBtn->swatchColor();
            wasMixed = m_secondaryColorBtn->isMixed();
            title = QStringLiteral("Secondary / Karaoke Color (\\2c)");
            break;
        case 3:
            initial = m_outlineColorBtn->swatchColor();
            wasMixed = m_outlineColorBtn->isMixed();
            title = QStringLiteral("Outline / Stroke Color (\\3c)");
            break;
        case 4:
            initial = m_shadowColorBtn->swatchColor();
            wasMixed = m_shadowColorBtn->isMixed();
            title = QStringLiteral("Shadow Color (\\4c)");
            break;
        default: break;
    }
    const QColor chosen = QColorDialog::getColor(initial, this, title, QColorDialog::ShowAlphaChannel);
    if (!chosen.isValid()) {
        return;
    }
    const core::AssColor assCol = qColorToAssColor(chosen);
    const bool alphaChanged = (chosen.alpha() != initial.alpha()) || wasMixed;
    const std::string_view alphaTag = alphaTagForChannel(channel);
    commitRichTextMutation([channel, assCol, alphaChanged, alphaTag](core::AssRichText& rt) {
        switch (channel) {
            case 1: rt.setPrimaryColor(assCol); break;
            case 2: rt.setSecondaryColor(assCol); break;
            case 3: rt.setOutlineColor(assCol); break;
            case 4: rt.setShadowColor(assCol); break;
            default: break;
        }
        if (assCol.a != 0 || alphaChanged || rt.findTagValue(alphaTag).has_value()) {
            rt.setTag(alphaTag, assCol.toAssOverrideAlpha());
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

void EffectControlsPanel::applyPositionChange(bool updateX, bool updateY, bool toggleEnabled) {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const bool enabled = m_posEnabled->isChecked();
    const double uiX = m_posX->value();
    const double uiY = m_posY->value();
    const bool xMixed = !m_posX->specialValueText().isEmpty();
    const bool yMixed = !m_posY->specialValueText().isEmpty();

    int resX = 1920;
    int resY = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int v = std::atoi(sx->c_str());
        if (v > 0) resX = v;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int v = std::atoi(sy->c_str());
        if (v > 0) resY = v;
    }

    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) targets.push_back(r);
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) {
        return;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    const bool shouldClear = toggleEnabled && !enabled;
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        core::AssEvent updated = *cur;
        auto rt = updated.richText();
        if (shouldClear) {
            rt.clearPos();
        } else {
            const auto* st = m_model->document().findStyle(cur->style);
            const int an = rt.alignment().value_or(st ? st->alignment : 2);
            const auto [defX, defY] = core::defaultAnchorPosition(
                an, resX, resY,
                cur->marginL > 0 ? cur->marginL : (st ? st->marginL : 10),
                cur->marginR > 0 ? cur->marginR : (st ? st->marginR : 10),
                cur->marginV > 0 ? cur->marginV : (st ? st->marginV : 10)
            );
            const auto existingPos = rt.pos();
            const auto existingMove = rt.move();
            if (!existingPos.has_value() && existingMove.has_value()) {
                if (toggleEnabled && targets.size() > 1) {
                    // Never silently destroy \move on animated clips during multi-select \pos toggle
                    continue;
                }
                const double curX = existingMove->x1;
                const double curY = existingMove->y1;
                const double nextX = (updateX || (!xMixed && !toggleEnabled)) ? uiX : (xMixed ? curX : uiX);
                const double nextY = (updateY || (!yMixed && !toggleEnabled)) ? uiY : (yMixed ? curY : uiY);
                if (!toggleEnabled) {
                    core::AssMove updatedMove = *existingMove;
                    updatedMove.x1 = nextX;
                    updatedMove.y1 = nextY;
                    rt.setMove(updatedMove);
                } else {
                    rt.setPos(nextX, nextY);
                }
            } else {
                const double curX = existingPos ? existingPos->first : defX;
                const double curY = existingPos ? existingPos->second : defY;

                // Never overwrite untouched mixed axis with spinbox minimum (-4096.0)!
                const double nextX = (updateX || (!xMixed && !toggleEnabled)) ? uiX : (xMixed ? curX : uiX);
                const double nextY = (updateY || (!yMixed && !toggleEnabled)) ? uiY : (yMixed ? curY : uiY);
                rt.setPos(nextX, nextY);
            }
        }
        updated.text = rt.serialize();
        if (updated.text != cur->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            QStringLiteral("Change Position"), EditMergeGroup::Pos
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes),
            QStringLiteral("Change Position (%1 clips)").arg(targets.size()),
            EditMergeGroup::Pos
        ));
    }
}

void EffectControlsPanel::applyOriginChange(bool updateX, bool updateY, bool toggleEnabled) {
    if (m_syncing || !m_model || !m_undoStack || !m_orgEnabled || !m_orgX || !m_orgY) {
        return;
    }
    const bool enabled = m_orgEnabled->isChecked();
    const double uiX = m_orgX->value();
    const double uiY = m_orgY->value();
    const bool xMixed = !m_orgX->specialValueText().isEmpty();
    const bool yMixed = !m_orgY->specialValueText().isEmpty();

    int resX = 1920;
    int resY = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int v = std::atoi(sx->c_str());
        if (v > 0) resX = v;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int v = std::atoi(sy->c_str());
        if (v > 0) resY = v;
    }

    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) targets.push_back(r);
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) {
        return;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    const bool shouldClear = toggleEnabled && !enabled;
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        core::AssEvent updated = *cur;
        auto rt = updated.richText();
        if (shouldClear) {
            rt.clearOrigin();
        } else {
            // Compute per-clip fallback anchor directly (never read m_posX/m_posY spinbox minimum -4096.0!)
            const auto* st = m_model->document().findStyle(cur->style);
            const int an = rt.alignment().value_or(st ? st->alignment : 2);
            const auto [defX, defY] = core::defaultAnchorPosition(
                an, resX, resY,
                cur->marginL > 0 ? cur->marginL : (st ? st->marginL : 10),
                cur->marginR > 0 ? cur->marginR : (st ? st->marginR : 10),
                cur->marginV > 0 ? cur->marginV : (st ? st->marginV : 10)
            );
            const auto existingOrg = rt.origin();
            const auto existingPos = rt.pos();
            const auto existingMove = rt.move();
            const double curX = existingOrg
                                    ? existingOrg->first
                                    : (existingPos ? existingPos->first : (existingMove ? existingMove->x1 : defX));
            const double curY = existingOrg
                                    ? existingOrg->second
                                    : (existingPos ? existingPos->second : (existingMove ? existingMove->y1 : defY));
            const double nextX = (updateX || (!xMixed && !toggleEnabled)) ? uiX : (xMixed ? curX : uiX);
            const double nextY = (updateY || (!yMixed && !toggleEnabled)) ? uiY : (yMixed ? curY : uiY);
            rt.setOrigin(nextX, nextY);
        }
        updated.text = rt.serialize();
        if (updated.text != cur->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            QStringLiteral("Change Pivot Origin"), EditMergeGroup::Pos
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes),
            QStringLiteral("Change Pivot Origin (%1 clips)").arg(targets.size()),
            EditMergeGroup::Pos
        ));
    }
}

void EffectControlsPanel::triggerStopwatchForProperty(core::KeyframeProperty prop, bool pairPositionXY) {
    if (!m_model || !m_kfPropCombo) return;
    const auto* ev = m_model->eventAt(activeRow());
    if (!ev) return;

    constexpr int64_t kAtKeyframeTolMs = 25;
    const int64_t durMs = std::max<int64_t>(200, ev->durationMs());
    const int64_t relMs = std::clamp<int64_t>(m_playheadMs - ev->start.milliseconds(), 0, durMs);

    const int idx = m_kfPropCombo->findData(static_cast<int>(prop));
    if (idx >= 0) {
        m_kfPropCombo->setCurrentIndex(idx);
    }

    auto findPointNear = [&](const core::KeyframeTrack* tr) -> int {
        if (!tr) return -1;
        for (size_t i = 0; i < tr->points.size(); ++i) {
            if (std::abs(tr->points[i].timeMs - relMs) <= kAtKeyframeTolMs) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    if (pairPositionXY) {
        auto* trX = findTrack(core::KeyframeProperty::PosX);
        auto* trY = findTrack(core::KeyframeProperty::PosY);
        const int hitX = findPointNear(trX);
        const int hitY = findPointNear(trY);
        if (hitX >= 0 || hitY >= 0) {
            // Playhead is already on a Position keyframe -> toggle it off at playhead
            if (trX && hitX >= 0) {
                trX->points.erase(trX->points.begin() + hitX);
            }
            if (trY && hitY >= 0) {
                trY->points.erase(trY->points.begin() + hitY);
            }
            std::erase_if(m_kfTracks, [](const core::KeyframeTrack& t) {
                return (t.property == core::KeyframeProperty::PosX || t.property == core::KeyframeProperty::PosY) &&
                       t.points.empty();
            });
            m_selectedKfIndex = 0;
            commitKeyframeTracks(
                QStringLiteral("Remove Position Keyframe"),
                {core::KeyframeProperty::PosX, core::KeyframeProperty::PosY}
            );
            return;
        }

        if (m_keyframesSection && !m_keyframesSection->isExpanded()) {
            m_keyframesSection->setExpanded(true);
        }
        auto seedAxis = [&](core::KeyframeProperty axisProp) {
            auto* tr = findTrack(axisProp);
            if (!tr) {
                core::KeyframeTrack created;
                created.property = axisProp;
                created.points.push_back(core::KeyframePoint{relMs, defaultValueForKeyframeProperty(axisProp), core::KeyframeEasing::EaseInOut, 1.0});
                core::normalizeKeyframeTrack(created);
                m_kfTracks.push_back(std::move(created));
            } else {
                const double val = core::evaluateKeyframeTrack(*tr, relMs);
                tr->points.push_back(core::KeyframePoint{relMs, val, core::KeyframeEasing::EaseInOut, 1.0});
                core::normalizeKeyframeTrack(*tr);
            }
        };
        seedAxis(core::KeyframeProperty::PosX);
        seedAxis(core::KeyframeProperty::PosY);
        if (auto* tr = findTrack(core::KeyframeProperty::PosX)) {
            for (size_t i = 0; i < tr->points.size(); ++i) {
                if (tr->points[i].timeMs == relMs) {
                    m_selectedKfIndex = static_cast<int>(i);
                    break;
                }
            }
        }
        commitKeyframeTracks(
            QStringLiteral("Add Position Keyframe"),
            {core::KeyframeProperty::PosX, core::KeyframeProperty::PosY}
        );
        return;
    }

    if (auto* tr = findTrack(prop)) {
        const int hit = findPointNear(tr);
        if (hit >= 0) {
            tr->points.erase(tr->points.begin() + hit);
            if (tr->points.empty()) {
                std::erase_if(m_kfTracks, [prop](const core::KeyframeTrack& t) { return t.property == prop; });
                m_selectedKfIndex = -1;
            } else {
                m_selectedKfIndex = std::clamp(hit, 0, static_cast<int>(tr->points.size()) - 1);
            }
            commitKeyframeTracks(QStringLiteral("Remove Keyframe"), {prop});
            return;
        }
    }

    if (m_keyframesSection && !m_keyframesSection->isExpanded()) {
        m_keyframesSection->setExpanded(true);
    }
    addKeyframeAtPlayhead(-1);
}

void EffectControlsPanel::applyScaleXChange() {
    if (m_syncing || !m_model || !m_undoStack || !m_scaleX) {
        return;
    }
    const double val = m_scaleX->value();
    const bool uniform = m_uniformScaleBtn && m_uniformScaleBtn->isChecked();

    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) targets.push_back(r);
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) {
        return;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        core::AssEvent updated = *cur;
        auto rt = updated.richText();
        const auto* st = m_model->document().findStyle(cur->style);
        const double curX = rt.scaleX().value_or(st ? st->scaleX : 100.0);
        const double curY = rt.scaleY().value_or(st ? st->scaleY : 100.0);
        rt.setScaleX(val);
        if (uniform) {
            // Preserve each clip's intentional non-uniform aspect ratio instead of flattening X == Y
            const double nextY = (curX > 1e-6) ? std::clamp(curY * (val / curX), 1.0, 1000.0) : val;
            rt.setScaleY(nextY);
        }
        updated.text = rt.serialize();
        if (updated.text != cur->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            QStringLiteral("Change Scale X"), EditMergeGroup::ScaleX
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes),
            QStringLiteral("Change Scale X (%1 clips)").arg(targets.size()),
            EditMergeGroup::ScaleX
        ));
    }
}

void EffectControlsPanel::applyScaleYChange() {
    if (m_syncing || !m_model || !m_undoStack || !m_scaleY) {
        return;
    }
    const double val = m_scaleY->value();
    const bool uniform = m_uniformScaleBtn && m_uniformScaleBtn->isChecked();

    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) targets.push_back(r);
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) {
        return;
    }

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        core::AssEvent updated = *cur;
        auto rt = updated.richText();
        const auto* st = m_model->document().findStyle(cur->style);
        const double curX = rt.scaleX().value_or(st ? st->scaleX : 100.0);
        const double curY = rt.scaleY().value_or(st ? st->scaleY : 100.0);
        rt.setScaleY(val);
        if (uniform) {
            const double nextX = (curY > 1e-6) ? std::clamp(curX * (val / curY), 1.0, 1000.0) : val;
            rt.setScaleX(nextX);
        }
        updated.text = rt.serialize();
        if (updated.text != cur->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
        }
    }
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            QStringLiteral("Change Scale Y"), EditMergeGroup::ScaleY
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes),
            QStringLiteral("Change Scale Y (%1 clips)").arg(targets.size()),
            EditMergeGroup::ScaleY
        ));
    }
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

core::KeyframeTrack* EffectControlsPanel::findTrack(core::KeyframeProperty prop) {
    for (auto& tr : m_kfTracks) {
        if (tr.property == prop) return &tr;
    }
    return nullptr;
}

double EffectControlsPanel::defaultValueForKeyframeProperty(core::KeyframeProperty prop) const {
    const auto* ev = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
    const auto* st = (ev && m_model) ? m_model->document().findStyle(ev->style) : nullptr;
    const auto rt = ev ? ev->richText() : core::AssRichText{};
    switch (prop) {
        case core::KeyframeProperty::ScaleUniform:
        case core::KeyframeProperty::ScaleX:    return rt.scaleX().value_or(st ? st->scaleX : 100.0);
        case core::KeyframeProperty::ScaleY:    return rt.scaleY().value_or(st ? st->scaleY : 100.0);
        case core::KeyframeProperty::RotationZ: return rt.rotationZ().value_or(st ? st->angle : 0.0);
        case core::KeyframeProperty::RotationX: return rt.rotationX().value_or(0.0);
        case core::KeyframeProperty::RotationY: return rt.rotationY().value_or(0.0);
        case core::KeyframeProperty::Opacity: {
            const uint8_t al = rt.overallAlpha().value_or(st ? st->primaryColor.a : uint8_t{0});
            return std::round((1.0 - static_cast<double>(al) / 255.0) * 100.0);
        }
        case core::KeyframeProperty::FontSize:  return rt.fontSize().value_or(st ? st->fontSize : 48.0);
        case core::KeyframeProperty::Border:    return rt.border().value_or(st ? st->outline : 2.0);
        case core::KeyframeProperty::Shadow:    return rt.shadow().value_or(st ? st->shadow : 2.0);
        case core::KeyframeProperty::Blur:      return rt.blur().value_or(0.0);
        case core::KeyframeProperty::PosX:
        case core::KeyframeProperty::PosY: {
            if (rt.pos()) {
                return (prop == core::KeyframeProperty::PosX) ? rt.pos()->first : rt.pos()->second;
            }
            if (const auto mv = rt.move()) {
                return (prop == core::KeyframeProperty::PosX) ? mv->x1 : mv->y1;
            }
            int resX = 1920, resY = 1080;
            if (m_model) {
                if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
                    const int v = std::atoi(sx->c_str());
                    if (v > 0) resX = v;
                }
                if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
                    const int v = std::atoi(sy->c_str());
                    if (v > 0) resY = v;
                }
            }
            const int an = rt.alignment().value_or(st ? st->alignment : 2);
            const int mL = ev && ev->marginL > 0 ? ev->marginL : (st ? st->marginL : 10);
            const int mR = ev && ev->marginR > 0 ? ev->marginR : (st ? st->marginR : 10);
            const int mV = ev && ev->marginV > 0 ? ev->marginV : (st ? st->marginV : 10);
            const auto [ax, ay] = core::defaultAnchorPosition(an, resX, resY, mL, mR, mV);
            return (prop == core::KeyframeProperty::PosX) ? ax : ay;
        }
    }
    return 100.0;
}

void EffectControlsPanel::updateKeyframeStopwatchStates() {
    const auto* ev = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
    const bool hasRelPh = (ev != nullptr);
    const int64_t relPh = ev ? (m_playheadMs - ev->start.milliseconds()) : -1;
    constexpr int64_t kAtKeyframeTolMs = 25;

    auto computeState = [&](std::initializer_list<core::KeyframeProperty> props) -> KeyframeButtonState {
        bool hasTrack = false;
        for (const auto p : props) {
            for (const auto& tr : m_kfTracks) {
                if (tr.property != p || tr.points.empty()) {
                    continue;
                }
                hasTrack = true;
                if (hasRelPh) {
                    for (const auto& pt : tr.points) {
                        if (std::abs(pt.timeMs - relPh) <= kAtKeyframeTolMs) {
                            return KeyframeButtonState::AtKeyframe;
                        }
                    }
                }
            }
        }
        return hasTrack ? KeyframeButtonState::Animated : KeyframeButtonState::Inactive;
    };

    auto applyButton = [&](KeyframeStopwatchButton* btn,
                           const QString& label,
                           std::initializer_list<core::KeyframeProperty> props) {
        if (!btn) return;
        const KeyframeButtonState st = computeState(props);
        btn->setStopwatchState(st);
        switch (st) {
            case KeyframeButtonState::AtKeyframe:
                btn->setToolTip(QStringLiteral("%1 Keyframe: Playhead on keyframe — click to remove at playhead").arg(label));
                break;
            case KeyframeButtonState::Animated:
                btn->setToolTip(QStringLiteral("%1 Keyframe: Animated track — click to add keyframe at playhead").arg(label));
                break;
            case KeyframeButtonState::Inactive:
            default:
                btn->setToolTip(QStringLiteral("%1 Keyframe: No track — click to add keyframe at playhead").arg(label));
                break;
        }
    };

    applyButton(m_kfOpacityStopwatch, QStringLiteral("Opacity"), {core::KeyframeProperty::Opacity});
    applyButton(m_kfPosStopwatch, QStringLiteral("Position"), {core::KeyframeProperty::PosX, core::KeyframeProperty::PosY});
    applyButton(
        m_kfScaleStopwatch,
        QStringLiteral("Scale"),
        {core::KeyframeProperty::ScaleUniform, core::KeyframeProperty::ScaleX, core::KeyframeProperty::ScaleY}
    );
    applyButton(m_kfRotStopwatch, QStringLiteral("Rotation Z"), {core::KeyframeProperty::RotationZ});
}

void EffectControlsPanel::bakePositionKeyframesToEvents() {
    if (!m_model || !m_undoStack || activeRow() < 0) {
        return;
    }
    const auto* ev = m_model->eventAt(activeRow());
    if (!ev) {
        return;
    }

    int rx = 1920;
    int ry = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int v = std::atoi(sx->c_str());
        if (v > 0) rx = v;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int v = std::atoi(sy->c_str());
        if (v > 0) ry = v;
    }

    const std::vector<core::AssEvent> baked = core::bakePiecewisePositionEvents(*ev, m_kfTracks, rx, ry);
    if (baked.empty()) {
        return;
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t baseIdx = static_cast<size_t>(activeRow());
    if (baseIdx >= after.eventCount()) {
        return;
    }
    after.removeEvent(baseIdx);
    for (size_t i = 0; i < baked.size(); ++i) {
        after.insertEvent(baseIdx + i, baked[i]);
    }

    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Bake Position Keyframe Path (%1 segments)").arg(baked.size())
    ));
}

void EffectControlsPanel::refreshKeyframeUi() {
    if (!m_kfPropCombo || !m_kfStrip || !m_kfTimeSpin || !m_kfValueSpin || !m_kfEasingCombo || !m_kfAccelSpin) {
        updateKeyframeStopwatchStates();
        return;
    }
    const bool prevSync = m_syncing;
    m_syncing = true;
    const QSignalBlocker bT(m_kfTimeSpin);
    const QSignalBlocker bV(m_kfValueSpin);
    const QSignalBlocker bE(m_kfEasingCombo);
    const QSignalBlocker bA(m_kfAccelSpin);

    const auto prop = static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt());
    const auto* ev = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
    const int64_t durMs = ev ? std::max<int64_t>(100, ev->durationMs()) : 3000;
    const int64_t relPh = ev ? (m_playheadMs - ev->start.milliseconds()) : 0;

    if (m_kfCompatBar && m_kfCompatLabel) {
        const auto diag = core::inspectKeyframeTrackAssCompatibility(m_kfTracks);
        const bool showWarn = (ev != nullptr) && (diag.positionApproximated || diag.positionDesyncedAxes);
        m_kfCompatBar->setVisible(showWarn);
        if (showWarn) {
            const QString fullWarn = QString::fromStdString(diag.warningMessage);
            const QString summary = diag.positionDesyncedAxes
                ? QStringLiteral("PosX/PosY timestamps differ for single \\move.")
                : QStringLiteral("ASS \\move approximates >2 points or eased position.");
            m_kfCompatLabel->setText(summary);
            m_kfCompatLabel->setToolTip(fullWarn);
            if (m_kfBakeBtn) {
                m_kfBakeBtn->setEnabled(true);
            }
        }
    }

    const auto* tr = findTrack(prop);
    if (!tr || tr->points.empty()) {
        m_selectedKfIndex = -1;
        m_kfStrip->setTrackData({}, durMs, -1);
        m_kfStrip->setRelativePlayheadMs(relPh);
        m_kfTimeSpin->setEnabled(false);
        m_kfValueSpin->setEnabled(false);
        m_kfEasingCombo->setEnabled(false);
        m_kfAccelSpin->setEnabled(false);
        m_kfTimeSpin->setValue(0);
        m_kfValueSpin->setValue(defaultValueForKeyframeProperty(prop));
        if (m_kfCurvePreview) m_kfCurvePreview->setCurve(core::KeyframeEasing::Linear, 1.0);
        updateKeyframeStopwatchStates();
        m_syncing = prevSync;
        return;
    }

    if (m_selectedKfIndex < 0 || static_cast<size_t>(m_selectedKfIndex) >= tr->points.size()) {
        m_selectedKfIndex = 0;
    }
    const auto& pt = tr->points[static_cast<size_t>(m_selectedKfIndex)];
    m_kfStrip->setTrackData(tr->points, durMs, m_selectedKfIndex);
    m_kfStrip->setRelativePlayheadMs(relPh);
    m_kfTimeSpin->setEnabled(true);
    m_kfValueSpin->setEnabled(true);
    m_kfEasingCombo->setEnabled(true);
    m_kfTimeSpin->setValue(static_cast<int>(std::clamp<int64_t>(pt.timeMs, 0, 600000)));
    m_kfValueSpin->setValue(pt.value);

    const int eIdx = m_kfEasingCombo->findData(static_cast<int>(pt.easing));
    if (eIdx >= 0) m_kfEasingCombo->setCurrentIndex(eIdx);
    m_kfAccelSpin->setValue(pt.accel);
    m_kfAccelSpin->setEnabled(pt.easing == core::KeyframeEasing::CustomAccel);
    if (m_kfCurvePreview) {
        m_kfCurvePreview->setCurve(pt.easing, pt.accel);
    }

    updateKeyframeStopwatchStates();
    m_syncing = prevSync;
}

void EffectControlsPanel::commitKeyframeTracks(
    const QString& description,
    const std::vector<core::KeyframeProperty>& syncedProps
) {
    if (!m_model || !m_undoStack) return;
    std::vector<int> targets;
    for (const int r : selectedRows()) {
        if (m_model->eventAt(r) != nullptr) targets.push_back(r);
    }
    if (targets.empty() && m_model->eventAt(activeRow()) != nullptr) {
        targets.push_back(activeRow());
    }
    if (targets.empty()) return;

    int rx = 1920, ry = 1080;
    if (const auto sx = m_model->document().scriptInfo("PlayResX")) {
        const int v = std::atoi(sx->c_str());
        if (v > 0) rx = v;
    }
    if (const auto sy = m_model->document().scriptInfo("PlayResY")) {
        const int v = std::atoi(sy->c_str());
        if (v > 0) ry = v;
    }

    const int primaryRow = (activeRow() >= 0 && m_model->eventAt(activeRow()) != nullptr)
                               ? activeRow()
                               : targets.front();
    const auto activeProp = m_kfPropCombo
        ? static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt())
        : core::KeyframeProperty::ScaleUniform;
    const std::vector<core::KeyframeProperty> propsToSync =
        syncedProps.empty() ? std::vector<core::KeyframeProperty>{activeProp} : syncedProps;

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        core::AssEvent updated = *cur;
        bool applied = false;
        if (r == primaryRow || targets.size() == 1) {
            applied = core::applyKeyframeTracksToEvent(updated, m_kfTracks, rx, ry);
        } else {
            // Only replace the explicitly modified property track(s) on non-primary clips;
            // NEVER wipe unrelated tracks on non-primary clips even when active clip's m_kfTracks is empty.
            auto clipTracks = core::extractKeyframeTracksFromEvent(*cur);
            for (const auto sp : propsToSync) {
                std::erase_if(clipTracks, [sp](const core::KeyframeTrack& t) { return t.property == sp; });
                if (const auto* activeTr = findTrack(sp)) {
                    clipTracks.push_back(*activeTr);
                }
            }
            applied = core::applyKeyframeTracksToEvent(updated, clipTracks, rx, ry);
        }
        if (applied && updated.text != cur->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
        }
    }
    if (changes.empty()) {
        refreshKeyframeUi();
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            description, EditMergeGroup::Keyframes
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes),
            QStringLiteral("%1 (%2 clips)").arg(description).arg(targets.size()),
            EditMergeGroup::Keyframes
        ));
    }
}

void EffectControlsPanel::addKeyframeAtPlayhead(int64_t explicitRelMs) {
    if (!m_model || !m_kfPropCombo) return;
    const auto* ev = m_model->eventAt(activeRow());
    if (!ev) return;

    const auto prop = static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt());
    const int64_t durMs = std::max<int64_t>(200, ev->durationMs());
    int64_t relMs = (explicitRelMs >= 0)
                        ? std::clamp<int64_t>(explicitRelMs, 0, durMs)
                        : std::clamp<int64_t>(m_playheadMs - ev->start.milliseconds(), 0, durMs);

    auto* tr = findTrack(prop);
    if (!tr) {
        // Premiere/AE standard: seed a single keyframe at current playhead with the property's real current value
        core::KeyframeTrack created;
        created.property = prop;
        const double baseVal = defaultValueForKeyframeProperty(prop);
        created.points.push_back(core::KeyframePoint{relMs, baseVal, core::KeyframeEasing::EaseInOut, 1.0});
        core::normalizeKeyframeTrack(created);
        m_kfTracks.push_back(std::move(created));
        m_selectedKfIndex = 0;
    } else {
        const double val = core::evaluateKeyframeTrack(*tr, relMs);
        tr->points.push_back(core::KeyframePoint{relMs, val, core::KeyframeEasing::EaseInOut, 1.0});
        core::normalizeKeyframeTrack(*tr);
        for (size_t i = 0; i < tr->points.size(); ++i) {
            if (tr->points[i].timeMs == relMs) {
                m_selectedKfIndex = static_cast<int>(i);
                break;
            }
        }
    }
    commitKeyframeTracks(QStringLiteral("Add Keyframe"));
}

void EffectControlsPanel::removeSelectedKeyframe() {
    if (!m_kfPropCombo || m_selectedKfIndex < 0) return;
    const auto prop = static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt());
    auto* tr = findTrack(prop);
    if (!tr || static_cast<size_t>(m_selectedKfIndex) >= tr->points.size()) return;
    tr->points.erase(tr->points.begin() + m_selectedKfIndex);
    if (tr->points.empty()) {
        std::erase_if(m_kfTracks, [prop](const core::KeyframeTrack& t) { return t.property == prop; });
        m_selectedKfIndex = -1;
    } else {
        m_selectedKfIndex = std::clamp(m_selectedKfIndex, 0, static_cast<int>(tr->points.size()) - 1);
    }
    commitKeyframeTracks(QStringLiteral("Delete Keyframe"));
}

void EffectControlsPanel::clearSelectedTrackKeyframes() {
    if (!m_kfPropCombo) return;
    const auto prop = static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt());
    std::erase_if(m_kfTracks, [prop](const core::KeyframeTrack& t) { return t.property == prop; });
    m_selectedKfIndex = -1;
    commitKeyframeTracks(QStringLiteral("Clear Track Keyframes"), {prop});
}

void EffectControlsPanel::applySelectedKeyframeEdits() {
    if (m_syncing || !m_kfPropCombo || m_selectedKfIndex < 0) return;
    const auto prop = static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt());
    auto* tr = findTrack(prop);
    if (!tr || static_cast<size_t>(m_selectedKfIndex) >= tr->points.size()) return;

    auto& pt = tr->points[static_cast<size_t>(m_selectedKfIndex)];
    pt.timeMs = std::max<int64_t>(0, static_cast<int64_t>(m_kfTimeSpin->value()));
    pt.value = m_kfValueSpin->value();
    pt.easing = static_cast<core::KeyframeEasing>(m_kfEasingCombo->currentData().toInt());
    pt.accel = std::clamp(m_kfAccelSpin->value(), 0.1, 10.0);

    m_kfAccelSpin->setEnabled(pt.easing == core::KeyframeEasing::CustomAccel);
    if (m_kfCurvePreview) {
        m_kfCurvePreview->setCurve(pt.easing, pt.accel);
    }

    const int64_t keptTime = pt.timeMs;
    core::normalizeKeyframeTrack(*tr);
    for (size_t i = 0; i < tr->points.size(); ++i) {
        if (tr->points[i].timeMs == keptTime) {
            m_selectedKfIndex = static_cast<int>(i);
            break;
        }
    }
    commitKeyframeTracks(QStringLiteral("Edit Keyframe"));
}

} // namespace aegicut::ui

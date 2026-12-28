#include "ui/EffectControlsPanel.hpp"

#include "core/OverrideTag.hpp"
#include "ui/UndoCommands.hpp"

#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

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

    // Transform section (flat pro NLE header instead of clunky QGroupBox)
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
    scaleRow->setSpacing(6);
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
    scaleRow->addWidget(m_scaleX);
    scaleRow->addWidget(m_scaleY);
    transformForm->addRow(QStringLiteral("Scale X / Y"), scaleRow);

    m_rotZ = new QDoubleSpinBox(container);
    m_rotZ->setRange(-360.0, 360.0);
    m_rotZ->setDecimals(1);
    m_rotZ->setSuffix(QStringLiteral("°"));
    transformForm->addRow(QStringLiteral("Rotation Z"), m_rotZ);

    root->addLayout(transformForm);

    // Appearance section
    addSectionHeader(QStringLiteral("Appearance"));
    auto* appearanceForm = new QFormLayout();
    appearanceForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    appearanceForm->setHorizontalSpacing(10);
    appearanceForm->setVerticalSpacing(6);

    m_fontSize = new QDoubleSpinBox(container);
    m_fontSize->setRange(4.0, 400.0);
    m_fontSize->setDecimals(1);
    m_fontSize->setValue(48.0);
    appearanceForm->addRow(QStringLiteral("Font Size"), m_fontSize);

    m_border = new QDoubleSpinBox(container);
    m_border->setRange(0.0, 50.0);
    m_border->setDecimals(2);
    m_border->setValue(2.0);
    appearanceForm->addRow(QStringLiteral("Outline"), m_border);

    m_shadow = new QDoubleSpinBox(container);
    m_shadow->setRange(0.0, 50.0);
    m_shadow->setDecimals(2);
    m_shadow->setValue(2.0);
    appearanceForm->addRow(QStringLiteral("Shadow"), m_shadow);

    root->addLayout(appearanceForm);

    // Compact square 3x3 Alignment (\an1 .. \an9)
    addSectionHeader(QStringLiteral("Alignment (\\an1–9)"));
    auto* alignWrap = new QHBoxLayout();
    auto* alignGrid = new QGridLayout();
    alignGrid->setSpacing(4);
    m_alignGroup = new QButtonGroup(this);
    m_alignGroup->setExclusive(true);

    // Numpad layout: top row 7,8,9; middle 4,5,6; bottom 1,2,3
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
            btn->setFixedSize(32, 28);
            m_alignGroup->addButton(btn, an);
            m_alignButtons[static_cast<size_t>(an - 1)] = btn;
            alignGrid->addWidget(btn, r, c);
        }
    }
    alignWrap->addStretch();
    alignWrap->addLayout(alignGrid);
    alignWrap->addStretch();

    root->addLayout(alignWrap);
    root->addStretch();

    scrollArea->setWidget(container);
    outerLayout->addWidget(scrollArea);

    // Signal connections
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
    connect(m_fontSize, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyFontSizeChange(); });
    connect(m_border, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyBorderChange(); });
    connect(m_shadow, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applyShadowChange(); });
    connect(m_alignGroup, &QButtonGroup::idClicked, this, [this](int an) { applyAlignmentChange(an); });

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
    const QSignalBlocker b1(m_posEnabled);
    const QSignalBlocker b2(m_posX);
    const QSignalBlocker b3(m_posY);
    const QSignalBlocker b4(m_scaleX);
    const QSignalBlocker b5(m_scaleY);
    const QSignalBlocker b6(m_rotZ);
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

    auto setSpinOrMixed = [](QDoubleSpinBox* spin, double firstVal, bool mixed) {
        if (mixed) {
            spin->setSpecialValueText(QStringLiteral("—"));
            spin->setValue(spin->minimum());
        } else {
            spin->setSpecialValueText(QString());
            spin->setValue(firstVal);
        }
    };

    bool firstInit = false;
    bool posEnabledFirst = false;
    bool posEnabledMixed = false;
    double posXFirst = 960.0, posYFirst = 540.0;
    bool posXMixed = false, posYMixed = false;
    double scaleXFirst = 100.0, scaleYFirst = 100.0, rotZFirst = 0.0;
    bool scaleXMixed = false, scaleYMixed = false, rotZMixed = false;
    double fsFirst = 48.0, bordFirst = 2.0, shadFirst = 2.0;
    bool fsMixed = false, bordMixed = false, shadMixed = false;
    int anFirst = 2;
    bool anMixed = false;

    for (const int r : targets) {
        const auto* ev = m_model->eventAt(r);
        if (!ev) continue;
        const auto* style = m_model->document().findStyle(ev->style);
        const auto rt = ev->richText();

        const auto pos = rt.pos();
        const bool pEn = pos.has_value();
        const double px = pEn ? pos->first : 960.0;
        const double py = pEn ? pos->second : 540.0;
        const double sx = rt.scaleX().value_or(style ? style->scaleX : 100.0);
        const double sy = rt.scaleY().value_or(style ? style->scaleY : 100.0);
        const double rz = rt.rotationZ().value_or(style ? style->angle : 0.0);
        const double fs = rt.fontSize().value_or(style ? style->fontSize : 48.0);
        const double bd = rt.border().value_or(style ? style->outline : 2.0);
        const double sh = rt.shadow().value_or(style ? style->shadow : 2.0);
        const int an = rt.alignment().value_or(style ? style->alignment : 2);

        if (!firstInit) {
            posEnabledFirst = pEn;
            posXFirst = px;
            posYFirst = py;
            scaleXFirst = sx;
            scaleYFirst = sy;
            rotZFirst = rz;
            fsFirst = fs;
            bordFirst = bd;
            shadFirst = sh;
            anFirst = an;
            firstInit = true;
        } else {
            if (pEn != posEnabledFirst) posEnabledMixed = true;
            if (std::abs(px - posXFirst) > 0.05) posXMixed = true;
            if (std::abs(py - posYFirst) > 0.05) posYMixed = true;
            if (std::abs(sx - scaleXFirst) > 0.05) scaleXMixed = true;
            if (std::abs(sy - scaleYFirst) > 0.05) scaleYMixed = true;
            if (std::abs(rz - rotZFirst) > 0.05) rotZMixed = true;
            if (std::abs(fs - fsFirst) > 0.05) fsMixed = true;
            if (std::abs(bd - bordFirst) > 0.01) bordMixed = true;
            if (std::abs(sh - shadFirst) > 0.01) shadMixed = true;
            if (an != anFirst) anMixed = true;
        }
    }

    if (posEnabledMixed) {
        m_posEnabled->setTristate(true);
        m_posEnabled->setCheckState(Qt::PartiallyChecked);
    } else {
        m_posEnabled->setTristate(false);
        m_posEnabled->setChecked(posEnabledFirst);
    }

    setSpinOrMixed(m_posX, posXFirst, posXMixed);
    setSpinOrMixed(m_posY, posYFirst, posYMixed);
    setSpinOrMixed(m_scaleX, scaleXFirst, scaleXMixed);
    setSpinOrMixed(m_scaleY, scaleYFirst, scaleYMixed);
    setSpinOrMixed(m_rotZ, rotZFirst, rotZMixed);
    setSpinOrMixed(m_fontSize, fsFirst, fsMixed);
    setSpinOrMixed(m_border, bordFirst, bordMixed);
    setSpinOrMixed(m_shadow, shadFirst, shadMixed);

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

    // Multi-clip edit: apply atomically across all selected clips in 1 Undo command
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
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setScaleX(m_scaleX->value());
    }, QStringLiteral("Change Scale X"), EditMergeGroup::ScaleX);
}

void EffectControlsPanel::applyScaleYChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setScaleY(m_scaleY->value());
    }, QStringLiteral("Change Scale Y"), EditMergeGroup::ScaleY);
}

void EffectControlsPanel::applyRotationChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setRotationZ(m_rotZ->value());
    }, QStringLiteral("Change Rotation"), EditMergeGroup::RotationZ);
}

void EffectControlsPanel::applyFontSizeChange() {
    commitRichTextMutation([this](core::AssRichText& rt) {
        rt.setFontSize(m_fontSize->value());
    }, QStringLiteral("Change Font Size"), EditMergeGroup::FontSize);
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

void EffectControlsPanel::applyAlignmentChange(int an) {
    commitRichTextMutation([an](core::AssRichText& rt) {
        rt.setAlignment(an);
    }, QStringLiteral("Change Alignment"), EditMergeGroup::Alignment);
}

} // namespace aegicut::ui

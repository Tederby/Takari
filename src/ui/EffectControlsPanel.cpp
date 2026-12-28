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
            if (row == m_activeRow) {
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

    const auto* ev = m_model ? m_model->eventAt(m_activeRow) : nullptr;
    setEnabled(ev != nullptr);
    if (!ev) {
        m_syncing = false;
        return;
    }

    const auto* style = m_model->document().findStyle(ev->style);
    const auto rt = ev->richText();

    if (const auto pos = rt.pos()) {
        m_posEnabled->setChecked(true);
        m_posX->setValue(pos->first);
        m_posY->setValue(pos->second);
    } else {
        m_posEnabled->setChecked(false);
        m_posX->setValue(960.0);
        m_posY->setValue(540.0);
    }

    m_scaleX->setValue(rt.scaleX().value_or(style ? style->scaleX : 100.0));
    m_scaleY->setValue(rt.scaleY().value_or(style ? style->scaleY : 100.0));
    m_rotZ->setValue(rt.rotationZ().value_or(style ? style->angle : 0.0));
    m_fontSize->setValue(rt.fontSize().value_or(style ? style->fontSize : 48.0));
    m_border->setValue(rt.border().value_or(style ? style->outline : 2.0));
    m_shadow->setValue(rt.shadow().value_or(style ? style->shadow : 2.0));

    const int an = rt.alignment().value_or(style ? style->alignment : 2);
    if (auto* btn = alignmentButton(an)) {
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
    const auto* current = m_model->eventAt(m_activeRow);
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

    m_undoStack->push(new EditEventCommand(m_model, m_activeRow, *current, updated, description, mergeGroup));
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

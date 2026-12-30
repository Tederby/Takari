#include "ui/widgets/LuaParamsWidget.hpp"

#include "core/KeyframeEngine.hpp"
#include "ui/panels/EffectControlsPanel.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

namespace {

QColor parseHexColor(const std::string& raw) {
    const QColor c(QString::fromStdString(raw));
    if (c.isValid()) return c;
    if (const auto parsed = core::AssColor::parse(raw)) {
        return QColor(parsed->r, parsed->g, parsed->b);
    }
    return QColor(255, 194, 72);
}

std::string toHexColor(const QColor& c) {
    return QStringLiteral("#%1%2%3")
        .arg(c.red(), 2, 16, QLatin1Char('0'))
        .arg(c.green(), 2, 16, QLatin1Char('0'))
        .arg(c.blue(), 2, 16, QLatin1Char('0'))
        .toUpper()
        .toStdString();
}

bool sameParamValue(const automation::LuaParamValue& a, const automation::LuaParamValue& b) {
    if (a.type != b.type) return false;
    switch (a.type) {
        case automation::LuaParamType::Float:
            return std::abs(a.floatVal - b.floatVal) <= 1e-9;
        case automation::LuaParamType::Int:
            return a.intVal == b.intVal;
        case automation::LuaParamType::Bool:
            return a.boolVal == b.boolVal;
        case automation::LuaParamType::Pos:
            return std::abs(a.posX - b.posX) <= 1e-9 && std::abs(a.posY - b.posY) <= 1e-9;
        case automation::LuaParamType::String:
        case automation::LuaParamType::Color:
        case automation::LuaParamType::Font:
        case automation::LuaParamType::Enum:
        case automation::LuaParamType::Easing:
            return a.stringVal == b.stringVal;
    }
    return false;
}

bool sameParamDef(const automation::LuaParamDef& a, const automation::LuaParamDef& b) {
    return a.id == b.id &&
           a.label == b.label &&
           a.hint == b.hint &&
           a.group == b.group &&
           a.type == b.type &&
           sameParamValue(a.defaultValue, b.defaultValue) &&
           std::abs(a.minVal - b.minVal) <= 1e-9 &&
           std::abs(a.maxVal - b.maxVal) <= 1e-9 &&
           std::abs(a.step - b.step) <= 1e-9 &&
           a.items == b.items;
}

bool sameParamDefs(
    const std::vector<automation::LuaParamDef>& a,
    const std::vector<automation::LuaParamDef>& b
) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!sameParamDef(a[i], b[i])) return false;
    }
    return true;
}

bool sameParamMap(const automation::LuaParamMap& a, const automation::LuaParamMap& b) {
    if (a.size() != b.size()) return false;
    for (const auto& [k, v] : a) {
        const auto it = b.find(k);
        if (it == b.end() || !sameParamValue(v, it->second)) return false;
    }
    return true;
}

} // namespace

LuaParamsWidget::LuaParamsWidget(QWidget* parent)
    : QWidget(parent) {
    qRegisterMetaType<aegicut::automation::LuaParamMap>("aegicut::automation::LuaParamMap");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(4);
    auto* hdr = new QLabel(QStringLiteral("REACTIVE LUA PARAMETERS"), this);
    hdr->setProperty("sectionHeader", true);
    auto* resetBtn = new QPushButton(QStringLiteral("Reset"), this);
    resetBtn->setProperty("compact", true);
    connect(resetBtn, &QPushButton::clicked, this, &LuaParamsWidget::resetToDefaults);
    hdrRow->addWidget(hdr);
    hdrRow->addStretch();
    hdrRow->addWidget(resetBtn);
    root->addLayout(hdrRow);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);

    m_content = new QWidget(m_scroll);
    m_contentLayout = new QVBoxLayout(m_content);
    m_contentLayout->setContentsMargins(2, 2, 2, 2);
    m_contentLayout->setSpacing(6);

    m_scroll->setWidget(m_content);
    root->addWidget(m_scroll, 1);

    rebuildUi();
}

void LuaParamsWidget::setParameterDefs(
    const std::vector<automation::LuaParamDef>& defs,
    const automation::LuaParamMap& preservedValues
) {
    // Strictly resolve from explicit preservedValues or parameter defaults —
    // never fall back to the previous script's m_values (prevents cross-script bleed).
    automation::LuaParamMap nextVals;
    for (const auto& d : defs) {
        if (const auto it = preservedValues.find(d.id);
            it != preservedValues.end() && it->second.type == d.type) {
            nextVals[d.id] = it->second;
        } else {
            nextVals[d.id] = d.defaultValue;
        }
    }
    if (m_uiBuilt && sameParamDefs(m_defs, defs) && sameParamMap(m_values, nextVals)) {
        return;
    }
    m_defs = defs;
    m_values = std::move(nextVals);
    rebuildUi();
}

void LuaParamsWidget::setParameterDefs(
    const QString& scriptId,
    const std::vector<automation::LuaParamDef>& defs,
    const automation::LuaParamMap& preservedValues,
    bool allowPreservedOnScriptSwitch
) {
    const bool scriptChanged = (scriptId != m_activeScriptId);
    if (scriptChanged) {
        m_activeScriptId = scriptId;
        m_values.clear();
    }

    automation::LuaParamMap nextVals;
    for (const auto& d : defs) {
        if (!scriptChanged || allowPreservedOnScriptSwitch) {
            if (const auto it = preservedValues.find(d.id);
                it != preservedValues.end() && it->second.type == d.type) {
                nextVals[d.id] = it->second;
                continue;
            }
        }
        if (!scriptChanged) {
            if (const auto cur = m_values.find(d.id);
                cur != m_values.end() && cur->second.type == d.type) {
                nextVals[d.id] = cur->second;
                continue;
            }
        }
        nextVals[d.id] = d.defaultValue;
    }

    if (!scriptChanged && m_uiBuilt && sameParamDefs(m_defs, defs) && sameParamMap(m_values, nextVals)) {
        return;
    }
    m_defs = defs;
    m_values = std::move(nextVals);
    rebuildUi();
}

void LuaParamsWidget::clearParameters() {
    m_activeScriptId.clear();
    m_defs.clear();
    m_values.clear();
    rebuildUi();
}

void LuaParamsWidget::resetToDefaults() {
    for (const auto& d : m_defs) {
        m_values[d.id] = d.defaultValue;
    }
    rebuildUi();
    emit paramsChanged(m_values);
}

void LuaParamsWidget::rebuildUi() {
    while (QLayoutItem* item = m_contentLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->blockSignals(true);
            for (QWidget* child : w->findChildren<QWidget*>()) {
                child->blockSignals(true);
            }
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    m_emptyLabel = nullptr;
    m_uiBuilt = true;

    if (m_defs.empty()) {
        m_emptyLabel = new QLabel(
            QStringLiteral("This script declares no reactive parameters.\n\n"
                           "Add takari.params({ ... }) at the top of your Lua script "
                           "(or add Parameters in Visual Builder) to auto-generate live NLE controls."),
            m_content
        );
        m_emptyLabel->setObjectName(QStringLiteral("subtleLabel"));
        m_emptyLabel->setWordWrap(true);
        m_contentLayout->addWidget(m_emptyLabel);

        auto* insertBtn = new QPushButton(QStringLiteral("+ Insert takari.params() Boilerplate"), m_content);
        insertBtn->setProperty("compact", true);
        connect(insertBtn, &QPushButton::clicked, this, &LuaParamsWidget::insertParamsSnippetRequested);
        m_contentLayout->addWidget(insertBtn);
        m_contentLayout->addStretch();
        return;
    }

    auto* form = new QFormLayout();
    form->setContentsMargins(2, 2, 2, 2);
    form->setSpacing(6);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    for (const auto& def : m_defs) {
        const std::string paramId = def.id;
        const auto curVal = m_values.count(paramId) ? m_values.at(paramId) : def.defaultValue;
        const QString labelText = QString::fromStdString(def.label.empty() ? def.id : def.label);
        QWidget* control = nullptr;

        switch (def.type) {
            case automation::LuaParamType::Float: {
                auto* spin = new ScrubDoubleSpinBox(m_content);
                spin->setRange(std::min(def.minVal, def.maxVal), std::max(def.minVal, def.maxVal));
                spin->setSingleStep(def.step > 0.0 ? def.step : 0.1);
                spin->setDecimals(2);
                spin->setValue(curVal.floatVal);
                installWheelScrollGuard(spin);
                connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, paramId](double v) {
                    m_values[paramId].type = automation::LuaParamType::Float;
                    m_values[paramId].floatVal = v;
                    emit paramsChanged(m_values);
                });
                control = spin;
                break;
            }
            case automation::LuaParamType::Int: {
                auto* spin = new ScrubSpinBox(m_content);
                const int lo = static_cast<int>(std::lround(std::min(def.minVal, def.maxVal)));
                const int hi = static_cast<int>(std::lround(std::max(def.minVal, def.maxVal)));
                spin->setRange(lo, hi);
                spin->setSingleStep(std::max(1, static_cast<int>(std::lround(def.step))));
                spin->setValue(static_cast<int>(curVal.intVal));
                installWheelScrollGuard(spin);
                connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, paramId](int v) {
                    m_values[paramId].type = automation::LuaParamType::Int;
                    m_values[paramId].intVal = v;
                    emit paramsChanged(m_values);
                });
                control = spin;
                break;
            }
            case automation::LuaParamType::Bool: {
                auto* cb = new QCheckBox(m_content);
                cb->setChecked(curVal.boolVal);
                connect(cb, &QCheckBox::toggled, this, [this, paramId](bool checked) {
                    m_values[paramId].type = automation::LuaParamType::Bool;
                    m_values[paramId].boolVal = checked;
                    emit paramsChanged(m_values);
                });
                control = cb;
                break;
            }
            case automation::LuaParamType::Color: {
                const QColor initCol = parseHexColor(curVal.stringVal);
                auto* btn = new ColorSwatchButton(QString::fromStdString(toHexColor(initCol)), m_content);
                btn->setSwatchColor(initCol);
                connect(btn, &QPushButton::clicked, this, [this, paramId, btn]() {
                    const QColor picked = QColorDialog::getColor(btn->swatchColor(), this, QStringLiteral("Pick Parameter Color"));
                    if (picked.isValid()) {
                        btn->setSwatchColor(picked);
                        m_values[paramId].type = automation::LuaParamType::Color;
                        m_values[paramId].stringVal = toHexColor(picked);
                        emit paramsChanged(m_values);
                    }
                });
                control = btn;
                break;
            }
            case automation::LuaParamType::Font: {
                auto* fc = new QFontComboBox(m_content);
                fc->setCurrentFont(QFont(QString::fromStdString(curVal.stringVal)));
                installWheelScrollGuard(fc);
                connect(fc, &QFontComboBox::currentFontChanged, this, [this, paramId](const QFont& f) {
                    m_values[paramId].type = automation::LuaParamType::Font;
                    m_values[paramId].stringVal = f.family().toStdString();
                    emit paramsChanged(m_values);
                });
                control = fc;
                break;
            }
            case automation::LuaParamType::Enum: {
                auto* combo = new QComboBox(m_content);
                for (const auto& it : def.items) {
                    combo->addItem(QString::fromStdString(it));
                }
                const int idx = combo->findText(QString::fromStdString(curVal.stringVal));
                if (idx >= 0) combo->setCurrentIndex(idx);
                installWheelScrollGuard(combo);
                connect(combo, &QComboBox::currentTextChanged, this, [this, paramId](const QString& txt) {
                    m_values[paramId].type = automation::LuaParamType::Enum;
                    m_values[paramId].stringVal = txt.toStdString();
                    emit paramsChanged(m_values);
                });
                control = combo;
                break;
            }
            case automation::LuaParamType::Easing: {
                auto* holder = new QWidget(m_content);
                auto* hl = new QHBoxLayout(holder);
                hl->setContentsMargins(0, 0, 0, 0);
                hl->setSpacing(4);
                auto* combo = new QComboBox(holder);
                const std::vector<std::pair<QString, QString>> curves = {
                    {QStringLiteral("Linear"), QStringLiteral("lin")},
                    {QStringLiteral("Ease In"), QStringLiteral("ease_in")},
                    {QStringLiteral("Ease Out"), QStringLiteral("ease_out")},
                    {QStringLiteral("Ease In-Out"), QStringLiteral("ease_in_out")},
                    {QStringLiteral("Overshoot"), QStringLiteral("overshoot")},
                    {QStringLiteral("Hold"), QStringLiteral("hold")}
                };
                for (const auto& [name, id] : curves) {
                    combo->addItem(name, id);
                }
                const int idx = combo->findData(QString::fromStdString(curVal.stringVal));
                if (idx >= 0) combo->setCurrentIndex(idx);
                auto* preview = new KeyframeCurvePreview(holder);
                preview->setFixedSize(46, 22);
                preview->setCurve(
                    core::keyframeEasingFromId(curVal.stringVal).value_or(core::KeyframeEasing::Linear),
                    1.0
                );
                connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, paramId, combo, preview](int) {
                    const std::string cid = combo->currentData().toString().toStdString();
                    preview->setCurve(core::keyframeEasingFromId(cid).value_or(core::KeyframeEasing::Linear), 1.0);
                    m_values[paramId].type = automation::LuaParamType::Easing;
                    m_values[paramId].stringVal = cid;
                    emit paramsChanged(m_values);
                });
                hl->addWidget(combo, 1);
                hl->addWidget(preview);
                control = holder;
                break;
            }
            case automation::LuaParamType::Pos: {
                auto* holder = new QWidget(m_content);
                auto* hl = new QHBoxLayout(holder);
                hl->setContentsMargins(0, 0, 0, 0);
                hl->setSpacing(4);
                auto* sx = new ScrubDoubleSpinBox(holder);
                auto* sy = new ScrubDoubleSpinBox(holder);
                sx->setRange(-4096.0, 8192.0);
                sy->setRange(-4096.0, 8192.0);
                sx->setPrefix(QStringLiteral("X "));
                sy->setPrefix(QStringLiteral("Y "));
                sx->setValue(curVal.posX);
                sy->setValue(curVal.posY);
                installWheelScrollGuard(sx);
                installWheelScrollGuard(sy);
                connect(sx, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, paramId](double v) {
                    m_values[paramId].type = automation::LuaParamType::Pos;
                    m_values[paramId].posX = v;
                    emit paramsChanged(m_values);
                });
                connect(sy, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, paramId](double v) {
                    m_values[paramId].type = automation::LuaParamType::Pos;
                    m_values[paramId].posY = v;
                    emit paramsChanged(m_values);
                });
                hl->addWidget(sx, 1);
                hl->addWidget(sy, 1);
                control = holder;
                break;
            }
            case automation::LuaParamType::String: {
                auto* edit = new QLineEdit(QString::fromStdString(curVal.stringVal), m_content);
                connect(edit, &QLineEdit::textEdited, this, [this, paramId](const QString& txt) {
                    m_values[paramId].type = automation::LuaParamType::String;
                    m_values[paramId].stringVal = txt.toStdString();
                    emit paramsChanged(m_values);
                });
                control = edit;
                break;
            }
        }

        if (control) {
            if (!def.hint.empty()) {
                control->setToolTip(QString::fromStdString(def.hint));
            }
            form->addRow(labelText, control);
        }
    }

    auto* formHost = new QWidget(m_content);
    formHost->setLayout(form);
    m_contentLayout->addWidget(formHost);
    m_contentLayout->addStretch();
}

} // namespace aegicut::ui

#include "ui/widgets/ExprFieldWidget.hpp"

#include "ui/panels/EffectControlsPanel.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QColorDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>

#include <cstdlib>

namespace aegicut::ui {

ExprFieldWidget::ExprFieldWidget(
    const QString& label,
    ValueKind kind,
    const automation::ExprField& initial,
    bool checkable,
    QWidget* parent
)
    : QWidget(parent),
      m_kind(kind),
      m_checkable(checkable),
      m_isExpr(initial.isExpr) {
    qRegisterMetaType<aegicut::automation::ExprField>("aegicut::automation::ExprField");

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);

    if (m_checkable) {
        m_enableCheck = new QCheckBox(label, this);
        m_enableCheck->setChecked(initial.enabled);
        m_enableCheck->setMinimumWidth(92);
        connect(m_enableCheck, &QCheckBox::toggled, this, [this](bool) {
            syncModeUi();
            emitCurrent();
        });
        row->addWidget(m_enableCheck);
    } else if (!label.isEmpty()) {
        auto* lbl = new QLabel(label, this);
        lbl->setMinimumWidth(92);
        row->addWidget(lbl);
    }

    m_stack = new QStackedWidget(this);

    // Page 0: Native Val widget
    if (m_kind == ValueKind::Number) {
        auto* spin = new ScrubDoubleSpinBox(m_stack);
        spin->setRange(-100000.0, 100000.0);
        spin->setDecimals(2);
        spin->setValue(initial.isExpr ? 0.0 : std::atof(initial.value.c_str()));
        installWheelScrollGuard(spin);
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) {
            emitCurrent();
        });
        m_valWidget = spin;
    } else if (m_kind == ValueKind::Color) {
        m_colorHex = (!initial.isExpr && !initial.value.empty()) ? initial.value : "#FFC248";
        QColor c(QString::fromStdString(m_colorHex));
        if (!c.isValid()) c = QColor(255, 194, 72);
        auto* swatch = new ColorSwatchButton(QString::fromStdString(m_colorHex), m_stack);
        swatch->setSwatchColor(c);
        connect(swatch, &QPushButton::clicked, this, [this, swatch]() {
            const QColor picked = QColorDialog::getColor(swatch->swatchColor(), this, QStringLiteral("Pick Color"));
            if (picked.isValid()) {
                swatch->setSwatchColor(picked);
                m_colorHex = QStringLiteral("#%1%2%3")
                    .arg(picked.red(), 2, 16, QLatin1Char('0'))
                    .arg(picked.green(), 2, 16, QLatin1Char('0'))
                    .arg(picked.blue(), 2, 16, QLatin1Char('0'))
                    .toUpper()
                    .toStdString();
                emitCurrent();
            }
        });
        m_valWidget = swatch;
    } else {
        auto* edit = new QLineEdit(initial.isExpr ? QString() : QString::fromStdString(initial.value), m_stack);
        connect(edit, &QLineEdit::editingFinished, this, &ExprFieldWidget::emitCurrent);
        m_valWidget = edit;
    }
    m_stack->addWidget(m_valWidget);

    // Page 1: Lua Expression input + token chip picker
    auto* exprHolder = new QWidget(m_stack);
    auto* exprRow = new QHBoxLayout(exprHolder);
    exprRow->setContentsMargins(0, 0, 0, 0);
    exprRow->setSpacing(2);

    m_exprEdit = new QLineEdit(initial.isExpr ? QString::fromStdString(initial.value) : QString(), exprHolder);
    m_exprEdit->setPlaceholderText(QStringLiteral("Lua expr (e.g. syl_x + math.sin(syl_i)*12)"));
    connect(m_exprEdit, &QLineEdit::editingFinished, this, &ExprFieldWidget::emitCurrent);

    m_tokenBtn = new QPushButton(QStringLiteral("+"), exprHolder);
    m_tokenBtn->setProperty("compact", true);
    m_tokenBtn->setFixedWidth(22);
    m_tokenBtn->setToolTip(QStringLiteral("Insert context variable or math expression"));
    connect(m_tokenBtn, &QPushButton::clicked, this, &ExprFieldWidget::showTokenMenu);

    exprRow->addWidget(m_exprEdit, 1);
    exprRow->addWidget(m_tokenBtn);
    m_stack->addWidget(exprHolder);

    row->addWidget(m_stack, 1);

    m_modeBtn = new QPushButton(this);
    m_modeBtn->setProperty("compact", true);
    m_modeBtn->setCheckable(true);
    m_modeBtn->setChecked(m_isExpr);
    m_modeBtn->setFixedWidth(30);
    m_modeBtn->setToolTip(QStringLiteral("Toggle Static Value vs Lua Expression (fx)"));
    connect(m_modeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_isExpr = checked;
        if (m_isExpr && m_exprEdit->text().trimmed().isEmpty()) {
            const auto cur = value();
            if (!cur.value.empty()) m_exprEdit->setText(QString::fromStdString(cur.value));
        }
        syncModeUi();
        emitCurrent();
    });
    row->addWidget(m_modeBtn);

    syncModeUi();
}

void ExprFieldWidget::syncModeUi() {
    const bool en = !m_checkable || (m_enableCheck && m_enableCheck->isChecked());
    m_modeBtn->setText(m_isExpr ? QStringLiteral("fx") : QStringLiteral("Val"));
    m_stack->setCurrentIndex(m_isExpr ? 1 : 0);
    m_stack->setEnabled(en);
    m_modeBtn->setEnabled(en);
}

automation::ExprField ExprFieldWidget::value() const {
    automation::ExprField out;
    out.enabled = !m_checkable || (m_enableCheck && m_enableCheck->isChecked());
    out.isExpr = m_isExpr;
    if (m_isExpr) {
        out.value = m_exprEdit->text().trimmed().toStdString();
    } else if (m_kind == ValueKind::Number) {
        const double v = static_cast<QDoubleSpinBox*>(m_valWidget)->value();
        out.value = QString::number(v, 'g', 6).toStdString();
    } else if (m_kind == ValueKind::Color) {
        out.value = m_colorHex;
    } else {
        out.value = static_cast<QLineEdit*>(m_valWidget)->text().toStdString();
    }
    return out;
}

void ExprFieldWidget::emitCurrent() {
    emit fieldChanged(value());
}

void ExprFieldWidget::showTokenMenu() {
    QMenu menu(this);
    auto addGroup = [&](const QString& title, const QStringList& tokens) {
        QMenu* sub = menu.addMenu(title);
        for (const QString& tok : tokens) {
            sub->addAction(tok, this, [this, tok]() {
                m_exprEdit->insert(tok);
                emitCurrent();
            });
        }
    };
    addGroup(QStringLiteral("Line & Screen"), {
        QStringLiteral("line.left"), QStringLiteral("line.center"), QStringLiteral("line.right"),
        QStringLiteral("line.middle"), QStringLiteral("line.start_time"), QStringLiteral("line.end_time"),
        QStringLiteral("line_dur"), QStringLiteral("line_i"), QStringLiteral("play_res_x"), QStringLiteral("play_res_y")
    });
    addGroup(QStringLiteral("Syllable (Karaskel)"), {
        QStringLiteral("syl_x"), QStringLiteral("syl_y"), QStringLiteral("syl_left"), QStringLiteral("syl_right"),
        QStringLiteral("syl_w"), QStringLiteral("syl_h"), QStringLiteral("syl_start"), QStringLiteral("syl_end"),
        QStringLiteral("syl_dur"), QStringLiteral("syl_i"), QStringLiteral("syl_n"), QStringLiteral("syl_text")
    });
    addGroup(QStringLiteral("Char / Word / Frame / Repeat"), {
        QStringLiteral("char_x"), QStringLiteral("char_y"), QStringLiteral("char_i"), QStringLiteral("char_n"), QStringLiteral("ch"),
        QStringLiteral("word_x"), QStringLiteral("word_y"), QStringLiteral("word_i"), QStringLiteral("word"),
        QStringLiteral("frame_i"), QStringLiteral("frame_n"), QStringLiteral("frame_t"), QStringLiteral("t_start"), QStringLiteral("t_end"),
        QStringLiteral("j"), QStringLiteral("j_n"), QStringLiteral("j_norm")
    });
    addGroup(QStringLiteral("Math & Easing"), {
        QStringLiteral("math.sin(syl_i * 0.8) * 12"),
        QStringLiteral("math.cos(j * 0.6) * 24"),
        QStringLiteral("math.random(-20, 20)"),
        QStringLiteral("takari.easing(\"ease_out\", frame_t)"),
        QStringLiteral("P.")
    });
    menu.exec(m_tokenBtn->mapToGlobal(QPoint(0, m_tokenBtn->height())));
}

} // namespace aegicut::ui

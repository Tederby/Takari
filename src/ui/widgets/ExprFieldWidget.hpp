#pragma once

#include "automation/VisualLuaRecipe.hpp"

#include <QCheckBox>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QString>
#include <QWidget>

namespace aegicut::ui {

// Dual-mode property input ("Val | fx") for the Power Visual Pipeline Builder:
//   - Val mode: native numeric ScrubDoubleSpinBox, ColorSwatchButton, or QLineEdit
//   - fx mode:  Lua expression field with quick-insert variable/math chip menu
class ExprFieldWidget : public QWidget {
    Q_OBJECT

public:
    enum class ValueKind {
        Number,
        Color,
        String
    };

    explicit ExprFieldWidget(
        const QString& label,
        ValueKind kind,
        const automation::ExprField& initial,
        bool checkable = true,
        QWidget* parent = nullptr
    );

    [[nodiscard]] automation::ExprField value() const;

signals:
    void fieldChanged(const aegicut::automation::ExprField& field);

private:
    void syncModeUi();
    void emitCurrent();
    void showTokenMenu();

    ValueKind m_kind{ValueKind::Number};
    bool m_checkable{true};
    bool m_isExpr{false};
    std::string m_colorHex{"#FFFFFF"};

    QCheckBox* m_enableCheck{nullptr};
    QPushButton* m_modeBtn{nullptr};
    QStackedWidget* m_stack{nullptr};
    QWidget* m_valWidget{nullptr};
    QLineEdit* m_exprEdit{nullptr};
    QPushButton* m_tokenBtn{nullptr};
};

} // namespace aegicut::ui

Q_DECLARE_METATYPE(aegicut::automation::ExprField)

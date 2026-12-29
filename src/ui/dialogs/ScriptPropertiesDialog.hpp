#pragma once

#include "core/AssDocument.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>

namespace aegicut::ui {

class ScriptPropertiesDialog : public QDialog {
    Q_OBJECT

public:
    ScriptPropertiesDialog(
        core::AssDocument document,
        int videoWidth,
        int videoHeight,
        QWidget* parent = nullptr
    );

    [[nodiscard]] const core::AssDocument& resultDocument() const noexcept { return m_doc; }
    [[nodiscard]] bool hasChanges() const noexcept { return m_changed; }

private:
    void applyPropertiesAndAccept();

    core::AssDocument m_doc;
    int m_videoW{1920};
    int m_videoH{1080};
    int m_origW{1920};
    int m_origH{1080};
    bool m_hadExplicitPlayRes{false};
    bool m_changed{false};

    QLineEdit* m_titleEdit{nullptr};
    ScrubSpinBox* m_resXSpin{nullptr};
    ScrubSpinBox* m_resYSpin{nullptr};
    QCheckBox* m_resampleCheck{nullptr};
    QComboBox* m_wrapCombo{nullptr};
    QCheckBox* m_scaledBorderCheck{nullptr};
    QComboBox* m_ycbcrCombo{nullptr};
};

} // namespace aegicut::ui

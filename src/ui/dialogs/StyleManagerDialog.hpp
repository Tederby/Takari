#pragma once

#include "core/AssDocument.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QFontComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QWidget>

#include <array>

namespace aegicut::ui {

class StylePreviewCanvas : public QWidget {
    Q_OBJECT

public:
    explicit StylePreviewCanvas(QWidget* parent = nullptr);
    void setStyleData(const core::AssStyle& style);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    core::AssStyle m_style;
};

class StyleManagerDialog : public QDialog {
    Q_OBJECT

public:
    explicit StyleManagerDialog(core::AssDocument document, QWidget* parent = nullptr);

    [[nodiscard]] const core::AssDocument& resultDocument() const noexcept { return m_doc; }
    [[nodiscard]] bool hasChanges() const noexcept { return m_changed; }
    [[nodiscard]] QString selectedStyleName() const;

private:
    void rebuildStyleList(int selectRow);
    void loadStyleIntoEditor(int index);
    void commitEditorToCurrentStyle();
    void pickStyleColor(int channel);
    void updateSwatchButton(QPushButton* btn, const core::AssColor& col, const QString& label);

    core::AssDocument m_doc;
    int m_currentIndex{-1};
    bool m_syncing{false};
    bool m_changed{false};

    QListWidget* m_styleList{nullptr};
    StylePreviewCanvas* m_preview{nullptr};

    QLineEdit* m_nameEdit{nullptr};
    QFontComboBox* m_fontCombo{nullptr};
    ScrubDoubleSpinBox* m_fontSizeSpin{nullptr};
    QPushButton* m_boldBtn{nullptr};
    QPushButton* m_italicBtn{nullptr};
    QPushButton* m_underlineBtn{nullptr};
    QPushButton* m_strikeBtn{nullptr};

    QPushButton* m_primaryColorBtn{nullptr};
    QPushButton* m_secondaryColorBtn{nullptr};
    QPushButton* m_outlineColorBtn{nullptr};
    QPushButton* m_backColorBtn{nullptr};

    QComboBox* m_borderStyleCombo{nullptr};
    ScrubDoubleSpinBox* m_outlineSpin{nullptr};
    ScrubDoubleSpinBox* m_shadowSpin{nullptr};
    ScrubDoubleSpinBox* m_scaleXSpin{nullptr};
    ScrubDoubleSpinBox* m_scaleYSpin{nullptr};
    ScrubDoubleSpinBox* m_spacingSpin{nullptr};
    ScrubDoubleSpinBox* m_angleSpin{nullptr};
    ScrubSpinBox* m_marginLSpin{nullptr};
    ScrubSpinBox* m_marginRSpin{nullptr};
    ScrubSpinBox* m_marginVSpin{nullptr};

    QButtonGroup* m_alignGroup{nullptr};
    std::array<QPushButton*, 9> m_alignBtns{};
};

} // namespace aegicut::ui

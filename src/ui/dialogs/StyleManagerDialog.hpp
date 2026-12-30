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
#include <map>
#include <vector>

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

    // Dual-pane Global Style Storage API (persisted in QSettings under "styles/storage")
    [[nodiscard]] QComboBox* storageSelector() const noexcept { return m_storageCombo; }
    [[nodiscard]] QListWidget* storageStyleList() const noexcept { return m_storageList; }
    [[nodiscard]] QListWidget* scriptStyleList() const noexcept { return m_styleList; }
    [[nodiscard]] QPushButton* copyToScriptButton() const noexcept { return m_copyToScriptBtn; }
    [[nodiscard]] QPushButton* copyToStorageButton() const noexcept { return m_copyToStorageBtn; }
    [[nodiscard]] QPushButton* importAssButton() const noexcept { return m_importAssBtn; }

    void addStorageCatalog(const QString& name);
    void deleteStorageCatalog(const QString& name);
    bool copyStorageStyleToScript(int storageIndex);
    bool copyScriptStyleToStorage(int scriptIndex);
    bool importStylesFromAssFile(const QString& filePath);
    void reloadStorage();
    void saveStorage() const;

private:
    void rebuildStyleList(int selectRow);
    void rebuildStorageCombo(const QString& selectName = QString());
    void rebuildStorageList(int selectRow = 0);
    void loadStyleIntoEditor(int index);
    void commitEditorToCurrentStyle();
    void pickStyleColor(int channel);

    core::AssDocument m_doc;
    int m_currentIndex{-1};
    bool m_syncing{false};
    bool m_changed{false};

    // Global Style Storage catalogs: catalogName -> styles
    std::map<QString, std::vector<core::AssStyle>> m_storages;
    QString m_activeStorageName{QStringLiteral("Default")};
    QComboBox* m_storageCombo{nullptr};
    QListWidget* m_storageList{nullptr};
    QPushButton* m_copyToScriptBtn{nullptr};
    QPushButton* m_copyToStorageBtn{nullptr};
    QPushButton* m_importAssBtn{nullptr};

    QListWidget* m_styleList{nullptr};
    StylePreviewCanvas* m_preview{nullptr};

    QLineEdit* m_nameEdit{nullptr};
    QFontComboBox* m_fontCombo{nullptr};
    ScrubDoubleSpinBox* m_fontSizeSpin{nullptr};
    QPushButton* m_boldBtn{nullptr};
    QPushButton* m_italicBtn{nullptr};
    QPushButton* m_underlineBtn{nullptr};
    QPushButton* m_strikeBtn{nullptr};

    ColorSwatchButton* m_primaryColorBtn{nullptr};
    ColorSwatchButton* m_secondaryColorBtn{nullptr};
    ColorSwatchButton* m_outlineColorBtn{nullptr};
    ColorSwatchButton* m_backColorBtn{nullptr};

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

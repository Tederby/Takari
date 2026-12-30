#include "ui/dialogs/StyleManagerDialog.hpp"

#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

namespace aegicut::ui {

namespace {

QColor assToQColor(const core::AssColor& c) {
    return QColor(static_cast<int>(c.r), static_cast<int>(c.g), static_cast<int>(c.b), 255 - static_cast<int>(c.a));
}

core::AssColor qColorToAss(const QColor& c) {
    core::AssColor out;
    out.r = static_cast<uint8_t>(std::clamp(c.red(), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(c.green(), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(c.blue(), 0, 255));
    out.a = static_cast<uint8_t>(std::clamp(255 - c.alpha(), 0, 255));
    return out;
}

} // namespace

// ---------------- StylePreviewCanvas ----------------

StylePreviewCanvas::StylePreviewCanvas(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(78);
}

void StylePreviewCanvas::setStyleData(const core::AssStyle& style) {
    m_style = style;
    update();
}

void StylePreviewCanvas::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    // Subtle dark video checkerboard backdrop
    constexpr int kCell = 10;
    for (int y = 0; y < height(); y += kCell) {
        for (int x = 0; x < width(); x += kCell) {
            const bool alt = (((x / kCell) + (y / kCell)) % 2) == 0;
            p.fillRect(x, y, kCell, kCell, alt ? QColor(20, 22, 27) : QColor(25, 27, 34));
        }
    }

    QFont f(QString::fromStdString(m_style.fontName));
    f.setPixelSize(std::clamp(static_cast<int>(m_style.fontSize * 0.58), 14, 34));
    f.setBold(m_style.bold);
    f.setItalic(m_style.italic);
    f.setUnderline(m_style.underline);
    f.setStrikeOut(m_style.strikeOut);
    f.setLetterSpacing(QFont::AbsoluteSpacing, m_style.spacing * 0.5);
    p.setFont(f);

    const QString sample = QStringLiteral("Takari Subtitle Preview — 字幕テスト");
    const QRect r = rect().adjusted(10, 4, -10, -4);

    QPainterPath textPath;
    textPath.addText(0.0, 0.0, f, sample);
    const QRectF pb = textPath.boundingRect();
    const QPointF origin(
        static_cast<qreal>(r.center().x()) - pb.center().x(),
        static_cast<qreal>(r.center().y()) - pb.center().y()
    );
    textPath.translate(origin);

    const qreal outlineW = std::clamp(m_style.outline * 0.65, 0.5, 14.0);
    if (m_style.borderStyle == 3) {
        const qreal boxPad = std::clamp(m_style.outline * 0.65, 2.0, 12.0);
        const QRectF box = textPath.boundingRect().adjusted(-boxPad - 4.0, -boxPad * 0.5 - 2.0, boxPad + 4.0, boxPad * 0.5 + 2.0);
        p.fillRect(box, assToQColor(m_style.backColor));
    } else if (m_style.shadow > 0.05) {
        const qreal shOff = std::clamp(m_style.shadow * 0.65, 0.5, 10.0);
        const QPainterPath shadowPath = textPath.translated(shOff, shOff);
        const QColor shadowCol = assToQColor(m_style.backColor);
        if (m_style.outline > 0.05) {
            p.strokePath(shadowPath, QPen(shadowCol, outlineW * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        p.fillPath(shadowPath, shadowCol);
    }

    if (m_style.borderStyle != 3 && m_style.outline > 0.05) {
        const QPen outlinePen(assToQColor(m_style.outlineColor), outlineW * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.strokePath(textPath, outlinePen);
    }

    p.fillPath(textPath, assToQColor(m_style.primaryColor));

    p.setPen(QColor(45, 49, 60));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

// ---------------- StyleManagerDialog ----------------

StyleManagerDialog::StyleManagerDialog(core::AssDocument document, QWidget* parent)
    : QDialog(parent), m_doc(std::move(document)) {
    setWindowTitle(QStringLiteral("Style Manager — [V4+ Styles]"));
    resize(980, 540);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* body = new QHBoxLayout();
    body->setSpacing(10);

    // Far-left: Global Style Storage (persisted via QSettings under styles/storage)
    auto* storageCol = new QVBoxLayout();
    storageCol->setSpacing(5);
    auto* storageLbl = new QLabel(QStringLiteral("GLOBAL STYLE STORAGE"), this);
    storageLbl->setProperty("sectionHeader", true);

    auto* storageSelRow = new QHBoxLayout();
    storageSelRow->setSpacing(4);
    m_storageCombo = new QComboBox(this);
    m_storageCombo->setMinimumWidth(110);
    auto* newStorageBtn = new QPushButton(QStringLiteral("+"), this);
    newStorageBtn->setProperty("compact", true);
    newStorageBtn->setFixedWidth(24);
    newStorageBtn->setToolTip(QStringLiteral("Create a new style storage catalog"));
    auto* delStorageBtn = new QPushButton(QStringLiteral("−"), this);
    delStorageBtn->setProperty("compact", true);
    delStorageBtn->setFixedWidth(24);
    delStorageBtn->setToolTip(QStringLiteral("Delete the selected style storage catalog"));
    storageSelRow->addWidget(m_storageCombo, 1);
    storageSelRow->addWidget(newStorageBtn);
    storageSelRow->addWidget(delStorageBtn);

    m_storageList = new QListWidget(this);
    m_storageList->setFixedWidth(180);

    auto* storageDelBtn = new QPushButton(QStringLiteral("Delete from Storage"), this);
    storageDelBtn->setProperty("compact", true);

    storageCol->addWidget(storageLbl);
    storageCol->addLayout(storageSelRow);
    storageCol->addWidget(m_storageList, 1);
    storageCol->addWidget(storageDelBtn);

    // Center transfer column
    auto* xferCol = new QVBoxLayout();
    xferCol->setSpacing(6);
    xferCol->addStretch();
    m_copyToScriptBtn = new QPushButton(QStringLiteral("Copy to Script →"), this);
    m_copyToScriptBtn->setProperty("compact", true);
    m_copyToScriptBtn->setToolTip(QStringLiteral("Copy selected storage style into the current script"));
    m_copyToStorageBtn = new QPushButton(QStringLiteral("← Copy to Storage"), this);
    m_copyToStorageBtn->setProperty("compact", true);
    m_copyToStorageBtn->setToolTip(QStringLiteral("Save selected script style into global storage"));
    m_importAssBtn = new QPushButton(QStringLiteral("Import from .ass..."), this);
    m_importAssBtn->setProperty("compact", true);
    m_importAssBtn->setToolTip(QStringLiteral("Import [V4+ Styles] from another .ass subtitle file"));
    xferCol->addWidget(m_copyToScriptBtn);
    xferCol->addWidget(m_copyToStorageBtn);
    xferCol->addSpacing(8);
    xferCol->addWidget(m_importAssBtn);
    xferCol->addStretch();

    // Middle: Current Script Styles & CRUD buttons
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(5);
    auto* listLbl = new QLabel(QStringLiteral("CURRENT SCRIPT STYLES"), this);
    listLbl->setProperty("sectionHeader", true);
    m_styleList = new QListWidget(this);
    m_styleList->setFixedWidth(180);

    auto* listBtnRow = new QGridLayout();
    listBtnRow->setSpacing(4);
    auto* addBtn = new QPushButton(QStringLiteral("New"), this);
    addBtn->setProperty("compact", true);
    auto* dupBtn = new QPushButton(QStringLiteral("Duplicate"), this);
    dupBtn->setProperty("compact", true);
    auto* delBtn = new QPushButton(QStringLiteral("Delete"), this);
    delBtn->setProperty("compact", true);
    listBtnRow->addWidget(addBtn, 0, 0);
    listBtnRow->addWidget(dupBtn, 0, 1);
    listBtnRow->addWidget(delBtn, 1, 0, 1, 2);

    leftCol->addWidget(listLbl);
    leftCol->addWidget(m_styleList, 1);
    leftCol->addLayout(listBtnRow);

    // Right: Live Preview + Full ASS Style Properties
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(8);

    m_preview = new StylePreviewCanvas(this);
    rightCol->addWidget(m_preview);

    auto* form = new QFormLayout();
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(6);

    m_nameEdit = new QLineEdit(this);
    form->addRow(QStringLiteral("Style Name"), m_nameEdit);

    auto* fontRow = new QHBoxLayout();
    fontRow->setSpacing(4);
    m_fontCombo = new QFontComboBox(this);
    m_fontCombo->setEditable(true);
    m_fontSizeSpin = new ScrubDoubleSpinBox(this);
    m_fontSizeSpin->setRange(4.0, 300.0);
    m_fontSizeSpin->setDecimals(1);
    m_fontSizeSpin->setFixedWidth(64);
    auto makeFmt = [&](const QString& t) {
        auto* b = new QPushButton(t, this);
        b->setCheckable(true);
        b->setProperty("compact", true);
        b->setFixedSize(24, 22);
        return b;
    };
    m_boldBtn = makeFmt(QStringLiteral("B"));
    m_italicBtn = makeFmt(QStringLiteral("I"));
    m_underlineBtn = makeFmt(QStringLiteral("U"));
    m_strikeBtn = makeFmt(QStringLiteral("S"));
    fontRow->addWidget(m_fontCombo, 1);
    fontRow->addWidget(m_fontSizeSpin);
    fontRow->addWidget(m_boldBtn);
    fontRow->addWidget(m_italicBtn);
    fontRow->addWidget(m_underlineBtn);
    fontRow->addWidget(m_strikeBtn);
    form->addRow(QStringLiteral("Font / Size"), fontRow);

    auto* colorRow = new QHBoxLayout();
    colorRow->setSpacing(4);
    m_primaryColorBtn = new ColorSwatchButton(QStringLiteral("Primary"), this);
    m_secondaryColorBtn = new ColorSwatchButton(QStringLiteral("Secondary"), this);
    m_secondaryColorBtn->setToolTip(QStringLiteral("Secondary / Karaoke Fill Color (\\2c)"));
    m_outlineColorBtn = new ColorSwatchButton(QStringLiteral("Outline"), this);
    m_backColorBtn = new ColorSwatchButton(QStringLiteral("Shadow"), this);
    for (auto* b : {m_primaryColorBtn, m_secondaryColorBtn, m_outlineColorBtn, m_backColorBtn}) {
        colorRow->addWidget(b, 1);
    }
    form->addRow(QStringLiteral("Colors"), colorRow);

    auto* edgeRow = new QHBoxLayout();
    edgeRow->setSpacing(5);
    m_borderStyleCombo = new QComboBox(this);
    m_borderStyleCombo->addItem(QStringLiteral("Outline + Shadow"), 1);
    m_borderStyleCombo->addItem(QStringLiteral("Opaque Box"), 3);
    m_outlineSpin = new ScrubDoubleSpinBox(this);
    m_outlineSpin->setRange(0.0, 40.0);
    m_outlineSpin->setDecimals(2);
    m_outlineSpin->setPrefix(QStringLiteral("Bord "));
    m_shadowSpin = new ScrubDoubleSpinBox(this);
    m_shadowSpin->setRange(0.0, 40.0);
    m_shadowSpin->setDecimals(2);
    m_shadowSpin->setPrefix(QStringLiteral("Shad "));
    edgeRow->addWidget(m_borderStyleCombo);
    edgeRow->addWidget(m_outlineSpin, 1);
    edgeRow->addWidget(m_shadowSpin, 1);
    form->addRow(QStringLiteral("Border"), edgeRow);

    auto* xformRow = new QHBoxLayout();
    xformRow->setSpacing(4);
    m_scaleXSpin = new ScrubDoubleSpinBox(this);
    m_scaleXSpin->setRange(10.0, 500.0);
    m_scaleXSpin->setPrefix(QStringLiteral("SX "));
    m_scaleXSpin->setSuffix(QStringLiteral("%"));
    m_scaleYSpin = new ScrubDoubleSpinBox(this);
    m_scaleYSpin->setRange(10.0, 500.0);
    m_scaleYSpin->setPrefix(QStringLiteral("SY "));
    m_scaleYSpin->setSuffix(QStringLiteral("%"));
    m_spacingSpin = new ScrubDoubleSpinBox(this);
    m_spacingSpin->setRange(-20.0, 100.0);
    m_spacingSpin->setPrefix(QStringLiteral("Sp "));
    m_angleSpin = new ScrubDoubleSpinBox(this);
    m_angleSpin->setRange(-360.0, 360.0);
    m_angleSpin->setPrefix(QStringLiteral("Rot "));
    m_angleSpin->setSuffix(QStringLiteral("°"));
    xformRow->addWidget(m_scaleXSpin, 1);
    xformRow->addWidget(m_scaleYSpin, 1);
    xformRow->addWidget(m_spacingSpin, 1);
    xformRow->addWidget(m_angleSpin, 1);
    form->addRow(QStringLiteral("Transform"), xformRow);

    auto* marginAlignRow = new QHBoxLayout();
    marginAlignRow->setSpacing(8);
    m_marginLSpin = new ScrubSpinBox(this);
    m_marginLSpin->setRange(0, 1000);
    m_marginLSpin->setPrefix(QStringLiteral("L "));
    m_marginRSpin = new ScrubSpinBox(this);
    m_marginRSpin->setRange(0, 1000);
    m_marginRSpin->setPrefix(QStringLiteral("R "));
    m_marginVSpin = new ScrubSpinBox(this);
    m_marginVSpin->setRange(0, 1000);
    m_marginVSpin->setPrefix(QStringLiteral("V "));

    auto* alignGrid = new QGridLayout();
    alignGrid->setSpacing(2);
    m_alignGroup = new QButtonGroup(this);
    m_alignGroup->setExclusive(true);
    constexpr int numpad[3][3] = {{7, 8, 9}, {4, 5, 6}, {1, 2, 3}};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const int an = numpad[r][c];
            auto* btn = new QPushButton(QString::number(an), this);
            btn->setCheckable(true);
            btn->setProperty("alignCell", true);
            btn->setFixedSize(26, 20);
            m_alignGroup->addButton(btn, an);
            m_alignBtns[static_cast<size_t>(an - 1)] = btn;
            alignGrid->addWidget(btn, r, c);
        }
    }
    marginAlignRow->addWidget(m_marginLSpin, 1);
    marginAlignRow->addWidget(m_marginRSpin, 1);
    marginAlignRow->addWidget(m_marginVSpin, 1);
    marginAlignRow->addSpacing(10);
    marginAlignRow->addLayout(alignGrid);
    form->addRow(QStringLiteral("Margins / \\an"), marginAlignRow);

    rightCol->addLayout(form);
    rightCol->addStretch();

    body->addLayout(storageCol);
    body->addLayout(xferCol);
    body->addLayout(leftCol);
    body->addLayout(rightCol, 1);
    root->addLayout(body, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    // Signals
    connect(m_styleList, &QListWidget::currentRowChanged, this, &StyleManagerDialog::loadStyleIntoEditor);
    connect(addBtn, &QPushButton::clicked, this, [this]() {
        core::AssStyle st;
        int n = 1;
        QString candidate = QStringLiteral("Style %1").arg(n);
        while (m_doc.findStyle(candidate.toStdString()) != nullptr) {
            candidate = QStringLiteral("Style %1").arg(++n);
        }
        st.name = candidate.toStdString();
        m_doc.addStyle(std::move(st));
        m_changed = true;
        rebuildStyleList(static_cast<int>(m_doc.styles().size()) - 1);
    });
    connect(dupBtn, &QPushButton::clicked, this, [this]() {
        if (m_currentIndex < 0) return;
        if (const auto idx = m_doc.duplicateStyle(static_cast<size_t>(m_currentIndex), "")) {
            m_changed = true;
            rebuildStyleList(static_cast<int>(*idx));
        }
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        if (m_currentIndex < 0 || m_doc.styles().size() <= 1) return;
        if (m_doc.removeStyle(static_cast<size_t>(m_currentIndex))) {
            m_changed = true;
            rebuildStyleList(std::min(m_currentIndex, static_cast<int>(m_doc.styles().size()) - 1));
        }
    });

    auto hookCommit = [this]() { commitEditorToCurrentStyle(); };
    connect(m_nameEdit, &QLineEdit::editingFinished, this, hookCommit);
    connect(m_fontCombo, &QFontComboBox::currentFontChanged, this, [this](const QFont&) { commitEditorToCurrentStyle(); });
    connect(m_fontSizeSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_boldBtn, &QPushButton::toggled, this, [this](bool) { commitEditorToCurrentStyle(); });
    connect(m_italicBtn, &QPushButton::toggled, this, [this](bool) { commitEditorToCurrentStyle(); });
    connect(m_underlineBtn, &QPushButton::toggled, this, [this](bool) { commitEditorToCurrentStyle(); });
    connect(m_strikeBtn, &QPushButton::toggled, this, [this](bool) { commitEditorToCurrentStyle(); });
    connect(m_borderStyleCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { commitEditorToCurrentStyle(); });
    connect(m_outlineSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_shadowSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_scaleXSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_scaleYSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_spacingSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_angleSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { commitEditorToCurrentStyle(); });
    connect(m_marginLSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { commitEditorToCurrentStyle(); });
    connect(m_marginRSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { commitEditorToCurrentStyle(); });
    connect(m_marginVSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { commitEditorToCurrentStyle(); });
    connect(m_alignGroup, &QButtonGroup::idClicked, this, [this](int) { commitEditorToCurrentStyle(); });

    connect(m_primaryColorBtn, &QPushButton::clicked, this, [this]() { pickStyleColor(1); });
    connect(m_secondaryColorBtn, &QPushButton::clicked, this, [this]() { pickStyleColor(2); });
    connect(m_outlineColorBtn, &QPushButton::clicked, this, [this]() { pickStyleColor(3); });
    connect(m_backColorBtn, &QPushButton::clicked, this, [this]() { pickStyleColor(4); });

    connect(m_storageCombo, &QComboBox::currentTextChanged, this, [this](const QString& text) {
        if (!text.isEmpty() && m_storages.contains(text)) {
            m_activeStorageName = text;
            rebuildStorageList(0);
        }
    });
    connect(newStorageBtn, &QPushButton::clicked, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, QStringLiteral("New Style Storage"), QStringLiteral("Storage name:"), QLineEdit::Normal, QString(), &ok
        ).trimmed();
        if (ok && !name.isEmpty()) {
            addStorageCatalog(name);
        }
    });
    connect(delStorageBtn, &QPushButton::clicked, this, [this]() {
        if (m_storages.size() > 1) {
            deleteStorageCatalog(m_activeStorageName);
        }
    });
    connect(storageDelBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_storageList->currentRow();
        auto it = m_storages.find(m_activeStorageName);
        if (it == m_storages.end() || row < 0 || static_cast<size_t>(row) >= it->second.size()) {
            return;
        }
        it->second.erase(it->second.begin() + row);
        saveStorage();
        rebuildStorageList(std::max(0, row - 1));
    });
    connect(m_copyToScriptBtn, &QPushButton::clicked, this, [this]() {
        copyStorageStyleToScript(m_storageList->currentRow());
    });
    connect(m_copyToStorageBtn, &QPushButton::clicked, this, [this]() {
        copyScriptStyleToStorage(m_styleList->currentRow());
    });
    connect(m_importAssBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Import Styles from .ass"),
            QString(),
            QStringLiteral("ASS Subtitles (*.ass *.ssa);;All Files (*)")
        );
        if (!path.isEmpty()) {
            if (!importStylesFromAssFile(path)) {
                QMessageBox::warning(this, QStringLiteral("Import Styles"), QStringLiteral("No valid styles could be imported from:\n%1").arg(path));
            }
        }
    });

    reloadStorage();
    rebuildStyleList(0);
}

QString StyleManagerDialog::selectedStyleName() const {
    if (m_currentIndex >= 0 && static_cast<size_t>(m_currentIndex) < m_doc.styles().size()) {
        return QString::fromStdString(m_doc.styles()[static_cast<size_t>(m_currentIndex)].name);
    }
    return {};
}

void StyleManagerDialog::reloadStorage() {
    m_storages.clear();
    QSettings settings;
    settings.beginGroup(QStringLiteral("styles/storage"));
    const QStringList groups = settings.childKeys();
    const auto fmt = core::AssStyle::defaultV4PlusFormat();
    for (const QString& key : groups) {
        const QStringList rawLines = settings.value(key).toStringList();
        std::vector<core::AssStyle> list;
        list.reserve(static_cast<size_t>(rawLines.size()));
        for (const QString& line : rawLines) {
            if (!line.trimmed().isEmpty()) {
                list.push_back(core::AssStyle::parseLine(line.toStdString(), fmt, true));
            }
        }
        m_storages[key] = std::move(list);
    }
    settings.endGroup();

    if (m_storages.empty()) {
        m_storages[QStringLiteral("Default")] = {};
    }
    if (!m_storages.contains(m_activeStorageName)) {
        m_activeStorageName = m_storages.begin()->first;
    }
    rebuildStorageCombo(m_activeStorageName);
    rebuildStorageList(0);
}

void StyleManagerDialog::saveStorage() const {
    QSettings settings;
    settings.beginGroup(QStringLiteral("styles/storage"));
    settings.remove(QString());
    const auto fmt = core::AssStyle::defaultV4PlusFormat();
    for (const auto& [name, styles] : m_storages) {
        QStringList rawLines;
        rawLines.reserve(static_cast<qsizetype>(styles.size()));
        for (const auto& st : styles) {
            rawLines.push_back(QString::fromStdString(st.serialize(fmt, true)));
        }
        settings.setValue(name, rawLines);
    }
    settings.endGroup();
    settings.sync();
}

void StyleManagerDialog::rebuildStorageCombo(const QString& selectName) {
    if (!m_storageCombo) {
        return;
    }
    const QSignalBlocker b(m_storageCombo);
    m_storageCombo->clear();
    int targetIdx = 0;
    int idx = 0;
    for (const auto& [name, _] : m_storages) {
        m_storageCombo->addItem(name);
        if (name == selectName) {
            targetIdx = idx;
        }
        ++idx;
    }
    if (m_storageCombo->count() > 0) {
        m_storageCombo->setCurrentIndex(targetIdx);
        m_activeStorageName = m_storageCombo->currentText();
    }
}

void StyleManagerDialog::rebuildStorageList(int selectRow) {
    if (!m_storageList) {
        return;
    }
    const QSignalBlocker b(m_storageList);
    m_storageList->clear();
    const auto it = m_storages.find(m_activeStorageName);
    if (it == m_storages.end()) {
        return;
    }
    for (const auto& st : it->second) {
        m_storageList->addItem(QString::fromStdString(st.name));
    }
    if (m_storageList->count() > 0) {
        m_storageList->setCurrentRow(std::clamp(selectRow, 0, m_storageList->count() - 1));
    }
}

void StyleManagerDialog::addStorageCatalog(const QString& name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    if (!m_storages.contains(trimmed)) {
        m_storages[trimmed] = {};
        saveStorage();
    }
    m_activeStorageName = trimmed;
    rebuildStorageCombo(trimmed);
    rebuildStorageList(0);
}

void StyleManagerDialog::deleteStorageCatalog(const QString& name) {
    if (m_storages.size() <= 1 || !m_storages.contains(name)) {
        return;
    }
    m_storages.erase(name);
    m_activeStorageName = m_storages.begin()->first;
    saveStorage();
    rebuildStorageCombo(m_activeStorageName);
    rebuildStorageList(0);
}

bool StyleManagerDialog::copyStorageStyleToScript(int storageIndex) {
    const auto it = m_storages.find(m_activeStorageName);
    if (it == m_storages.end() || storageIndex < 0 || static_cast<size_t>(storageIndex) >= it->second.size()) {
        return false;
    }
    core::AssStyle st = it->second[static_cast<size_t>(storageIndex)];
    st.dirty = true;
    int existingIdx = -1;
    for (size_t i = 0; i < m_doc.styles().size(); ++i) {
        if (m_doc.styles()[i].name == st.name) {
            existingIdx = static_cast<int>(i);
            break;
        }
    }
    if (existingIdx >= 0) {
        m_doc.setStyle(static_cast<size_t>(existingIdx), st);
        rebuildStyleList(existingIdx);
    } else {
        m_doc.addStyle(std::move(st));
        rebuildStyleList(static_cast<int>(m_doc.styles().size()) - 1);
    }
    m_changed = true;
    return true;
}

bool StyleManagerDialog::copyScriptStyleToStorage(int scriptIndex) {
    if (scriptIndex < 0 || static_cast<size_t>(scriptIndex) >= m_doc.styles().size()) {
        return false;
    }
    auto& list = m_storages[m_activeStorageName];
    const core::AssStyle st = m_doc.styles()[static_cast<size_t>(scriptIndex)];
    int existingIdx = -1;
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].name == st.name) {
            existingIdx = static_cast<int>(i);
            break;
        }
    }
    if (existingIdx >= 0) {
        list[static_cast<size_t>(existingIdx)] = st;
        saveStorage();
        rebuildStorageList(existingIdx);
    } else {
        list.push_back(st);
        saveStorage();
        rebuildStorageList(static_cast<int>(list.size()) - 1);
    }
    return true;
}

bool StyleManagerDialog::importStylesFromAssFile(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QByteArray bytes = f.readAll();
    const core::AssDocument imported = core::AssDocument::parse(std::string_view(bytes.constData(), static_cast<size_t>(bytes.size())));
    if (imported.styles().empty()) {
        return false;
    }
    for (const auto& st : imported.styles()) {
        bool replaced = false;
        for (size_t i = 0; i < m_doc.styles().size(); ++i) {
            if (m_doc.styles()[i].name == st.name) {
                m_doc.setStyle(i, st);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            m_doc.addStyle(st);
        }
    }
    m_changed = true;
    rebuildStyleList(std::max(0, static_cast<int>(m_doc.styles().size()) - 1));
    return true;
}

void StyleManagerDialog::rebuildStyleList(int selectRow) {
    const QSignalBlocker b(m_styleList);
    m_styleList->clear();
    for (const auto& st : m_doc.styles()) {
        m_styleList->addItem(QString::fromStdString(st.name));
    }
    const int target = std::clamp(selectRow, 0, std::max(0, m_styleList->count() - 1));
    if (m_styleList->count() > 0) {
        m_styleList->setCurrentRow(target);
        loadStyleIntoEditor(target);
    } else {
        m_currentIndex = -1;
    }
}

void StyleManagerDialog::loadStyleIntoEditor(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_doc.styles().size()) {
        m_currentIndex = -1;
        return;
    }
    m_currentIndex = index;
    const auto& st = m_doc.styles()[static_cast<size_t>(index)];

    m_syncing = true;
    m_nameEdit->setText(QString::fromStdString(st.name));
    const QString fn = QString::fromStdString(st.fontName);
    m_fontCombo->setCurrentFont(QFont(fn));
    if (m_fontCombo->currentFont().family().compare(fn, Qt::CaseInsensitive) != 0) {
        m_fontCombo->setEditText(fn);
    }
    m_fontSizeSpin->setValue(st.fontSize);
    m_boldBtn->setChecked(st.bold);
    m_italicBtn->setChecked(st.italic);
    m_underlineBtn->setChecked(st.underline);
    m_strikeBtn->setChecked(st.strikeOut);

    m_primaryColorBtn->setSwatchColor(assToQColor(st.primaryColor));
    m_secondaryColorBtn->setSwatchColor(assToQColor(st.secondaryColor));
    m_outlineColorBtn->setSwatchColor(assToQColor(st.outlineColor));
    m_backColorBtn->setSwatchColor(assToQColor(st.backColor));

    m_borderStyleCombo->setCurrentIndex(st.borderStyle == 3 ? 1 : 0);
    m_outlineSpin->setValue(st.outline);
    m_shadowSpin->setValue(st.shadow);
    m_scaleXSpin->setValue(st.scaleX);
    m_scaleYSpin->setValue(st.scaleY);
    m_spacingSpin->setValue(st.spacing);
    m_angleSpin->setValue(st.angle);
    m_marginLSpin->setValue(st.marginL);
    m_marginRSpin->setValue(st.marginR);
    m_marginVSpin->setValue(st.marginV);

    const int an = std::clamp(st.alignment, 1, 9);
    if (auto* btn = m_alignBtns[static_cast<size_t>(an - 1)]) {
        btn->setChecked(true);
    }
    m_preview->setStyleData(st);
    m_syncing = false;
}

void StyleManagerDialog::commitEditorToCurrentStyle() {
    if (m_syncing || m_currentIndex < 0 || static_cast<size_t>(m_currentIndex) >= m_doc.styles().size()) {
        return;
    }
    const size_t idx = static_cast<size_t>(m_currentIndex);
    const QString newName = m_nameEdit->text().trimmed();
    if (!newName.isEmpty() && newName.toStdString() != m_doc.styles()[idx].name) {
        if (m_doc.renameStyle(idx, newName.toStdString(), true)) {
            if (auto* item = m_styleList->item(m_currentIndex)) {
                item->setText(newName);
            }
            m_changed = true;
        }
    }

    core::AssStyle st = m_doc.styles()[idx];
    const QString fn = m_fontCombo->currentText().trimmed();
    if (!fn.isEmpty()) st.fontName = fn.toStdString();
    st.fontSize = m_fontSizeSpin->value();
    st.bold = m_boldBtn->isChecked();
    st.italic = m_italicBtn->isChecked();
    st.underline = m_underlineBtn->isChecked();
    st.strikeOut = m_strikeBtn->isChecked();
    st.borderStyle = m_borderStyleCombo->currentData().toInt();
    st.outline = m_outlineSpin->value();
    st.shadow = m_shadowSpin->value();
    st.scaleX = m_scaleXSpin->value();
    st.scaleY = m_scaleYSpin->value();
    st.spacing = m_spacingSpin->value();
    st.angle = m_angleSpin->value();
    st.marginL = m_marginLSpin->value();
    st.marginR = m_marginRSpin->value();
    st.marginV = m_marginVSpin->value();
    const int an = m_alignGroup->checkedId();
    if (an >= 1 && an <= 9) st.alignment = an;

    m_doc.setStyle(idx, st);
    m_preview->setStyleData(st);
    m_changed = true;
}

void StyleManagerDialog::pickStyleColor(int channel) {
    if (m_currentIndex < 0 || static_cast<size_t>(m_currentIndex) >= m_doc.styles().size()) {
        return;
    }
    const size_t idx = static_cast<size_t>(m_currentIndex);
    core::AssStyle st = m_doc.styles()[idx];

    QColor initial = Qt::white;
    QString title = QStringLiteral("Pick Style Color");
    if (channel == 1) { initial = assToQColor(st.primaryColor); title = QStringLiteral("Primary Fill Color"); }
    else if (channel == 2) { initial = assToQColor(st.secondaryColor); title = QStringLiteral("Secondary / Karaoke Color"); }
    else if (channel == 3) { initial = assToQColor(st.outlineColor); title = QStringLiteral("Outline Color"); }
    else if (channel == 4) { initial = assToQColor(st.backColor); title = QStringLiteral("Shadow / Box Color"); }

    const QColor chosen = QColorDialog::getColor(initial, this, title, QColorDialog::ShowAlphaChannel);
    if (!chosen.isValid()) {
        return;
    }
    const core::AssColor assCol = qColorToAss(chosen);
    if (channel == 1) { st.primaryColor = assCol; m_primaryColorBtn->setSwatchColor(assToQColor(assCol)); }
    else if (channel == 2) { st.secondaryColor = assCol; m_secondaryColorBtn->setSwatchColor(assToQColor(assCol)); }
    else if (channel == 3) { st.outlineColor = assCol; m_outlineColorBtn->setSwatchColor(assToQColor(assCol)); }
    else if (channel == 4) { st.backColor = assCol; m_backColorBtn->setSwatchColor(assToQColor(assCol)); }

    m_doc.setStyle(idx, st);
    m_preview->setStyleData(st);
    m_changed = true;
}

} // namespace aegicut::ui

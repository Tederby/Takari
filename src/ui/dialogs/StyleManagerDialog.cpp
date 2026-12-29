#include "ui/dialogs/StyleManagerDialog.hpp"

#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QPainter>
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

    if (m_style.borderStyle == 3) {
        const QFontMetrics fm(f);
        const QRect box = fm.boundingRect(r, Qt::AlignCenter, sample).adjusted(-10, -4, 10, 4);
        p.fillRect(box, assToQColor(m_style.backColor));
    } else if (m_style.shadow > 0.1) {
        const int off = std::clamp(static_cast<int>(m_style.shadow), 1, 5);
        p.setPen(assToQColor(m_style.backColor));
        p.drawText(r.translated(off, off), Qt::AlignCenter, sample);
    }

    if (m_style.borderStyle != 3 && m_style.outline > 0.1) {
        const int o = std::clamp(static_cast<int>(m_style.outline), 1, 3);
        p.setPen(assToQColor(m_style.outlineColor));
        for (int dx = -o; dx <= o; ++dx) {
            for (int dy = -o; dy <= o; ++dy) {
                if (dx != 0 || dy != 0) {
                    p.drawText(r.translated(dx, dy), Qt::AlignCenter, sample);
                }
            }
        }
    }

    p.setPen(assToQColor(m_style.primaryColor));
    p.drawText(r, Qt::AlignCenter, sample);

    p.setPen(QColor(45, 49, 60));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}

// ---------------- StyleManagerDialog ----------------

StyleManagerDialog::StyleManagerDialog(core::AssDocument document, QWidget* parent)
    : QDialog(parent), m_doc(std::move(document)) {
    setWindowTitle(QStringLiteral("Style Manager — [V4+ Styles]"));
    resize(780, 520);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* body = new QHBoxLayout();
    body->setSpacing(10);

    // Left: Style List & CRUD buttons
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(5);
    auto* listLbl = new QLabel(QStringLiteral("SCRIPT STYLES"), this);
    listLbl->setProperty("sectionHeader", true);
    m_styleList = new QListWidget(this);
    m_styleList->setFixedWidth(185);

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
    m_primaryColorBtn = new QPushButton(QStringLiteral("Primary"), this);
    m_secondaryColorBtn = new QPushButton(QStringLiteral("Secondary"), this);
    m_secondaryColorBtn->setToolTip(QStringLiteral("Secondary / Karaoke Fill Color (\\2c)"));
    m_outlineColorBtn = new QPushButton(QStringLiteral("Outline"), this);
    m_backColorBtn = new QPushButton(QStringLiteral("Shadow"), this);
    for (auto* b : {m_primaryColorBtn, m_secondaryColorBtn, m_outlineColorBtn, m_backColorBtn}) {
        b->setProperty("compact", true);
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

    rebuildStyleList(0);
}

QString StyleManagerDialog::selectedStyleName() const {
    if (m_currentIndex >= 0 && static_cast<size_t>(m_currentIndex) < m_doc.styles().size()) {
        return QString::fromStdString(m_doc.styles()[static_cast<size_t>(m_currentIndex)].name);
    }
    return {};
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

void StyleManagerDialog::updateSwatchButton(QPushButton* btn, const core::AssColor& col, const QString& label) {
    if (!btn) return;
    btn->setText(label);
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { border-left: 10px solid %1; text-align: left; padding-left: 6px; }"
    ).arg(assToQColor(col).name()));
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

    updateSwatchButton(m_primaryColorBtn, st.primaryColor, QStringLiteral("Primary"));
    updateSwatchButton(m_secondaryColorBtn, st.secondaryColor, QStringLiteral("Secondary"));
    updateSwatchButton(m_outlineColorBtn, st.outlineColor, QStringLiteral("Outline"));
    updateSwatchButton(m_backColorBtn, st.backColor, QStringLiteral("Shadow"));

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
    if (channel == 1) { st.primaryColor = assCol; updateSwatchButton(m_primaryColorBtn, assCol, QStringLiteral("Primary")); }
    else if (channel == 2) { st.secondaryColor = assCol; updateSwatchButton(m_secondaryColorBtn, assCol, QStringLiteral("Secondary")); }
    else if (channel == 3) { st.outlineColor = assCol; updateSwatchButton(m_outlineColorBtn, assCol, QStringLiteral("Outline")); }
    else if (channel == 4) { st.backColor = assCol; updateSwatchButton(m_backColorBtn, assCol, QStringLiteral("Shadow")); }

    m_doc.setStyle(idx, st);
    m_preview->setStyleData(st);
    m_changed = true;
}

} // namespace aegicut::ui

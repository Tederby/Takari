#include "ui/dialogs/ScriptPropertiesDialog.hpp"

#include "core/ResampleEngine.hpp"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

#include <cstdlib>

namespace aegicut::ui {

ScriptPropertiesDialog::ScriptPropertiesDialog(
    core::AssDocument document,
    int videoWidth,
    int videoHeight,
    QWidget* parent
)
    : QDialog(parent),
      m_doc(std::move(document)),
      m_videoW(videoWidth > 0 ? videoWidth : 1920),
      m_videoH(videoHeight > 0 ? videoHeight : 1080) {
    setWindowTitle(QStringLiteral("Script Properties & Resample Resolution"));
    resize(440, 290);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* form = new QFormLayout();
    form->setSpacing(7);

    m_titleEdit = new QLineEdit(QString::fromStdString(m_doc.scriptInfo("Title").value_or("Untitled")), this);
    form->addRow(QStringLiteral("Title"), m_titleEdit);

    int curW = 1920;
    int curH = 1080;
    bool hasX = false;
    bool hasY = false;
    if (const auto rx = m_doc.scriptInfo("PlayResX")) {
        const int v = std::atoi(rx->c_str());
        if (v > 0) { curW = v; hasX = true; }
    }
    if (const auto ry = m_doc.scriptInfo("PlayResY")) {
        const int v = std::atoi(ry->c_str());
        if (v > 0) { curH = v; hasY = true; }
    }
    m_origW = curW;
    m_origH = curH;
    m_hadExplicitPlayRes = hasX && hasY;

    auto* resRow = new QHBoxLayout();
    resRow->setSpacing(5);
    m_resXSpin = new ScrubSpinBox(this);
    m_resXSpin->setRange(160, 7680);
    m_resXSpin->setValue(curW);
    m_resYSpin = new ScrubSpinBox(this);
    m_resYSpin->setRange(120, 4320);
    m_resYSpin->setValue(curH);

    auto* matchVideoBtn = new QPushButton(QStringLiteral("From Video (%1x%2)").arg(m_videoW).arg(m_videoH), this);
    matchVideoBtn->setProperty("compact", true);
    connect(matchVideoBtn, &QPushButton::clicked, this, [this]() {
        m_resXSpin->setValue(m_videoW);
        m_resYSpin->setValue(m_videoH);
        m_resampleCheck->setChecked(true);
    });

    resRow->addWidget(m_resXSpin, 1);
    resRow->addWidget(m_resYSpin, 1);
    resRow->addWidget(matchVideoBtn);
    form->addRow(QStringLiteral("PlayRes"), resRow);

    m_resampleCheck = new QCheckBox(QStringLiteral("Resample styles, margins, fonts & \\pos/\\move coordinates"), this);
    m_resampleCheck->setChecked(true);
    form->addRow(QString(), m_resampleCheck);

    m_wrapCombo = new QComboBox(this);
    m_wrapCombo->addItem(QStringLiteral("0: Smart wrapping (top line wider)"), 0);
    m_wrapCombo->addItem(QStringLiteral("1: End-of-line word wrapping"), 1);
    m_wrapCombo->addItem(QStringLiteral("2: No word wrapping (\\N only)"), 2);
    m_wrapCombo->addItem(QStringLiteral("3: Smart wrapping (bottom line wider)"), 3);
    const int curWrap = std::atoi(m_doc.scriptInfo("WrapStyle").value_or("0").c_str());
    if (curWrap >= 0 && curWrap <= 3) m_wrapCombo->setCurrentIndex(curWrap);
    form->addRow(QStringLiteral("WrapStyle"), m_wrapCombo);

    m_scaledBorderCheck = new QCheckBox(QStringLiteral("ScaledBorderAndShadow: yes"), this);
    const std::string sbs = m_doc.scriptInfo("ScaledBorderAndShadow").value_or("yes");
    m_scaledBorderCheck->setChecked(sbs != "no" && sbs != "0");
    form->addRow(QStringLiteral("Borders"), m_scaledBorderCheck);

    m_ycbcrCombo = new QComboBox(this);
    m_ycbcrCombo->addItems({
        QStringLiteral("TV.709"),
        QStringLiteral("TV.601"),
        QStringLiteral("PC.709"),
        QStringLiteral("PC.601"),
        QStringLiteral("None")
    });
    const QString curMat = QString::fromStdString(m_doc.scriptInfo("YCbCr Matrix").value_or("TV.709"));
    const int mIdx = m_ycbcrCombo->findText(curMat, Qt::MatchFixedString);
    if (mIdx >= 0) m_ycbcrCombo->setCurrentIndex(mIdx);
    form->addRow(QStringLiteral("YCbCr Matrix"), m_ycbcrCombo);

    root->addLayout(form);
    root->addStretch();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &ScriptPropertiesDialog::applyPropertiesAndAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

void ScriptPropertiesDialog::applyPropertiesAndAccept() {
    m_doc.setScriptInfo("Title", m_titleEdit->text().trimmed().toStdString());
    m_doc.setScriptInfo("WrapStyle", std::to_string(m_wrapCombo->currentData().toInt()));
    m_doc.setScriptInfo("ScaledBorderAndShadow", m_scaledBorderCheck->isChecked() ? "yes" : "no");
    m_doc.setScriptInfo("YCbCr Matrix", m_ycbcrCombo->currentText().toStdString());

    const int targetW = m_resXSpin->value();
    const int targetH = m_resYSpin->value();
    const bool resChanged = (targetW != m_origW || targetH != m_origH);
    if (m_resampleCheck->isChecked() && m_hadExplicitPlayRes && resChanged) {
        core::ResampleOptions opt;
        opt.targetWidth = targetW;
        opt.targetHeight = targetH;
        opt.setScaledBorderAndShadow = m_scaledBorderCheck->isChecked();
        (void)core::resampleDocumentResolution(m_doc, opt);
    } else {
        m_doc.setScriptInfo("PlayResX", std::to_string(targetW));
        m_doc.setScriptInfo("PlayResY", std::to_string(targetH));
    }

    m_changed = true;
    accept();
}

} // namespace aegicut::ui

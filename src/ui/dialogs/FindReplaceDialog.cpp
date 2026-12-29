#include "ui/dialogs/FindReplaceDialog.hpp"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

namespace aegicut::ui {

FindReplaceDialog::FindReplaceDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Find & Replace"));
    resize(420, 210);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* form = new QFormLayout();
    form->setSpacing(6);

    m_findEdit = new QLineEdit(this);
    m_findEdit->setPlaceholderText(QStringLiteral("Text or regex pattern to find..."));
    m_replaceEdit = new QLineEdit(this);
    m_replaceEdit->setPlaceholderText(QStringLiteral("Replacement text..."));

    m_fieldCombo = new QComboBox(this);
    m_fieldCombo->addItem(QStringLiteral("Subtitle Text"), static_cast<int>(FindField::Text));
    m_fieldCombo->addItem(QStringLiteral("Actor"), static_cast<int>(FindField::Actor));
    m_fieldCombo->addItem(QStringLiteral("Style"), static_cast<int>(FindField::Style));
    m_fieldCombo->addItem(QStringLiteral("Effect"), static_cast<int>(FindField::Effect));

    form->addRow(QStringLiteral("Find"), m_findEdit);
    form->addRow(QStringLiteral("Replace"), m_replaceEdit);
    form->addRow(QStringLiteral("In Field"), m_fieldCombo);
    root->addLayout(form);

    auto* optRow = new QHBoxLayout();
    m_caseCheck = new QCheckBox(QStringLiteral("Match Case"), this);
    m_regexCheck = new QCheckBox(QStringLiteral("Regex"), this);
    m_selectedOnlyCheck = new QCheckBox(QStringLiteral("Selected Lines Only"), this);
    optRow->addWidget(m_caseCheck);
    optRow->addWidget(m_regexCheck);
    optRow->addWidget(m_selectedOnlyCheck);
    optRow->addStretch();
    root->addLayout(optRow);

    m_statusLabel = new QLabel(QString(), this);
    m_statusLabel->setObjectName(QStringLiteral("subtleLabel"));
    root->addWidget(m_statusLabel);

    auto* btnRow = new QHBoxLayout();
    auto* findNextBtn = new QPushButton(QStringLiteral("Find Next"), this);
    auto* replaceBtn = new QPushButton(QStringLiteral("Replace"), this);
    auto* replaceAllBtn = new QPushButton(QStringLiteral("Replace All"), this);
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), this);
    btnRow->addWidget(findNextBtn);
    btnRow->addWidget(replaceBtn);
    btnRow->addWidget(replaceAllBtn);
    btnRow->addStretch();
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(findNextBtn, &QPushButton::clicked, this, [this]() { emit findNextRequested(currentRequest()); });
    connect(m_findEdit, &QLineEdit::returnPressed, this, [this]() { emit findNextRequested(currentRequest()); });
    connect(replaceBtn, &QPushButton::clicked, this, [this]() { emit replaceCurrentRequested(currentRequest()); });
    connect(replaceAllBtn, &QPushButton::clicked, this, [this]() { emit replaceAllRequested(currentRequest()); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
}

void FindReplaceDialog::setStatusMessage(const QString& msg) {
    if (m_statusLabel) {
        m_statusLabel->setText(msg);
    }
}

FindReplaceRequest FindReplaceDialog::currentRequest() const {
    FindReplaceRequest req;
    req.findText = m_findEdit->text();
    req.replaceText = m_replaceEdit->text();
    req.field = static_cast<FindField>(m_fieldCombo->currentData().toInt());
    req.matchCase = m_caseCheck->isChecked();
    req.useRegex = m_regexCheck->isChecked();
    req.selectedOnly = m_selectedOnlyCheck->isChecked();
    return req;
}

} // namespace aegicut::ui

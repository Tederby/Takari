#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>

namespace aegicut::ui {

enum class FindField {
    Text = 0,
    Actor,
    Style,
    Effect
};

struct FindReplaceRequest {
    QString findText;
    QString replaceText;
    FindField field{FindField::Text};
    bool matchCase{false};
    bool useRegex{false};
    bool selectedOnly{false};
};

class FindReplaceDialog : public QDialog {
    Q_OBJECT

public:
    explicit FindReplaceDialog(QWidget* parent = nullptr);

    void setStatusMessage(const QString& msg);
    [[nodiscard]] FindReplaceRequest currentRequest() const;

signals:
    void findNextRequested(const aegicut::ui::FindReplaceRequest& req);
    void replaceCurrentRequested(const aegicut::ui::FindReplaceRequest& req);
    void replaceAllRequested(const aegicut::ui::FindReplaceRequest& req);

private:
    QLineEdit* m_findEdit{nullptr};
    QLineEdit* m_replaceEdit{nullptr};
    QComboBox* m_fieldCombo{nullptr};
    QCheckBox* m_caseCheck{nullptr};
    QCheckBox* m_regexCheck{nullptr};
    QCheckBox* m_selectedOnlyCheck{nullptr};
    QLabel* m_statusLabel{nullptr};
};

} // namespace aegicut::ui

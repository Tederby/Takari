#pragma once

#include "core/QcAnalyzer.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QUndoStack>
#include <QWidget>

#include <cstddef>
#include <cstdint>

namespace aegicut::ui {

// Left Dock of the "Review & Export" workspace:
// Live automated QC issue auditor + 1-click finishing tools (Auto-Fix, Timing Polish, Shift Times).
class QcAuditorPanel : public QWidget {
    Q_OBJECT

public:
    explicit QcAuditorPanel(SubtitleTableModel* model, QWidget* parent = nullptr);

    void setUndoStack(QUndoStack* undoStack) noexcept { m_undoStack = undoStack; }
    void refreshAudit();
    void setQcProfile(core::QcProfile profile);
    [[nodiscard]] core::QcProfile activeProfile() const noexcept;
    [[nodiscard]] const core::QcReport& lastReport() const noexcept { return m_report; }
    [[nodiscard]] QListWidget* issueList() const noexcept { return m_issueList; }
    [[nodiscard]] QLabel* summaryLabel() const noexcept { return m_summaryLabel; }
    [[nodiscard]] QPushButton* fixSelectedButton() const noexcept { return m_fixSelectedBtn; }
    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(260, 180); }

    [[nodiscard]] static bool isAutoFixableCategory(core::QcCategory cat) noexcept;
    bool fixIssueAt(size_t reportIndex);
    bool fixSelectedIssue();

signals:
    void issueSelected(int row, int64_t timestampMs);
    void issueFixed(int row);
    void qcProfileChanged(aegicut::core::QcProfile profile);
    void safeCleanupRequested();
    void timingPostProcessRequested();
    void shiftTimesRequested();

protected:
    void showEvent(QShowEvent* event) override;

private:
    void scheduleAuditRefresh();
    void rebuildListView();
    void updateFixSelectedState();

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    core::QcReport m_report;
    QLabel* m_summaryLabel{nullptr};
    QComboBox* m_profileCombo{nullptr};
    QComboBox* m_severityFilter{nullptr};
    QListWidget* m_issueList{nullptr};
    QPushButton* m_fixSelectedBtn{nullptr};
    QTimer* m_debounceTimer{nullptr};
    bool m_dirtyWhileHidden{false};
};

} // namespace aegicut::ui

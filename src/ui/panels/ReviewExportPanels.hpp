#pragma once

#include "core/QcAnalyzer.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QWidget>

#include <cstdint>

namespace aegicut::ui {

// Left Dock of the "Review & Export" workspace:
// Live automated QC issue auditor + 1-click finishing tools (Auto-Fix, Timing Polish, Shift Times).
class QcAuditorPanel : public QWidget {
    Q_OBJECT

public:
    explicit QcAuditorPanel(SubtitleTableModel* model, QWidget* parent = nullptr);

    void refreshAudit();
    [[nodiscard]] const core::QcReport& lastReport() const noexcept { return m_report; }
    [[nodiscard]] QListWidget* issueList() const noexcept { return m_issueList; }

signals:
    void issueSelected(int row, int64_t timestampMs);
    void safeCleanupRequested();
    void timingPostProcessRequested();
    void shiftTimesRequested();

private:
    void rebuildListView();

    SubtitleTableModel* m_model{nullptr};
    core::QcReport m_report;
    QLabel* m_summaryLabel{nullptr};
    QComboBox* m_severityFilter{nullptr};
    QListWidget* m_issueList{nullptr};
};

// Right Dock of the "Review & Export" workspace:
// Script health summary, PlayRes check, and 1-click multi-format Export & Import hub.
class ExportHubPanel : public QWidget {
    Q_OBJECT

public:
    explicit ExportHubPanel(SubtitleTableModel* model, QWidget* parent = nullptr);

    void refreshSummary();

signals:
    void saveAssRequested();
    void exportSrtRequested();
    void exportVttRequested();
    void exportYttRequested();
    void exportTxtRequested();
    void videoExportRequested();
    void importSrtRequested();
    void importTxtRequested();
    void extractMkvSubRequested();
    void scriptPropertiesRequested();
    void styleManagerRequested();

private:
    SubtitleTableModel* m_model{nullptr};
    QLabel* m_statsLabel{nullptr};
    QLabel* m_readinessLabel{nullptr};
};

} // namespace aegicut::ui

#pragma once

#include "ui/models/SubtitleTableModel.hpp"

#include <QLabel>
#include <QPushButton>
#include <QWidget>

namespace aegicut::ui {

// Right Dock of the "Review & Export" workspace:
// Script health summary, PlayRes check, and 1-click multi-format Export & Import hub.
class ExportHubPanel : public QWidget {
    Q_OBJECT

public:
    explicit ExportHubPanel(SubtitleTableModel* model, QWidget* parent = nullptr);

    void refreshSummary();
    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(220, 160); }

signals:
    void saveAssRequested();
    void exportSrtRequested();
    void exportVttRequested();
    void exportYttRequested();
    void exportTtmlRequested();
    void exportLrcRequested();
    void exportSbvRequested();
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

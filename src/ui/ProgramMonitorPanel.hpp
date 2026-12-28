#pragma once

#include <QLabel>
#include <QPushButton>
#include <QWidget>

namespace aegicut::ui {

class ProgramMonitorPanel : public QWidget {
    Q_OBJECT

public:
    explicit ProgramMonitorPanel(QWidget* parent = nullptr);

    void setPreviewSubtitleText(const QString& text);
    void setTimecode(const QString& timecode);
    void setResolution(int width, int height);

private:
    QLabel* m_resolutionBadge{nullptr};
    QLabel* m_viewportLabel{nullptr};
    QLabel* m_subtitleOverlayLabel{nullptr};
    QLabel* m_timecodeLabel{nullptr};
    QPushButton* m_playButton{nullptr};
};

} // namespace aegicut::ui

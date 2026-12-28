#pragma once

#include "ui/SubtitleTableModel.hpp"

#include <QWidget>

namespace aegicut::ui {

class TimelineCanvasWidget : public QWidget {
    Q_OBJECT

public:
    explicit TimelineCanvasWidget(SubtitleTableModel* model, QWidget* parent = nullptr);

    void setSelectedRow(int row);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    SubtitleTableModel* m_model{nullptr};
    int m_selectedRow{-1};
};

class TimelinePanel : public QWidget {
    Q_OBJECT

public:
    explicit TimelinePanel(SubtitleTableModel* model, QWidget* parent = nullptr);

    void setSelectedRow(int row);

private:
    TimelineCanvasWidget* m_canvas{nullptr};
};

} // namespace aegicut::ui

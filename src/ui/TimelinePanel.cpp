#include "ui/TimelinePanel.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace aegicut::ui {

TimelineCanvasWidget::TimelineCanvasWidget(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    setMinimumHeight(110);
    if (m_model) {
        connect(m_model, &QAbstractItemModel::modelReset, this, qOverload<>(&QWidget::update));
        connect(m_model, &QAbstractItemModel::dataChanged, this, qOverload<>(&QWidget::update));
        connect(m_model, &QAbstractItemModel::rowsInserted, this, qOverload<>(&QWidget::update));
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, qOverload<>(&QWidget::update));
    }
}

void TimelineCanvasWidget::setSelectedRow(int row) {
    m_selectedRow = row;
    update();
}

void TimelineCanvasWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int w = width();
    const int h = height();
    const int headerWidth = 110;
    const int rulerHeight = 24;

    // Background
    p.fillRect(rect(), QColor(24, 24, 24));

    // Track header column
    p.fillRect(0, 0, headerWidth, h, QColor(33, 33, 33));
    p.setPen(QColor(18, 18, 18));
    p.drawLine(headerWidth, 0, headerWidth, h);

    // Ruler
    p.fillRect(headerWidth + 1, 0, w - headerWidth - 1, rulerHeight, QColor(30, 30, 30));
    p.setPen(QColor(60, 60, 60));
    p.drawLine(0, rulerHeight, w, rulerHeight);

    // Track lanes
    const int laneHeight = 28;
    const QString lanes[3] = {QStringLiteral("S1  Subtitle"), QStringLiteral("V1  Video"), QStringLiteral("A1  Audio DSP")};
    for (int i = 0; i < 3; ++i) {
        const int y = rulerHeight + i * laneHeight;
        p.fillRect(headerWidth + 1, y, w - headerWidth - 1, laneHeight, (i % 2 == 0) ? QColor(28, 28, 28) : QColor(24, 24, 24));
        p.setPen(QColor(45, 45, 45));
        p.drawLine(0, y + laneHeight, w, y + laneHeight);
        p.setPen(QColor(190, 190, 190));
        p.drawText(QRect(8, y, headerWidth - 12, laneHeight), Qt::AlignVCenter | Qt::AlignLeft, lanes[i]);
    }

    // Time ticks (40 px per second)
    const double pxPerSec = 40.0;
    p.setPen(QColor(120, 120, 120));
    for (int sec = 0; headerWidth + static_cast<int>(sec * pxPerSec) < w; ++sec) {
        const int x = headerWidth + static_cast<int>(sec * pxPerSec);
        p.drawLine(x, rulerHeight - 8, x, rulerHeight);
        if (sec % 2 == 0) {
            p.drawText(x + 3, rulerHeight - 10, QStringLiteral("%1s").arg(sec));
        }
    }

    // Subtitle clips on S1 lane
    if (m_model) {
        const int count = std::min(m_model->rowCount(), 200);
        for (int i = 0; i < count; ++i) {
            const auto* ev = m_model->eventAt(i);
            if (!ev) {
                continue;
            }
            const int x1 = headerWidth + static_cast<int>(ev->start.seconds() * pxPerSec);
            const int x2 = headerWidth + static_cast<int>(ev->end.seconds() * pxPerSec);
            const int clipW = std::max(6, x2 - x1);
            if (x1 > w) {
                continue;
            }
            const QRect clipRect(x1, rulerHeight + 3, clipW, laneHeight - 6);
            const bool selected = (i == m_selectedRow);
            const QColor fillColor = selected ? QColor(45, 140, 235)
                                              : (ev->type == core::AssEventType::Comment ? QColor(70, 75, 90) : QColor(58, 108, 158));
            p.fillRect(clipRect, fillColor);
            p.setPen(selected ? QColor(255, 255, 255) : QColor(30, 50, 75));
            p.drawRect(clipRect);
            if (clipW > 24) {
                p.setPen(QColor(240, 240, 240));
                p.drawText(clipRect.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                           QString::fromStdString(ev->visibleText()));
            }
        }
    }

    // Playhead indicator
    const int playheadX = headerWidth + 20;
    p.setPen(QColor(45, 140, 235));
    p.drawLine(playheadX, 0, playheadX, h);
}

TimelinePanel::TimelinePanel(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 6);
    layout->setSpacing(4);

    auto* toolbar = new QHBoxLayout();
    auto* selBtn = new QPushButton(QStringLiteral("Select [V]"), this);
    selBtn->setCheckable(true);
    selBtn->setChecked(true);
    auto* razorBtn = new QPushButton(QStringLiteral("Razor [C]"), this);
    razorBtn->setCheckable(true);
    auto* snapBtn = new QPushButton(QStringLiteral("Snap [S]"), this);
    snapBtn->setCheckable(true);
    snapBtn->setChecked(true);
    auto* hintLabel = new QLabel(QStringLiteral("Multi-Track Timeline & Audio Waveform DSP (Phase 2)"), this);
    hintLabel->setStyleSheet(QStringLiteral("color: #888888; font-size: 11px;"));

    toolbar->addWidget(selBtn);
    toolbar->addWidget(razorBtn);
    toolbar->addWidget(snapBtn);
    toolbar->addStretch();
    toolbar->addWidget(hintLabel);

    m_canvas = new TimelineCanvasWidget(model, this);

    layout->addLayout(toolbar);
    layout->addWidget(m_canvas, 1);
}

void TimelinePanel::setSelectedRow(int row) {
    if (m_canvas) {
        m_canvas->setSelectedRow(row);
    }
}

} // namespace aegicut::ui

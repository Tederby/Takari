#include "ui/panels/ToolsPanel.hpp"

#include <QIcon>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QString>

namespace aegicut::ui {

namespace {

constexpr int kToolButtonSize = 28;

QFrame* makeDivider(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    line->setStyleSheet(QStringLiteral("background-color: #2a2d36; border: none;"));
    line->setFixedHeight(1);
    return line;
}

} // namespace

ToolsPanel::ToolsPanel(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("ToolsPanel"));
    m_grid = new QGridLayout(this);
    m_grid->setContentsMargins(4, 4, 4, 4);
    m_grid->setSpacing(3);

    m_buttonGroup = new QButtonGroup(this);
    m_buttonGroup->setExclusive(true);

    const auto metas = allAppToolMeta();
    for (size_t i = 0; i < metas.size(); ++i) {
        const auto& meta = metas[i];
        auto* btn = new QPushButton(this);
        btn->setCheckable(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setProperty("toolPalette", true);
        btn->setFixedSize(kToolButtonSize, kToolButtonSize);
        btn->setIcon(QIcon(QString::fromLatin1(meta.iconResource)));
        btn->setIconSize(QSize(15, 15));
        btn->setToolTip(QStringLiteral("<b>%1</b> (%2)<br>%3")
                            .arg(QString::fromLatin1(meta.label),
                                 QString::fromLatin1(meta.defaultShortcut),
                                 QString::fromLatin1(meta.tooltip)));
        m_buttons[i] = btn;
        m_buttonGroup->addButton(btn, static_cast<int>(meta.tool));
    }

    for (size_t i = 0; i < m_dividers.size(); ++i) {
        m_dividers[i] = makeDivider(this);
    }

    if (m_buttons[0]) {
        m_buttons[0]->setChecked(true);
    }

    connect(m_buttonGroup, &QButtonGroup::idClicked, this, [this](int id) {
        const auto tool = static_cast<AppTool>(id);
        m_activeTool = tool;
        emit toolSelected(tool);
    });

    rebuildGrid(LayoutMode::Vertical1Col);
}

void ToolsPanel::setActiveTool(AppTool tool) {
    m_activeTool = tool;
    const size_t idx = static_cast<size_t>(tool);
    if (idx < m_buttons.size() && m_buttons[idx]) {
        const QSignalBlocker blocker(m_buttonGroup);
        m_buttons[idx]->setChecked(true);
    }
}

QPushButton* ToolsPanel::toolButton(AppTool tool) const noexcept {
    const size_t idx = static_cast<size_t>(tool);
    return (idx < m_buttons.size()) ? m_buttons[idx] : nullptr;
}

QSize ToolsPanel::minimumSizeHint() const {
    return QSize(38, 120);
}

QSize ToolsPanel::sizeHint() const {
    return QSize(42, 460);
}

void ToolsPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const int w = event ? event->size().width() : width();
    const int h = event ? event->size().height() : height();

    LayoutMode desired = LayoutMode::Vertical1Col;
    if (w > h && w >= 220) {
        desired = LayoutMode::Horizontal1Row;
    } else if (w >= 68) {
        desired = LayoutMode::Vertical2Col;
    }
    if (desired != m_layoutMode) {
        rebuildGrid(desired);
    }
}

void ToolsPanel::rebuildGrid(LayoutMode mode) {
    m_layoutMode = mode;

    // Detach existing layout items without deleting widgets
    while (QLayoutItem* item = m_grid->takeAt(0)) {
        delete item;
    }

    const auto metas = allAppToolMeta();

    if (mode == LayoutMode::Horizontal1Row) {
        int col = 0;
        size_t divIdx = 0;
        AppToolGroup lastGroup = metas[0].group;
        for (size_t i = 0; i < metas.size(); ++i) {
            if (metas[i].group != lastGroup && divIdx < m_dividers.size()) {
                QFrame* div = m_dividers[divIdx++];
                div->setFrameShape(QFrame::VLine);
                div->setFixedSize(1, kToolButtonSize - 6);
                m_grid->addWidget(div, 0, col++, Qt::AlignCenter);
                lastGroup = metas[i].group;
            }
            m_grid->addWidget(m_buttons[i], 0, col++, Qt::AlignCenter);
        }
        m_grid->setColumnStretch(col, 1);
        m_grid->setRowStretch(1, 1);
        return;
    }

    const int cols = (mode == LayoutMode::Vertical2Col) ? 2 : 1;
    int row = 0;
    int col = 0;
    size_t divIdx = 0;
    AppToolGroup lastGroup = metas[0].group;

    for (size_t i = 0; i < metas.size(); ++i) {
        if (metas[i].group != lastGroup && divIdx < m_dividers.size()) {
            if (col != 0) {
                ++row;
                col = 0;
            }
            QFrame* div = m_dividers[divIdx++];
            div->setFrameShape(QFrame::HLine);
            div->setMinimumSize(18, 1);
            div->setMaximumSize(16777215, 1);
            m_grid->addWidget(div, row++, 0, 1, cols, Qt::AlignVCenter);
            lastGroup = metas[i].group;
        }
        m_grid->addWidget(m_buttons[i], row, col, Qt::AlignCenter);
        ++col;
        if (col >= cols) {
            col = 0;
            ++row;
        }
    }
    if (col != 0) {
        ++row;
    }
    m_grid->setRowStretch(row, 1);
    m_grid->setColumnStretch(cols, 1);
}

} // namespace aegicut::ui

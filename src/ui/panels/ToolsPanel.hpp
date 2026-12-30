#pragma once

#include "ui/app/AppTool.hpp"

#include <QButtonGroup>
#include <QFrame>
#include <QGridLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QWidget>

#include <array>

namespace aegicut::ui {

class KeymapRegistry;

// Standalone Premiere Pro-style dockable Tools Palette.
// Displays all 14 unified AppTool buttons grouped into Selection, Timeline Edit,
// Visual Typesetting, and Navigation, automatically adapting between vertical
// (1-col / 2-col) and horizontal layouts on resizeEvent inside a frameless QScrollArea.
class ToolsPanel : public QWidget {
    Q_OBJECT

public:
    explicit ToolsPanel(QWidget* parent = nullptr);

    void setActiveTool(AppTool tool);
    void updateToolTooltips(const KeymapRegistry& keymap);
    [[nodiscard]] AppTool activeTool() const noexcept { return m_activeTool; }
    [[nodiscard]] QPushButton* toolButton(AppTool tool) const noexcept;
    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] QSize sizeHint() const override;

signals:
    void toolSelected(aegicut::ui::AppTool tool);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    enum class LayoutMode {
        Vertical1Col,
        Vertical2Col,
        Horizontal1Row
    };

    void rebuildGrid(LayoutMode mode);

    QScrollArea* m_scrollArea{nullptr};
    QWidget* m_content{nullptr};
    QGridLayout* m_grid{nullptr};
    QButtonGroup* m_buttonGroup{nullptr};
    std::array<QPushButton*, 14> m_buttons{};
    std::array<QFrame*, 3> m_dividers{};
    AppTool m_activeTool{AppTool::Select};
    LayoutMode m_layoutMode{LayoutMode::Vertical1Col};
};

} // namespace aegicut::ui

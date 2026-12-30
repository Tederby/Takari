#pragma once

#include <QDoubleSpinBox>
#include <QPoint>
#include <QSpinBox>
#include <QString>
#include <QWidget>

#include <array>
#include <optional>

class QVBoxLayout;

namespace aegicut::ui {

enum class WorkspacePreset {
    Subtitling = 0, // Default: Film / Anime / YouTube dialogue timing & editing
    AudioSync,      // Precision Audio-First Timing (Dialogue Sync, Word Captions, Syllable Karaoke + Lua Quick-FX)
    Typesetting,    // Visual styling, large Program Monitor + Properties
    Lua,            // Full Automation 4 LuaJIT Code IDE + Visual Pipeline Builder + Live Preview
    Review          // Translation & full-width Grid review
};

[[nodiscard]] QString workspacePresetName(WorkspacePreset preset);
[[nodiscard]] QString workspacePresetKey(WorkspacePreset preset);
[[nodiscard]] WorkspacePreset workspacePresetFromKey(const QString& key);

// Premiere Pro / DaVinci Resolve-style flat top-bar Workspace Switcher.
// Painted directly via QPainter: flat neutral tabs + 2px bottom Amber indicator, zero reflow.
class WorkspaceSwitcherBar : public QWidget {
    Q_OBJECT

public:
    explicit WorkspaceSwitcherBar(QWidget* parent = nullptr);

    void setActiveWorkspace(WorkspacePreset preset);
    [[nodiscard]] WorkspacePreset activeWorkspace() const noexcept { return m_active; }
    [[nodiscard]] QSize sizeHint() const override;

signals:
    void workspaceSelected(aegicut::ui::WorkspacePreset preset);
    void workspaceResetRequested(aegicut::ui::WorkspacePreset preset);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct TabRect {
        WorkspacePreset preset{WorkspacePreset::Subtitling};
        QString label;
        QRect rect;
    };

    void recomputeRects() const;

    WorkspacePreset m_active{WorkspacePreset::Subtitling};
    int m_hoverIdx{-1};
    mutable std::array<TabRect, 5> m_tabs;
};

// Installs a lightweight event filter that passes QWheelEvent through to parent QScrollArea
// whenever `widget` does not explicitly have keyboard focus (fixes broken scroll inside inspectors).
void installWheelScrollGuard(QWidget* widget);

// Premiere Pro / After Effects-style horizontal drag-to-scrub double spinbox.
// Drag horizontally to adjust smoothly (Shift = 0.1x precision, Ctrl = 5x coarse); click (<3px) to type.
class ScrubDoubleSpinBox : public QDoubleSpinBox {
    Q_OBJECT

public:
    explicit ScrubDoubleSpinBox(QWidget* parent = nullptr);

    void setScrubSensitivity(double unitsPerPixel) noexcept { m_sensitivity = unitsPerPixel; }
    void setMixedScrubBaseValue(std::optional<double> baseValue) noexcept { m_mixedScrubBase = baseValue; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void enterTextEditMode();
    void commitTextEditMode();
    void cancelTextEditMode();

    double m_sensitivity{0.25};
    bool m_textEditMode{false};
    bool m_pressed{false};
    bool m_scrubbing{false};
    QPoint m_pressGlobalPos;
    int m_lastGlobalX{0};
    double m_accumValue{0.0};
    double m_preEditValue{0.0};
    QString m_preEditSpecialText;
    std::optional<double> m_mixedScrubBase;
};

// Integer counterpart of ScrubDoubleSpinBox for Opacity %, Fade ms, etc.
class ScrubSpinBox : public QSpinBox {
    Q_OBJECT

public:
    explicit ScrubSpinBox(QWidget* parent = nullptr);

    void setScrubSensitivity(double unitsPerPixel) noexcept { m_sensitivity = unitsPerPixel; }
    void setMixedScrubBaseValue(std::optional<int> baseValue) noexcept { m_mixedScrubBase = baseValue; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void enterTextEditMode();
    void commitTextEditMode();
    void cancelTextEditMode();

    double m_sensitivity{1.0};
    bool m_textEditMode{false};
    bool m_pressed{false};
    bool m_scrubbing{false};
    QPoint m_pressGlobalPos;
    int m_lastGlobalX{0};
    double m_accumValue{0.0};
    int m_preEditValue{0};
    QString m_preEditSpecialText;
    std::optional<int> m_mixedScrubBase;
};

// Flat NLE disclosure section (After Effects / Premiere / Blender style — no bloated cards).
// Shows a crisp triangle chevron, uppercase title, and an optional active-override dot when collapsed.
class CollapsibleSection : public QWidget {
    Q_OBJECT

public:
    explicit CollapsibleSection(const QString& title, bool expanded = true, QWidget* parent = nullptr);

    void setContentWidget(QWidget* content);
    void setExpanded(bool expanded);
    [[nodiscard]] bool isExpanded() const noexcept { return m_expanded; }
    void setActiveIndicator(bool active);
    [[nodiscard]] bool hasActiveIndicator() const noexcept { return m_activeIndicator; }

signals:
    void toggled(bool expanded);

private:
    class HeaderWidget;

    HeaderWidget* m_header{nullptr};
    QWidget* m_content{nullptr};
    QVBoxLayout* m_rootLayout{nullptr};
    bool m_expanded{true};
    bool m_activeIndicator{false};
};

} // namespace aegicut::ui

#pragma once

#include "core/OverrideTag.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QUndoStack>
#include <QWidget>

#include <functional>

namespace aegicut::ui {

enum class VisualToolMode {
    Off = 0,
    PositionMove, // \pos & \move path handles
    Scale,        // \fscx & \fscy handles
    RotateOrigin, // \frz ring & \org pivot handle
    RectClip,     // \clip / \iclip 4-corner mask
    Eyedropper    // Sample video frame RGB pixel into \1c / \3c / \4c
};

// Transparent interactive Visual Typesetting overlay rendered directly over ProgramMonitor's video viewport.
// Maps PlayResX x PlayResY ASS coordinates accurately onto letterboxed/zoomed video frames.
class VideoOverlayWidget : public QWidget {
    Q_OBJECT

public:
    explicit VideoOverlayWidget(QWidget* parent = nullptr);

    void bindDocument(SubtitleTableModel* model, QUndoStack* undoStack);
    void setActiveRow(int row);
    [[nodiscard]] int activeRow() const noexcept { return m_activeRow; }

    void setToolMode(VisualToolMode mode);
    [[nodiscard]] VisualToolMode toolMode() const noexcept { return m_mode; }

    void setSafeMarginsVisible(bool visible);
    [[nodiscard]] bool isSafeMarginsVisible() const noexcept { return m_showSafeMargins; }

    void setEyedropperChannel(int channel); // 1=Fill, 3=Outline, 4=Shadow
    [[nodiscard]] int eyedropperChannel() const noexcept { return m_eyedropperChannel; }

    void setVideoResolution(int width, int height);
    void setScriptResolution(int playResX, int playResY);
    void setZoomFactor(double linearZoom);

    // Optional framebuffer sampler callback (connected to MpvVideoWidget::grabFramebuffer)
    void setPixelSampler(std::function<QColor(const QPoint&)> sampler);

    // Coordinate mapping between widget space and PlayRes script space
    [[nodiscard]] QRectF videoRect() const noexcept;
    [[nodiscard]] QPointF scriptToWidget(double sx, double sy) const noexcept;
    [[nodiscard]] QPointF widgetToScript(const QPointF& wp) const noexcept;

    // 1-click actions from Program Monitor visual toolbar
    void togglePosMoveOnActiveLine();
    void toggleClipInverseOnActiveLine();
    void clearClipOnActiveLine();
    void nudgeActivePosition(double dxScript, double dyScript);

signals:
    void colorSampled(const QColor& color, int channel);
    void statusMessage(const QString& message);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    enum class DragHandle {
        None,
        PosMain,
        MoveStart,
        MoveEnd,
        ScaleX,
        ScaleY,
        ScaleUniform,
        RotateRing,
        OriginPivot,
        ClipTL,
        ClipTR,
        ClipBL,
        ClipBR,
        ClipNewRect
    };

    [[nodiscard]] QPointF resolveAnchorScript(const core::AssEvent& ev) const;
    [[nodiscard]] QPointF resolvePivotScript(const core::AssEvent& ev, const QPointF& anchor) const;
    void applyLiveMutation(const core::AssEvent& updated);
    void commitDragUndo(const QString& description);
    void updateMouseTransparency();

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int m_activeRow{-1};
    VisualToolMode m_mode{VisualToolMode::Off};
    bool m_showSafeMargins{false};
    int m_eyedropperChannel{1};

    int m_videoW{1920};
    int m_videoH{1080};
    int m_playResX{1920};
    int m_playResY{1080};
    double m_zoomFactor{1.0};

    std::function<QColor(const QPoint&)> m_pixelSampler;

    // Active drag state
    DragHandle m_dragHandle{DragHandle::None};
    core::AssEvent m_dragOriginal;
    bool m_dragModified{false};
    QPointF m_dragStartWidget;
    QPointF m_dragStartScript;
    QPointF m_origAnchorScript;
    double m_origScaleX{100.0};
    double m_origScaleY{100.0};
    double m_origRotZ{0.0};
    double m_dragStartAngleDeg{0.0};
    core::AssRectClip m_origClip;
    QPointF m_hoverPos;
    bool m_hoverInside{false};
    QColor m_lastSampledColor;
};

} // namespace aegicut::ui

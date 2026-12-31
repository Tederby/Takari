#pragma once

#include "core/OverrideTag.hpp"
#include "ui/models/SubtitleSelectionModel.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QUndoStack>
#include <QWidget>

#include <functional>
#include <map>
#include <vector>

namespace aegicut::ui {

enum class VisualToolMode {
    Off = 0,
    PositionMove, // \pos & \move path handles
    Scale,        // \fscx & \fscy handles
    RotateOrigin, // \frz ring & \org pivot handle
    Rotate3D,     // \frx / \fry 3D perspective rotation handles
    RectClip,     // \clip / \iclip 4-corner mask
    VectorClip,   // \clip(m ...) / \iclip(m ...) vector bezier mask
    Eyedropper    // Sample video frame RGB pixel into \1c / \3c / \4c
};

enum class VectorClipSubTool {
    Drag = 0,
    Line,
    Bicubic,
    Convert,
    Split,
    Remove,
    Freehand,
    Smooth
};

// Transparent interactive Visual Typesetting overlay rendered directly over ProgramMonitor's video viewport.
// Maps PlayResX x PlayResY ASS coordinates accurately onto letterboxed/zoomed video frames.
class VideoOverlayWidget : public QWidget {
    Q_OBJECT

public:
    struct VectorClipNode {
        char cmd{'l'}; // 'm', 'l', or 'b'
        double x{0.0};
        double y{0.0};
    };

    explicit VideoOverlayWidget(QWidget* parent = nullptr);

    void bindDocument(SubtitleTableModel* model, QUndoStack* undoStack);
    void setSelectionModel(SubtitleSelectionModel* selectionModel);
    void setActiveRow(int row);
    void setSelectedRows(const std::vector<int>& rows, int primaryRow);
    [[nodiscard]] int activeRow() const noexcept { return m_selectionModel ? m_selectionModel->activeRow() : -1; }
    [[nodiscard]] std::vector<int> selectedRows() const {
        return m_selectionModel ? m_selectionModel->selectedRowsVector() : std::vector<int>{};
    }

    void setToolMode(VisualToolMode mode);
    [[nodiscard]] VisualToolMode toolMode() const noexcept { return m_mode; }
    void setVectorClipSubTool(VectorClipSubTool subTool);
    [[nodiscard]] VectorClipSubTool vectorClipSubTool() const noexcept { return m_vectorClipSubTool; }
    void setHandPanOverride(bool active);
    [[nodiscard]] bool isHandPanOverride() const noexcept { return m_handPanOverride; }

    void setSafeMarginsVisible(bool visible);
    [[nodiscard]] bool isSafeMarginsVisible() const noexcept { return m_showSafeMargins; }

    void setEyedropperChannel(int channel); // 1=Fill, 3=Outline, 4=Shadow
    [[nodiscard]] int eyedropperChannel() const noexcept { return m_eyedropperChannel; }

    void setVideoResolution(int width, int height);
    void setScriptResolution(int playResX, int playResY);
    void setZoomFactor(double linearZoom);
    void setPanOffset(double panX, double panY);

    // Optional framebuffer sampler callback (connected to MpvVideoWidget::grabFramebuffer)
    void setPixelSampler(std::function<QColor(const QPoint&)> sampler);
    void setFrameGrabber(std::function<QImage()> grabber);
    void invalidateCachedFrame() noexcept { m_cachedEyedropperFrame = QImage(); }
    void cancelActiveDrag();

    // Coordinate mapping between widget space and PlayRes script space
    [[nodiscard]] QRectF videoRect() const noexcept;
    [[nodiscard]] QPointF scriptToWidget(double sx, double sy) const noexcept;
    [[nodiscard]] QPointF widgetToScript(const QPointF& wp) const noexcept;

    // 1-click actions from Program Monitor visual toolbar
    void togglePosMoveOnActiveLine();
    void toggleClipInverseOnActiveLine();
    void clearClipOnActiveLine();
    void nudgeActivePosition(double dxScript, double dyScript);

    // Vector \clip(m ...) / \iclip(m ...) editing & serialization API
    void setVectorClipInverse(bool inverse);
    [[nodiscard]] bool isVectorClipInverse() const noexcept { return m_vectorClipInverse; }
    [[nodiscard]] const std::vector<VectorClipNode>& vectorClipNodes() const noexcept { return m_vectorNodes; }
    void setVectorClipNodes(std::vector<VectorClipNode> nodes);
    bool loadVectorClipFromActiveLine();
    [[nodiscard]] QString serializeVectorClip() const;
    void applyVectorClipToActiveLine(const QString& description = QStringLiteral("Edit Vector Clip"));
    void clearVectorClipNodes();

signals:
    void colorSampled(const QColor& color, int channel);
    void statusMessage(const QString& message);
    void vectorClipSubToolChanged(aegicut::ui::VectorClipSubTool subTool);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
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
        Rotate3DX,
        Rotate3DY,
        Rotate3DBoth,
        ClipTL,
        ClipTR,
        ClipBL,
        ClipBR,
        ClipNewRect,
        VectorNode,
        VectorFreehand
    };

    [[nodiscard]] QPointF resolveAnchorScript(const core::AssEvent& ev) const;
    [[nodiscard]] QPointF resolvePivotScript(const core::AssEvent& ev, const QPointF& anchor) const;
    [[nodiscard]] DragHandle hitTestHandle(const QPointF& pos, const core::AssEvent& ev) const;
    [[nodiscard]] int hitTestVectorNode(const QPointF& pos) const;
    [[nodiscard]] int hitTestVectorSegment(const QPointF& pos, double maxDistPx = 10.0) const;
    [[nodiscard]] Qt::CursorShape cursorForHandle(DragHandle h) const noexcept;
    [[nodiscard]] QColor samplePixelAt(const QPoint& pos);
    void applyLiveBatchMutation(const std::map<int, core::AssEvent>& updatedRows);
    void commitDragUndo(const QString& description);
    void revertActiveDrag();
    void onSelectionChanged();
    void updateMouseTransparency();
    void writeVectorClipToEvent(core::AssEvent& ev) const;

    SubtitleTableModel* m_model{nullptr};
    SubtitleSelectionModel* m_selectionModel{nullptr};
    QUndoStack* m_undoStack{nullptr};
    VisualToolMode m_mode{VisualToolMode::Off};
    VectorClipSubTool m_vectorClipSubTool{VectorClipSubTool::Drag};
    bool m_handPanOverride{false};
    bool m_showSafeMargins{false};
    int m_eyedropperChannel{1};

    int m_videoW{1920};
    int m_videoH{1080};
    int m_playResX{1920};
    int m_playResY{1080};
    double m_zoomFactor{1.0};
    double m_panX{0.0};
    double m_panY{0.0};

    std::function<QColor(const QPoint&)> m_pixelSampler;
    std::function<QImage()> m_frameGrabber;
    QImage m_cachedEyedropperFrame;

    // Active drag state (supports multi-clip visual typesetting + Escape rollback)
    DragHandle m_dragHandle{DragHandle::None};
    DragHandle m_hoverHandle{DragHandle::None};
    core::AssEvent m_dragOriginal;
    std::map<int, core::AssEvent> m_dragOriginals;
    std::map<int, QPointF> m_dragOrigAnchors;
    bool m_dragThresholdCrossed{false};
    bool m_dragModified{false};
    QPointF m_dragStartWidget;
    QPointF m_dragStartScript;
    QPointF m_origAnchorScript;
    double m_origScaleX{100.0};
    double m_origScaleY{100.0};
    double m_origRotZ{0.0};
    double m_origRotX{0.0};
    double m_origRotY{0.0};
    double m_dragStartAngleDeg{0.0};
    core::AssRectClip m_origClip;
    std::vector<VectorClipNode> m_vectorNodes;
    std::vector<VectorClipNode> m_dragOrigVectorNodes;
    int m_dragVectorNodeIndex{-1};
    bool m_vectorClipInverse{false};
    QPointF m_hoverPos;
    bool m_hoverInside{false};
    QColor m_lastSampledColor;
};

} // namespace aegicut::ui

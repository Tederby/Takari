#pragma once

#include "core/KaraokeEngine.hpp"
#include "core/TimelineOps.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/models/SubtitleSelectionModel.hpp"
#include "ui/models/SubtitleTableModel.hpp"
#include "ui/widgets/SpectrogramCache.hpp"

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QUndoStack>
#include <QVector>
#include <QWidget>

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace aegicut::ui {

enum class TimelineTool {
    Select,
    TrackSelectForward,
    TrackSelectBackward,
    RippleEdit,
    RollingEdit,
    Razor,
    Slip,
    Slide,
    Hand,
    Zoom
};

enum class AudioDisplayMode {
    Waveform,
    Spectrogram
};

struct TimelineMarker {
    int64_t timeMs{0};
    QString label;
    QString comment;
    QColor color{88, 206, 138};
};

struct ClipMarker {
    int64_t offsetMs{0};
    QString label;
    QColor color{88, 206, 138};
};

struct FilmstripThumb {
    int64_t timeMs{0};
    QImage image;
};

// Premiere Pro-style horizontal Zoom Scroll Bar:
// - Dragging the center thumb pans horizontally without moving the playhead.
// - Dragging the left or right circular handle zooms anchored to the opposite edge.
// - Double-clicking the track resets to Zoom to Fit.
class TimelineZoomScrollBar : public QWidget {
    Q_OBJECT

public:
    explicit TimelineZoomScrollBar(QWidget* parent = nullptr);

    void setViewRange(double totalSec, double viewStartSec, double visibleSec);
    [[nodiscard]] double totalSeconds() const noexcept { return m_totalSec; }
    [[nodiscard]] double viewStartSeconds() const noexcept { return m_viewStartSec; }
    [[nodiscard]] double visibleSeconds() const noexcept { return m_visibleSec; }

signals:
    void viewRangeRequested(double viewStartSec, double visibleSec);
    void zoomToFitRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    enum class DragPart {
        None,
        ThumbPan,
        LeftHandle,
        RightHandle
    };

    struct ThumbGeom {
        int trackLeft{0};
        int trackWidth{1};
        int thumbLeft{0};
        int thumbRight{1};
        QRect leftCircle;
        QRect rightCircle;
        QRect thumbRect;
    };

    [[nodiscard]] ThumbGeom computeGeometry() const noexcept;
    [[nodiscard]] DragPart hitTest(const QPoint& pos) const noexcept;

    double m_totalSec{30.0};
    double m_viewStartSec{0.0};
    double m_visibleSec{30.0};

    DragPart m_dragPart{DragPart::None};
    DragPart m_hoverPart{DragPart::None};
    int m_dragOriginX{0};
    double m_dragOriginStartSec{0.0};
    double m_dragOriginVisibleSec{30.0};
};

class TimelineCanvasWidget : public QWidget {
    Q_OBJECT

public:
    explicit TimelineCanvasWidget(
        SubtitleTableModel* model,
        QUndoStack* undoStack,
        QWidget* parent = nullptr
    );

    void setSelectionModel(SubtitleSelectionModel* selectionModel);
    void setSelectedRow(int row);
    void setSelectedRows(const std::set<int>& rows, int primaryRow);
    [[nodiscard]] const std::set<int>& selectedRows() const noexcept;
    [[nodiscard]] int primarySelectedRow() const noexcept;

    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept { return m_playheadMs; }
    void ensureTimeVisible(int64_t ms);

    void setTool(TimelineTool tool);
    [[nodiscard]] TimelineTool tool() const noexcept { return m_tool; }

    void setSnappingEnabled(bool enabled);
    [[nodiscard]] bool isSnappingEnabled() const noexcept { return m_snapEnabled; }

    void setAudioDisplayMode(AudioDisplayMode mode);
    [[nodiscard]] AudioDisplayMode audioDisplayMode() const noexcept { return m_audioMode; }

    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setSceneSnapMode(core::SceneSnapMode mode) noexcept { m_sceneSnapMode = mode; }
    [[nodiscard]] core::SceneSnapMode sceneSnapMode() const noexcept { return m_sceneSnapMode; }

    void setFilmstripThumbnails(std::vector<FilmstripThumb> thumbs);
    void setFilmstripVisible(bool visible);
    [[nodiscard]] bool isFilmstripVisible() const noexcept { return m_filmstripVisible; }

    void setMarkers(const std::vector<TimelineMarker>& markers);
    [[nodiscard]] const std::vector<TimelineMarker>& markers() const noexcept { return m_markers; }
    void setClipMarkers(int row, std::vector<ClipMarker> markers);
    [[nodiscard]] std::vector<ClipMarker> clipMarkers(int row) const;
    void clearClipMarkers(int row);
    void setRippleMarkers(bool enabled) noexcept { m_rippleMarkers = enabled; }
    [[nodiscard]] bool rippleMarkers() const noexcept { return m_rippleMarkers; }
    [[nodiscard]] int selectedMarkerIndex() const noexcept { return m_selectedMarkerIdx; }
    void setSelectedMarkerIndex(int idx) noexcept {
        m_selectedMarkerIdx = (idx >= 0 && static_cast<size_t>(idx) < m_markers.size()) ? idx : -1;
        update();
    }
    void clearSelectedMarker() noexcept { m_selectedMarkerIdx = -1; update(); }
    void setKaraokeTapMarkers(const std::vector<int64_t>& tapTimesMs, const std::vector<std::string>& syllables);

    void setLoopRange(int64_t inMs, int64_t outMs);

    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void setPixelsPerSecond(double pxPerSec);
    [[nodiscard]] double pixelsPerSecond() const noexcept { return m_pxPerSec; }
    [[nodiscard]] double minPixelsPerSecond() const;

    void setViewStartSeconds(double sec);
    void setViewRange(double viewStartSec, double visibleSec);
    [[nodiscard]] double viewStartSeconds() const noexcept { return m_viewStartSec; }
    [[nodiscard]] double visibleTimelineSeconds() const noexcept;
    [[nodiscard]] double totalTimelineSeconds() const;

    void setLaneHeight(int px);
    [[nodiscard]] int laneHeight() const noexcept { return m_laneHeight; }
    void setAudioLaneHeight(int px);
    [[nodiscard]] int audioLaneHeight() const noexcept { return m_audioLaneHeight; }
    [[nodiscard]] bool isDragging() const noexcept { return m_dragMode != DragMode::None; }
    [[nodiscard]] bool isDraggingClipsOrMarquee() const noexcept {
        return m_dragMode == DragMode::MoveClips ||
               m_dragMode == DragMode::TrimLeft ||
               m_dragMode == DragMode::TrimRight ||
               m_dragMode == DragMode::RippleEditLeft ||
               m_dragMode == DragMode::RippleEditRight ||
               m_dragMode == DragMode::RollingEdit ||
               m_dragMode == DragMode::SlipClip ||
               m_dragMode == DragMode::SlideClip ||
               m_dragMode == DragMode::MarqueeSelect ||
               m_dragMode == DragMode::ZoomMarquee ||
               m_dragMode == DragMode::DragKaraokeDivider;
    }
    [[nodiscard]] bool isScrubbingPlayhead() const noexcept { return m_dragMode == DragMode::ScrubPlayhead; }
    void cancelActiveDrag();

    // Track header states & explicit track management (Premiere Pro style)
    int addNewSubtitleTrack();
    void deleteEmptyTracks();
    void removeExplicitLayer(int assLayer);
    void selectAllClipsOnLayer(int assLayer);
    [[nodiscard]] bool isLayerHidden(int layer) const noexcept { return m_hiddenLayers.contains(layer); }
    [[nodiscard]] bool isLayerLocked(int layer) const noexcept { return m_lockedLayers.contains(layer); }
    [[nodiscard]] bool isLayerSyncLocked(int layer) const noexcept { return m_syncLockedLayers.contains(layer); }
    [[nodiscard]] bool isLayerMuted(int layer) const noexcept { return m_mutedLayers.contains(layer); }
    [[nodiscard]] bool isLayerSoloed(int layer) const noexcept { return m_soloedLayers.contains(layer); }
    [[nodiscard]] bool isLayerTargeted(int layer) const noexcept { return !m_untargetedLayers.contains(layer); }
    void setLayerSyncLocked(int layer, bool locked);
    void setLayerMuted(int layer, bool muted);
    void setLayerSoloed(int layer, bool soloed);
    [[nodiscard]] int followTargetLayer() const noexcept { return m_followTargetLayer; }
    void setFollowTargetLayer(int assLayer);
    void setClipCollisionMode(core::ClipCollisionMode mode) noexcept { m_collisionMode = mode; }
    [[nodiscard]] core::ClipCollisionMode clipCollisionMode() const noexcept { return m_collisionMode; }
    [[nodiscard]] const std::set<int>& hiddenLayers() const noexcept { return m_hiddenLayers; }
    [[nodiscard]] const std::set<int>& lockedLayers() const noexcept { return m_lockedLayers; }
    [[nodiscard]] const core::OverlapLaneLayout& laneLayout() const noexcept { return m_laneLayout; }
    [[nodiscard]] static constexpr int headerWidth() noexcept { return kHeaderWidth; }
    [[nodiscard]] static constexpr int rulerHeight() noexcept { return kRulerHeight; }
    [[nodiscard]] QString trackHeaderTooltipAt(const QPoint& pos) const;

signals:
    void playheadScrubbed(int64_t ms);
    void playheadScrubFinished(int64_t ms);
    void rowSelected(int row);
    void clipDoubleClicked(int row);
    void selectionChanged(const QVector<int>& rows, int primaryRow);
    void razorSplitRequested(int row, int64_t ms);
    void razorSplitAllRequested(int64_t ms);
    void clipSlipped(int row, int64_t deltaMs, bool finalCommit);
    void karaokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);
    void layerVisibilityChanged();
    void trackMuteChanged(int assLayer, bool muted);
    void trackSoloChanged(int assLayer, bool soloed);
    void trackSyncLockChanged(int assLayer, bool syncLocked);
    void followTargetLayerChanged(int assLayer);
    void deleteTrackRequested(int assLayer);
    void markerAddedAt(int64_t ms);
    void markerMoved(int index, int64_t newMs);
    void markerDeleted(int index);
    void markerRenamed(int index, const QString& label);
    void splitAtSingleMarkerRequested(int64_t ms);
    void clearAllMarkersRequested();
    void viewRangeChanged();
    // Clip & empty-lane context menu signals
    void clipInsertRequested(int64_t atMs, int assLayer);
    void clipDuplicateRequested();
    void clipDeleteRequested();
    void clipRippleDeleteRequested();
    void clipToggleCommentRequested();
    void clipAssignStyleRequested(const QString& styleName);
    void clipSplitAtPlayheadRequested();
    void audioDisplayModeChanged(aegicut::ui::AudioDisplayMode mode);
    void snappingToggledRequested();

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    enum class DragMode {
        None,
        ScrubPlayhead,
        DragMarker,
        MarqueeSelect,
        ZoomMarquee,
        PanView,
        MoveClips,
        TrimLeft,
        TrimRight,
        RippleEditLeft,
        RippleEditRight,
        RollingEdit,
        SlipClip,
        SlideClip,
        DragKaraokeDivider,
        ResizeAudioLane,
        ScrollVertical
    };

    struct ClipHit {
        int row{-1};
        DragMode edgeMode{DragMode::None};
    };

    struct RollingHit {
        int leftRow{-1};
        int rightRow{-1};
        int64_t boundaryMs{0};
    };

    void rebuildLaneLayout() const;
    [[nodiscard]] int timeToX(int64_t ms) const noexcept;
    [[nodiscard]] int64_t xToTime(int x) const noexcept;
    [[nodiscard]] int filmstripHeight() const noexcept;
    [[nodiscard]] int tracksTopY() const noexcept;
    [[nodiscard]] int subtitleViewportHeight() const noexcept;
    [[nodiscard]] int maxVerticalScrollPx() const noexcept;
    [[nodiscard]] QRect verticalScrollThumbRect() const noexcept;
    [[nodiscard]] int audioLaneTopY() const noexcept;
    [[nodiscard]] ClipHit hitTestClip(const QPoint& pos) const;
    [[nodiscard]] RollingHit hitTestRollingBoundary(const QPoint& pos) const;
    [[nodiscard]] int hitTestKaraokeDivider(const QPoint& pos) const;
    [[nodiscard]] int hitTestMarker(const QPoint& pos) const;
    [[nodiscard]] int hitTestHeaderLayer(const QPoint& pos) const;
    [[nodiscard]] bool handleTrackHeaderClick(const QPoint& pos);
    [[nodiscard]] double maxViewStartSeconds() const;
    void clampViewStart();
    [[nodiscard]] int64_t snapTime(
        int64_t rawMs,
        const std::set<int>& ignoreRows,
        bool snapEnabled,
        bool includePlayhead = true,
        int64_t* snappedTargetOut = nullptr
    ) const;
    [[nodiscard]] int64_t applySnap(int64_t rawMs, const std::set<int>& ignoreRows, int64_t* snappedTargetOut = nullptr) const;
    [[nodiscard]] bool effectiveSnapEnabled(Qt::KeyboardModifiers mods) const noexcept {
        return ((mods & Qt::ShiftModifier) != 0) ? !m_snapEnabled : m_snapEnabled;
    }
    [[nodiscard]] bool shouldRenderKaraokeDividers() const noexcept;
    [[nodiscard]] int assLayerAtY(int y) const;
    void drawDragHudBadge(QPainter& p) const;
    void selectTrackForwardFrom(int anchorRow, bool singleLayerOnly, bool backward);
    void updateMarqueeSelection(const QRect& marqueeRect, bool additive);
    void writeSelectionToModel(const std::set<int>& rows, int primaryRow);
    void emitSelectionSnapshot();
    void drawAudioTrack(QPainter& p, const QRect& rect) const;

    static constexpr int kHeaderWidth = 148;
    static constexpr int kRulerHeight = 36;
    static constexpr int kFilmstripLaneHeight = 30;
    static constexpr int kVideoLaneHeight = 22;
    static constexpr int kEdgeGrabPx = 7;

    SubtitleTableModel* m_model{nullptr};
    SubtitleSelectionModel* m_selectionModel{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int64_t m_playheadMs{0};
    double m_pxPerSec{60.0};
    double m_viewStartSec{0.0};
    int m_laneHeight{28};
    int m_audioLaneHeight{58};
    int m_audioResizeOriginY{0};
    int m_audioResizeOriginH{58};
    int m_verticalScrollPx{0};
    int m_vScrollDragOriginY{0};
    int m_vScrollDragOriginPx{0};

    TimelineTool m_tool{TimelineTool::Select};
    bool m_snapEnabled{true};
    core::SceneSnapMode m_sceneSnapMode{core::SceneSnapMode::DragMagnet};
    AudioDisplayMode m_audioMode{AudioDisplayMode::Waveform};

    mutable core::OverlapLaneLayout m_laneLayout;
    mutable bool m_laneLayoutDirty{true};

    std::set<int> m_explicitLayers;
    std::set<int> m_hiddenLayers;
    std::set<int> m_lockedLayers;
    std::set<int> m_syncLockedLayers;
    std::set<int> m_mutedLayers;
    std::set<int> m_soloedLayers;
    std::set<int> m_untargetedLayers;
    int m_followTargetLayer{-1};
    core::ClipCollisionMode m_collisionMode{core::ClipCollisionMode::MoveToOtherTrack};

    std::shared_ptr<media::AudioAnalysisData> m_audioData;
    SpectrogramCache m_spectrogramCache;
    std::vector<FilmstripThumb> m_filmstripThumbs;
    bool m_filmstripVisible{true};
    std::vector<TimelineMarker> m_markers;
    std::map<int, std::vector<ClipMarker>> m_clipMarkers;
    bool m_rippleMarkers{true};
    int m_selectedMarkerIdx{-1};
    int m_dragMarkerIdx{-1};
    int64_t m_dragMarkerPreviewMs{0};
    std::vector<int64_t> m_karaokeTapMs;
    std::vector<std::string> m_karaokeSyllables;
    int64_t m_loopInMs{-1};
    int64_t m_loopOutMs{-1};

    // Active drag / marquee / pan / divider state
    DragMode m_dragMode{DragMode::None};
    int m_dragRow{-1};
    int m_rollLeftRow{-1};
    int m_rollRightRow{-1};
    int64_t m_rollPreviewMs{0};
    int m_dragKaraokeIdx{-1};
    int64_t m_dragKaraokePreviewMs{0};
    QPoint m_dragStartPos;
    bool m_dragThresholdCrossed{false};
    bool m_dragDuplicateOnRelease{false};
    bool m_dragRateStretchOnRelease{false};
    int64_t m_dragAnchorMs{0};
    core::AssEvent m_dragOriginalEvent;
    std::map<int, core::AssEvent> m_dragGroupOriginals;
    int64_t m_dragGroupDeltaMs{0};
    int m_dragLayerDelta{0};
    int m_dragTargetAssLayer{-1};
    int64_t m_previewStartMs{0};
    int64_t m_previewEndMs{0};
    int64_t m_rippleDeltaMs{0};
    int64_t m_slipDeltaMs{0};
    int64_t m_slideDeltaMs{0};
    int m_slidePrevRow{-1};
    int m_slideNextRow{-1};
    int64_t m_activeSnapGuideMs{-1};
    QPoint m_lastDragCursorPos;
    QString m_dragHudText;
    QPoint m_marqueeOrigin;
    QPoint m_marqueeCurrent;
    bool m_marqueeAdditive{false};
    std::set<int> m_marqueeBaseSelection;
    QPoint m_panOriginPos;
    double m_panOriginStartSec{0.0};
    int m_panOriginVertScroll{0};
    int m_hoverX{-1};
    int m_hoverRow{-1};
    int m_hoverKaraokeIdx{-1};
};

} // namespace aegicut::ui

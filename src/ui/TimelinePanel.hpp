#pragma once

#include "core/KaraokeEngine.hpp"
#include "core/TimelineOps.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/SubtitleTableModel.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPoint>
#include <QPushButton>
#include <QRect>
#include <QSpinBox>
#include <QUndoStack>
#include <QVector>
#include <QWidget>

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace aegicut::ui {

enum class TimelineTool {
    Select,
    TrackSelectForward,
    RollingEdit,
    Razor,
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

    void setSelectedRow(int row);
    void setSelectedRows(const std::set<int>& rows, int primaryRow);
    [[nodiscard]] const std::set<int>& selectedRows() const noexcept { return m_selectedRows; }
    [[nodiscard]] int primarySelectedRow() const noexcept { return m_selectedRow; }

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
    void setMarkers(const std::vector<TimelineMarker>& markers);
    [[nodiscard]] const std::vector<TimelineMarker>& markers() const noexcept { return m_markers; }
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

    void setViewStartSeconds(double sec);
    void setViewRange(double viewStartSec, double visibleSec);
    [[nodiscard]] double viewStartSeconds() const noexcept { return m_viewStartSec; }
    [[nodiscard]] double visibleTimelineSeconds() const noexcept;
    [[nodiscard]] double totalTimelineSeconds() const;

    void setLaneHeight(int px);
    [[nodiscard]] int laneHeight() const noexcept { return m_laneHeight; }
    [[nodiscard]] bool isDragging() const noexcept { return m_dragMode != DragMode::None; }
    [[nodiscard]] bool isDraggingClipsOrMarquee() const noexcept {
        return m_dragMode == DragMode::MoveClips ||
               m_dragMode == DragMode::TrimLeft ||
               m_dragMode == DragMode::TrimRight ||
               m_dragMode == DragMode::RollingEdit ||
               m_dragMode == DragMode::MarqueeSelect ||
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
    [[nodiscard]] bool isLayerTargeted(int layer) const noexcept { return !m_untargetedLayers.contains(layer); }
    [[nodiscard]] const std::set<int>& hiddenLayers() const noexcept { return m_hiddenLayers; }
    [[nodiscard]] const std::set<int>& lockedLayers() const noexcept { return m_lockedLayers; }
    [[nodiscard]] const core::OverlapLaneLayout& laneLayout() const noexcept { return m_laneLayout; }
    [[nodiscard]] static constexpr int headerWidth() noexcept { return kHeaderWidth; }
    [[nodiscard]] static constexpr int rulerHeight() noexcept { return kRulerHeight; }

signals:
    void playheadScrubbed(int64_t ms);
    void rowSelected(int row);
    void selectionChanged(const QVector<int>& rows, int primaryRow);
    void razorSplitRequested(int row, int64_t ms);
    void razorSplitAllRequested(int64_t ms);
    void karaokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);
    void layerVisibilityChanged();
    void deleteTrackRequested(int assLayer);
    void markerAddedAt(int64_t ms);
    void markerMoved(int index, int64_t newMs);
    void markerDeleted(int index);
    void markerRenamed(int index, const QString& label);
    void splitAtSingleMarkerRequested(int64_t ms);
    void clearAllMarkersRequested();
    void viewRangeChanged();

protected:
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
        PanView,
        MoveClips,
        TrimLeft,
        TrimRight,
        RollingEdit,
        DragKaraokeDivider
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
    [[nodiscard]] int subtitleViewportHeight() const noexcept;
    [[nodiscard]] int maxVerticalScrollPx() const noexcept;
    [[nodiscard]] int audioLaneTopY() const noexcept;
    [[nodiscard]] ClipHit hitTestClip(const QPoint& pos) const;
    [[nodiscard]] RollingHit hitTestRollingBoundary(const QPoint& pos) const;
    [[nodiscard]] int hitTestKaraokeDivider(const QPoint& pos) const;
    [[nodiscard]] int hitTestMarker(const QPoint& pos) const;
    [[nodiscard]] int hitTestHeaderLayer(const QPoint& pos) const;
    [[nodiscard]] bool handleTrackHeaderClick(const QPoint& pos);
    [[nodiscard]] int64_t applySnap(int64_t rawMs, const std::set<int>& ignoreRows, int64_t* snappedTargetOut = nullptr) const;
    void selectTrackForwardFrom(int anchorRow, bool singleLayerOnly, bool backward);
    void updateMarqueeSelection(const QRect& marqueeRect, bool additive);
    void emitSelectionSnapshot();
    void drawAudioTrack(QPainter& p, const QRect& rect) const;

    static constexpr int kHeaderWidth = 148;
    static constexpr int kRulerHeight = 28;
    static constexpr int kVideoLaneHeight = 24;
    static constexpr int kAudioLaneHeight = 58;
    static constexpr int kEdgeGrabPx = 7;

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int m_selectedRow{-1};
    std::set<int> m_selectedRows;
    int64_t m_playheadMs{0};
    double m_pxPerSec{60.0};
    double m_viewStartSec{0.0};
    int m_laneHeight{28};
    int m_verticalScrollPx{0};

    TimelineTool m_tool{TimelineTool::Select};
    bool m_snapEnabled{true};
    AudioDisplayMode m_audioMode{AudioDisplayMode::Waveform};

    mutable core::OverlapLaneLayout m_laneLayout;
    mutable bool m_laneLayoutDirty{true};

    std::set<int> m_explicitLayers;
    std::set<int> m_hiddenLayers;
    std::set<int> m_lockedLayers;
    std::set<int> m_untargetedLayers;

    std::shared_ptr<media::AudioAnalysisData> m_audioData;
    std::vector<TimelineMarker> m_markers;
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
    int64_t m_dragAnchorMs{0};
    core::AssEvent m_dragOriginalEvent;
    std::map<int, core::AssEvent> m_dragGroupOriginals;
    int64_t m_dragGroupDeltaMs{0};
    int m_dragLayerDelta{0};
    int64_t m_previewStartMs{0};
    int64_t m_previewEndMs{0};
    int64_t m_activeSnapGuideMs{-1};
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

// Interactive visual syllable chip strip for Karaoke Mode:
// Displays clickable cards for Timed (duration pill), Singing (Takari Amber),
// Next Tap (Steel Blue), and Pending syllables — replacing raw text HUD.
class KaraokeSyllableStripWidget : public QWidget {
    Q_OBJECT

public:
    explicit KaraokeSyllableStripWidget(QWidget* parent = nullptr);

    void updateFromSession(const core::KaraokeTapSession& session);
    void clearSession();
    [[nodiscard]] size_t chipCount() const noexcept { return m_chips.size(); }

signals:
    void syllableClicked(int syllableIndex);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct ChipInfo {
        QString text;
        QString timingText;
        bool isTimed{false};
        bool isSinging{false};
        bool isNextTarget{false};
        QRect rect;
    };

    void recomputeLayout() const;

    mutable std::vector<ChipInfo> m_chips;
    mutable int m_scrollOffsetX{0};
    int m_hoverChipIdx{-1};
    bool m_isComplete{false};
    bool m_hasSession{false};
};

class TimelinePanel : public QWidget {
    Q_OBJECT

public:
    TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setSelectedRow(int row);
    void setSelectedRows(const std::set<int>& rows, int primaryRow);
    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept;
    void ensureTimeVisible(int64_t ms);

    void setTool(TimelineTool tool);
    [[nodiscard]] TimelineTool tool() const noexcept;
    void setSnappingEnabled(bool enabled);
    void toggleSnapping();
    void setSelectionFollowsPlayhead(bool enabled);
    [[nodiscard]] bool isSelectionFollowsPlayhead() const noexcept;
    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setLoopRange(int64_t inMs, int64_t outMs);

    void addMarkerAt(int64_t ms, const QString& label = QString());
    bool deleteSelectedMarker();
    bool deleteMarkerAt(int index);
    bool deleteMarkerNear(int64_t ms, int64_t toleranceMs = 300);
    void moveMarker(int index, int64_t newMs);
    void renameMarker(int index, const QString& label);
    void clearMarkers();
    [[nodiscard]] std::vector<int64_t> markersMs() const;
    [[nodiscard]] const std::vector<TimelineMarker>& markers() const noexcept { return m_markers; }

    // Live Karaoke Tap-to-Syllable controls
    void setKaraokeTapMode(bool enabled);
    [[nodiscard]] bool isKaraokeTapMode() const noexcept { return m_karaokeTapMode; }
    void updateKaraokeHud(const core::KaraokeTapSession& session);
    [[nodiscard]] core::KaraokeTagType selectedKaraokeTagType() const;
    void setSelectedKaraokeTagType(core::KaraokeTagType type);
    [[nodiscard]] bool isKaraokeAnchorStartEnabled() const noexcept;
    void setKaraokeAnchorStartEnabled(bool enabled);
    [[nodiscard]] int karaokeLatencyOffsetMs() const noexcept;
    void setKaraokeLatencyOffsetMs(int offsetMs);
    [[nodiscard]] QLineEdit* karaokeSplitEdit() const noexcept { return m_karaokeSplitEdit; }
    [[nodiscard]] KaraokeSyllableStripWidget* karaokeStrip() const noexcept { return m_karaokeStrip; }
    [[nodiscard]] QPushButton* followPlayheadButton() const noexcept { return m_followPlayheadBtn; }

    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void cancelActiveDrag();
    [[nodiscard]] bool isDragging() const noexcept;
    [[nodiscard]] bool isDraggingClipsOrMarquee() const noexcept;
    [[nodiscard]] bool isScrubbingPlayhead() const noexcept;

    [[nodiscard]] TimelineCanvasWidget* canvas() const noexcept { return m_canvas; }
    [[nodiscard]] TimelineZoomScrollBar* zoomScrollBar() const noexcept { return m_zoomScrollBar; }

signals:
    void playheadScrubbed(int64_t ms);
    void rowSelected(int row);
    void selectionChanged(const QVector<int>& rows, int primaryRow);
    void razorSplitRequested(int row, int64_t ms);
    void razorSplitAllRequested(int64_t ms);
    void liveSplitAtPlayheadRequested();
    void liveTrimStartRequested();
    void liveTrimEndRequested();
    void addMarkerOrTapRequested();
    void splitAtMarkersRequested();
    void selectionFollowsPlayheadToggled(bool enabled);
    void karaokeTapModeToggled(bool enabled);
    void karaokeTagTypeChanged(aegicut::core::KaraokeTagType tagType);
    void karaokeAutoSyllabifyRequested();
    void karaokeUndoTapRequested();
    void karaokeClearTapsRequested();
    void karaokeStripTagsRequested();
    void karaokeFinalizeRequested();
    void karaokeAnchorStartToggled(bool enabled);
    void karaokeShiftTimingRequested(int deltaMs);
    void karaokeCustomSplitApplied(const QString& delimitedText);
    void karaokeSyllableChipClicked(int syllableIndex);
    void karaokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);
    void layerVisibilityChanged();
    void deleteTrackRequested(int assLayer);
    void splitAtSingleMarkerRequested(int64_t ms);

private:
    void syncScrollBar();
    void updateFollowButtonForKaraokeMode();

    TimelineCanvasWidget* m_canvas{nullptr};
    TimelineZoomScrollBar* m_zoomScrollBar{nullptr};

    // Vertical Premiere Tools Palette
    QPushButton* m_selectBtn{nullptr};
    QPushButton* m_trackSelectBtn{nullptr};
    QPushButton* m_rollingBtn{nullptr};
    QPushButton* m_razorBtn{nullptr};
    QPushButton* m_handBtn{nullptr};
    QPushButton* m_zoomToolBtn{nullptr};

    // Top Header Controls
    QPushButton* m_snapBtn{nullptr};
    QPushButton* m_followPlayheadBtn{nullptr};
    QPushButton* m_audioModeBtn{nullptr};
    QPushButton* m_karaokeModeBtn{nullptr};

    // Overhauled Karaoke Mode Workbench
    QWidget* m_karaokeBar{nullptr};
    QComboBox* m_karaokeTagCombo{nullptr};
    QPushButton* m_karaokeAnchorBtn{nullptr};
    QSpinBox* m_karaokeOffsetSpin{nullptr};
    QLineEdit* m_karaokeSplitEdit{nullptr};
    KaraokeSyllableStripWidget* m_karaokeStrip{nullptr};
    QLabel* m_karaokeStatusLabel{nullptr};

    std::vector<TimelineMarker> m_markers;
    bool m_karaokeTapMode{false};
    bool m_savedFollowBeforeKaraoke{false};
};

} // namespace aegicut::ui

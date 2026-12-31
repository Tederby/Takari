#pragma once

#include "ui/app/AppTool.hpp"
#include "ui/panels/TimelineCanvas.hpp"

#include <QAction>
#include <QButtonGroup>
#include <QPushButton>
#include <QToolButton>
#include <QUndoStack>
#include <QVector>
#include <QWidget>

#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <vector>

namespace aegicut::ui {

class KeymapRegistry;

enum class QuantizationMode {
    Centisecond10ms = 0,
    VideoFrame = 1,
    Keyframe = 2,
};

class TimelinePanel : public QWidget {
    Q_OBJECT

public:
    TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setSelectionModel(SubtitleSelectionModel* selectionModel);
    void setSelectedRow(int row);
    void setSelectedRows(const std::set<int>& rows, int primaryRow);
    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept;
    void ensureTimeVisible(int64_t ms);

    void setTool(TimelineTool tool);
    [[nodiscard]] TimelineTool tool() const noexcept;
    void setActiveAppTool(AppTool tool);
    [[nodiscard]] AppTool activeAppTool() const noexcept { return m_activeAppTool; }
    void updateToolTooltips(const KeymapRegistry& keymap);
    [[nodiscard]] QWidget* toolStripWidget() const noexcept { return m_toolStrip; }
    [[nodiscard]] QPushButton* toolButton(AppTool tool) const noexcept;
    [[nodiscard]] QToolButton* trimMenuButton() const noexcept { return m_trimMenuBtn; }
    [[nodiscard]] bool areSecondaryTrimToolsCollapsed() const noexcept { return m_trimToolsCollapsed; }

    void setSnappingEnabled(bool enabled);
    void toggleSnapping();
    void setQuantizationMode(QuantizationMode mode);
    [[nodiscard]] QuantizationMode quantizationMode() const noexcept { return m_quantizationMode; }
    [[nodiscard]] QPushButton* quantizationModeButton() const noexcept { return m_quantModeBtn; }
    void setSelectionFollowsPlayhead(bool enabled);
    [[nodiscard]] bool isSelectionFollowsPlayhead() const noexcept;
    void setFollowTargetLayer(int assLayer);
    [[nodiscard]] int followTargetLayer() const noexcept;
    void setClipCollisionMode(core::ClipCollisionMode mode);
    [[nodiscard]] core::ClipCollisionMode clipCollisionMode() const noexcept;
    void setAudioScrubbingEnabled(bool enabled);
    [[nodiscard]] bool isAudioScrubbingEnabled() const noexcept;
    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setLoopRange(int64_t inMs, int64_t outMs);

    void addMarkerAt(int64_t ms, const QString& label = QString());
    void setMarkers(std::vector<TimelineMarker> markers);
    bool deleteSelectedMarker();
    bool deleteMarkerAt(int index);
    bool deleteMarkerNear(int64_t ms, int64_t toleranceMs = 300);
    void moveMarker(int index, int64_t newMs);
    void renameMarker(int index, const QString& label);
    void clearMarkers();
    void jumpToNextMarker();
    void jumpToPrevMarker();
    void setMarkerColor(int index, const QColor& color);
    void setMarkerComment(int index, const QString& comment);
    [[nodiscard]] std::vector<int64_t> markersMs() const;
    [[nodiscard]] const std::vector<TimelineMarker>& markers() const noexcept { return m_markers; }

    // Live Karaoke Tap-to-Syllable canvas divider display
    void setKaraokeTapMode(bool enabled);
    [[nodiscard]] bool isKaraokeTapMode() const noexcept { return m_karaokeTapMode; }
    void updateKaraokeHud(const core::KaraokeTapSession& session);
    [[nodiscard]] QPushButton* followPlayheadButton() const noexcept { return m_followPlayheadBtn; }

    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void zoomToTimeRange(int64_t startMs, int64_t endMs);
    void cancelActiveDrag();
    [[nodiscard]] bool isDragging() const noexcept;
    [[nodiscard]] bool isDraggingClipsOrMarquee() const noexcept;
    [[nodiscard]] bool isScrubbingPlayhead() const noexcept;

    [[nodiscard]] TimelineCanvasWidget* canvas() const noexcept { return m_canvas; }
    [[nodiscard]] TimelineZoomScrollBar* zoomScrollBar() const noexcept { return m_zoomScrollBar; }

signals:
    void appToolSelected(aegicut::ui::AppTool tool);
    void playheadScrubbed(int64_t ms);
    void playheadScrubFinished(int64_t ms);
    void followTargetLayerChanged(int assLayer);
    void rowSelected(int row);
    void clipDoubleClicked(int row);
    void selectionChanged(const QVector<int>& rows, int primaryRow);
    void razorSplitRequested(int row, int64_t ms);
    void razorSplitAllRequested(int64_t ms);
    void liveSplitAtPlayheadRequested();
    void liveTrimStartRequested();
    void liveTrimEndRequested();
    void addMarkerOrTapRequested();
    void splitAtMarkersRequested();
    void selectionFollowsPlayheadToggled(bool enabled);
    void audioScrubbingToggled(bool enabled);
    void karaokeBoundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);
    void layerVisibilityChanged();
    void deleteTrackRequested(int assLayer);
    void splitAtSingleMarkerRequested(int64_t ms);
    void clipInsertRequested(int64_t atMs, int assLayer);
    void clipDuplicateRequested();
    void clipDeleteRequested();
    void clipRippleDeleteRequested();
    void clipToggleCommentRequested();
    void clipAssignStyleRequested(const QString& styleName);
    void quantizationModeChanged(aegicut::ui::QuantizationMode mode);
    void markersChanged();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void syncScrollBar();
    void updateFollowButtonForKaraokeMode();
    void updateTrimToolCollapse(int panelWidth);
    void updateTrimMenuButtonState();
    void clampAudioLaneForHeight(int panelHeight);

    TimelineCanvasWidget* m_canvas{nullptr};
    TimelineZoomScrollBar* m_zoomScrollBar{nullptr};

    // Surface-local NLE tool strip (left side of headerBar)
    QWidget* m_toolStrip{nullptr};
    QButtonGroup* m_toolGroup{nullptr};
    std::array<QPushButton*, 9> m_toolButtons{};
    std::array<QAction*, 4> m_trimMenuActions{};
    QToolButton* m_trimMenuBtn{nullptr};
    AppTool m_activeAppTool{AppTool::Select};
    bool m_trimToolsCollapsed{false};
    int m_unclampedAudioLaneHeight{-1};

    // Top Header Controls
    QPushButton* m_snapBtn{nullptr};
    QPushButton* m_quantModeBtn{nullptr};
    QuantizationMode m_quantizationMode{QuantizationMode::Centisecond10ms};
    QPushButton* m_followPlayheadBtn{nullptr};
    QPushButton* m_audioModeBtn{nullptr};
    QPushButton* m_audioScrubBtn{nullptr};

    std::vector<TimelineMarker> m_markers;
    bool m_karaokeTapMode{false};
    bool m_savedFollowBeforeKaraoke{false};
};

} // namespace aegicut::ui

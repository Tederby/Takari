#pragma once

#include "ui/panels/AudioSyncWorkbenchPanel.hpp"
#include "ui/panels/TimelineCanvas.hpp"

#include <QLineEdit>
#include <QPushButton>
#include <QUndoStack>
#include <QVector>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <set>
#include <vector>

namespace aegicut::ui {

class TimelinePanel : public QWidget {
    Q_OBJECT

public:
    TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setAudioSyncWorkbench(AudioSyncWorkbenchPanel* workbench);
    [[nodiscard]] AudioSyncWorkbenchPanel* audioSyncWorkbench() const noexcept { return m_audioSyncWorkbench; }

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
    void setFollowTargetLayer(int assLayer);
    [[nodiscard]] int followTargetLayer() const noexcept;
    void setClipCollisionMode(core::ClipCollisionMode mode);
    [[nodiscard]] core::ClipCollisionMode clipCollisionMode() const noexcept;
    void setAudioScrubbingEnabled(bool enabled);
    [[nodiscard]] bool isAudioScrubbingEnabled() const noexcept;
    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setLoopRange(int64_t inMs, int64_t outMs);

    void addMarkerAt(int64_t ms, const QString& label = QString());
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
    [[nodiscard]] QLineEdit* karaokeSplitEdit() const noexcept {
        return m_audioSyncWorkbench ? m_audioSyncWorkbench->splitEdit() : nullptr;
    }
    [[nodiscard]] AudioUnitStripWidget* karaokeStrip() const noexcept {
        return m_audioSyncWorkbench ? m_audioSyncWorkbench->syllableStrip() : nullptr;
    }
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
    void karaokeTapRequested();
    void splitAtMarkersRequested();
    void selectionFollowsPlayheadToggled(bool enabled);
    void audioScrubbingToggled(bool enabled);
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
    void clipInsertRequested(int64_t atMs, int assLayer);
    void clipDuplicateRequested();
    void clipDeleteRequested();
    void clipRippleDeleteRequested();
    void clipToggleCommentRequested();
    void clipAssignStyleRequested(const QString& styleName);

private:
    void syncScrollBar();
    void updateFollowButtonForKaraokeMode();

    TimelineCanvasWidget* m_canvas{nullptr};
    TimelineZoomScrollBar* m_zoomScrollBar{nullptr};

    // Vertical Premiere Tools Palette
    QPushButton* m_selectBtn{nullptr};
    QPushButton* m_trackSelectBtn{nullptr};
    QPushButton* m_trackSelectBackBtn{nullptr};
    QPushButton* m_rippleBtn{nullptr};
    QPushButton* m_rollingBtn{nullptr};
    QPushButton* m_razorBtn{nullptr};
    QPushButton* m_slideBtn{nullptr};
    QPushButton* m_handBtn{nullptr};
    QPushButton* m_zoomToolBtn{nullptr};

    // Top Header Controls
    QPushButton* m_snapBtn{nullptr};
    QPushButton* m_followPlayheadBtn{nullptr};
    QPushButton* m_audioModeBtn{nullptr};
    QPushButton* m_audioScrubBtn{nullptr};

    // External Dockable Audio & Sync Workbench (decoupled from Timeline layout)
    AudioSyncWorkbenchPanel* m_audioSyncWorkbench{nullptr};

    std::vector<TimelineMarker> m_markers;
    bool m_karaokeTapMode{false};
    bool m_savedFollowBeforeKaraoke{false};
};

} // namespace aegicut::ui

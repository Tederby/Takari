#pragma once

#include "core/KaraokeEngine.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/SubtitleTableModel.hpp"

#include <QComboBox>
#include <QLabel>
#include <QPoint>
#include <QPushButton>
#include <QRect>
#include <QScrollBar>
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
    Razor,
    Hand
};

enum class AudioDisplayMode {
    Waveform,
    Spectrogram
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
    void setMarkers(const std::vector<int64_t>& markerTimesMs);
    void setKaraokeTapMarkers(const std::vector<int64_t>& tapTimesMs, const std::vector<std::string>& syllables);

    void setLoopRange(int64_t inMs, int64_t outMs);

    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void setPixelsPerSecond(double pxPerSec);
    [[nodiscard]] double pixelsPerSecond() const noexcept { return m_pxPerSec; }

    void setViewStartSeconds(double sec);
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
               m_dragMode == DragMode::MarqueeSelect;
    }
    [[nodiscard]] bool isScrubbingPlayhead() const noexcept { return m_dragMode == DragMode::ScrubPlayhead; }
    void cancelActiveDrag();

signals:
    void playheadScrubbed(int64_t ms);
    void rowSelected(int row);
    void selectionChanged(const QVector<int>& rows, int primaryRow);
    void razorSplitRequested(int row, int64_t ms);
    void viewRangeChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    enum class DragMode {
        None,
        ScrubPlayhead,
        MarqueeSelect,
        PanView,
        MoveClips,
        TrimLeft,
        TrimRight
    };

    struct ClipHit {
        int row{-1};
        DragMode edgeMode{DragMode::None};
    };

    [[nodiscard]] int timeToX(int64_t ms) const noexcept;
    [[nodiscard]] int64_t xToTime(int x) const noexcept;
    [[nodiscard]] std::vector<int> distinctLayers() const;
    [[nodiscard]] int laneIndexForLayer(const std::vector<int>& layers, int layer) const;
    [[nodiscard]] int subtitleViewportHeight() const noexcept;
    [[nodiscard]] int maxVerticalScrollPx(const std::vector<int>& layers) const noexcept;
    [[nodiscard]] ClipHit hitTestClip(const QPoint& pos) const;
    [[nodiscard]] int64_t applySnap(int64_t rawMs, const std::set<int>& ignoreRows, int64_t* snappedTargetOut = nullptr) const;
    void updateMarqueeSelection(const QRect& marqueeRect, bool additive);
    void emitSelectionSnapshot();
    void drawAudioTrack(QPainter& p, const QRect& rect) const;

    static constexpr int kHeaderWidth = 116;
    static constexpr int kRulerHeight = 30;
    static constexpr int kVideoLaneHeight = 26;
    static constexpr int kAudioLaneHeight = 56;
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

    std::shared_ptr<media::AudioAnalysisData> m_audioData;
    std::vector<int64_t> m_markersMs;
    std::vector<int64_t> m_karaokeTapMs;
    std::vector<std::string> m_karaokeSyllables;
    int64_t m_loopInMs{-1};
    int64_t m_loopOutMs{-1};

    // Active drag / marquee / pan state
    DragMode m_dragMode{DragMode::None};
    int m_dragRow{-1};
    QPoint m_dragStartPos;
    bool m_dragThresholdCrossed{false};
    int64_t m_dragAnchorMs{0};
    core::AssEvent m_dragOriginalEvent;
    std::map<int, core::AssEvent> m_dragGroupOriginals;
    int64_t m_dragGroupDeltaMs{0};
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
    void setSnappingEnabled(bool enabled);
    void toggleSnapping();
    void setSelectionFollowsPlayhead(bool enabled);
    [[nodiscard]] bool isSelectionFollowsPlayhead() const noexcept;
    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setLoopRange(int64_t inMs, int64_t outMs);

    void addMarkerAt(int64_t ms);
    void clearMarkers();
    [[nodiscard]] const std::vector<int64_t>& markersMs() const noexcept { return m_markersMs; }

    // Live Karaoke Tap-to-Syllable controls
    void setKaraokeTapMode(bool enabled);
    [[nodiscard]] bool isKaraokeTapMode() const noexcept { return m_karaokeTapMode; }
    void updateKaraokeHud(const core::KaraokeTapSession& session);
    [[nodiscard]] core::KaraokeTagType selectedKaraokeTagType() const;

    void zoomIn();
    void zoomOut();
    void zoomToFit();
    void cancelActiveDrag();
    [[nodiscard]] bool isDragging() const noexcept;
    [[nodiscard]] bool isDraggingClipsOrMarquee() const noexcept;
    [[nodiscard]] bool isScrubbingPlayhead() const noexcept;

    [[nodiscard]] TimelineCanvasWidget* canvas() const noexcept { return m_canvas; }

signals:
    void playheadScrubbed(int64_t ms);
    void rowSelected(int row);
    void selectionChanged(const QVector<int>& rows, int primaryRow);
    void razorSplitRequested(int row, int64_t ms);
    void liveSplitAtPlayheadRequested();
    void liveTrimStartRequested();
    void liveTrimEndRequested();
    void addMarkerOrTapRequested();
    void splitAtMarkersRequested();
    void selectionFollowsPlayheadToggled(bool enabled);
    void karaokeTapModeToggled(bool enabled);
    void karaokeAutoSyllabifyRequested();
    void karaokeUndoTapRequested();
    void karaokeFinalizeRequested();

private:
    void syncScrollBar();

    TimelineCanvasWidget* m_canvas{nullptr};
    QScrollBar* m_hScrollBar{nullptr};

    QPushButton* m_selectBtn{nullptr};
    QPushButton* m_razorBtn{nullptr};
    QPushButton* m_handBtn{nullptr};
    QPushButton* m_snapBtn{nullptr};
    QPushButton* m_followPlayheadBtn{nullptr};
    QPushButton* m_audioModeBtn{nullptr};
    QPushButton* m_karaokeModeBtn{nullptr};

    QWidget* m_karaokeBar{nullptr};
    QComboBox* m_karaokeTagCombo{nullptr};
    QLabel* m_karaokeHudLabel{nullptr};

    std::vector<int64_t> m_markersMs;
    bool m_karaokeTapMode{false};
};

} // namespace aegicut::ui

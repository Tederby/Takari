#pragma once

#include "core/KaraokeEngine.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/SubtitleTableModel.hpp"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>
#include <QUndoStack>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <vector>

namespace aegicut::ui {

enum class TimelineTool {
    Select,
    Razor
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
    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept { return m_playheadMs; }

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
    [[nodiscard]] double totalTimelineSeconds() const;

signals:
    void playheadScrubbed(int64_t ms);
    void rowSelected(int row);
    void razorSplitRequested(int row, int64_t ms);
    void viewRangeChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    enum class DragMode {
        None,
        ScrubPlayhead,
        MoveClip,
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
    [[nodiscard]] ClipHit hitTestClip(const QPoint& pos) const;
    [[nodiscard]] int64_t applySnap(int64_t rawMs, int ignoreRow, int64_t* snappedTargetOut = nullptr) const;
    void drawAudioTrack(QPainter& p, const QRect& rect) const;

    static constexpr int kHeaderWidth = 116;
    static constexpr int kRulerHeight = 26;
    static constexpr int kLaneHeight = 28;
    static constexpr int kAudioLaneHeight = 56;
    static constexpr int kEdgeGrabPx = 7;

    SubtitleTableModel* m_model{nullptr};
    QUndoStack* m_undoStack{nullptr};
    int m_selectedRow{-1};
    int64_t m_playheadMs{0};
    double m_pxPerSec{60.0};
    double m_viewStartSec{0.0};

    TimelineTool m_tool{TimelineTool::Select};
    bool m_snapEnabled{true};
    AudioDisplayMode m_audioMode{AudioDisplayMode::Waveform};

    std::shared_ptr<media::AudioAnalysisData> m_audioData;
    std::vector<int64_t> m_markersMs;
    std::vector<int64_t> m_karaokeTapMs;
    std::vector<std::string> m_karaokeSyllables;
    int64_t m_loopInMs{-1};
    int64_t m_loopOutMs{-1};

    // Active drag state
    DragMode m_dragMode{DragMode::None};
    int m_dragRow{-1};
    int64_t m_dragAnchorMs{0};
    core::AssEvent m_dragOriginalEvent;
    int64_t m_previewStartMs{0};
    int64_t m_previewEndMs{0};
    int64_t m_activeSnapGuideMs{-1};
    int m_hoverX{-1};
};

class TimelinePanel : public QWidget {
    Q_OBJECT

public:
    TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent = nullptr);

    void setSelectedRow(int row);
    void setPlayheadMs(int64_t ms);
    [[nodiscard]] int64_t playheadMs() const noexcept;

    void setTool(TimelineTool tool);
    void setSnappingEnabled(bool enabled);
    void toggleSnapping();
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

    [[nodiscard]] TimelineCanvasWidget* canvas() const noexcept { return m_canvas; }

signals:
    void playheadScrubbed(int64_t ms);
    void rowSelected(int row);
    void razorSplitRequested(int row, int64_t ms);
    void liveSplitAtPlayheadRequested();
    void liveTrimStartRequested();
    void liveTrimEndRequested();
    void addMarkerOrTapRequested();
    void splitAtMarkersRequested();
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
    QPushButton* m_snapBtn{nullptr};
    QPushButton* m_audioModeBtn{nullptr};
    QPushButton* m_karaokeModeBtn{nullptr};

    QWidget* m_karaokeBar{nullptr};
    QComboBox* m_karaokeTagCombo{nullptr};
    QLabel* m_karaokeHudLabel{nullptr};

    std::vector<int64_t> m_markersMs;
    bool m_karaokeTapMode{false};
};

} // namespace aegicut::ui

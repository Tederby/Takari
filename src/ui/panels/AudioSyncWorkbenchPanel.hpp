#pragma once

#include "core/AudioSyncAnalyzer.hpp"
#include "core/KaraokeEngine.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/widgets/NleWidgets.hpp"
#include "ui/widgets/SpectrogramCache.hpp"

#include <QButtonGroup>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRect>
#include <QScrollArea>
#include <QSlider>
#include <QTabWidget>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aegicut::ui {

enum class AudioSyncMode {
    Dialogue = 0,
    WordSync = 1,
    SyllableKaraoke = 2
};

enum class AudioZoomDisplayMode {
    Waveform = 0,
    Spectrogram,
    HybridOverlay
};

enum class KaraokeInputMode {
    Tap = 0,
    HoldToSing,
    PunchIn
};

// Interactive visual Word / Syllable unit chip strip with horizontal wheel scrolling.
// Supports Left-click (jump/select), Middle/Right-click (instant single-unit audition),
// Alt+Click (inline split at midpoint), and Ctrl+Click (inline merge with next unit).
class AudioUnitStripWidget : public QWidget {
    Q_OBJECT

public:
    explicit AudioUnitStripWidget(QWidget* parent = nullptr);

    void updateFromSession(const core::KaraokeTapSession& session);
    void clearSession();
    [[nodiscard]] size_t chipCount() const noexcept { return m_chips.size(); }

signals:
    void unitClicked(int unitIndex);
    void unitAuditionRequested(int unitIndex);
    void unitSplitRequested(int unitIndex);
    void unitMergeWithNextRequested(int unitIndex);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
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

    void recomputeLayout(bool centerActive) const;

    mutable std::vector<ChipInfo> m_chips;
    mutable int m_scrollOffsetX{0};
    mutable int m_totalWidth{0};
    int m_hoverChipIdx{-1};
    bool m_isComplete{false};
    bool m_hasSession{false};
};

// High-resolution Precision Audio Focus Stage shared across Dialogue Sync, Word Sync, and Syllable Karaoke.
// Renders PCM Waveform, 64-bin Vocal FFT Spectrogram, or Hybrid Overlay; draggable Green Start / Red End
// line handles; video keyframe snap guides; adjacent-line ghosts; VAD speech shading; onset/beat ticks;
// ghost preview bounds; and draggable Amber sub-line dividers (with Shift+Drag ripple, Alt+Click split,
// Ctrl+Click merge, and Middle-click single-unit audition).
class PrecisionAudioZoomWidget : public QWidget {
    Q_OBJECT

public:
    explicit PrecisionAudioZoomWidget(QWidget* parent = nullptr);

    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setKeyframesMs(const std::vector<int64_t>& keyframesMs);
    void setSpeechRegions(const std::vector<core::SpeechRegion>& regions);
    void setOnsetTimesMs(const std::vector<int64_t>& onsetsMs);
    void setDisplayMode(AudioZoomDisplayMode mode);
    [[nodiscard]] AudioZoomDisplayMode displayMode() const noexcept { return m_displayMode; }
    void setVerticalGain(double gain);
    [[nodiscard]] double verticalGain() const noexcept { return m_verticalGain; }
    void setSpectrogramColormap(SpectrogramColormap map);
    [[nodiscard]] SpectrogramColormap spectrogramColormap() const noexcept { return m_spectrogramCache.colormap(); }
    void setSpectrogramGainDb(double gainDb);
    [[nodiscard]] double spectrogramGainDb() const noexcept { return m_spectrogramCache.gainDb(); }
    void setSpectrogramFloorDb(double floorDb);
    [[nodiscard]] double spectrogramFloorDb() const noexcept { return m_spectrogramCache.floorDb(); }
    void setShowSubLineDividers(bool show);
    void setPlayheadMs(int64_t ms);

    void setActiveLineBounds(
        int64_t lineStartMs,
        int64_t lineEndMs,
        int64_t prevEndMs = -1,
        int64_t nextStartMs = -1,
        bool reframe = true
    );
    void updateLineBoundsQuiet(int64_t lineStartMs, int64_t lineEndMs);
    void updateFromSession(const core::KaraokeTapSession& session, int64_t lineStartMs, int64_t lineEndMs);
    void clearSession();

    void setPendingHoldReleaseMs(int64_t ms);
    void clearPendingHoldRelease();

    void setGhostPreviewBounds(int64_t startMs, int64_t endMs);
    void clearGhostPreview();

signals:
    void seekRequested(int64_t ms);
    void lineBoundsDragged(int64_t newStartMs, int64_t newEndMs, bool finalCommit);
    void boundaryDragged(int tapIndex, int64_t newMs, bool rippleShift, bool finalCommit);
    void inlineSplitAtTimeRequested(int64_t timeMs);
    void inlineMergeDividerRequested(int tapIndex);
    void unitAuditionRequested(int unitIndex);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    enum class DragTarget {
        None,
        LineStart,
        LineEnd,
        SubDivider,
        PanView
    };

    [[nodiscard]] int msToX(int64_t ms) const noexcept;
    [[nodiscard]] int64_t xToMs(int x) const noexcept;
    [[nodiscard]] int64_t maxTimelineMs() const noexcept;
    void clampViewWindow(int64_t desiredStartMs, int64_t spanMs) noexcept;
    [[nodiscard]] int hitTestDivider(const QPoint& pos) const noexcept;
    [[nodiscard]] int unitIndexAtX(int x) const noexcept;
    [[nodiscard]] int64_t snapToNearestKeyframe(int64_t rawMs) const noexcept;

    static constexpr int kSylHeaderH = 24;

    std::shared_ptr<media::AudioAnalysisData> m_audio;
    SpectrogramCache m_spectrogramCache;
    std::vector<int64_t> m_keyframesMs;
    std::vector<core::SpeechRegion> m_speechRegions;
    std::vector<int64_t> m_onsetsMs;

    AudioZoomDisplayMode m_displayMode{AudioZoomDisplayMode::HybridOverlay};
    double m_verticalGain{1.0};
    bool m_showDividers{true};

    int64_t m_viewStartMs{0};
    int64_t m_viewEndMs{4000};
    int64_t m_lineStartMs{0};
    int64_t m_lineEndMs{4000};
    int64_t m_lastFramedLineStartMs{-1};
    int64_t m_lastFramedLineEndMs{-1};
    int64_t m_prevEndMs{-1};
    int64_t m_nextStartMs{-1};
    int64_t m_playheadMs{0};
    bool m_hasLine{false};
    bool m_hasSession{false};

    bool m_hasGhostPreview{false};
    int64_t m_ghostStartMs{0};
    int64_t m_ghostEndMs{0};
    int64_t m_pendingHoldReleaseMs{-1};
    bool m_suppressReframe{false};

    std::vector<int64_t> m_tapTimesMs;
    std::vector<std::string> m_syllables;

    DragTarget m_dragTarget{DragTarget::None};
    int m_hoverDivIdx{-1};
    int m_dragDivIdx{-1};
    bool m_dragRipple{false};
    int64_t m_dragPreviewMs{0};
    int m_panOriginX{0};
    int64_t m_panOriginStartMs{0};
    int64_t m_panOriginEndMs{4000};
};

// Unified Precision Audio & Sync Workbench:
//   Top:    Shared PrecisionAudioZoomWidget (Waveform / Spectrogram / Hybrid) + Bounded Audition Bar
//   Bottom: 2 Modes inside QScrollArea:
//             1) Dialogue Sync (Aegisub Audio Box++ + VAD Snap + 2-Point Drift + Live Lead-In/Out)
//             2) Timed Unit Sync ([Words | Syllables] segmented toggle + Tap / Hold-to-Sing / Punch-In
//                + Latency Offset + Onset Pre-Split + Chorus Clone + Kanji Timer + Lua & FX Workspace jump)
class AudioSyncWorkbenchPanel : public QWidget {
    Q_OBJECT

public:
    explicit AudioSyncWorkbenchPanel(QWidget* parent = nullptr);

    [[nodiscard]] QSize minimumSizeHint() const override { return QSize(320, 180); }

    void setActiveMode(AudioSyncMode mode);
    [[nodiscard]] AudioSyncMode activeMode() const noexcept;

    void setTapModeActive(bool active);
    [[nodiscard]] bool isTapModeActive() const noexcept { return m_active; }
    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setKeyframesMs(const std::vector<int64_t>& keyframesMs);
    void setSpeechRegions(const std::vector<core::SpeechRegion>& regions);
    void setOnsetTimesMs(const std::vector<int64_t>& onsetsMs);
    void setPlayheadMs(int64_t ms);
    void setActiveLineInfo(int64_t startMs, int64_t endMs, int64_t prevEndMs = -1, int64_t nextStartMs = -1);
    void updateActiveLineBoundsPreview(int64_t startMs, int64_t endMs);
    void updateFromSession(const core::KaraokeTapSession& session, int64_t lineStartMs = -1, int64_t lineEndMs = -1);

    [[nodiscard]] core::KaraokeTagType selectedTagType() const;
    void setSelectedTagType(core::KaraokeTagType type);

    [[nodiscard]] KaraokeInputMode inputMode() const noexcept;
    void setInputMode(KaraokeInputMode mode);

    [[nodiscard]] bool isAnchorStartEnabled() const noexcept;
    void setAnchorStartEnabled(bool enabled);

    [[nodiscard]] int latencyOffsetMs() const noexcept;
    void setLatencyOffsetMs(int offsetMs);

    [[nodiscard]] bool isLoopAuditionEnabled() const noexcept;
    [[nodiscard]] bool isVocalFocusEnabled() const noexcept;
    void setVocalFocusEnabled(bool enabled);

    [[nodiscard]] QLineEdit* splitEdit() const noexcept { return m_splitEdit; }
    [[nodiscard]] AudioUnitStripWidget* unitStrip() const noexcept { return m_unitStrip; }
    [[nodiscard]] AudioUnitStripWidget* syllableStrip() const noexcept { return m_unitStrip; }
    [[nodiscard]] AudioUnitStripWidget* wordStrip() const noexcept { return m_unitStrip; }
    [[nodiscard]] PrecisionAudioZoomWidget* zoomedAudio() const noexcept { return m_zoomedAudio; }

signals:
    void modeChanged(aegicut::ui::AudioSyncMode mode);
    void tapModeToggled(bool enabled);
    void inputModeChanged(aegicut::ui::KaraokeInputMode mode);
    void tagTypeChanged(aegicut::core::KaraokeTagType tagType);
    void anchorStartToggled(bool enabled);

    // Precision audio stage & bounded audition signals
    void seekRequested(int64_t ms);
    void lineBoundsDragged(int64_t newStartMs, int64_t newEndMs, bool finalCommit);
    void boundaryDragged(int tapIndex, int64_t newMs, bool rippleShift, bool finalCommit);
    void inlineSplitAtTimeRequested(int64_t timeMs);
    void inlineMergeDividerRequested(int tapIndex);
    void unitAuditionRequested(int unitIndex);
    void auditionPreRollRequested();
    void auditionHeadRequested();
    void auditionLineRequested(bool loop);
    void auditionTailRequested();
    void auditionPostRollRequested();
    void playbackSpeedRequested(double speed);
    void vocalFocusToggled(bool enabled);
    void frameLyricOnTimelineRequested();
    void spectrogramColormapChanged(aegicut::ui::SpectrogramColormap colormap);
    void spectrogramGainDbChanged(double gainDb);
    void spectrogramFloorDbChanged(double floorDb);

    // Dialogue Sync actions
    void snapStartToKeyframeRequested();
    void snapEndToKeyframeRequested();
    void applyLeadInRequested(int ms);
    void applyLeadOutRequested(int ms);
    void closeAdjacentGapRequested();
    void snapLineToSpeechRequested();
    void linearDriftSyncRequested();
    void commitAndNextLineRequested();

    // Timed Unit Sync (Word & Syllable Karaoke) actions
    void autoWordSplitRequested(bool batchSelected);
    void autoSyllabifyRequested(bool batchSelected);
    void smartOnsetPreSplitRequested(bool batchSelected);
    void customSplitApplied(const QString& delimitedText);
    void syllableChipClicked(int unitIndex);
    void unitSplitRequested(int unitIndex);
    void unitMergeWithNextRequested(int unitIndex);
    void tapRequested();
    void undoTapRequested();
    void clearTapsRequested();
    void stripTagsRequested();
    void shiftTimingRequested(int deltaMs);
    void finalizeRequested();
    void chorusRhythmCloneRequested();
    void kanjiTimerRequested();
    void runKaraTemplaterRequested();
    void openLuaFxWorkspaceRequested();

private:
    void cycleAudioDisplayMode();

    bool m_active{false};
    bool m_wordUnitMode{false};
    QTabWidget* m_tabs{nullptr};

    // Top Precision Audio Stage & Transport
    PrecisionAudioZoomWidget* m_zoomedAudio{nullptr};
    QPushButton* m_loopBtn{nullptr};
    QComboBox* m_speedCombo{nullptr};
    QPushButton* m_vocalEqBtn{nullptr};
    QPushButton* m_specModeBtn{nullptr};
    ScrubDoubleSpinBox* m_gainSpin{nullptr};
    QComboBox* m_specColormapCombo{nullptr};
    QSlider* m_specGainSlider{nullptr};
    QLabel* m_specGainValueLabel{nullptr};
    QSlider* m_specFloorSlider{nullptr};
    QLabel* m_specFloorValueLabel{nullptr};

    // Tab 1: Dialogue Sync
    QLabel* m_diagBoundsLabel{nullptr};

    // Tab 2: Unified Timed Unit Sync (Words | Syllables)
    QButtonGroup* m_unitModeGroup{nullptr};
    QPushButton* m_wordsModeBtn{nullptr};
    QPushButton* m_syllablesModeBtn{nullptr};
    QPushButton* m_tapModeBtn{nullptr};
    QComboBox* m_inputModeCombo{nullptr};
    QComboBox* m_tagCombo{nullptr};
    QPushButton* m_anchorBtn{nullptr};
    ScrubSpinBox* m_offsetSpin{nullptr};
    QLabel* m_statusLabel{nullptr};
    AudioUnitStripWidget* m_unitStrip{nullptr};
    QLineEdit* m_splitEdit{nullptr};
};

} // namespace aegicut::ui

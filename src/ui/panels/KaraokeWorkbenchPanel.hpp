#pragma once

#include "core/AssColor.hpp"
#include "core/KaraokeEngine.hpp"
#include "core/KaraokeFxEngine.hpp"
#include "media/AudioWaveformExtractor.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QColor>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRect>
#include <QTabWidget>
#include <QWidget>

#include <cstdint>
#include <memory>
#include <vector>

namespace aegicut::ui {

// Interactive visual syllable cell strip with horizontal wheel scrolling.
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

// Dedicated auto-zoomed Syllable Audio Waveform view framed strictly around the active lyric line.
// Eliminates overlapping syllable labels on the full timeline; supports dragging syllable boundaries live.
class KaraokeZoomedAudioWidget : public QWidget {
    Q_OBJECT

public:
    explicit KaraokeZoomedAudioWidget(QWidget* parent = nullptr);

    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setPlayheadMs(int64_t ms);
    void updateFromSession(const core::KaraokeTapSession& session, int64_t lineStartMs, int64_t lineEndMs);
    void clearSession();

signals:
    void seekRequested(int64_t ms);
    void boundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    [[nodiscard]] int msToX(int64_t ms) const noexcept;
    [[nodiscard]] int64_t xToMs(int x) const noexcept;
    [[nodiscard]] int hitTestDivider(const QPoint& pos) const noexcept;

    static constexpr int kSylHeaderH = 24;

    std::shared_ptr<media::AudioAnalysisData> m_audio;
    int64_t m_viewStartMs{0};
    int64_t m_viewEndMs{4000};
    int64_t m_lineStartMs{0};
    int64_t m_lineEndMs{4000};
    int64_t m_playheadMs{0};
    bool m_hasSession{false};

    std::vector<int64_t> m_tapTimesMs;
    std::vector<std::string> m_syllables;
    int m_hoverDivIdx{-1};
    int m_dragDivIdx{-1};
    int64_t m_dragPreviewMs{0};
};

// Ground-up Karaoke Studio:
//   Tab 1 ("Timing"): Auto-zoomed audio waveform + draggable syllable dividers + live 1-button tapping
//   Tab 2 ("Fansub FX"): Non-destructive Anime OP/ED eye-candy ASS FX generator & customizer
class KaraokeWorkbenchPanel : public QWidget {
    Q_OBJECT

public:
    explicit KaraokeWorkbenchPanel(QWidget* parent = nullptr);

    void setTapModeActive(bool active);
    [[nodiscard]] bool isTapModeActive() const noexcept { return m_active; }
    void setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data);
    void setPlayheadMs(int64_t ms);
    void updateFromSession(const core::KaraokeTapSession& session, int64_t lineStartMs = -1, int64_t lineEndMs = -1);

    [[nodiscard]] core::KaraokeTagType selectedTagType() const;
    void setSelectedTagType(core::KaraokeTagType type);

    [[nodiscard]] bool isAnchorStartEnabled() const noexcept;
    void setAnchorStartEnabled(bool enabled);

    [[nodiscard]] int latencyOffsetMs() const noexcept;
    void setLatencyOffsetMs(int offsetMs);

    [[nodiscard]] core::KaraokeFxConfig currentFxConfig() const;

    [[nodiscard]] QLineEdit* splitEdit() const noexcept { return m_splitEdit; }
    [[nodiscard]] KaraokeSyllableStripWidget* syllableStrip() const noexcept { return m_strip; }
    [[nodiscard]] KaraokeZoomedAudioWidget* zoomedAudio() const noexcept { return m_zoomedAudio; }

signals:
    void tapModeToggled(bool enabled);
    void tagTypeChanged(aegicut::core::KaraokeTagType tagType);
    void anchorStartToggled(bool enabled);
    void autoSyllabifyRequested();
    void customSplitApplied(const QString& delimitedText);
    void syllableChipClicked(int syllableIndex);
    void seekRequested(int64_t ms);
    void boundaryDragged(int tapIndex, int64_t newMs, bool finalCommit);
    void tapNowRequested();
    void undoTapRequested();
    void clearTapsRequested();
    void stripTagsRequested();
    void shiftTimingRequested(int deltaMs);
    void finalizeRequested();
    void frameLyricOnTimelineRequested();

    // Non-destructive Anime Fansub FX Generator signals
    void applyFxToCurrentLineRequested(const aegicut::core::KaraokeFxConfig& config);
    void applyFxToAllLinesRequested(const aegicut::core::KaraokeFxConfig& config);
    void revertFxRequested();
    void luaScriptsRequested();

private:
    void pickFxColor(int slot);
    void updateColorButtonStyle(QPushButton* btn, const QColor& color);

    bool m_active{false};
    QTabWidget* m_tabs{nullptr};

    // Tab 1: Timing Studio
    QPushButton* m_modeToggleBtn{nullptr};
    QComboBox* m_tagCombo{nullptr};
    QPushButton* m_anchorBtn{nullptr};
    ScrubSpinBox* m_offsetSpin{nullptr};
    QLabel* m_statusLabel{nullptr};
    KaraokeZoomedAudioWidget* m_zoomedAudio{nullptr};
    KaraokeSyllableStripWidget* m_strip{nullptr};
    QLineEdit* m_splitEdit{nullptr};

    // Tab 2: Fansub Eye-Candy FX Generator
    QComboBox* m_fxPresetCombo{nullptr};
    QComboBox* m_fxPositionCombo{nullptr};
    QPushButton* m_fxHighlightBtn{nullptr};
    QPushButton* m_fxBaseBtn{nullptr};
    QPushButton* m_fxGlowBtn{nullptr};
    QColor m_fxHighlightColor{255, 194, 72};
    QColor m_fxBaseColor{240, 244, 255};
    QColor m_fxGlowColor{72, 168, 255};
    ScrubDoubleSpinBox* m_fxBlurSpin{nullptr};
    ScrubDoubleSpinBox* m_fxPopScaleSpin{nullptr};
    ScrubSpinBox* m_fxFadeInSpin{nullptr};
    ScrubSpinBox* m_fxFadeOutSpin{nullptr};
};

} // namespace aegicut::ui

#pragma once

#include "core/KaraokeEngine.hpp"
#include "ui/NleWidgets.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRect>
#include <QWidget>

#include <vector>

namespace aegicut::ui {

// Interactive visual syllable strip for Karaoke Mode:
// Sharp flat multimedia cells for Timed, Singing (Amber), Next Tap (Steel Blue), and Pending syllables.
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

// Dedicated dockable Karaoke Workbench panel (decoupled from Timeline so Karaoke controls
// never crush subtitle tracks in Subtitling/Typesetting workspaces).
class KaraokeWorkbenchPanel : public QWidget {
    Q_OBJECT

public:
    explicit KaraokeWorkbenchPanel(QWidget* parent = nullptr);

    void setTapModeActive(bool active);
    [[nodiscard]] bool isTapModeActive() const noexcept { return m_active; }
    void updateFromSession(const core::KaraokeTapSession& session);

    [[nodiscard]] core::KaraokeTagType selectedTagType() const;
    void setSelectedTagType(core::KaraokeTagType type);

    [[nodiscard]] bool isAnchorStartEnabled() const noexcept;
    void setAnchorStartEnabled(bool enabled);

    [[nodiscard]] int latencyOffsetMs() const noexcept;
    void setLatencyOffsetMs(int offsetMs);

    [[nodiscard]] QLineEdit* splitEdit() const noexcept { return m_splitEdit; }
    [[nodiscard]] KaraokeSyllableStripWidget* syllableStrip() const noexcept { return m_strip; }

signals:
    void tapModeToggled(bool enabled);
    void tagTypeChanged(aegicut::core::KaraokeTagType tagType);
    void anchorStartToggled(bool enabled);
    void autoSyllabifyRequested();
    void customSplitApplied(const QString& delimitedText);
    void syllableChipClicked(int syllableIndex);
    void tapNowRequested();
    void undoTapRequested();
    void clearTapsRequested();
    void stripTagsRequested();
    void shiftTimingRequested(int deltaMs);
    void finalizeRequested();

private:
    bool m_active{false};
    QPushButton* m_modeToggleBtn{nullptr};
    QComboBox* m_tagCombo{nullptr};
    QPushButton* m_anchorBtn{nullptr};
    ScrubSpinBox* m_offsetSpin{nullptr};
    QLabel* m_statusLabel{nullptr};
    QLineEdit* m_splitEdit{nullptr};
    KaraokeSyllableStripWidget* m_strip{nullptr};
};

} // namespace aegicut::ui

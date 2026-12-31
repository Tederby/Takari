#include "ui/panels/TimelinePanel.hpp"
#include "ui/app/KeymapRegistry.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QMenu>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace aegicut::ui {

namespace {

constexpr int kTimelineToolBtnSize = 24;
constexpr int kTrimCollapseWidthThreshold = 920;
constexpr int kCompactAudioLaneHeightThreshold = 220;
constexpr int kCompactAudioLaneMaxHeight = 42;

constexpr std::array<AppTool, 9> kTimelineTools{{
    AppTool::Select,
    AppTool::TrackSelectForward,
    AppTool::TrackSelectBackward,
    AppTool::RippleEdit,
    AppTool::RollingEdit,
    AppTool::Razor,
    AppTool::Slide,
    AppTool::Hand,
    AppTool::Zoom,
}};

bool isSecondaryTrimTool(AppTool tool) noexcept {
    return tool == AppTool::TrackSelectForward ||
           tool == AppTool::TrackSelectBackward ||
           tool == AppTool::RippleEdit ||
           tool == AppTool::RollingEdit;
}

int secondaryTrimIndex(AppTool tool) noexcept {
    switch (tool) {
        case AppTool::TrackSelectForward: return 0;
        case AppTool::TrackSelectBackward: return 1;
        case AppTool::RippleEdit: return 2;
        case AppTool::RollingEdit: return 3;
        default: return -1;
    }
}

ShortcutAction timelineShortcutAction(AppTool tool) noexcept {
    switch (tool) {
        case AppTool::Select: return ShortcutAction::ToolSelect;
        case AppTool::TrackSelectForward: return ShortcutAction::ToolTrackSelect;
        case AppTool::TrackSelectBackward: return ShortcutAction::ToolTrackSelectBackward;
        case AppTool::RippleEdit: return ShortcutAction::ToolRippleEdit;
        case AppTool::RollingEdit: return ShortcutAction::ToolRollingEdit;
        case AppTool::Razor: return ShortcutAction::ToolRazor;
        case AppTool::Slide: return ShortcutAction::ToolSlide;
        case AppTool::Hand: return ShortcutAction::ToolHand;
        case AppTool::Zoom: return ShortcutAction::ToolZoom;
        default: return ShortcutAction::ToolSelect;
    }
}

QFrame* makeHeaderDivider(QWidget* parent) {
    auto* sep = new QFrame(parent);
    sep->setObjectName(QStringLiteral("toolbarDivider"));
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedWidth(1);
    sep->setFixedHeight(18);
    return sep;
}

} // namespace

// ---------------- TimelinePanel ----------------

TimelinePanel::TimelinePanel(SubtitleTableModel* model, QUndoStack* undoStack, QWidget* parent)
    : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(4, 4, 4, 4);
    rootLayout->setSpacing(4);

    // Compact, uncluttered NLE Header Bar (fits cleanly on 1280px+ without overflow)
    auto* headerBar = new QHBoxLayout();
    headerBar->setContentsMargins(2, 0, 2, 0);
    headerBar->setSpacing(4);

    // Surface-local 24x24px segmented NLE Tool Strip (0px added vertical height)
    m_toolStrip = new QWidget(this);
    m_toolStrip->setObjectName(QStringLiteral("timelineToolStrip"));
    m_toolStrip->setFixedHeight(kTimelineToolBtnSize);
    auto* toolStripLayout = new QHBoxLayout(m_toolStrip);
    toolStripLayout->setContentsMargins(0, 0, 0, 0);
    toolStripLayout->setSpacing(1);

    m_toolGroup = new QButtonGroup(this);
    m_toolGroup->setExclusive(true);

    m_trimMenuBtn = new QToolButton(m_toolStrip);
    m_trimMenuBtn->setObjectName(QStringLiteral("timelineTrimMenuBtn"));
    m_trimMenuBtn->setText(QStringLiteral("Trim"));
    m_trimMenuBtn->setIcon(QIcon(QString::fromLatin1(appToolMeta(AppTool::TrackSelectForward).iconResource)));
    m_trimMenuBtn->setIconSize(QSize(13, 13));
    m_trimMenuBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_trimMenuBtn->setPopupMode(QToolButton::InstantPopup);
    m_trimMenuBtn->setCheckable(true);
    m_trimMenuBtn->setFocusPolicy(Qt::NoFocus);
    m_trimMenuBtn->setProperty("compact", true);
    m_trimMenuBtn->setProperty("timelineToolMenu", true);
    m_trimMenuBtn->setFixedHeight(kTimelineToolBtnSize);
    m_trimMenuBtn->setToolTip(QStringLiteral("<b>Secondary Trim Tools</b><br>Track Select (A / Shift+A), Ripple (B), Rolling (N)"));
    auto* trimMenu = new QMenu(m_trimMenuBtn);
    m_trimMenuBtn->setMenu(trimMenu);

    for (size_t i = 0; i < kTimelineTools.size(); ++i) {
        const AppTool tool = kTimelineTools[i];
        const auto& meta = appToolMeta(tool);
        auto* btn = new QPushButton(m_toolStrip);
        btn->setCheckable(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setProperty("timelineTool", true);
        btn->setFixedSize(kTimelineToolBtnSize, kTimelineToolBtnSize);
        btn->setIcon(QIcon(QString::fromLatin1(meta.iconResource)));
        btn->setIconSize(QSize(14, 14));
        btn->setToolTip(QStringLiteral("<b>%1</b> (%2)<br>%3")
                            .arg(QString::fromLatin1(meta.label),
                                 QString::fromLatin1(meta.defaultShortcut),
                                 QString::fromLatin1(meta.tooltip)));
        m_toolButtons[i] = btn;
        m_toolGroup->addButton(btn, static_cast<int>(tool));
        toolStripLayout->addWidget(btn);

        if (isSecondaryTrimTool(tool)) {
            const int trimIdx = secondaryTrimIndex(tool);
            auto* act = trimMenu->addAction(
                QIcon(QString::fromLatin1(meta.iconResource)),
                QStringLiteral("%1\t%2").arg(QString::fromLatin1(meta.label),
                                             QString::fromLatin1(meta.defaultShortcut)),
                this,
                [this, tool]() {
                    m_activeAppTool = tool;
                    setActiveAppTool(tool);
                    emit appToolSelected(tool);
                }
            );
            act->setCheckable(true);
            if (trimIdx >= 0 && static_cast<size_t>(trimIdx) < m_trimMenuActions.size()) {
                m_trimMenuActions[static_cast<size_t>(trimIdx)] = act;
            }
            if (trimIdx == 3) {
                toolStripLayout->addWidget(m_trimMenuBtn);
            }
        }
    }
    m_trimMenuBtn->setVisible(false);
    if (m_toolButtons[0]) {
        m_toolButtons[0]->setChecked(true);
    }

    connect(m_toolGroup, &QButtonGroup::idClicked, this, [this](int id) {
        const auto tool = static_cast<AppTool>(id);
        m_activeAppTool = tool;
        updateTrimMenuButtonState();
        emit appToolSelected(tool);
    });

    m_snapBtn = new QPushButton(QStringLiteral("Snap"), this);
    m_snapBtn->setCheckable(true);
    m_snapBtn->setChecked(true);
    m_snapBtn->setProperty("compact", true);
    m_snapBtn->setFixedHeight(24);
    m_snapBtn->setIcon(QIcon(QStringLiteral(":/icons/snap.svg")));
    m_snapBtn->setToolTip(QStringLiteral(
        "<b>Magnetic Snapping</b> (S)<br>"
        "Snap clips and markers to playhead, keyframes, markers, and edges.<br>"
        "Hold <b>Shift</b> while dragging clips/markers to temporarily toggle snap, "
        "or hold <b>Shift</b> while scrubbing the playhead to snap it."
    ));

    m_quantModeBtn = new QPushButton(QStringLiteral("10ms CS"), this);
    m_quantModeBtn->setObjectName(QStringLiteral("timelineQuantModeBtn"));
    m_quantModeBtn->setProperty("compact", true);
    m_quantModeBtn->setFixedHeight(24);
    m_quantModeBtn->setToolTip(QStringLiteral("<b>Quantization Mode</b><br>Click to cycle: 10ms CS → Frame → Keyframe"));

    m_followPlayheadBtn = new QPushButton(QStringLiteral("Follow"), this);
    m_followPlayheadBtn->setCheckable(true);
    m_followPlayheadBtn->setChecked(false);
    m_followPlayheadBtn->setProperty("compact", true);
    m_followPlayheadBtn->setFixedHeight(24);
    m_followPlayheadBtn->setMinimumWidth(82);
    m_followPlayheadBtn->setIcon(QIcon(QStringLiteral(":/icons/follow.svg")));
    m_followPlayheadBtn->setToolTip(QStringLiteral("<b>Selection Follows Playhead</b><br>Automatically select the subtitle clip under the playhead during scrub or playback.<br>Click any subtitle track header to follow only that track (click again for default)."));

    // Compact Live-Cut / Edit menu button (aligned uniformly with QPushButton[compact="true"])
    auto* editToolBtn = new QToolButton(this);
    editToolBtn->setText(QStringLiteral("Cut"));
    editToolBtn->setIcon(QIcon(QStringLiteral(":/icons/split.svg")));
    editToolBtn->setIconSize(QSize(14, 14));
    editToolBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    editToolBtn->setPopupMode(QToolButton::MenuButtonPopup);
    editToolBtn->setProperty("compact", true);
    editToolBtn->setProperty("splitMenu", true);
    editToolBtn->setFixedHeight(24);
    editToolBtn->setToolTip(QStringLiteral("<b>Split at Playhead</b> (Ctrl+K) — click arrow for Trim L/R & Split @ Markers"));
    auto* editMenu = new QMenu(editToolBtn);
    editMenu->addAction(QStringLiteral("Split at Playhead\tCtrl+K"), this, &TimelinePanel::liveSplitAtPlayheadRequested);
    editMenu->addAction(QStringLiteral("Trim Start & Cut Overlap\tQ / ["), this, &TimelinePanel::liveTrimStartRequested);
    editMenu->addAction(QStringLiteral("Trim End (Discard Tail)\tW / ]"), this, &TimelinePanel::liveTrimEndRequested);
    editMenu->addSeparator();
    editMenu->addAction(QStringLiteral("Split Clip at Markers"), this, &TimelinePanel::splitAtMarkersRequested);
    editToolBtn->setMenu(editMenu);
    connect(editToolBtn, &QToolButton::clicked, this, &TimelinePanel::liveSplitAtPlayheadRequested);

    auto* markerToolBtn = new QToolButton(this);
    markerToolBtn->setText(QStringLiteral("Marker"));
    markerToolBtn->setIcon(QIcon(QStringLiteral(":/icons/marker.svg")));
    markerToolBtn->setIconSize(QSize(14, 14));
    markerToolBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    markerToolBtn->setPopupMode(QToolButton::MenuButtonPopup);
    markerToolBtn->setProperty("compact", true);
    markerToolBtn->setProperty("splitMenu", true);
    markerToolBtn->setFixedHeight(24);
    markerToolBtn->setToolTip(QStringLiteral("<b>Add Marker</b> (M) — click arrow to split or clear markers"));
    auto* markerMenu = new QMenu(markerToolBtn);
    markerMenu->addAction(QStringLiteral("Add Marker at Playhead\tM"), this, &TimelinePanel::addMarkerOrTapRequested);
    markerMenu->addAction(QStringLiteral("Next Marker\tShift+M"), this, &TimelinePanel::jumpToNextMarker);
    markerMenu->addAction(QStringLiteral("Previous Marker\tCtrl+Shift+M"), this, &TimelinePanel::jumpToPrevMarker);
    markerMenu->addSeparator();
    markerMenu->addAction(QStringLiteral("Split Clip at Markers"), this, &TimelinePanel::splitAtMarkersRequested);
    markerMenu->addSeparator();
    markerMenu->addAction(QStringLiteral("Clear All Markers"), this, &TimelinePanel::clearMarkers);
    markerToolBtn->setMenu(markerMenu);
    connect(markerToolBtn, &QToolButton::clicked, this, &TimelinePanel::addMarkerOrTapRequested);

    m_audioModeBtn = new QPushButton(QStringLiteral("Spectrum"), this);
    m_audioModeBtn->setCheckable(true);
    m_audioModeBtn->setProperty("compact", true);
    m_audioModeBtn->setFixedHeight(24);
    m_audioModeBtn->setIcon(QIcon(QStringLiteral(":/icons/spectrum.svg")));
    m_audioModeBtn->setToolTip(QStringLiteral("<b>Audio Display</b><br>Toggle A1 between PCM Waveform and 64-bin FFT Spectrogram."));

    m_audioScrubBtn = new QPushButton(QStringLiteral("Audio Scrub"), this);
    m_audioScrubBtn->setCheckable(true);
    m_audioScrubBtn->setChecked(false);
    m_audioScrubBtn->setProperty("compact", true);
    m_audioScrubBtn->setFixedHeight(24);
    m_audioScrubBtn->setToolTip(QStringLiteral("<b>Audio Scrubbing</b> (Shift+S)<br>Play short audio grains while dragging the playhead or stepping frames."));

    auto* zoomOutBtn = new QPushButton(QStringLiteral("-"), this);
    zoomOutBtn->setProperty("compact", true);
    zoomOutBtn->setFixedSize(24, 24);
    zoomOutBtn->setToolTip(QStringLiteral("<b>Zoom Out</b> (-)"));

    auto* zoomInBtn = new QPushButton(QStringLiteral("+"), this);
    zoomInBtn->setProperty("compact", true);
    zoomInBtn->setFixedSize(24, 24);
    zoomInBtn->setToolTip(QStringLiteral("<b>Zoom In</b> (=)"));

    auto* zoomFitBtn = new QPushButton(QStringLiteral("Fit"), this);
    zoomFitBtn->setProperty("compact", true);
    zoomFitBtn->setFixedHeight(24);
    zoomFitBtn->setToolTip(QStringLiteral("<b>Zoom to Fit</b> (\\)"));

    headerBar->addWidget(m_toolStrip);
    headerBar->addWidget(makeHeaderDivider(this));
    headerBar->addWidget(m_snapBtn);
    headerBar->addWidget(m_quantModeBtn);
    headerBar->addWidget(m_followPlayheadBtn);
    headerBar->addWidget(makeHeaderDivider(this));
    headerBar->addWidget(editToolBtn);
    headerBar->addWidget(markerToolBtn);
    headerBar->addWidget(makeHeaderDivider(this));
    headerBar->addWidget(m_audioModeBtn);
    headerBar->addWidget(m_audioScrubBtn);
    headerBar->addStretch();
    headerBar->addWidget(zoomOutBtn);
    headerBar->addWidget(zoomInBtn);
    headerBar->addWidget(zoomFitBtn);

    // Full-width Timeline Canvas + Horizontal Zoom Scroll Bar
    m_canvas = new TimelineCanvasWidget(model, undoStack, this);
    m_zoomScrollBar = new TimelineZoomScrollBar(this);

    rootLayout->addLayout(headerBar);
    rootLayout->addWidget(m_canvas, 1);
    rootLayout->addWidget(m_zoomScrollBar);

    connect(m_snapBtn, &QPushButton::toggled, this, [this](bool checked) { m_canvas->setSnappingEnabled(checked); });
    connect(m_quantModeBtn, &QPushButton::clicked, this, [this]() {
        switch (m_quantizationMode) {
            case QuantizationMode::Centisecond10ms:
                setQuantizationMode(QuantizationMode::VideoFrame);
                break;
            case QuantizationMode::VideoFrame:
                setQuantizationMode(QuantizationMode::Keyframe);
                break;
            case QuantizationMode::Keyframe:
                setQuantizationMode(QuantizationMode::Centisecond10ms);
                break;
        }
    });
    connect(m_followPlayheadBtn, &QPushButton::toggled, this, &TimelinePanel::selectionFollowsPlayheadToggled);
    connect(m_audioModeBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_canvas->setAudioDisplayMode(checked ? AudioDisplayMode::Spectrogram : AudioDisplayMode::Waveform);
    });
    connect(m_audioScrubBtn, &QPushButton::toggled, this, &TimelinePanel::audioScrubbingToggled);

    connect(zoomOutBtn, &QPushButton::clicked, this, &TimelinePanel::zoomOut);
    connect(zoomInBtn, &QPushButton::clicked, this, &TimelinePanel::zoomIn);
    connect(zoomFitBtn, &QPushButton::clicked, this, &TimelinePanel::zoomToFit);

    connect(m_canvas, &TimelineCanvasWidget::playheadScrubbed, this, &TimelinePanel::playheadScrubbed);
    connect(m_canvas, &TimelineCanvasWidget::playheadScrubFinished, this, &TimelinePanel::playheadScrubFinished);
    connect(m_canvas, &TimelineCanvasWidget::followTargetLayerChanged, this, [this](int assLayer) {
        updateFollowButtonForKaraokeMode();
        emit followTargetLayerChanged(assLayer);
    });
    connect(m_canvas, &TimelineCanvasWidget::rowSelected, this, &TimelinePanel::rowSelected);
    connect(m_canvas, &TimelineCanvasWidget::clipDoubleClicked, this, &TimelinePanel::clipDoubleClicked);
    connect(m_canvas, &TimelineCanvasWidget::selectionChanged, this, &TimelinePanel::selectionChanged);
    connect(m_canvas, &TimelineCanvasWidget::razorSplitRequested, this, &TimelinePanel::razorSplitRequested);
    connect(m_canvas, &TimelineCanvasWidget::razorSplitAllRequested, this, &TimelinePanel::razorSplitAllRequested);
    connect(m_canvas, &TimelineCanvasWidget::karaokeBoundaryDragged, this, &TimelinePanel::karaokeBoundaryDragged);
    connect(m_canvas, &TimelineCanvasWidget::layerVisibilityChanged, this, &TimelinePanel::layerVisibilityChanged);
    connect(m_canvas, &TimelineCanvasWidget::deleteTrackRequested, this, &TimelinePanel::deleteTrackRequested);
    connect(m_canvas, &TimelineCanvasWidget::markerAddedAt, this, [this](int64_t ms) { addMarkerAt(ms); });
    connect(m_canvas, &TimelineCanvasWidget::markerMoved, this, &TimelinePanel::moveMarker);
    connect(m_canvas, &TimelineCanvasWidget::markerDeleted, this, &TimelinePanel::deleteMarkerAt);
    connect(m_canvas, &TimelineCanvasWidget::markerRenamed, this, &TimelinePanel::renameMarker);
    connect(m_canvas, &TimelineCanvasWidget::splitAtSingleMarkerRequested, this, &TimelinePanel::splitAtSingleMarkerRequested);
    connect(m_canvas, &TimelineCanvasWidget::clearAllMarkersRequested, this, &TimelinePanel::clearMarkers);
    connect(m_canvas, &TimelineCanvasWidget::viewRangeChanged, this, &TimelinePanel::syncScrollBar);
    connect(m_canvas, &TimelineCanvasWidget::clipInsertRequested, this, &TimelinePanel::clipInsertRequested);
    connect(m_canvas, &TimelineCanvasWidget::clipDuplicateRequested, this, &TimelinePanel::clipDuplicateRequested);
    connect(m_canvas, &TimelineCanvasWidget::clipDeleteRequested, this, &TimelinePanel::clipDeleteRequested);
    connect(m_canvas, &TimelineCanvasWidget::clipRippleDeleteRequested, this, &TimelinePanel::clipRippleDeleteRequested);
    connect(m_canvas, &TimelineCanvasWidget::clipToggleCommentRequested, this, &TimelinePanel::clipToggleCommentRequested);
    connect(m_canvas, &TimelineCanvasWidget::clipAssignStyleRequested, this, &TimelinePanel::clipAssignStyleRequested);
    connect(m_canvas, &TimelineCanvasWidget::clipSplitAtPlayheadRequested, this, &TimelinePanel::liveSplitAtPlayheadRequested);
    connect(m_canvas, &TimelineCanvasWidget::audioDisplayModeChanged, this, [this](AudioDisplayMode mode) {
        if (m_audioModeBtn) {
            const QSignalBlocker b(m_audioModeBtn);
            m_audioModeBtn->setChecked(mode == AudioDisplayMode::Spectrogram);
        }
    });
    connect(m_canvas, &TimelineCanvasWidget::snappingToggledRequested, this, &TimelinePanel::toggleSnapping);

    connect(m_zoomScrollBar, &TimelineZoomScrollBar::viewRangeRequested, this, [this](double startSec, double visSec) {
        m_canvas->setViewRange(startSec, visSec);
    });
    connect(m_zoomScrollBar, &TimelineZoomScrollBar::zoomToFitRequested, this, &TimelinePanel::zoomToFit);

    syncScrollBar();
}

void TimelinePanel::setSelectionModel(SubtitleSelectionModel* selectionModel) {
    if (m_canvas) {
        m_canvas->setSelectionModel(selectionModel);
    }
}

void TimelinePanel::setSelectedRow(int row) {
    if (m_canvas) {
        m_canvas->setSelectedRow(row);
    }
}

void TimelinePanel::setSelectedRows(const std::set<int>& rows, int primaryRow) {
    if (m_canvas) {
        m_canvas->setSelectedRows(rows, primaryRow);
    }
}

void TimelinePanel::setPlayheadMs(int64_t ms) {
    if (m_canvas) {
        m_canvas->setPlayheadMs(ms);
    }
}

int64_t TimelinePanel::playheadMs() const noexcept {
    return m_canvas ? m_canvas->playheadMs() : 0;
}

void TimelinePanel::ensureTimeVisible(int64_t ms) {
    if (m_canvas) {
        m_canvas->ensureTimeVisible(ms);
    }
}

void TimelinePanel::setTool(TimelineTool tool) {
    if (m_canvas) {
        m_canvas->setTool(tool);
    }
}

TimelineTool TimelinePanel::tool() const noexcept {
    return m_canvas ? m_canvas->tool() : TimelineTool::Select;
}

void TimelinePanel::setActiveAppTool(AppTool tool) {
    m_activeAppTool = tool;
    if (m_toolGroup) {
        const QSignalBlocker blocker(m_toolGroup);
        bool matched = false;
        for (size_t i = 0; i < kTimelineTools.size(); ++i) {
            if (kTimelineTools[i] == tool && m_toolButtons[i]) {
                m_toolGroup->setExclusive(true);
                m_toolButtons[i]->setChecked(true);
                matched = true;
                break;
            }
        }
        if (!matched) {
            if (auto* checked = m_toolGroup->checkedButton()) {
                m_toolGroup->setExclusive(false);
                checked->setChecked(false);
                m_toolGroup->setExclusive(true);
            }
        }
    }
    updateTrimMenuButtonState();
}

void TimelinePanel::updateToolTooltips(const KeymapRegistry& keymap) {
    for (size_t i = 0; i < kTimelineTools.size(); ++i) {
        const AppTool tool = kTimelineTools[i];
        const auto& meta = appToolMeta(tool);
        QString sc = keymap.shortcutHint(timelineShortcutAction(tool));
        if (sc.isEmpty()) {
            sc = QString::fromLatin1(meta.defaultShortcut);
        }
        if (m_toolButtons[i]) {
            m_toolButtons[i]->setToolTip(
                QStringLiteral("<b>%1</b> (%2)<br>%3")
                    .arg(QString::fromLatin1(meta.label),
                         sc,
                         QString::fromLatin1(meta.tooltip))
            );
        }
        const int trimIdx = secondaryTrimIndex(tool);
        if (trimIdx >= 0 && static_cast<size_t>(trimIdx) < m_trimMenuActions.size() && m_trimMenuActions[static_cast<size_t>(trimIdx)]) {
            m_trimMenuActions[static_cast<size_t>(trimIdx)]->setText(
                QStringLiteral("%1\t%2").arg(QString::fromLatin1(meta.label), sc)
            );
        }
    }
}

QPushButton* TimelinePanel::toolButton(AppTool tool) const noexcept {
    for (size_t i = 0; i < kTimelineTools.size(); ++i) {
        if (kTimelineTools[i] == tool) {
            return m_toolButtons[i];
        }
    }
    return nullptr;
}

void TimelinePanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const int w = event ? event->size().width() : width();
    const int h = event ? event->size().height() : height();
    updateTrimToolCollapse(w);
    clampAudioLaneForHeight(h);
}

void TimelinePanel::updateTrimToolCollapse(int panelWidth) {
    const bool collapse = panelWidth < kTrimCollapseWidthThreshold;
    if (collapse == m_trimToolsCollapsed) {
        return;
    }
    m_trimToolsCollapsed = collapse;
    for (size_t i = 0; i < kTimelineTools.size(); ++i) {
        if (isSecondaryTrimTool(kTimelineTools[i]) && m_toolButtons[i]) {
            m_toolButtons[i]->setVisible(!collapse);
        }
    }
    if (m_trimMenuBtn) {
        m_trimMenuBtn->setVisible(collapse);
    }
    updateTrimMenuButtonState();
}

void TimelinePanel::updateTrimMenuButtonState() {
    const int activeTrimIdx = secondaryTrimIndex(m_activeAppTool);
    for (size_t i = 0; i < m_trimMenuActions.size(); ++i) {
        if (m_trimMenuActions[i]) {
            const QSignalBlocker b(m_trimMenuActions[i]);
            m_trimMenuActions[i]->setChecked(static_cast<int>(i) == activeTrimIdx);
        }
    }
    if (m_trimMenuBtn) {
        const QSignalBlocker b(m_trimMenuBtn);
        m_trimMenuBtn->setChecked(activeTrimIdx >= 0);
        if (activeTrimIdx >= 0) {
            const auto& meta = appToolMeta(m_activeAppTool);
            m_trimMenuBtn->setIcon(QIcon(QString::fromLatin1(meta.iconResource)));
        } else {
            m_trimMenuBtn->setIcon(QIcon(QString::fromLatin1(appToolMeta(AppTool::TrackSelectForward).iconResource)));
        }
    }
}

void TimelinePanel::clampAudioLaneForHeight(int panelHeight) {
    if (!m_canvas) {
        return;
    }
    const int current = m_canvas->audioLaneHeight();
    if (panelHeight > 0 && panelHeight < kCompactAudioLaneHeightThreshold) {
        if (m_unclampedAudioLaneHeight < 0) {
            m_unclampedAudioLaneHeight = current;
        }
        if (current > kCompactAudioLaneMaxHeight) {
            m_canvas->setAudioLaneHeight(kCompactAudioLaneMaxHeight);
        }
    } else if (m_unclampedAudioLaneHeight >= 0) {
        const int restore = m_unclampedAudioLaneHeight;
        m_unclampedAudioLaneHeight = -1;
        if (current == kCompactAudioLaneMaxHeight && restore > kCompactAudioLaneMaxHeight) {
            m_canvas->setAudioLaneHeight(restore);
        }
    }
}

void TimelinePanel::setSnappingEnabled(bool enabled) {
    if (m_snapBtn) {
        const QSignalBlocker b(m_snapBtn);
        m_snapBtn->setChecked(enabled);
    }
    if (m_canvas) {
        m_canvas->setSnappingEnabled(enabled);
    }
}

void TimelinePanel::toggleSnapping() {
    if (m_canvas) {
        setSnappingEnabled(!m_canvas->isSnappingEnabled());
    }
}

void TimelinePanel::setQuantizationMode(QuantizationMode mode) {
    if (m_quantizationMode == mode && m_quantModeBtn) {
        return;
    }
    m_quantizationMode = mode;
    if (m_quantModeBtn) {
        switch (mode) {
            case QuantizationMode::Centisecond10ms:
                m_quantModeBtn->setText(QStringLiteral("10ms CS"));
                m_quantModeBtn->setToolTip(QStringLiteral("<b>Quantization: 10ms Centisecond</b><br>Click to cycle: 10ms CS → Frame → Keyframe"));
                break;
            case QuantizationMode::VideoFrame:
                m_quantModeBtn->setText(QStringLiteral("Frame"));
                m_quantModeBtn->setToolTip(QStringLiteral("<b>Quantization: Video Frame</b><br>Click to cycle: 10ms CS → Frame → Keyframe"));
                break;
            case QuantizationMode::Keyframe:
                m_quantModeBtn->setText(QStringLiteral("Keyframe"));
                m_quantModeBtn->setToolTip(QStringLiteral("<b>Quantization: Keyframe</b><br>Click to cycle: 10ms CS → Frame → Keyframe"));
                break;
        }
    }
    emit quantizationModeChanged(mode);
}

void TimelinePanel::setSelectionFollowsPlayhead(bool enabled) {
    if (m_followPlayheadBtn) {
        const QSignalBlocker b(m_followPlayheadBtn);
        m_followPlayheadBtn->setChecked(enabled);
    }
    m_savedFollowBeforeKaraoke = enabled;
}

bool TimelinePanel::isSelectionFollowsPlayhead() const noexcept {
    return m_followPlayheadBtn && m_followPlayheadBtn->isChecked();
}

void TimelinePanel::setFollowTargetLayer(int assLayer) {
    if (m_canvas) {
        m_canvas->setFollowTargetLayer(assLayer);
    }
}

int TimelinePanel::followTargetLayer() const noexcept {
    return m_canvas ? m_canvas->followTargetLayer() : -1;
}

void TimelinePanel::setClipCollisionMode(core::ClipCollisionMode mode) {
    if (m_canvas) {
        m_canvas->setClipCollisionMode(mode);
    }
}

core::ClipCollisionMode TimelinePanel::clipCollisionMode() const noexcept {
    return m_canvas ? m_canvas->clipCollisionMode() : core::ClipCollisionMode::MoveToOtherTrack;
}

void TimelinePanel::setAudioScrubbingEnabled(bool enabled) {
    if (m_audioScrubBtn) {
        const QSignalBlocker b(m_audioScrubBtn);
        m_audioScrubBtn->setChecked(enabled);
    }
}

bool TimelinePanel::isAudioScrubbingEnabled() const noexcept {
    return m_audioScrubBtn && m_audioScrubBtn->isChecked();
}

void TimelinePanel::setAudioAnalysis(std::shared_ptr<media::AudioAnalysisData> data) {
    if (m_canvas) {
        m_canvas->setAudioAnalysis(std::move(data));
    }
}

void TimelinePanel::setLoopRange(int64_t inMs, int64_t outMs) {
    if (m_canvas) {
        m_canvas->setLoopRange(inMs, outMs);
    }
}

void TimelinePanel::addMarkerAt(int64_t ms, const QString& label) {
    m_markers.push_back(TimelineMarker{std::max<int64_t>(0, ms), label, QString(), QColor(88, 206, 138)});
    std::sort(m_markers.begin(), m_markers.end(), [](const TimelineMarker& a, const TimelineMarker& b) {
        return a.timeMs < b.timeMs;
    });
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
    emit markersChanged();
}

void TimelinePanel::setMarkers(std::vector<TimelineMarker> markers) {
    for (auto& m : markers) {
        m.timeMs = std::max<int64_t>(0, m.timeMs);
        if (!m.color.isValid()) {
            m.color = QColor(88, 206, 138);
        }
    }
    std::sort(markers.begin(), markers.end(), [](const TimelineMarker& a, const TimelineMarker& b) {
        return a.timeMs < b.timeMs;
    });
    m_markers = std::move(markers);
    if (m_canvas) {
        m_canvas->clearSelectedMarker();
        m_canvas->setMarkers(m_markers);
    }
}

bool TimelinePanel::deleteSelectedMarker() {
    if (!m_canvas) {
        return false;
    }
    const int idx = m_canvas->selectedMarkerIndex();
    if (idx < 0 || static_cast<size_t>(idx) >= m_markers.size()) {
        return false;
    }
    return deleteMarkerAt(idx);
}

bool TimelinePanel::deleteMarkerAt(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return false;
    }
    m_markers.erase(m_markers.begin() + index);
    if (m_canvas) {
        m_canvas->clearSelectedMarker();
        m_canvas->setMarkers(m_markers);
    }
    emit markersChanged();
    return true;
}

bool TimelinePanel::deleteMarkerNear(int64_t ms, int64_t toleranceMs) {
    int bestIdx = -1;
    int64_t bestDist = toleranceMs + 1;
    for (size_t i = 0; i < m_markers.size(); ++i) {
        const int64_t d = std::abs(m_markers[i].timeMs - ms);
        if (d < bestDist) {
            bestDist = d;
            bestIdx = static_cast<int>(i);
        }
    }
    return (bestIdx >= 0) ? deleteMarkerAt(bestIdx) : false;
}

void TimelinePanel::moveMarker(int index, int64_t newMs) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    const bool wasSelected = m_canvas && (m_canvas->selectedMarkerIndex() == index);
    TimelineMarker moved = m_markers[static_cast<size_t>(index)];
    moved.timeMs = std::max<int64_t>(0, newMs);
    m_markers.erase(m_markers.begin() + index);
    auto insertIt = std::upper_bound(
        m_markers.begin(),
        m_markers.end(),
        moved.timeMs,
        [](int64_t t, const TimelineMarker& m) { return t < m.timeMs; }
    );
    const int newIdx = static_cast<int>(std::distance(m_markers.begin(), insertIt));
    m_markers.insert(insertIt, std::move(moved));
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
        if (wasSelected) {
            m_canvas->setSelectedMarkerIndex(newIdx);
        }
    }
    emit markersChanged();
}

void TimelinePanel::renameMarker(int index, const QString& label) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].label = label;
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
    emit markersChanged();
}

void TimelinePanel::setMarkerColor(int index, const QColor& color) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].color = color.isValid() ? color : QColor(88, 206, 138);
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
    emit markersChanged();
}

void TimelinePanel::setMarkerComment(int index, const QString& comment) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].comment = comment;
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
    emit markersChanged();
}

void TimelinePanel::jumpToNextMarker() {
    if (m_markers.empty() || !m_canvas) {
        return;
    }
    const int64_t cur = m_canvas->playheadMs();
    for (size_t i = 0; i < m_markers.size(); ++i) {
        if (m_markers[i].timeMs > cur + 1) {
            m_canvas->setSelectedMarkerIndex(static_cast<int>(i));
            m_canvas->setPlayheadMs(m_markers[i].timeMs);
            emit playheadScrubbed(m_markers[i].timeMs);
            emit playheadScrubFinished(m_markers[i].timeMs);
            return;
        }
    }
}

void TimelinePanel::jumpToPrevMarker() {
    if (m_markers.empty() || !m_canvas) {
        return;
    }
    const int64_t cur = m_canvas->playheadMs();
    for (int i = static_cast<int>(m_markers.size()) - 1; i >= 0; --i) {
        if (m_markers[static_cast<size_t>(i)].timeMs < cur - 1) {
            m_canvas->setSelectedMarkerIndex(i);
            m_canvas->setPlayheadMs(m_markers[static_cast<size_t>(i)].timeMs);
            emit playheadScrubbed(m_markers[static_cast<size_t>(i)].timeMs);
            emit playheadScrubFinished(m_markers[static_cast<size_t>(i)].timeMs);
            return;
        }
    }
}

void TimelinePanel::clearMarkers() {
    const bool hadMarkers = !m_markers.empty();
    m_markers.clear();
    if (m_canvas) {
        m_canvas->clearSelectedMarker();
        m_canvas->setMarkers(m_markers);
    }
    if (hadMarkers) {
        emit markersChanged();
    }
}

std::vector<int64_t> TimelinePanel::markersMs() const {
    std::vector<int64_t> out;
    out.reserve(m_markers.size());
    for (const auto& m : m_markers) {
        out.push_back(m.timeMs);
    }
    return out;
}

void TimelinePanel::updateFollowButtonForKaraokeMode() {
    if (!m_followPlayheadBtn) {
        return;
    }
    if (m_karaokeTapMode) {
        m_savedFollowBeforeKaraoke = m_followPlayheadBtn->isChecked();
        m_followPlayheadBtn->setText(QStringLiteral("Follow: Karaoke"));
        m_followPlayheadBtn->setEnabled(false);
        m_followPlayheadBtn->setToolTip(QStringLiteral(
            "<b>Karaoke Auto-Advance Active</b><br>"
            "Row tracking is managed by Karaoke Mode while active. Exit Karaoke Mode (Esc) to use manual Follow."
        ));
    } else {
        const int pinned = m_canvas ? m_canvas->followTargetLayer() : -1;
        m_followPlayheadBtn->setText(pinned >= 0 ? QStringLiteral("Follow L%1").arg(pinned) : QStringLiteral("Follow"));
        m_followPlayheadBtn->setEnabled(true);
        const QSignalBlocker b(m_followPlayheadBtn);
        m_followPlayheadBtn->setChecked(m_savedFollowBeforeKaraoke);
        m_followPlayheadBtn->setToolTip(QStringLiteral(
            "<b>Selection Follows Playhead</b><br>"
            "Automatically select the subtitle clip under the playhead during scrub or playback.<br>"
            "Click any subtitle track header to follow only that track (click again for default)."
        ));
    }
}

void TimelinePanel::setKaraokeTapMode(bool enabled) {
    if (m_karaokeTapMode == enabled) {
        return;
    }
    m_karaokeTapMode = enabled;
    updateFollowButtonForKaraokeMode();
    if (!enabled && m_canvas) {
        m_canvas->setKaraokeTapMarkers({}, {});
    }
}

void TimelinePanel::updateKaraokeHud(const core::KaraokeTapSession& session) {
    if (!m_canvas) {
        return;
    }
    if (!session.isActive()) {
        m_canvas->setKaraokeTapMarkers({}, {});
        return;
    }
    std::vector<int64_t> tapsMs;
    tapsMs.reserve(session.tapTimes().size());
    for (const auto& t : session.tapTimes()) {
        tapsMs.push_back(t.milliseconds());
    }
    m_canvas->setKaraokeTapMarkers(tapsMs, session.syllables());
}

void TimelinePanel::zoomIn() {
    if (m_canvas) m_canvas->zoomIn();
}

void TimelinePanel::zoomOut() {
    if (m_canvas) m_canvas->zoomOut();
}

void TimelinePanel::zoomToFit() {
    if (m_canvas) m_canvas->zoomToFit();
}

void TimelinePanel::zoomToTimeRange(int64_t startMs, int64_t endMs) {
    if (!m_canvas) {
        return;
    }
    const int64_t s = std::max<int64_t>(0, startMs);
    const int64_t e = std::max<int64_t>(s + 400, endMs);
    const double padSec = std::max(0.35, static_cast<double>(e - s) / 1000.0 * 0.18);
    const double viewStart = std::max(0.0, static_cast<double>(s) / 1000.0 - padSec);
    const double visSec = std::max(1.0, static_cast<double>(e - s) / 1000.0 + padSec * 2.0);
    m_canvas->setViewRange(viewStart, visSec);
}

void TimelinePanel::cancelActiveDrag() {
    if (m_canvas) m_canvas->cancelActiveDrag();
}

bool TimelinePanel::isDragging() const noexcept {
    return m_canvas && m_canvas->isDragging();
}

bool TimelinePanel::isDraggingClipsOrMarquee() const noexcept {
    return m_canvas && m_canvas->isDraggingClipsOrMarquee();
}

bool TimelinePanel::isScrubbingPlayhead() const noexcept {
    return m_canvas && m_canvas->isScrubbingPlayhead();
}

void TimelinePanel::syncScrollBar() {
    if (!m_canvas || !m_zoomScrollBar) {
        return;
    }
    const QSignalBlocker b(m_zoomScrollBar);
    m_zoomScrollBar->setViewRange(
        m_canvas->totalTimelineSeconds(),
        m_canvas->viewStartSeconds(),
        m_canvas->visibleTimelineSeconds()
    );
}

} // namespace aegicut::ui

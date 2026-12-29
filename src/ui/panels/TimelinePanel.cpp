#include "ui/panels/TimelinePanel.hpp"

#include <QButtonGroup>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace aegicut::ui {

namespace {

QFrame* makeHeaderDivider(QWidget* parent) {
    auto* sep = new QFrame(parent);
    sep->setObjectName(QStringLiteral("toolbarDivider"));
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedWidth(1);
    sep->setFixedHeight(18);
    return sep;
}

QPushButton* makeToolPaletteButton(
    const QString& iconPath,
    const QString& fallbackGlyph,
    const QString& tooltipHtml,
    QWidget* parent
) {
    auto* btn = new QPushButton(parent);
    btn->setProperty("toolPalette", true);
    btn->setCheckable(true);
    btn->setFixedSize(24, 24);
    btn->setToolTip(tooltipHtml);
    btn->setFocusPolicy(Qt::NoFocus);
    const QIcon icon(iconPath);
    if (!icon.isNull()) {
        btn->setIcon(icon);
        btn->setIconSize(QSize(15, 15));
    } else {
        btn->setText(fallbackGlyph);
    }
    return btn;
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

    m_snapBtn = new QPushButton(QStringLiteral("Snap"), this);
    m_snapBtn->setCheckable(true);
    m_snapBtn->setChecked(true);
    m_snapBtn->setProperty("compact", true);
    m_snapBtn->setFixedHeight(24);
    m_snapBtn->setIcon(QIcon(QStringLiteral(":/icons/snap.svg")));
    m_snapBtn->setToolTip(QStringLiteral("<b>Magnetic Snapping</b> (S)<br>Snap clips to playhead, keyframes, markers, and edges."));

    m_followPlayheadBtn = new QPushButton(QStringLiteral("Follow"), this);
    m_followPlayheadBtn->setCheckable(true);
    m_followPlayheadBtn->setChecked(false);
    m_followPlayheadBtn->setProperty("compact", true);
    m_followPlayheadBtn->setFixedHeight(24);
    m_followPlayheadBtn->setMinimumWidth(92);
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

    headerBar->addWidget(m_snapBtn);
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

    // Body: Left Premiere Vertical Tools Palette + Right (Canvas + Zoom Scroll Bar)
    auto* bodyRow = new QHBoxLayout();
    bodyRow->setContentsMargins(0, 0, 0, 0);
    bodyRow->setSpacing(4);

    auto* toolsFrame = new QFrame(this);
    toolsFrame->setObjectName(QStringLiteral("toolsPalette"));
    toolsFrame->setFixedWidth(58);
    auto* toolsOuter = new QVBoxLayout(toolsFrame);
    toolsOuter->setContentsMargins(3, 4, 3, 4);
    toolsOuter->setSpacing(0);
    auto* toolsLayout = new QGridLayout();
    toolsLayout->setContentsMargins(0, 0, 0, 0);
    toolsLayout->setHorizontalSpacing(3);
    toolsLayout->setVerticalSpacing(3);

    auto* toolGroup = new QButtonGroup(this);
    toolGroup->setExclusive(true);

    m_selectBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-select.svg"), QStringLiteral("V"),
        QStringLiteral("<b>Selection Tool</b> (V)<br>Select, move, trim edges, Alt+Drag to duplicate, or marquee-select clips."),
        toolsFrame
    );
    m_selectBtn->setChecked(true);

    m_trackSelectBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-track-select.svg"), QStringLiteral("»"),
        QStringLiteral("<b>Track Select Forward</b> (A)<br>Select clicked clip and all downstream clips (Shift = single layer, Alt = backward)."),
        toolsFrame
    );

    m_trackSelectBackBtn = makeToolPaletteButton(
        QString(), QStringLiteral("«"),
        QStringLiteral("<b>Track Select Backward</b> (Shift+A)<br>Select clicked clip and all upstream clips to the left (Shift = single layer, Alt = forward)."),
        toolsFrame
    );

    m_rippleBtn = makeToolPaletteButton(
        QString(), QStringLiteral("B"),
        QStringLiteral("<b>Ripple Edit Tool</b> (B)<br>Trim clip edge and ripple downstream clips automatically without gaps or overlaps."),
        toolsFrame
    );

    m_rollingBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-rolling.svg"), QStringLiteral("N"),
        QStringLiteral("<b>Rolling Edit Tool</b> (N)<br>Drag a shared boundary between two adjacent subtitles simultaneously without creating gaps."),
        toolsFrame
    );

    m_razorBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-razor.svg"), QStringLiteral("C"),
        QStringLiteral("<b>Razor Tool</b> (C)<br>Click any clip to split it (Shift+Click slices all unlocked tracks)."),
        toolsFrame
    );

    m_slideBtn = makeToolPaletteButton(
        QString(), QStringLiteral("U"),
        QStringLiteral("<b>Slide Tool</b> (U)<br>Move a clip left/right while automatically trimming neighboring clip edges to compensate."),
        toolsFrame
    );

    m_handBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-hand.svg"), QStringLiteral("H"),
        QStringLiteral("<b>Hand Tool</b> (H)<br>Drag to pan timeline horizontally and vertically (or hold Middle Mouse)."),
        toolsFrame
    );

    m_zoomToolBtn = makeToolPaletteButton(
        QStringLiteral(":/icons/tool-zoom.svg"), QStringLiteral("Z"),
        QStringLiteral("<b>Zoom Tool</b> (Z)<br>Click to zoom in, Alt+Click to zoom out, or drag a region to zoom to fit."),
        toolsFrame
    );

    toolGroup->addButton(m_selectBtn);
    toolGroup->addButton(m_trackSelectBtn);
    toolGroup->addButton(m_trackSelectBackBtn);
    toolGroup->addButton(m_rippleBtn);
    toolGroup->addButton(m_rollingBtn);
    toolGroup->addButton(m_razorBtn);
    toolGroup->addButton(m_slideBtn);
    toolGroup->addButton(m_handBtn);
    toolGroup->addButton(m_zoomToolBtn);

    // Compact 2-column Premiere-style grid (5 rows x 2 cols = ~136px min height instead of 292px)
    toolsLayout->addWidget(m_selectBtn,          0, 0);
    toolsLayout->addWidget(m_trackSelectBtn,     0, 1);
    toolsLayout->addWidget(m_trackSelectBackBtn, 1, 0);
    toolsLayout->addWidget(m_rippleBtn,          1, 1);
    toolsLayout->addWidget(m_rollingBtn,         2, 0);
    toolsLayout->addWidget(m_razorBtn,           2, 1);
    toolsLayout->addWidget(m_slideBtn,           3, 0);
    toolsLayout->addWidget(m_handBtn,            3, 1);
    toolsLayout->addWidget(m_zoomToolBtn,        4, 0);
    toolsOuter->addLayout(toolsLayout);
    toolsOuter->addStretch();

    auto* canvasCol = new QVBoxLayout();
    canvasCol->setContentsMargins(0, 0, 0, 0);
    canvasCol->setSpacing(3);

    m_canvas = new TimelineCanvasWidget(model, undoStack, this);
    m_zoomScrollBar = new TimelineZoomScrollBar(this);

    canvasCol->addWidget(m_canvas, 1);
    canvasCol->addWidget(m_zoomScrollBar);

    bodyRow->addWidget(toolsFrame);
    bodyRow->addLayout(canvasCol, 1);

    rootLayout->addLayout(headerBar);
    rootLayout->addLayout(bodyRow, 1);

    connect(m_selectBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Select); });
    connect(m_trackSelectBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::TrackSelectForward); });
    connect(m_trackSelectBackBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::TrackSelectBackward); });
    connect(m_rippleBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::RippleEdit); });
    connect(m_rollingBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::RollingEdit); });
    connect(m_razorBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Razor); });
    connect(m_slideBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Slide); });
    connect(m_handBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Hand); });
    connect(m_zoomToolBtn, &QPushButton::clicked, this, [this]() { setTool(TimelineTool::Zoom); });

    connect(m_snapBtn, &QPushButton::toggled, this, [this](bool checked) { m_canvas->setSnappingEnabled(checked); });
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
    if (m_selectBtn && m_trackSelectBtn && m_trackSelectBackBtn && m_rippleBtn &&
        m_rollingBtn && m_razorBtn && m_slideBtn && m_handBtn && m_zoomToolBtn) {
        const QSignalBlocker b1(m_selectBtn);
        const QSignalBlocker b2(m_trackSelectBtn);
        const QSignalBlocker b2b(m_trackSelectBackBtn);
        const QSignalBlocker bRip(m_rippleBtn);
        const QSignalBlocker b3(m_rollingBtn);
        const QSignalBlocker b4(m_razorBtn);
        const QSignalBlocker bSlide(m_slideBtn);
        const QSignalBlocker b5(m_handBtn);
        const QSignalBlocker b6(m_zoomToolBtn);
        m_selectBtn->setChecked(tool == TimelineTool::Select);
        m_trackSelectBtn->setChecked(tool == TimelineTool::TrackSelectForward);
        m_trackSelectBackBtn->setChecked(tool == TimelineTool::TrackSelectBackward);
        m_rippleBtn->setChecked(tool == TimelineTool::RippleEdit);
        m_rollingBtn->setChecked(tool == TimelineTool::RollingEdit);
        m_razorBtn->setChecked(tool == TimelineTool::Razor);
        m_slideBtn->setChecked(tool == TimelineTool::Slide);
        m_handBtn->setChecked(tool == TimelineTool::Hand);
        m_zoomToolBtn->setChecked(tool == TimelineTool::Zoom);
    }
    if (m_canvas) {
        m_canvas->setTool(tool);
    }
}

TimelineTool TimelinePanel::tool() const noexcept {
    return m_canvas ? m_canvas->tool() : TimelineTool::Select;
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
}

void TimelinePanel::renameMarker(int index, const QString& label) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].label = label;
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
}

void TimelinePanel::setMarkerColor(int index, const QColor& color) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].color = color.isValid() ? color : QColor(88, 206, 138);
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
}

void TimelinePanel::setMarkerComment(int index, const QString& comment) {
    if (index < 0 || static_cast<size_t>(index) >= m_markers.size()) {
        return;
    }
    m_markers[static_cast<size_t>(index)].comment = comment;
    if (m_canvas) {
        m_canvas->setMarkers(m_markers);
    }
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
    m_markers.clear();
    if (m_canvas) {
        m_canvas->clearSelectedMarker();
        m_canvas->setMarkers(m_markers);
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

void TimelinePanel::setAudioSyncWorkbench(AudioSyncWorkbenchPanel* workbench) {
    m_audioSyncWorkbench = workbench;
    if (!m_audioSyncWorkbench) {
        return;
    }
    m_audioSyncWorkbench->setTapModeActive(m_karaokeTapMode);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::tapModeToggled, this, [this](bool enabled) {
        if (m_karaokeTapMode != enabled) {
            setKaraokeTapMode(enabled);
            emit karaokeTapModeToggled(enabled);
        }
    });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::tagTypeChanged, this, &TimelinePanel::karaokeTagTypeChanged);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::anchorStartToggled, this, &TimelinePanel::karaokeAnchorStartToggled);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::autoSyllabifyRequested, this, [this](bool) {
        emit karaokeAutoSyllabifyRequested();
    });
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::customSplitApplied, this, &TimelinePanel::karaokeCustomSplitApplied);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::syllableChipClicked, this, &TimelinePanel::karaokeSyllableChipClicked);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::tapNowRequested, this, &TimelinePanel::karaokeTapRequested);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::undoTapRequested, this, &TimelinePanel::karaokeUndoTapRequested);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::clearTapsRequested, this, &TimelinePanel::karaokeClearTapsRequested);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::stripTagsRequested, this, &TimelinePanel::karaokeStripTagsRequested);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::shiftTimingRequested, this, &TimelinePanel::karaokeShiftTimingRequested);
    connect(m_audioSyncWorkbench, &AudioSyncWorkbenchPanel::finalizeRequested, this, &TimelinePanel::karaokeFinalizeRequested);
}

void TimelinePanel::setKaraokeTapMode(bool enabled) {
    if (m_karaokeTapMode == enabled) {
        return;
    }
    m_karaokeTapMode = enabled;
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setTapModeActive(enabled);
    }
    updateFollowButtonForKaraokeMode();
    if (!enabled && m_canvas) {
        m_canvas->setKaraokeTapMarkers({}, {});
    }
}

void TimelinePanel::updateKaraokeHud(const core::KaraokeTapSession& session) {
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->updateFromSession(session);
    }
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

core::KaraokeTagType TimelinePanel::selectedKaraokeTagType() const {
    return m_audioSyncWorkbench ? m_audioSyncWorkbench->selectedTagType() : core::KaraokeTagType::Kf;
}

void TimelinePanel::setSelectedKaraokeTagType(core::KaraokeTagType type) {
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setSelectedTagType(type);
    }
}

bool TimelinePanel::isKaraokeAnchorStartEnabled() const noexcept {
    return !m_audioSyncWorkbench || m_audioSyncWorkbench->isAnchorStartEnabled();
}

void TimelinePanel::setKaraokeAnchorStartEnabled(bool enabled) {
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setAnchorStartEnabled(enabled);
    }
}

int TimelinePanel::karaokeLatencyOffsetMs() const noexcept {
    return m_audioSyncWorkbench ? m_audioSyncWorkbench->latencyOffsetMs() : -80;
}

void TimelinePanel::setKaraokeLatencyOffsetMs(int offsetMs) {
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->setLatencyOffsetMs(offsetMs);
    }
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

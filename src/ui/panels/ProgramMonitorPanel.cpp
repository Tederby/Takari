#include "ui/panels/ProgramMonitorPanel.hpp"
#include "ui/app/KeymapRegistry.hpp"

#include "core/AssTime.hpp"

#include <QAbstractItemView>
#include <QClipboard>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QIcon>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStringList>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

namespace {

class MonitorGuidesOverlay final : public QWidget {
public:
    explicit MonitorGuidesOverlay(QWidget* parent = nullptr)
        : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setVisible(false);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        const int w = width();
        const int h = height();
        if (w <= 0 || h <= 0) return;

        // Rule-of-thirds and center crosshair guides
        QPen guidePen(QColor(0, 210, 255, 110), 1.0, Qt::DashLine);
        p.setPen(guidePen);
        p.drawLine(w / 2, 0, w / 2, h);
        p.drawLine(0, h / 2, w, h / 2);

        QPen thirdPen(QColor(255, 255, 255, 55), 1.0, Qt::DotLine);
        p.setPen(thirdPen);
        p.drawLine(w / 3, 0, w / 3, h);
        p.drawLine((w * 2) / 3, 0, (w * 2) / 3, h);
        p.drawLine(0, h / 3, w, h / 3);
        p.drawLine(0, (h * 2) / 3, w, (h * 2) / 3);

        // Edge tick rulers
        p.setPen(QColor(220, 228, 240, 140));
        constexpr int kMajor = 20;
        for (int i = 1; i < kMajor; ++i) {
            const int x = (w * i) / kMajor;
            const int tickH = (i % 5 == 0) ? 10 : 5;
            p.drawLine(x, 0, x, tickH);
            const int y = (h * i) / kMajor;
            const int tickW = (i % 5 == 0) ? 10 : 5;
            p.drawLine(0, y, tickW, y);
        }
    }
};

constexpr int kVisualRailWidth = 30;
constexpr int kVisualRailBtnSize = 24;

constexpr std::array<AppTool, 6> kMonitorVisualTools{{
    AppTool::VisualPosition,
    AppTool::VisualScale,
    AppTool::VisualRotateOrigin,
    AppTool::VisualRectClip,
    AppTool::VisualEyedropper,
    AppTool::Hand,
}};

ShortcutAction monitorShortcutAction(AppTool tool) noexcept {
    switch (tool) {
        case AppTool::VisualPosition: return ShortcutAction::ToolVisualPosition;
        case AppTool::VisualScale: return ShortcutAction::ToolVisualScale;
        case AppTool::VisualRotateOrigin: return ShortcutAction::ToolVisualRotateOrigin;
        case AppTool::VisualRectClip: return ShortcutAction::ToolVisualRectClip;
        case AppTool::VisualEyedropper: return ShortcutAction::ToolVisualEyedropper;
        case AppTool::Hand: return ShortcutAction::ToolHand;
        default: return ShortcutAction::ToolVisualPosition;
    }
}

QString formatAudioTrackLabel(const media::AudioTrackInfo& track) {
    QString label = QStringLiteral("A%1").arg(track.mpvTrackId);
    if (!track.language.isEmpty()) {
        label += QStringLiteral(": %1").arg(track.language);
    }
    if (!track.title.isEmpty()) {
        label += QStringLiteral(" - %1").arg(track.title);
    }
    QStringList tech;
    if (!track.codecName.isEmpty()) {
        tech.push_back(track.codecName.toUpper());
    }
    if (track.channels > 0) {
        tech.push_back(QStringLiteral("%1ch").arg(track.channels));
    }
    if (!tech.isEmpty()) {
        label += QStringLiteral(" (%1)").arg(tech.join(QStringLiteral(" ")));
    }
    return label;
}

} // namespace

// ---------------- MonitorScrubBar ----------------

MonitorScrubBar::MonitorScrubBar(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(20);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Program Monitor Timeline — click or drag to scrub full sequence independently of Timeline zoom"));
}

void MonitorScrubBar::setDurationMs(int64_t durationMs) {
    m_durationMs = std::max<int64_t>(1000, durationMs);
    update();
}

void MonitorScrubBar::setPositionMs(int64_t positionMs) {
    m_positionMs = std::clamp<int64_t>(positionMs, 0, std::max(m_durationMs, positionMs));
    update();
}

void MonitorScrubBar::setLoopRange(int64_t inMs, int64_t outMs) {
    m_loopInMs = inMs;
    m_loopOutMs = outMs;
    update();
}

int64_t MonitorScrubBar::xToMs(int x) const noexcept {
    constexpr int kPad = 8;
    const int trackW = std::max(1, width() - kPad * 2);
    const double frac = std::clamp(static_cast<double>(x - kPad) / static_cast<double>(trackW), 0.0, 1.0);
    return static_cast<int64_t>(std::llround(frac * static_cast<double>(m_durationMs)));
}

int MonitorScrubBar::msToX(int64_t ms) const noexcept {
    constexpr int kPad = 8;
    const int trackW = std::max(1, width() - kPad * 2);
    const double frac = std::clamp(static_cast<double>(ms) / static_cast<double>(std::max<int64_t>(1, m_durationMs)), 0.0, 1.0);
    return kPad + static_cast<int>(std::lround(frac * static_cast<double>(trackW)));
}

void MonitorScrubBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    constexpr int kPad = 8;
    const int trackW = std::max(1, width() - kPad * 2);
    const int cy = height() / 2;

    // Background trough
    p.setPen(QColor(45, 49, 66));
    p.setBrush(QColor(19, 20, 26));
    p.drawRoundedRect(QRectF(kPad, cy - 3.0, trackW, 6.0), 3.0, 3.0);

    // Subtle quarter tick marks
    p.setPen(QColor(56, 62, 82));
    for (int i = 1; i < 4; ++i) {
        const int tx = kPad + (trackW * i) / 4;
        p.drawLine(tx, cy - 6, tx, cy - 3);
    }

    // Loop In/Out range
    if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs) {
        const int lx1 = msToX(m_loopInMs);
        const int lx2 = msToX(m_loopOutMs);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 178, 36, 95));
        p.drawRoundedRect(QRectF(lx1, cy - 3.0, std::max(2, lx2 - lx1), 6.0), 2.0, 2.0);
    }

    // Played progress fill
    const int px = msToX(m_positionMs);
    if (px > kPad) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(59, 142, 234, 170));
        p.drawRoundedRect(QRectF(kPad, cy - 3.0, px - kPad, 6.0), 3.0, 3.0);
    }

    // Takari Amber playhead handle
    p.setPen(QPen(QColor(23, 24, 31), 1.2));
    p.setBrush(QColor(255, 178, 36));
    const QPolygonF head({
        QPointF(px - 5.0, 2.0),
        QPointF(px + 5.0, 2.0),
        QPointF(px + 5.0, 9.0),
        QPointF(px, 16.0),
        QPointF(px - 5.0, 9.0)
    });
    p.drawPolygon(head);
}

void MonitorScrubBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        const int64_t ms = xToMs(event->position().toPoint().x());
        m_positionMs = ms;
        update();
        emit seekRequested(ms);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void MonitorScrubBar::mouseMoveEvent(QMouseEvent* event) {
    const int x = event->position().toPoint().x();
    const int64_t hoverMs = xToMs(x);
    if (m_dragging) {
        m_positionMs = hoverMs;
        update();
        emit seekRequested(hoverMs);
        event->accept();
        return;
    }
    setToolTip(QStringLiteral("Seek to %1").arg(QString::fromStdString(core::AssTime(hoverMs).toString())));
}

void MonitorScrubBar::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

// ---------------- ProgramMonitorPanel ----------------

ProgramMonitorPanel::ProgramMonitorPanel(QWidget* parent)
    : QWidget(parent) {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(6, 6, 6, 6);
    rootLayout->setSpacing(6);

    // Top HUD bar — fixed/ignored-min-width badges so digit/text updates NEVER resize ProgramMonitor
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);
    auto* titleLabel = new QLabel(QStringLiteral("Program Monitor"), this);
    titleLabel->setObjectName(QStringLiteral("panelTitle"));

    m_mediaNameBadge = new QLabel(QString(), this);
    m_mediaNameBadge->setProperty("badge", QStringLiteral("info"));
    m_mediaNameBadge->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_mediaNameBadge->setMaximumWidth(260);
    m_mediaNameBadge->setVisible(false);

    m_speedBadge = new QToolButton(this);
    m_speedBadge->setText(QStringLiteral("1.0x"));
    m_speedBadge->setProperty("compact", true);
    m_speedBadge->setPopupMode(QToolButton::InstantPopup);
    m_speedBadge->setMinimumWidth(std::max(54, m_speedBadge->fontMetrics().horizontalAdvance(QStringLiteral("-4.0x")) + 22));
    m_speedBadge->setToolTip(QStringLiteral("Playback speed (click to change — synced with Audio & Sync)"));
    auto* speedMenu = new QMenu(m_speedBadge);
    for (const double sp : {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 4.0}) {
        QString lbl = QString::number(sp, 'f', 2);
        while (lbl.endsWith(QLatin1Char('0')) && !lbl.endsWith(QStringLiteral(".0"))) lbl.chop(1);
        speedMenu->addAction(lbl + QLatin1Char('x'), this, [this, sp]() {
            setPlaybackSpeed(sp);
            emit userPlaybackSpeedSelected(sp);
        });
    }
    m_speedBadge->setMenu(speedMenu);

    m_frameBadge = new QLabel(QString(), this);
    m_frameBadge->setProperty("badge", QStringLiteral("info"));
    m_frameBadge->setFixedWidth(124);
    m_frameBadge->setAlignment(Qt::AlignCenter);
    m_frameBadge->setVisible(false);

    m_fontsBadge = new QLabel(QString(), this);
    m_fontsBadge->setProperty("badge", QStringLiteral("ok"));
    m_fontsBadge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_fontsBadge->setVisible(false);

    m_loopBadge = new QLabel(QString(), this);
    m_loopBadge->setProperty("badge", QStringLiteral("warn"));
    m_loopBadge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_loopBadge->setVisible(false);

    m_resolutionBadge = new QLabel(QStringLiteral("1920×1080"), this);
    m_resolutionBadge->setObjectName(QStringLiteral("subtleLabel"));
    m_resolutionBadge->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_resolutionBadge->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    topBar->addWidget(titleLabel);
    topBar->addWidget(m_mediaNameBadge);
    topBar->addWidget(m_speedBadge);
    topBar->addWidget(m_frameBadge);
    topBar->addWidget(m_fontsBadge);
    topBar->addWidget(m_loopBadge);
    auto* safeBtn = new QPushButton(QStringLiteral("Safe"), this);
    safeBtn->setCheckable(true);
    safeBtn->setProperty("compact", true);
    safeBtn->setToolTip(QStringLiteral("Toggle Action Safe (90%) and Title Safe (80%) broadcast margins"));

    m_visualToolsToggleBtn = new QPushButton(QStringLiteral("Tools"), this);
    m_visualToolsToggleBtn->setObjectName(QStringLiteral("monitorToolsToggleBtn"));
    m_visualToolsToggleBtn->setCheckable(true);
    m_visualToolsToggleBtn->setChecked(false);
    m_visualToolsToggleBtn->setProperty("compact", true);
    m_visualToolsToggleBtn->setToolTip(QStringLiteral("Toggle Visual Typesetting Tool Rail (P, Y, R, Shift+C, E, H)"));
    connect(m_visualToolsToggleBtn, &QPushButton::toggled, this, &ProgramMonitorPanel::setVisualToolRailExpanded);

    m_guidesBtn = new QPushButton(QStringLiteral("Guides"), this);
    m_guidesBtn->setCheckable(true);
    m_guidesBtn->setChecked(false);
    m_guidesBtn->setProperty("compact", true);
    m_guidesBtn->setToolTip(QStringLiteral("Toggle edge rulers, rule-of-thirds, and center crosshair guides"));
    connect(m_guidesBtn, &QPushButton::toggled, this, &ProgramMonitorPanel::setGuidesVisible);

    topBar->addWidget(m_resolutionBadge, 1);
    topBar->addWidget(m_visualToolsToggleBtn);
    topBar->addWidget(m_guidesBtn);
    topBar->addWidget(safeBtn);

    // Compact contextual options strip shown only when an on-video Visual Tool with sub-options is active
    m_visualToolBar = new QWidget(this);
    m_visualToolBar->setFixedHeight(24);
    auto* vtLayout = new QHBoxLayout(m_visualToolBar);
    vtLayout->setContentsMargins(2, 0, 2, 0);
    vtLayout->setSpacing(4);

    m_visualToolHintLabel = new QLabel(QString(), m_visualToolBar);
    m_visualToolHintLabel->setObjectName(QStringLiteral("subtleLabel"));
    vtLayout->addWidget(m_visualToolHintLabel);

    m_posMoveToggleBtn = new QPushButton(QStringLiteral("\\pos ↔ \\move"), m_visualToolBar);
    m_posMoveToggleBtn->setProperty("compact", true);
    m_posMoveToggleBtn->setVisible(false);

    m_clipInvBtn = new QPushButton(QStringLiteral("Invert"), m_visualToolBar);
    m_clipInvBtn->setProperty("compact", true);
    m_clipInvBtn->setVisible(false);

    m_clipClearBtn = new QPushButton(QStringLiteral("Clear Clip"), m_visualToolBar);
    m_clipClearBtn->setProperty("compact", true);
    m_clipClearBtn->setVisible(false);

    m_eyedropperChannelCombo = new QComboBox(m_visualToolBar);
    m_eyedropperChannelCombo->addItem(QStringLiteral("→ Fill (\\1c)"), 1);
    m_eyedropperChannelCombo->addItem(QStringLiteral("→ Outline (\\3c)"), 3);
    m_eyedropperChannelCombo->addItem(QStringLiteral("→ Shadow (\\4c)"), 4);
    m_eyedropperChannelCombo->setMinimumWidth(112);
    m_eyedropperChannelCombo->setVisible(false);

    vtLayout->addWidget(m_posMoveToggleBtn);
    vtLayout->addWidget(m_clipInvBtn);
    vtLayout->addWidget(m_clipClearBtn);
    vtLayout->addWidget(m_eyedropperChannelCombo);
    vtLayout->addStretch();
    m_visualToolBar->setVisible(false);

    // Zero-reflow 2px focus indicator strip (avoids QStyle::unpolish/polish layout jitter)
    m_focusBar = new QWidget(this);
    m_focusBar->setFixedHeight(2);
    m_focusBar->setAutoFillBackground(true);
    setPanelFocused(false);
    rootLayout->addWidget(m_focusBar);
    rootLayout->addLayout(topBar);
    rootLayout->addWidget(m_visualToolBar);

    // Fatal media/OpenGL error banner (hidden unless a fatal playback/init error occurs)
    m_errorBanner = new QLabel(QString(), this);
    m_errorBanner->setObjectName(QStringLiteral("mediaErrorBanner"));
    m_errorBanner->setWordWrap(true);
    m_errorBanner->setVisible(false);
    rootLayout->addWidget(m_errorBanner);

    // Dark 16:9 viewport stack + transparent Visual Typesetting overlay in the same QGridLayout cell
    m_viewportFrame = new QFrame(this);
    m_viewportFrame->setObjectName(QStringLiteral("programViewport"));
    m_viewportFrame->setMinimumHeight(120);
    auto* frameLayout = new QGridLayout(m_viewportFrame);
    frameLayout->setContentsMargins(0, 0, 0, 0);
    frameLayout->setSpacing(0);

    m_viewportStack = new QStackedWidget(m_viewportFrame);

    // Page 0: Placeholder + text preview overlay when no video is loaded
    auto* placeholderPage = new QWidget(m_viewportStack);
    auto* placeholderLayout = new QVBoxLayout(placeholderPage);
    placeholderLayout->setContentsMargins(16, 16, 16, 16);

    m_viewportLabel = new QLabel(
        QStringLiteral("Drop Video, Audio, or .ass Subtitle Here"),
        placeholderPage
    );
    m_viewportLabel->setObjectName(QStringLiteral("viewportPlaceholder"));
    m_viewportLabel->setAlignment(Qt::AlignCenter);

    auto* quickBtnRow = new QHBoxLayout();
    quickBtnRow->setSpacing(6);
    quickBtnRow->addStretch();
    auto* openMediaBtn = new QPushButton(QStringLiteral("Open Video / Audio"), placeholderPage);
    openMediaBtn->setProperty("compact", true);
    openMediaBtn->setIcon(QIcon(QStringLiteral(":/icons/open-media.svg")));
    auto* openSubBtn = new QPushButton(QStringLiteral("Open .ass Script"), placeholderPage);
    openSubBtn->setProperty("compact", true);
    openSubBtn->setIcon(QIcon(QStringLiteral(":/icons/open.svg")));
    quickBtnRow->addWidget(openMediaBtn);
    quickBtnRow->addWidget(openSubBtn);
    quickBtnRow->addStretch();
    connect(openMediaBtn, &QPushButton::clicked, this, &ProgramMonitorPanel::openMediaRequested);
    connect(openSubBtn, &QPushButton::clicked, this, &ProgramMonitorPanel::openSubtitleRequested);

    m_subtitleOverlayLabel = new QLabel(QString(), placeholderPage);
    m_subtitleOverlayLabel->setObjectName(QStringLiteral("subtitleOverlayLabel"));
    m_subtitleOverlayLabel->setAlignment(Qt::AlignCenter);
    m_subtitleOverlayLabel->setWordWrap(true);
    m_subtitleOverlayLabel->setFixedHeight(44);
    QSizePolicy overlaySp(QSizePolicy::Ignored, QSizePolicy::Fixed);
    overlaySp.setRetainSizeWhenHidden(true);
    m_subtitleOverlayLabel->setSizePolicy(overlaySp);
    m_subtitleOverlayLabel->setVisible(false);

    placeholderLayout->addStretch();
    placeholderLayout->addWidget(m_viewportLabel);
    placeholderLayout->addSpacing(8);
    placeholderLayout->addLayout(quickBtnRow);
    placeholderLayout->addStretch();
    placeholderLayout->addWidget(m_subtitleOverlayLabel);

    // Page 1: Live libmpv OpenGL video + libass subtitle widget
    // Under headless offscreen QPA (Qt 6.4), attaching a QOpenGLWidget child taints
    // the top-level QWidgetRepaintManager with RHI compositing and segfaults in rhiFlush()
    // on expose. Keep MpvVideoWidget unparented (still live for state/API) in offscreen mode.
    const bool isOffscreen = (QGuiApplication::platformName() == QLatin1String("offscreen"));
    m_scrubEngine.setOffscreenMode(isOffscreen);
    m_viewportStack->addWidget(placeholderPage);
    if (isOffscreen) {
        m_videoWidget = new media::MpvVideoWidget(nullptr);
        auto* offscreenVideoPage = new QWidget(m_viewportStack);
        m_viewportStack->addWidget(offscreenVideoPage);
    } else {
        m_videoWidget = new media::MpvVideoWidget(m_viewportStack);
        m_viewportStack->addWidget(m_videoWidget);
    }
    m_viewportStack->setCurrentIndex(0);

    m_visualOverlay = new VideoOverlayWidget(m_viewportFrame);
    m_visualOverlay->setFrameGrabber([this, isOffscreen]() -> QImage {
        if (!isOffscreen && m_videoWidget && m_videoWidget->isMediaLoaded()) {
            return m_videoWidget->grabFramebuffer();
        }
        return QImage();
    });

    m_guidesOverlay = new MonitorGuidesOverlay(m_viewportFrame);

    frameLayout->addWidget(m_viewportStack, 0, 0);
    frameLayout->addWidget(m_visualOverlay, 0, 0);
    frameLayout->addWidget(m_guidesOverlay, 0, 0);
    m_visualOverlay->raise();
    m_guidesOverlay->raise();

    // Frameless 30px-wide collapsible vertical rail for Visual Typesetting tools (left edge of viewport)
    m_visualToolRail = new QWidget(this);
    m_visualToolRail->setObjectName(QStringLiteral("visualToolRail"));
    m_visualToolRail->setFixedWidth(kVisualRailWidth);
    auto* railLayout = new QVBoxLayout(m_visualToolRail);
    railLayout->setContentsMargins(2, 4, 2, 4);
    railLayout->setSpacing(2);

    m_visualToolGroup = new QButtonGroup(this);
    m_visualToolGroup->setExclusive(true);

    for (size_t i = 0; i < kMonitorVisualTools.size(); ++i) {
        if (i == 5) {
            auto* div = new QFrame(m_visualToolRail);
            div->setObjectName(QStringLiteral("visualToolRailDivider"));
            div->setFrameShape(QFrame::HLine);
            div->setFixedHeight(1);
            railLayout->addWidget(div);
        }
        const AppTool tool = kMonitorVisualTools[i];
        const auto& meta = appToolMeta(tool);
        auto* btn = new QPushButton(m_visualToolRail);
        btn->setCheckable(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setProperty("visualRailTool", true);
        btn->setFixedSize(kVisualRailBtnSize, kVisualRailBtnSize);
        btn->setIcon(QIcon(QString::fromLatin1(meta.iconResource)));
        btn->setIconSize(QSize(14, 14));
        btn->setToolTip(QStringLiteral("<b>%1</b> (%2)<br>%3")
                            .arg(QString::fromLatin1(meta.label),
                                 QString::fromLatin1(meta.defaultShortcut),
                                 QString::fromLatin1(meta.tooltip)));
        m_visualToolButtons[i] = btn;
        m_visualToolGroup->addButton(btn, static_cast<int>(tool));
        railLayout->addWidget(btn, 0, Qt::AlignHCenter);
    }
    railLayout->addStretch(1);
    m_visualToolRail->setVisible(false);

    connect(m_visualToolGroup, &QButtonGroup::idClicked, this, [this](int id) {
        const auto tool = static_cast<AppTool>(id);
        m_activeAppTool = tool;
        emit appToolSelected(tool);
    });

    auto* viewportRow = new QHBoxLayout();
    viewportRow->setContentsMargins(0, 0, 0, 0);
    viewportRow->setSpacing(0);
    viewportRow->addWidget(m_visualToolRail);
    viewportRow->addWidget(m_viewportFrame, 1);
    rootLayout->addLayout(viewportRow, 1);

    connect(m_posMoveToggleBtn, &QPushButton::clicked, m_visualOverlay, &VideoOverlayWidget::togglePosMoveOnActiveLine);
    connect(m_clipInvBtn, &QPushButton::clicked, m_visualOverlay, &VideoOverlayWidget::toggleClipInverseOnActiveLine);
    connect(m_clipClearBtn, &QPushButton::clicked, m_visualOverlay, &VideoOverlayWidget::clearClipOnActiveLine);
    connect(m_eyedropperChannelCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_visualOverlay) {
            m_visualOverlay->setEyedropperChannel(m_eyedropperChannelCombo->currentData().toInt());
        }
    });
    connect(safeBtn, &QPushButton::toggled, m_visualOverlay, &VideoOverlayWidget::setSafeMarginsVisible);

    // Independent Program Monitor mini timeline scrubber (Premiere Pro style)
    m_scrubBar = new MonitorScrubBar(this);
    rootLayout->addWidget(m_scrubBar);

    // Transport bar — editable timecode + monochrome vector SVG icons
    auto* transportBar = new QHBoxLayout();
    transportBar->setSpacing(4);

    m_timecodeEdit = new QLineEdit(QStringLiteral("0:00:00.00"), this);
    m_timecodeEdit->setObjectName(QStringLiteral("timecodeEdit"));
    m_timecodeEdit->setMinimumWidth(std::max(96, m_timecodeEdit->fontMetrics().horizontalAdvance(QStringLiteral("0:00:00.00")) + 20));
    m_timecodeEdit->setMaximumWidth(124);
    m_timecodeEdit->setAlignment(Qt::AlignCenter);
    m_timecodeEdit->setToolTip(QStringLiteral("Click & type timecode (e.g. 0:01:23.45, 1:23, or 45.5) then press Enter to jump"));

    auto makeTransportBtn = [this](const QString& iconPath, const QString& fallback, const QString& tip) {
        auto* btn = new QPushButton(this);
        btn->setProperty("transport", true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        const QIcon ic(iconPath);
        if (!ic.isNull()) {
            btn->setIcon(ic);
            btn->setIconSize(QSize(15, 15));
        } else {
            btn->setText(fallback);
        }
        return btn;
    };

    auto* prev5Btn = makeTransportBtn(
        QStringLiteral(":/icons/prev-5f.svg"), QStringLiteral("<<"),
        QStringLiteral("<b>Step Back 5 Frames</b> (Shift+Left)")
    );
    auto* prevBtn = makeTransportBtn(
        QStringLiteral(":/icons/prev-frame.svg"), QStringLiteral("<"),
        QStringLiteral("<b>Step Back 1 Frame</b> (Left)")
    );
    m_playButton = makeTransportBtn(
        QStringLiteral(":/icons/play.svg"), QStringLiteral("Play"),
        QStringLiteral("<b>Play / Pause</b> (Space)")
    );
    auto* nextBtn = makeTransportBtn(
        QStringLiteral(":/icons/next-frame.svg"), QStringLiteral(">"),
        QStringLiteral("<b>Step Forward 1 Frame</b> (Right)")
    );
    auto* next5Btn = makeTransportBtn(
        QStringLiteral(":/icons/next-5f.svg"), QStringLiteral(">>"),
        QStringLiteral("<b>Step Forward 5 Frames</b> (Shift+Right)")
    );

    m_audioTrackCombo = new QComboBox(this);
    m_audioTrackCombo->setToolTip(QStringLiteral("Select Audio Track (MKV Multi-Audio)"));
    m_audioTrackCombo->setMaximumWidth(210);
    m_audioTrackCombo->setVisible(false);

    m_zoomCombo = new QComboBox(this);
    m_zoomCombo->setEditable(true);
    m_zoomCombo->setInsertPolicy(QComboBox::NoInsert);
    m_zoomCombo->setMinimumWidth(std::max(78, m_zoomCombo->fontMetrics().horizontalAdvance(QStringLiteral("400%")) + 34));
    m_zoomCombo->setMaximumWidth(104);
    // itemData: 0.0 = Fit-to-viewport; >0.0 = explicit native pixel percentage
    m_zoomCombo->addItem(QStringLiteral("Fit"), 0.0);
    m_zoomCombo->addItem(QStringLiteral("25%"), 25.0);
    m_zoomCombo->addItem(QStringLiteral("50%"), 50.0);
    m_zoomCombo->addItem(QStringLiteral("75%"), 75.0);
    m_zoomCombo->addItem(QStringLiteral("100%"), 100.0);
    m_zoomCombo->addItem(QStringLiteral("125%"), 125.0);
    m_zoomCombo->addItem(QStringLiteral("150%"), 150.0);
    m_zoomCombo->addItem(QStringLiteral("200%"), 200.0);
    m_zoomCombo->addItem(QStringLiteral("400%"), 400.0);
    m_zoomCombo->setToolTip(QStringLiteral("Viewport zoom (Fit or native video pixel % e.g. 100%, 150%)"));
    connect(m_zoomCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
        if (idx >= 0) {
            const double pct = m_zoomCombo->itemData(idx).toDouble();
            if (pct <= 0.0) {
                setZoomFit();
            } else {
                setZoomPercent(pct);
            }
        }
    });
    if (m_zoomCombo->lineEdit()) {
        m_zoomCombo->lineEdit()->installEventFilter(this);
        connect(m_zoomCombo->lineEdit(), &QLineEdit::returnPressed, this, [this]() {
            QString txt = m_zoomCombo->currentText().trimmed();
            if (txt.compare(QStringLiteral("Fit"), Qt::CaseInsensitive) == 0) {
                setZoomFit();
                return;
            }
            txt.remove(QLatin1Char('%'));
            bool ok = false;
            const double pct = txt.toDouble(&ok);
            if (ok && pct > 0.0) {
                setZoomPercent(pct);
            }
        });
    }

    if (m_viewportFrame) {
        m_viewportFrame->installEventFilter(this);
    }
    if (m_viewportStack) {
        m_viewportStack->installEventFilter(this);
        for (int i = 0; i < m_viewportStack->count(); ++i) {
            if (QWidget* page = m_viewportStack->widget(i)) {
                page->installEventFilter(this);
            }
        }
    }
    if (m_visualOverlay) {
        m_visualOverlay->installEventFilter(this);
    }

    transportBar->addWidget(m_timecodeEdit);
    transportBar->addStretch();
    transportBar->addWidget(prev5Btn);
    transportBar->addWidget(prevBtn);
    transportBar->addWidget(m_playButton);
    transportBar->addWidget(nextBtn);
    transportBar->addWidget(next5Btn);
    transportBar->addStretch();
    transportBar->addWidget(m_audioTrackCombo);
    transportBar->addWidget(m_zoomCombo);

    rootLayout->addLayout(transportBar);

    connect(m_scrubBar, &MonitorScrubBar::seekRequested, this, [this](int64_t ms) {
        emit seekRequested(ms);
    });
    connect(m_timecodeEdit, &QLineEdit::returnPressed, this, [this]() {
        const auto parsed = core::AssTime::parseFlexible(m_timecodeEdit->text().toStdString());
        if (parsed) {
            m_lastDisplayedMs = parsed->milliseconds();
            emit seekRequested(m_lastDisplayedMs);
            m_timecodeEdit->setText(QString::fromStdString(parsed->toString()));
        } else {
            m_timecodeEdit->setText(QString::fromStdString(core::AssTime(m_lastDisplayedMs).toString()));
        }
        m_timecodeEdit->clearFocus();
    });
    connect(m_timecodeEdit, &QLineEdit::editingFinished, this, [this]() {
        const QSignalBlocker b(m_timecodeEdit);
        m_timecodeEdit->setText(QString::fromStdString(core::AssTime(m_lastDisplayedMs).toString()));
    });

    connect(prev5Btn, &QPushButton::clicked, this, [this]() { stepFrames(-5); });
    connect(prevBtn, &QPushButton::clicked, this, [this]() { stepFrames(-1); });
    connect(m_playButton, &QPushButton::clicked, this, &ProgramMonitorPanel::togglePlayPause);
    connect(nextBtn, &QPushButton::clicked, this, [this]() { stepFrames(1); });
    connect(next5Btn, &QPushButton::clicked, this, [this]() { stepFrames(5); });

    connect(m_audioTrackCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0) {
            return;
        }
        const int trackId = m_audioTrackCombo->itemData(idx).toInt();
        if (trackId > 0) {
            emit audioTrackSelected(trackId);
        }
    });

    connect(m_videoWidget, &media::MpvVideoWidget::positionChanged, this, [this](int64_t ms) {
        setTimecode(QString::fromStdString(core::AssTime(ms).toString()));
        if (m_scrubBar) {
            m_scrubBar->setPositionMs(ms);
        }
        updateFrameBadge();
        emit positionChanged(ms);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::durationChanged, this, [this](int64_t durMs) {
        if (m_scrubBar && durMs > 0) {
            m_scrubBar->setDurationMs(durMs);
        }
        emit durationChanged(durMs);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::pausedChanged, this, [this](bool paused) {
        const QIcon ic(paused ? QStringLiteral(":/icons/play.svg") : QStringLiteral(":/icons/pause.svg"));
        if (!ic.isNull()) {
            m_playButton->setIcon(ic);
            m_playButton->setText(QString());
        } else {
            m_playButton->setText(paused ? QStringLiteral("Play") : QStringLiteral("Pause"));
        }
        emit pausedChanged(paused);
    });
    connect(m_videoWidget, &media::MpvVideoWidget::videoResolutionChanged, this, [this](int w, int h) {
        setResolution(w, h);
        if (m_visualOverlay) {
            m_visualOverlay->setVideoResolution(w, h);
        }
    });
    connect(m_videoWidget, &media::MpvVideoWidget::playbackSpeedChanged, this, &ProgramMonitorPanel::setPlaybackSpeedBadge);
    connect(m_videoWidget, &media::MpvVideoWidget::audioTracksChanged, this, &ProgramMonitorPanel::setAudioTracks);
    connect(m_videoWidget, &media::MpvVideoWidget::activeAudioTrackChanged, this, &ProgramMonitorPanel::setActiveAudioTrack);
    connect(m_videoWidget, &media::MpvVideoWidget::mediaError, this, &ProgramMonitorPanel::showMediaError);
    connect(m_videoWidget, &media::MpvVideoWidget::mediaDiagnostic, this, &ProgramMonitorPanel::showMediaDiagnostic);
    connect(m_videoWidget, &media::MpvVideoWidget::mediaErrorCleared, this, &ProgramMonitorPanel::clearMediaError);
}

ProgramMonitorPanel::~ProgramMonitorPanel() {
    if (m_videoWidget && !m_videoWidget->parent()) {
        delete m_videoWidget;
        m_videoWidget = nullptr;
    }
}

void ProgramMonitorPanel::setScriptResolution(int playResX, int playResY) {
    if (m_visualOverlay) {
        m_visualOverlay->setScriptResolution(playResX, playResY);
    }
}

void ProgramMonitorPanel::bindVisualOverlay(SubtitleTableModel* model, QUndoStack* undoStack) {
    if (m_visualOverlay) {
        m_visualOverlay->bindDocument(model, undoStack);
    }
}

void ProgramMonitorPanel::setVisualSelectionModel(SubtitleSelectionModel* selectionModel) {
    if (m_visualOverlay) {
        m_visualOverlay->setSelectionModel(selectionModel);
    }
}

void ProgramMonitorPanel::setVisualActiveRow(int row) {
    if (m_visualOverlay) {
        m_visualOverlay->setActiveRow(row);
    }
}

void ProgramMonitorPanel::setVisualSelectedRows(const std::vector<int>& rows, int primaryRow) {
    if (m_visualOverlay) {
        m_visualOverlay->setSelectedRows(rows, primaryRow);
    }
}

void ProgramMonitorPanel::setVisualToolbarVisible(bool visible) {
    if (!visible) {
        setVisualToolMode(VisualToolMode::Off);
    }
}

void ProgramMonitorPanel::setVisualToolMode(VisualToolMode mode) {
    if (m_visualOverlay) {
        m_visualOverlay->setToolMode(mode);
    }
    const bool hasContextControls =
        (mode == VisualToolMode::PositionMove ||
         mode == VisualToolMode::RectClip ||
         mode == VisualToolMode::Eyedropper);
    if (m_visualToolBar) {
        m_visualToolBar->setVisible(hasContextControls);
    }
    if (m_visualToolHintLabel) {
        switch (mode) {
            case VisualToolMode::PositionMove:
                m_visualToolHintLabel->setText(QStringLiteral("Pos / Move:"));
                break;
            case VisualToolMode::RectClip:
                m_visualToolHintLabel->setText(QStringLiteral("Clip Mask:"));
                break;
            case VisualToolMode::Eyedropper:
                m_visualToolHintLabel->setText(QStringLiteral("Eyedropper:"));
                break;
            default:
                m_visualToolHintLabel->clear();
                break;
        }
    }
    if (m_posMoveToggleBtn) m_posMoveToggleBtn->setVisible(mode == VisualToolMode::PositionMove);
    if (m_clipInvBtn) m_clipInvBtn->setVisible(mode == VisualToolMode::RectClip);
    if (m_clipClearBtn) m_clipClearBtn->setVisible(mode == VisualToolMode::RectClip);
    if (m_eyedropperChannelCombo) m_eyedropperChannelCombo->setVisible(mode == VisualToolMode::Eyedropper);
    if (mode != VisualToolMode::Off && !m_visualToolRailExpanded) {
        setVisualToolRailExpanded(true);
    }
}

void ProgramMonitorPanel::setActiveAppTool(AppTool tool) {
    m_activeAppTool = tool;
    if (m_visualToolGroup) {
        const QSignalBlocker blocker(m_visualToolGroup);
        bool matched = false;
        for (size_t i = 0; i < kMonitorVisualTools.size(); ++i) {
            if (kMonitorVisualTools[i] == tool && m_visualToolButtons[i]) {
                m_visualToolGroup->setExclusive(true);
                m_visualToolButtons[i]->setChecked(true);
                matched = true;
                break;
            }
        }
        if (!matched) {
            if (auto* checked = m_visualToolGroup->checkedButton()) {
                m_visualToolGroup->setExclusive(false);
                checked->setChecked(false);
                m_visualToolGroup->setExclusive(true);
            }
        }
    }
    if (isVisualAppTool(tool) && !m_visualToolRailExpanded) {
        setVisualToolRailExpanded(true);
    }
}

void ProgramMonitorPanel::updateToolTooltips(const KeymapRegistry& keymap) {
    for (size_t i = 0; i < kMonitorVisualTools.size(); ++i) {
        if (!m_visualToolButtons[i]) {
            continue;
        }
        const AppTool tool = kMonitorVisualTools[i];
        const auto& meta = appToolMeta(tool);
        QString sc = keymap.shortcutHint(monitorShortcutAction(tool));
        if (sc.isEmpty()) {
            sc = QString::fromLatin1(meta.defaultShortcut);
        }
        m_visualToolButtons[i]->setToolTip(
            QStringLiteral("<b>%1</b> (%2)<br>%3")
                .arg(QString::fromLatin1(meta.label),
                     sc,
                     QString::fromLatin1(meta.tooltip))
        );
    }
}

void ProgramMonitorPanel::setVisualToolRailExpanded(bool expanded) {
    m_visualToolRailExpanded = expanded;
    if (m_visualToolRail) {
        m_visualToolRail->setVisible(expanded);
    }
    if (m_visualToolsToggleBtn) {
        const QSignalBlocker b(m_visualToolsToggleBtn);
        m_visualToolsToggleBtn->setChecked(expanded);
    }
}

QPushButton* ProgramMonitorPanel::visualToolButton(AppTool tool) const noexcept {
    for (size_t i = 0; i < kMonitorVisualTools.size(); ++i) {
        if (kMonitorVisualTools[i] == tool) {
            return m_visualToolButtons[i];
        }
    }
    return nullptr;
}

void ProgramMonitorPanel::setPreviewSubtitleText(const QString& text) {
    m_subtitleOverlayLabel->setText(text);
    m_subtitleOverlayLabel->setVisible(!text.trimmed().isEmpty());
}

void ProgramMonitorPanel::setTimecode(const QString& timecode) {
    if (const auto parsed = core::AssTime::parseFlexible(timecode.toStdString())) {
        m_lastDisplayedMs = parsed->milliseconds();
        if (m_scrubBar) {
            m_scrubBar->setPositionMs(m_lastDisplayedMs);
        }
    }
    if (m_timecodeEdit && !m_timecodeEdit->hasFocus()) {
        const QSignalBlocker b(m_timecodeEdit);
        m_timecodeEdit->setText(timecode);
    }
    if (m_visualOverlay) {
        m_visualOverlay->invalidateCachedFrame();
    }
}

void ProgramMonitorPanel::setPanelFocused(bool focused) {
    if (!m_focusBar) {
        return;
    }
    QPalette pal = m_focusBar->palette();
    pal.setColor(QPalette::Window, focused ? QColor(59, 142, 234) : QColor(25, 27, 35));
    m_focusBar->setPalette(pal);
    m_focusBar->update();
}

void ProgramMonitorPanel::setTimelineDurationMs(int64_t durationMs) {
    if (m_scrubBar && durationMs > 0) {
        m_scrubBar->setDurationMs(durationMs);
    }
}

void ProgramMonitorPanel::setResolution(int width, int height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    m_videoWidth = width;
    m_videoHeight = height;
    m_resolutionBadge->setText(QStringLiteral("%1×%2").arg(width).arg(height));
    if (!m_fitToViewport) {
        recomputeZoomForViewport();
    }
}

void ProgramMonitorPanel::setPlaybackSpeedBadge(double speed) {
    QString formatted = QString::number(speed, 'f', 2);
    while (formatted.endsWith(QLatin1Char('0')) && !formatted.endsWith(QStringLiteral(".0"))) {
        formatted.chop(1);
    }
    m_speedBadge->setText(formatted + QLatin1Char('x'));
}

void ProgramMonitorPanel::setLoopRangeBadge(int64_t inMs, int64_t outMs) {
    if (m_scrubBar) {
        m_scrubBar->setLoopRange(inMs, outMs);
    }
    if (inMs >= 0 && outMs > inMs) {
        m_loopBadge->setText(QStringLiteral("Loop %1 - %2")
                                 .arg(QString::fromStdString(core::AssTime(inMs).toString()),
                                      QString::fromStdString(core::AssTime(outMs).toString())));
        m_loopBadge->setVisible(true);
    } else {
        m_loopBadge->setVisible(false);
    }
}

void ProgramMonitorPanel::setEmbeddedFontCount(int count) {
    if (count > 0) {
        m_fontsBadge->setText(QStringLiteral("%1 MKV Font%2").arg(count).arg(count == 1 ? QString() : QStringLiteral("s")));
        m_fontsBadge->setToolTip(QStringLiteral("Embedded MKV fonts loaded into libass renderer"));
        m_fontsBadge->setVisible(true);
    } else {
        m_fontsBadge->setVisible(false);
    }
}

void ProgramMonitorPanel::setFrameTimeIndex(core::FrameTimeIndex index) {
    if (m_videoWidget) {
        m_videoWidget->setFrameTimeIndex(std::move(index));
    }
    updateFrameBadge();
}

void ProgramMonitorPanel::setHwDecMode(media::HwDecMode mode) {
    if (m_videoWidget) {
        m_videoWidget->setHwDecMode(mode);
    }
}

void ProgramMonitorPanel::setAudioTracks(const QVector<media::AudioTrackInfo>& tracks, int activeTrackId) {
    const QSignalBlocker blocker(m_audioTrackCombo);
    m_audioTrackCombo->clear();

    int selectedComboIdx = -1;
    for (int i = 0; i < tracks.size(); ++i) {
        const auto& track = tracks[i];
        m_audioTrackCombo->addItem(formatAudioTrackLabel(track), track.mpvTrackId);
        if (track.mpvTrackId == activeTrackId) {
            selectedComboIdx = i;
        }
    }

    if (selectedComboIdx >= 0) {
        m_audioTrackCombo->setCurrentIndex(selectedComboIdx);
    } else if (m_audioTrackCombo->count() > 0) {
        m_audioTrackCombo->setCurrentIndex(0);
    }
    m_audioTrackCombo->setVisible(m_audioTrackCombo->count() > 0);
}

void ProgramMonitorPanel::setActiveAudioTrack(int mpvTrackId) {
    const QSignalBlocker blocker(m_audioTrackCombo);
    for (int i = 0; i < m_audioTrackCombo->count(); ++i) {
        if (m_audioTrackCombo->itemData(i).toInt() == mpvTrackId) {
            m_audioTrackCombo->setCurrentIndex(i);
            break;
        }
    }
}

void ProgramMonitorPanel::showMediaError(const QString& errorMessage) {
    if (errorMessage.trimmed().isEmpty()) {
        return;
    }
    m_errorBanner->setText(QStringLiteral("Media Diagnostic: %1").arg(errorMessage));
    m_errorBanner->setVisible(true);
    emit mediaError(errorMessage);
}

void ProgramMonitorPanel::showMediaDiagnostic(const QString& diagnosticMessage) {
    if (diagnosticMessage.trimmed().isEmpty()) {
        return;
    }
    m_lastDiagnostic = diagnosticMessage;
    if (m_resolutionBadge) {
        m_resolutionBadge->setToolTip(QStringLiteral("Last renderer diagnostic:\n%1").arg(diagnosticMessage));
    }
    emit mediaDiagnostic(diagnosticMessage);
}

void ProgramMonitorPanel::clearMediaError() {
    m_errorBanner->clear();
    m_errorBanner->setVisible(false);
    m_lastDiagnostic.clear();
    if (m_resolutionBadge) {
        m_resolutionBadge->setToolTip(QString());
    }
}

void ProgramMonitorPanel::updateFrameBadge() {
    if (!m_videoWidget || !m_videoWidget->isMediaLoaded()) {
        m_frameBadge->setVisible(false);
        return;
    }
    const auto& idx = m_videoWidget->frameTimeIndex();
    if (!idx.empty()) {
        const size_t cur = m_videoWidget->currentFrameIndex();
        const QString mode = idx.isVfr() ? QStringLiteral("VFR") : QStringLiteral("CFR");
        m_frameBadge->setText(
            QStringLiteral("F %1/%2 | %3").arg(cur).arg(idx.frameCount()).arg(mode)
        );
        m_frameBadge->setVisible(true);
    } else {
        m_frameBadge->setText(QStringLiteral("F %1").arg(m_videoWidget->currentFrameIndex()));
        m_frameBadge->setVisible(true);
    }
}

bool ProgramMonitorPanel::loadMedia(const QString& filePath) {
    if (!m_videoWidget) {
        return false;
    }
    clearMediaError();
    setEmbeddedFontCount(0);
    setAudioTracks({}, 0);
    m_scrubEngine.clearPcmBuffer();

    // Reveal the QOpenGLWidget BEFORE calling loadMedia() so Qt initializes its
    // OpenGL context promptly instead of racing hidden behind page 0.
    m_viewportStack->setCurrentIndex(1);
    if (!m_videoWidget->loadMedia(filePath)) {
        m_viewportStack->setCurrentIndex(0);
        if (m_mediaNameBadge) {
            m_mediaNameBadge->clear();
            m_mediaNameBadge->setVisible(false);
        }
        return false;
    }
    if (m_mediaNameBadge) {
        const QFileInfo fi(filePath);
        const QString fileName = fi.fileName().isEmpty() ? filePath : fi.fileName();
        const QString elided = m_mediaNameBadge->fontMetrics().elidedText(fileName, Qt::ElideMiddle, 240);
        m_mediaNameBadge->setText(elided);
        m_mediaNameBadge->setToolTip(fi.absoluteFilePath());
        m_mediaNameBadge->setVisible(true);
    }
    updateFrameBadge();
    emit mediaLoaded(filePath);
    return true;
}

void ProgramMonitorPanel::updateAssSubtitleContent(const QByteArray& assUtf8) {
    if (m_videoWidget) {
        m_videoWidget->updateAssSubtitleContent(assUtf8);
    }
}

void ProgramMonitorPanel::togglePlayPause() {
    if (m_videoWidget) {
        m_videoWidget->togglePlayPause();
    }
}

void ProgramMonitorPanel::setPaused(bool paused) {
    if (!paused) {
        m_scrubEngine.stop();
    }
    if (m_videoWidget) {
        m_videoWidget->setPaused(paused);
    }
}

void ProgramMonitorPanel::seekMs(int64_t ms) {
    if (m_videoWidget) {
        m_videoWidget->seekMs(ms);
    }
}

void ProgramMonitorPanel::setAudioScrubbingEnabled(bool enabled) {
    if (m_videoWidget) {
        m_videoWidget->setAudioScrubbingEnabled(enabled);
    }
    if (!enabled) {
        m_scrubEngine.stop();
    }
}

bool ProgramMonitorPanel::isAudioScrubbingEnabled() const noexcept {
    return m_videoWidget && m_videoWidget->isAudioScrubbingEnabled();
}

void ProgramMonitorPanel::setAudioScrubData(int sampleRate, std::shared_ptr<const std::vector<int16_t>> pcm16) {
    if (pcm16 && !pcm16->empty()) {
        m_scrubEngine.setPcmBuffer(sampleRate, std::move(pcm16));
    } else {
        m_scrubEngine.clearPcmBuffer();
    }
}

void ProgramMonitorPanel::scrubAudioAtMs(int64_t ms, int burstMs) {
    if (!isAudioScrubbingEnabled() || !isPaused()) {
        return;
    }
    if (m_scrubEngine.hasPcmBuffer() && m_scrubEngine.hasNativeAudioOutput()) {
        m_scrubEngine.playGrainAtMs(ms, burstMs);
        return;
    }
    if (m_videoWidget) {
        m_videoWidget->scrubAudioAtMs(ms, burstMs);
    }
}

void ProgramMonitorPanel::playAudioSliceMs(int64_t startMs, int64_t endMs) {
    if (endMs <= startMs) {
        return;
    }
    m_lastAudioSliceStartMs = startMs;
    m_lastAudioSliceEndMs = endMs;
    ++m_audioSlicePlayCount;
    // Prefer zero-latency RAM PCM playback only at 1.0x without Vocal Focus EQ;
    // otherwise route through libmpv so Vocal Focus EQ and custom playback speed apply accurately.
    const bool needsMpvProcessing =
        (m_videoWidget && (m_videoWidget->isVocalFocusEnabled() ||
                           std::abs(m_videoWidget->playbackSpeed() - 1.0) > 1e-3));
    if (!needsMpvProcessing && m_scrubEngine.hasPcmBuffer() && m_scrubEngine.hasNativeAudioOutput()) {
        if (m_videoWidget && !m_videoWidget->isPaused()) {
            m_videoWidget->setPaused(true);
        }
        if (m_scrubEngine.playSliceMs(startMs, endMs)) {
            return;
        }
    }
    if (m_videoWidget && m_videoWidget->isMediaLoaded()) {
        m_videoWidget->playBoundedSliceMs(startMs, endMs);
    }
}

void ProgramMonitorPanel::stopAudioSlice() {
    m_scrubEngine.stop();
}

void ProgramMonitorPanel::setVocalFocusEnabled(bool enabled) {
    if (m_videoWidget) {
        m_videoWidget->setVocalFocusEnabled(enabled);
    }
}

bool ProgramMonitorPanel::isVocalFocusEnabled() const noexcept {
    return m_videoWidget && m_videoWidget->isVocalFocusEnabled();
}

void ProgramMonitorPanel::stepFrames(int delta) {
    if (m_videoWidget) {
        m_videoWidget->stepFrames(delta);
        if (m_videoWidget->isAudioScrubbingEnabled() && m_videoWidget->isPaused()) {
            scrubAudioAtMs(m_videoWidget->positionMs(), 75);
        }
    }
}

void ProgramMonitorPanel::setHandPanActive(bool active) {
    if (m_handPanActive == active) {
        return;
    }
    m_handPanActive = active;
    if (!m_handPanActive) {
        m_panningViewport = false;
    }
    if (m_visualOverlay) {
        m_visualOverlay->setHandPanOverride(active);
    }
    applyViewportCursor(active ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void ProgramMonitorPanel::setZoomFit() {
    m_fitToViewport = true;
    if (m_zoomCombo) {
        const QSignalBlocker b(m_zoomCombo);
        m_zoomCombo->setCurrentIndex(0);
    }
    applyCustomZoom(0.0);
    setViewportPan(0.0, 0.0);
}

void ProgramMonitorPanel::setZoomPercent(double percent) {
    const double clampedPct = std::clamp(percent, 10.0, 800.0);
    m_fitToViewport = false;
    m_zoomPercent = clampedPct;
    if (m_zoomCombo) {
        const QSignalBlocker b(m_zoomCombo);
        const QString formatted = QStringLiteral("%1%").arg(static_cast<int>(std::lround(clampedPct)));
        int matchedIndex = -1;
        for (int i = 1; i < m_zoomCombo->count(); ++i) {
            if (std::abs(m_zoomCombo->itemData(i).toDouble() - clampedPct) < 0.5) {
                matchedIndex = i;
                break;
            }
        }
        m_zoomCombo->setCurrentIndex(matchedIndex);
        m_zoomCombo->setEditText(formatted);
    }
    recomputeZoomForViewport();
}

void ProgramMonitorPanel::recomputeZoomForViewport() {
    if (m_fitToViewport) {
        applyCustomZoom(0.0);
        return;
    }
    const double vw = static_cast<double>(std::max(1, m_viewportFrame ? m_viewportFrame->width() : 640));
    const double vh = static_cast<double>(std::max(1, m_viewportFrame ? m_viewportFrame->height() : 360));
    const double aspect = static_cast<double>(std::max(1, m_videoWidth)) /
                          static_cast<double>(std::max(1, m_videoHeight));
    double fitW = vw;
    const double fitH = vw / aspect;
    if (fitH > vh) {
        fitW = vh * aspect;
    }
    const double dpr = std::max(1.0, m_viewportFrame ? m_viewportFrame->devicePixelRatioF() : 1.0);
    const double fitPhysW = std::max(1.0, fitW * dpr);
    const double scaleRelToFit = (m_zoomPercent / 100.0) * (static_cast<double>(std::max(1, m_videoWidth)) / fitPhysW);
    const double log2Zoom = std::log2(std::max(0.01, scaleRelToFit));
    applyCustomZoom(log2Zoom);
}

void ProgramMonitorPanel::computeScaledVideoMetrics(
    double& outScaledW,
    double& outScaledH,
    double& outMaxPanX,
    double& outMaxPanY
) const noexcept {
    const double vw = static_cast<double>(std::max(1, m_viewportFrame ? m_viewportFrame->width() : 1));
    const double vh = static_cast<double>(std::max(1, m_viewportFrame ? m_viewportFrame->height() : 1));
    const double aspect = static_cast<double>(std::max(1, m_videoWidth)) /
                          static_cast<double>(std::max(1, m_videoHeight));
    double fitW = vw;
    double fitH = vw / aspect;
    if (fitH > vh) {
        fitH = vh;
        fitW = vh * aspect;
    }
    outScaledW = std::max(1.0, fitW * m_currentZoomFactor);
    outScaledH = std::max(1.0, fitH * m_currentZoomFactor);
    if (m_fitToViewport) {
        outMaxPanX = 0.0;
        outMaxPanY = 0.0;
        return;
    }
    outMaxPanX = (outScaledW > vw + 1.0)
                     ? std::clamp((outScaledW - vw) / (2.0 * outScaledW), 0.0, 1.0)
                     : 0.0;
    outMaxPanY = (outScaledH > vh + 1.0)
                     ? std::clamp((outScaledH - vh) / (2.0 * outScaledH), 0.0, 1.0)
                     : 0.0;
}

void ProgramMonitorPanel::setViewportPan(double panX, double panY) {
    double scaledW = 1.0;
    double scaledH = 1.0;
    double maxPanX = 0.0;
    double maxPanY = 0.0;
    computeScaledVideoMetrics(scaledW, scaledH, maxPanX, maxPanY);
    m_panX = std::clamp(panX, -maxPanX, maxPanX);
    m_panY = std::clamp(panY, -maxPanY, maxPanY);
    if (m_videoWidget) {
        if (m_panX == 0.0 && m_panY == 0.0) {
            m_videoWidget->resetVideoPan();
        } else {
            m_videoWidget->setVideoPan(m_panX, m_panY);
        }
    }
    if (m_visualOverlay) {
        m_visualOverlay->setPanOffset(m_panX, m_panY);
    }
}

void ProgramMonitorPanel::applyCustomZoom(double log2Zoom) {
    const double clamped = std::clamp(log2Zoom, -2.0, 3.0);
    m_currentZoomFactor = std::pow(2.0, clamped);
    if (m_videoWidget) {
        m_videoWidget->setVideoZoom(clamped);
    }
    if (m_visualOverlay) {
        m_visualOverlay->setZoomFactor(m_currentZoomFactor);
    }
    setViewportPan(m_panX, m_panY);
}

bool ProgramMonitorPanel::isViewportEventTarget(const QObject* watched) const noexcept {
    if (!watched) {
        return false;
    }
    if (watched == m_viewportFrame || watched == m_viewportStack ||
        watched == m_visualOverlay || watched == m_videoWidget) {
        return true;
    }
    if (m_viewportStack) {
        for (int i = 0; i < m_viewportStack->count(); ++i) {
            if (watched == m_viewportStack->widget(i)) {
                return true;
            }
        }
    }
    return false;
}

void ProgramMonitorPanel::applyViewportCursor(Qt::CursorShape cursor) {
    if (m_viewportFrame) {
        m_viewportFrame->setCursor(cursor);
    }
    if (m_videoWidget && m_videoWidget->parent()) {
        m_videoWidget->setCursor(cursor);
    }
    if (m_visualOverlay && (m_handPanActive || m_panningViewport)) {
        m_visualOverlay->setCursor(cursor);
    }
}

bool ProgramMonitorPanel::eventFilter(QObject* watched, QEvent* event) {
    if (m_zoomCombo && watched == m_zoomCombo->lineEdit() && event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && m_zoomCombo->view() && !m_zoomCombo->view()->isVisible()) {
            m_zoomCombo->showPopup();
            QTimer::singleShot(0, m_zoomCombo, [this]() {
                if (m_zoomCombo && m_zoomCombo->lineEdit()) {
                    m_zoomCombo->lineEdit()->setFocus();
                    m_zoomCombo->lineEdit()->selectAll();
                }
            });
            return true;
        }
    }

    if (watched == m_viewportFrame && event->type() == QEvent::Resize) {
        if (!m_fitToViewport) {
            recomputeZoomForViewport();
        } else {
            setViewportPan(0.0, 0.0);
        }
        return QWidget::eventFilter(watched, event);
    }

    if (isViewportEventTarget(watched)) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::RightButton && !m_panningViewport) {
                const QPointF localPos = m_viewportFrame
                    ? m_viewportFrame->mapFromGlobal(me->globalPosition())
                    : me->position();
                QMenu menu(this);
                auto* copyCoordsAct = menu.addAction(QStringLiteral("Copy Video Coords (\\pos(x,y))"));
                auto* toggleGuidesAct = menu.addAction(QStringLiteral("Toggle Rulers && Center Guides"));
                toggleGuidesAct->setCheckable(true);
                toggleGuidesAct->setChecked(m_guidesVisible);
                QAction* chosen = menu.exec(me->globalPosition().toPoint());
                if (chosen == copyCoordsAct) {
                    copyVideoCoordsAt(localPos);
                } else if (chosen == toggleGuidesAct) {
                    setGuidesVisible(!m_guidesVisible);
                }
                return true;
            }
            const bool isPanTrigger =
                (me->button() == Qt::MiddleButton) ||
                (me->button() == Qt::LeftButton && m_handPanActive);
            if (isPanTrigger) {
                double scaledW = 1.0;
                double scaledH = 1.0;
                double maxPanX = 0.0;
                double maxPanY = 0.0;
                computeScaledVideoMetrics(scaledW, scaledH, maxPanX, maxPanY);
                if (maxPanX > 1e-4 || maxPanY > 1e-4) {
                    m_panningViewport = true;
                    m_panDragOriginGlobal = me->globalPosition();
                    m_panOriginX = m_panX;
                    m_panOriginY = m_panY;
                    applyViewportCursor(Qt::ClosedHandCursor);
                }
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_panningViewport) {
            auto* me = static_cast<QMouseEvent*>(event);
            const QPointF delta = me->globalPosition() - m_panDragOriginGlobal;
            double scaledW = 1.0;
            double scaledH = 1.0;
            double maxPanX = 0.0;
            double maxPanY = 0.0;
            computeScaledVideoMetrics(scaledW, scaledH, maxPanX, maxPanY);
            const double newPanX = m_panOriginX + delta.x() / std::max(1.0, scaledW);
            const double newPanY = m_panOriginY + delta.y() / std::max(1.0, scaledH);
            setViewportPan(newPanX, newPanY);
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_panningViewport) {
            m_panningViewport = false;
            applyViewportCursor(m_handPanActive ? Qt::OpenHandCursor : Qt::ArrowCursor);
            if (m_visualOverlay && !m_handPanActive) {
                m_visualOverlay->setHandPanOverride(false);
            }
            return true;
        } else if (event->type() == QEvent::MouseButtonDblClick) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (m_handPanActive || me->button() == Qt::MiddleButton) {
                setViewportPan(0.0, 0.0);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ProgramMonitorPanel::setGuidesVisible(bool visible) {
    m_guidesVisible = visible;
    if (m_guidesOverlay) {
        m_guidesOverlay->setVisible(visible);
        if (visible) {
            m_guidesOverlay->raise();
            m_guidesOverlay->update();
        }
    }
    if (m_guidesBtn) {
        const QSignalBlocker b(m_guidesBtn);
        m_guidesBtn->setChecked(visible);
    }
}

void ProgramMonitorPanel::copyVideoCoordsAt(const QPointF& widgetPos) {
    const double vw = static_cast<double>(std::max(1, m_viewportFrame ? m_viewportFrame->width() : 1));
    const double vh = static_cast<double>(std::max(1, m_viewportFrame ? m_viewportFrame->height() : 1));
    double scaledW = 1.0;
    double scaledH = 1.0;
    double maxPanX = 0.0;
    double maxPanY = 0.0;
    computeScaledVideoMetrics(scaledW, scaledH, maxPanX, maxPanY);

    const double left = (vw - scaledW) * 0.5 + m_panX * scaledW;
    const double top = (vh - scaledH) * 0.5 + m_panY * scaledH;
    const double normX = std::clamp((widgetPos.x() - left) / std::max(1.0, scaledW), 0.0, 1.0);
    const double normY = std::clamp((widgetPos.y() - top) / std::max(1.0, scaledH), 0.0, 1.0);

    const int vx = static_cast<int>(std::lround(normX * static_cast<double>(std::max(1, m_videoWidth))));
    const int vy = static_cast<int>(std::lround(normY * static_cast<double>(std::max(1, m_videoHeight))));
    const QString tag = QStringLiteral("\\pos(%1,%2)").arg(vx).arg(vy);
    if (auto* cb = QGuiApplication::clipboard()) {
        cb->setText(tag);
    }
    QToolTip::showText(QCursor::pos(), QStringLiteral("Copied %1").arg(tag), this);
}

void ProgramMonitorPanel::setPlaybackSpeed(double speed) {
    m_lastRequestedSpeed = std::clamp(speed, 0.1, 4.0);
    if (m_videoWidget) {
        m_videoWidget->setPlaybackSpeed(m_lastRequestedSpeed);
    } else {
        setPlaybackSpeedBadge(m_lastRequestedSpeed);
    }
    emit playbackSpeedChanged(m_lastRequestedSpeed);
}

double ProgramMonitorPanel::playbackSpeed() const noexcept {
    return m_videoWidget ? m_videoWidget->playbackSpeed() : m_lastRequestedSpeed;
}

bool ProgramMonitorPanel::isMediaLoaded() const noexcept {
    return m_videoWidget && m_videoWidget->isMediaLoaded();
}

bool ProgramMonitorPanel::isPaused() const noexcept {
    return !m_videoWidget || m_videoWidget->isPaused();
}

int64_t ProgramMonitorPanel::positionMs() const noexcept {
    return m_videoWidget ? m_videoWidget->positionMs() : 0;
}

int64_t ProgramMonitorPanel::precisePositionMs() const {
    return m_videoWidget ? m_videoWidget->precisePositionMs() : 0;
}

} // namespace aegicut::ui

#include "ui/app/MainWindow.hpp"

#include <QApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
#include <QSettings>
#include <QStatusBar>

#include <algorithm>

namespace aegicut::ui {

void MainWindow::resetPremiereLayout() {
    applyWorkspaceLayout(m_workspace);
}

void MainWindow::resetActiveWorkspaceLayout() {
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.remove(QStringLiteral("workspaces/v5/%1/state").arg(workspacePresetKey(m_workspace)));
    }
    applyWorkspaceLayout(m_workspace);
    statusBar()->showMessage(QStringLiteral("Reset %1 workspace layout").arg(workspacePresetName(m_workspace)), 2000);
}

void MainWindow::setWorkspacePreset(WorkspacePreset preset, bool restoreSavedState) {
    if (m_panelMaximized) {
        toggleMaximizePanelUnderCursor();
    }
    if (m_workspace != preset) {
        saveWorkspaceState();
    }
    // Disarm intrusive Karaoke Tap Mode & Quick FX preview when leaving Audio & Sync workspace
    if (m_workspace == WorkspacePreset::AudioSync && preset != WorkspacePreset::AudioSync) {
        if (m_timeline && m_timeline->isKaraokeTapMode()) {
            setKaraokeTapMode(false);
        }
        clearLuaLivePreview();
    }

    // Clear non-destructive Lua Live Preview when leaving Lua workspace
    if (m_workspace == WorkspacePreset::Lua && preset != WorkspacePreset::Lua) {
        clearLuaLivePreview();
    }

    m_workspace = preset;
    if (m_workspaceBar) {
        m_workspaceBar->setActiveWorkspace(preset);
    }

    const bool restored = restoreSavedState && restoreWorkspaceState(preset);
    if (!restored) {
        applyWorkspaceLayout(preset);
    }

    // Apply workspace-specific ergonomic defaults
    if (m_timeline && m_timeline->canvas()) {
        if (preset == WorkspacePreset::AudioSync) {
            m_timeline->canvas()->setAudioLaneHeight(100);
        } else if (preset == WorkspacePreset::Typesetting) {
            m_timeline->canvas()->setAudioLaneHeight(50);
        } else {
            m_timeline->canvas()->setAudioLaneHeight(58);
        }
    }
    if (preset == WorkspacePreset::AudioSync) {
        const int cur = currentGridSourceRow();
        refreshAudioSyncActiveLine();
        if (cur >= 0) {
            loadKaraokeRow(cur, false);
        }
        if (m_audioSyncWorkbench && m_audioSyncWorkbench->isQuickFxLivePreviewEnabled()) {
            scheduleLuaLivePreview();
        }
    }
    if (preset == WorkspacePreset::Review) {
        if (m_qcPanel) m_qcPanel->refreshAudit();
        if (m_exportPanel) m_exportPanel->refreshSummary();
    }
    if (preset == WorkspacePreset::Lua) {
        updateLuaTargetSummary();
        if (m_luaStudioPanel && m_luaStudioPanel->isLivePreviewEnabled()) {
            scheduleLuaLivePreview();
        }
    }
    if (m_programMonitor) {
        if (preset == WorkspacePreset::Typesetting) {
            m_programMonitor->setVisualToolbarVisible(true);
            m_programMonitor->setVisualToolMode(VisualToolMode::PositionMove);
        } else {
            m_programMonitor->setVisualToolMode(VisualToolMode::Off);
            m_programMonitor->setVisualToolbarVisible(false);
        }
    }
    clampWindowToAvailableScreen();
    statusBar()->showMessage(QStringLiteral("Workspace: %1").arg(workspacePresetName(preset)), 2000);
}

void MainWindow::updateEmptyWorkspaceOverlay() {
    if (!m_emptyWorkspaceWidget) {
        return;
    }
    const QDockWidget* docks[] = {
        m_programMonitorDock, m_effectDock, m_gridDock, m_rawEditorDock, m_timelineDock,
        m_karaokeDock, m_qcDock, m_exportDock, m_luaLibraryDock, m_luaStudioDock
    };
    bool anyOpen = false;
    for (const QDockWidget* d : docks) {
        if (d && !d->isHidden() && !d->isFloating()) {
            anyOpen = true;
            break;
        }
    }
    m_emptyWorkspaceWidget->setVisible(!anyOpen);
}

void MainWindow::applyWorkspaceLayout(WorkspacePreset preset) {
    // Detach and re-place docks deterministically with explicit NLE proportions
    if (m_programMonitorDock) removeDockWidget(m_programMonitorDock);
    removeDockWidget(m_effectDock);
    removeDockWidget(m_gridDock);
    removeDockWidget(m_rawEditorDock);
    removeDockWidget(m_timelineDock);
    removeDockWidget(m_karaokeDock);
    removeDockWidget(m_qcDock);
    removeDockWidget(m_exportDock);
    removeDockWidget(m_luaLibraryDock);
    removeDockWidget(m_luaStudioDock);

    if (m_programMonitorDock) m_programMonitorDock->setFloating(false);
    m_effectDock->setFloating(false);
    m_gridDock->setFloating(false);
    m_rawEditorDock->setFloating(false);
    m_timelineDock->setFloating(false);
    m_karaokeDock->setFloating(false);
    m_qcDock->setFloating(false);
    m_exportDock->setFloating(false);
    if (m_luaLibraryDock) m_luaLibraryDock->setFloating(false);
    if (m_luaStudioDock) m_luaStudioDock->setFloating(false);

    // Give Lua Studio full vertical height on the right in Lua & FX; full-width bottom elsewhere
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(
        Qt::BottomRightCorner,
        preset == WorkspacePreset::Lua ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea
    );

    switch (preset) {
        case WorkspacePreset::Subtitling: {
            // Default general-purpose workspace:
            // Top: Properties (left) | Preview (center) | Subtitle Editor (right)
            // Bottom (100% width): Tabbed Timeline & Subtitle Grid
            addDockWidget(Qt::TopDockWidgetArea, m_effectDock);
            addDockWidget(Qt::TopDockWidgetArea, m_programMonitorDock);
            addDockWidget(Qt::TopDockWidgetArea, m_rawEditorDock);
            splitDockWidget(m_effectDock, m_programMonitorDock, Qt::Horizontal);
            splitDockWidget(m_programMonitorDock, m_rawEditorDock, Qt::Horizontal);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_luaLibraryDock);
            addDockWidget(Qt::RightDockWidgetArea, m_luaStudioDock);
            tabifyDockWidget(m_timelineDock, m_gridDock);

            m_programMonitorDock->show();
            m_effectDock->show();
            m_rawEditorDock->show();
            m_timelineDock->show();
            m_gridDock->show();
            m_karaokeDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            if (m_luaLibraryDock) m_luaLibraryDock->hide();
            if (m_luaStudioDock) m_luaStudioDock->hide();
            m_timelineDock->raise();

            resizeDocks({m_effectDock, m_programMonitorDock, m_rawEditorDock}, {270, 560, 390}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {380, 250}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Typesetting: {
            // Visual Typesetting workspace:
            // Large Preview (left); right side has Properties + Subtitle Editor; slim tabbed bottom
            addDockWidget(Qt::TopDockWidgetArea, m_programMonitorDock);
            addDockWidget(Qt::TopDockWidgetArea, m_effectDock);
            addDockWidget(Qt::TopDockWidgetArea, m_rawEditorDock);
            splitDockWidget(m_programMonitorDock, m_effectDock, Qt::Horizontal);
            splitDockWidget(m_effectDock, m_rawEditorDock, Qt::Vertical);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_luaLibraryDock);
            addDockWidget(Qt::RightDockWidgetArea, m_luaStudioDock);
            tabifyDockWidget(m_timelineDock, m_gridDock);

            m_programMonitorDock->show();
            m_effectDock->show();
            m_rawEditorDock->show();
            m_timelineDock->show();
            m_gridDock->show();
            m_karaokeDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            if (m_luaLibraryDock) m_luaLibraryDock->hide();
            if (m_luaStudioDock) m_luaStudioDock->hide();
            m_timelineDock->raise();

            resizeDocks({m_programMonitorDock, m_effectDock}, {820, 340}, Qt::Horizontal);
            resizeDocks({m_effectDock, m_rawEditorDock}, {360, 180}, Qt::Vertical);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {440, 195}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::AudioSync: {
            // Precision Audio & Sync workspace:
            // Left: Preview | Right (wide dominant share): Audio & Sync Workbench / Subtitle Editor
            // Bottom: Full-width Tabbed Timeline & Subtitle Grid
            addDockWidget(Qt::TopDockWidgetArea, m_programMonitorDock);
            addDockWidget(Qt::TopDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::TopDockWidgetArea, m_rawEditorDock);
            splitDockWidget(m_programMonitorDock, m_karaokeDock, Qt::Horizontal);
            tabifyDockWidget(m_karaokeDock, m_rawEditorDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_luaLibraryDock);
            addDockWidget(Qt::RightDockWidgetArea, m_luaStudioDock);
            tabifyDockWidget(m_timelineDock, m_gridDock);

            m_effectDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            if (m_luaLibraryDock) m_luaLibraryDock->hide();
            if (m_luaStudioDock) m_luaStudioDock->hide();
            m_programMonitorDock->show();
            m_karaokeDock->show();
            m_rawEditorDock->show();
            m_timelineDock->show();
            m_gridDock->show();
            m_karaokeDock->raise();
            m_timelineDock->raise();

            resizeDocks({m_programMonitorDock, m_karaokeDock}, {520, 660}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {390, 230}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Lua: {
            // Dedicated Dual-Mode Lua Automation & Visual FX Studio Workspace:
            // Left: Lua Library & Params | Center: Preview (Live Preview) | Right (Full Height): Lua Studio IDE/Visual Builder
            // Bottom (under Left+Center): Tabbed Timeline & Subtitle Grid
            addDockWidget(Qt::TopDockWidgetArea, m_luaLibraryDock);
            addDockWidget(Qt::TopDockWidgetArea, m_programMonitorDock);
            splitDockWidget(m_luaLibraryDock, m_programMonitorDock, Qt::Horizontal);
            addDockWidget(Qt::RightDockWidgetArea, m_luaStudioDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
            addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            tabifyDockWidget(m_timelineDock, m_gridDock);

            m_effectDock->hide();
            m_rawEditorDock->hide();
            m_karaokeDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            m_programMonitorDock->show();
            m_luaLibraryDock->show();
            m_luaStudioDock->show();
            m_timelineDock->show();
            m_gridDock->show();
            m_timelineDock->raise();

            resizeDocks({m_luaLibraryDock, m_programMonitorDock, m_luaStudioDock}, {250, 480, 560}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {410, 185}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Review: {
            // Purpose-built Final Finishing Workspace ("Review & Export"):
            // Left: Live QC Issue Auditor | Center: Clean Preview | Right: Multi-Format Export Hub
            // Bottom: Slim Full-Width Subtitle Grid / Timeline
            addDockWidget(Qt::TopDockWidgetArea, m_qcDock);
            addDockWidget(Qt::TopDockWidgetArea, m_programMonitorDock);
            addDockWidget(Qt::TopDockWidgetArea, m_exportDock);
            splitDockWidget(m_qcDock, m_programMonitorDock, Qt::Horizontal);
            splitDockWidget(m_programMonitorDock, m_exportDock, Qt::Horizontal);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
            addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_luaLibraryDock);
            addDockWidget(Qt::RightDockWidgetArea, m_luaStudioDock);
            tabifyDockWidget(m_gridDock, m_timelineDock);

            m_effectDock->hide();
            m_rawEditorDock->hide();
            m_karaokeDock->hide();
            if (m_luaLibraryDock) m_luaLibraryDock->hide();
            if (m_luaStudioDock) m_luaStudioDock->hide();
            m_programMonitorDock->show();
            m_qcDock->show();
            m_exportDock->show();
            m_gridDock->show();
            m_timelineDock->show();
            m_gridDock->raise();

            resizeDocks({m_qcDock, m_programMonitorDock, m_exportDock}, {330, 520, 310}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_gridDock}, {420, 195}, Qt::Vertical);
            break;
        }
    }
    updateEmptyWorkspaceOverlay();
}

void MainWindow::saveWorkspaceState() const {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    settings.setValue(QStringLiteral("workspaces/v5/%1/state").arg(workspacePresetKey(m_workspace)), saveState());
}

bool MainWindow::restoreWorkspaceState(WorkspacePreset preset) {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return false;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    const QByteArray state = settings.value(QStringLiteral("workspaces/v5/%1/state").arg(workspacePresetKey(preset))).toByteArray();
    if (state.isEmpty()) {
        return false;
    }
    // Always ensure docks are attached before restoreState so Qt restores visibility & split ratios reliably
    applyWorkspaceLayout(preset);
    return restoreState(state);
}

void MainWindow::clampWindowToAvailableScreen() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen") ||
        isMaximized() || isFullScreen()) {
        return;
    }
    QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen();
    if (!scr) {
        return;
    }
    const QRect avail = scr->availableGeometry();
    if (!avail.isValid()) {
        return;
    }

    // Reserve approximate native frame chrome so window bottom never overflows beneath screen edge
    // (including setups with Windows taskbar docked at top/left/right).
    const QRect fg = frameGeometry();
    const QRect g = geometry();
    const int frameExtraW = std::max(0, fg.width() - g.width());
    const int frameExtraH = std::max(32, fg.height() - g.height());
    const int maxClientW = std::max(640, avail.width() - frameExtraW);
    const int maxClientH = std::max(480, avail.height() - frameExtraH);

    const int nextW = std::min(width(), maxClientW);
    const int nextH = std::min(height(), maxClientH);
    if (nextW != width() || nextH != height()) {
        resize(nextW, nextH);
    }

    QRect nextFrame = frameGeometry();
    int dx = 0;
    int dy = 0;
    if (nextFrame.bottom() > avail.bottom()) {
        dy = avail.bottom() - nextFrame.bottom();
    }
    if (nextFrame.top() + dy < avail.top()) {
        dy = avail.top() - nextFrame.top();
    }
    if (nextFrame.right() > avail.right()) {
        dx = avail.right() - nextFrame.right();
    }
    if (nextFrame.left() + dx < avail.left()) {
        dx = avail.left() - nextFrame.left();
    }
    if (dx != 0 || dy != 0) {
        move(pos() + QPoint(dx, dy));
    }
}

void MainWindow::loadSessionSettings() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        applyWorkspaceLayout(WorkspacePreset::Subtitling);
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    m_recentFiles = settings.value(QStringLiteral("files/recent")).toStringList();
    rebuildRecentFilesMenu();

    const QByteArray geom = settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geom.isEmpty()) {
        restoreGeometry(geom);
    }
    const WorkspacePreset savedWs = workspacePresetFromKey(
        settings.value(QStringLiteral("workspaces/active"), QStringLiteral("subtitling")).toString()
    );
    setWorkspacePreset(savedWs, true);
    const bool savedScrub = settings.value(QStringLiteral("playback/audioScrubbing"), false).toBool();
    setAudioScrubbingEnabled(savedScrub);
    const QString savedCol = settings.value(QStringLiteral("timeline/collisionMode"), QStringLiteral("move_track")).toString();
    setClipCollisionMode(
        savedCol == QLatin1String("overwrite")
            ? core::ClipCollisionMode::OverwriteTrim
            : core::ClipCollisionMode::MoveToOtherTrack
    );
    clampWindowToAvailableScreen();
}

void MainWindow::saveSessionSettings() const {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("workspaces/active"), workspacePresetKey(m_workspace));
    settings.setValue(QStringLiteral("files/recent"), m_recentFiles);
    saveWorkspaceState();
}

void MainWindow::toggleMaximizePanelUnderCursor() {
    if (m_panelMaximized) {
        if (m_programMonitorDock) m_programMonitorDock->setVisible(m_preMaxPreviewVisible);
        if (m_effectDock) m_effectDock->setVisible(m_preMaxEffectVisible);
        if (m_gridDock) m_gridDock->setVisible(m_preMaxGridVisible);
        if (m_rawEditorDock) m_rawEditorDock->setVisible(m_preMaxRawVisible);
        if (m_timelineDock) m_timelineDock->setVisible(m_preMaxTimelineVisible);
        if (m_karaokeDock) m_karaokeDock->setVisible(m_preMaxKaraokeVisible);
        if (m_qcDock) m_qcDock->setVisible(m_preMaxQcVisible);
        if (m_exportDock) m_exportDock->setVisible(m_preMaxExportVisible);
        if (m_luaLibraryDock) m_luaLibraryDock->setVisible(m_preMaxLuaLibVisible);
        if (m_luaStudioDock) m_luaStudioDock->setVisible(m_preMaxLuaStudioVisible);
        if (!m_preMaximizeState.isEmpty()) {
            restoreState(m_preMaximizeState);
        }
        m_panelMaximized = false;
        statusBar()->showMessage(QStringLiteral("Restored workspace layout"), 1500);
        return;
    }

    const QPoint globalPos = QCursor::pos();
    auto underCursor = [&](QWidget* w) -> bool {
        if (!w || !w->isVisible()) return false;
        return w->rect().contains(w->mapFromGlobal(globalPos));
    };

    QWidget* target = nullptr;
    if (underCursor(m_timelineDock)) target = m_timelineDock;
    else if (underCursor(m_gridDock)) target = m_gridDock;
    else if (underCursor(m_rawEditorDock)) target = m_rawEditorDock;
    else if (underCursor(m_karaokeDock)) target = m_karaokeDock;
    else if (underCursor(m_effectDock)) target = m_effectDock;
    else if (underCursor(m_qcDock)) target = m_qcDock;
    else if (underCursor(m_exportDock)) target = m_exportDock;
    else if (underCursor(m_luaLibraryDock)) target = m_luaLibraryDock;
    else if (underCursor(m_luaStudioDock)) target = m_luaStudioDock;
    else if (underCursor(m_programMonitorDock)) target = m_programMonitorDock;
    else {
        // Fallback to focused panel when cursor is outside or in headless tests
        QWidget* fw = focusWidget();
        if (fw && m_timelineDock && (fw == m_timelineDock || m_timelineDock->isAncestorOf(fw))) target = m_timelineDock;
        else if (fw && m_gridDock && (fw == m_gridDock || m_gridDock->isAncestorOf(fw))) target = m_gridDock;
        else if (fw && m_rawEditorDock && (fw == m_rawEditorDock || m_rawEditorDock->isAncestorOf(fw))) target = m_rawEditorDock;
        else if (fw && m_karaokeDock && (fw == m_karaokeDock || m_karaokeDock->isAncestorOf(fw))) target = m_karaokeDock;
        else if (fw && m_effectDock && (fw == m_effectDock || m_effectDock->isAncestorOf(fw))) target = m_effectDock;
        else if (fw && m_qcDock && (fw == m_qcDock || m_qcDock->isAncestorOf(fw))) target = m_qcDock;
        else if (fw && m_exportDock && (fw == m_exportDock || m_exportDock->isAncestorOf(fw))) target = m_exportDock;
        else if (fw && m_luaLibraryDock && (fw == m_luaLibraryDock || m_luaLibraryDock->isAncestorOf(fw))) target = m_luaLibraryDock;
        else if (fw && m_luaStudioDock && (fw == m_luaStudioDock || m_luaStudioDock->isAncestorOf(fw))) target = m_luaStudioDock;
        else target = m_programMonitorDock;
    }

    m_preMaximizeState = saveState();
    m_preMaxPreviewVisible = m_programMonitorDock && m_programMonitorDock->isVisible();
    m_preMaxEffectVisible = m_effectDock && m_effectDock->isVisible();
    m_preMaxGridVisible = m_gridDock && m_gridDock->isVisible();
    m_preMaxRawVisible = m_rawEditorDock && m_rawEditorDock->isVisible();
    m_preMaxTimelineVisible = m_timelineDock && m_timelineDock->isVisible();
    m_preMaxKaraokeVisible = m_karaokeDock && m_karaokeDock->isVisible();
    m_preMaxQcVisible = m_qcDock && m_qcDock->isVisible();
    m_preMaxExportVisible = m_exportDock && m_exportDock->isVisible();
    m_preMaxLuaLibVisible = m_luaLibraryDock && m_luaLibraryDock->isVisible();
    m_preMaxLuaStudioVisible = m_luaStudioDock && m_luaStudioDock->isVisible();

    if (m_effectDock) m_effectDock->setVisible(target == m_effectDock);
    if (m_gridDock) m_gridDock->setVisible(target == m_gridDock);
    if (m_rawEditorDock) m_rawEditorDock->setVisible(target == m_rawEditorDock);
    if (m_timelineDock) m_timelineDock->setVisible(target == m_timelineDock);
    if (m_karaokeDock) m_karaokeDock->setVisible(target == m_karaokeDock);
    if (m_qcDock) m_qcDock->setVisible(target == m_qcDock);
    if (m_exportDock) m_exportDock->setVisible(target == m_exportDock);
    if (m_luaLibraryDock) m_luaLibraryDock->setVisible(target == m_luaLibraryDock);
    if (m_luaStudioDock) m_luaStudioDock->setVisible(target == m_luaStudioDock);
    if (m_programMonitorDock) m_programMonitorDock->setVisible(target == m_programMonitorDock);

    m_panelMaximized = true;
    statusBar()->showMessage(QStringLiteral("Maximized panel (press ` again to restore)"), 1800);
}

} // namespace aegicut::ui

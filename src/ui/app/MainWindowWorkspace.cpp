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
        settings.remove(QStringLiteral("workspaces/v7/%1/state").arg(workspacePresetKey(m_workspace)));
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
        m_programMonitor->setVisualToolRailExpanded(preset == WorkspacePreset::Typesetting);
    }
    setActiveTool(preset == WorkspacePreset::Typesetting ? AppTool::VisualPosition : AppTool::Select);
    clampWindowToAvailableScreen();
    statusBar()->showMessage(QStringLiteral("Workspace: %1").arg(workspacePresetName(preset)), 2000);
}

void MainWindow::updateEmptyWorkspaceOverlay() {
    if (!m_emptyWorkspaceWidget) {
        return;
    }
    const bool anyOpen = std::any_of(m_dockEntries.begin(), m_dockEntries.end(), [](const DockEntry& e) {
        return e.dock && !e.dock->isHidden() && !e.dock->isFloating();
    });
    m_emptyWorkspaceWidget->setVisible(!anyOpen);
}

void MainWindow::applyWorkspaceLayout(WorkspacePreset preset) {
    // Detach and unfloat all registered docks deterministically
    for (const auto& entry : m_dockEntries) {
        if (entry.dock) {
            removeDockWidget(entry.dock);
            entry.dock->setFloating(false);
        }
    }

    // ToolsDock owns TopLeftCorner cleanly; bottom timeline spans full width except under Lua Studio
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(
        Qt::BottomRightCorner,
        preset == WorkspacePreset::Lua ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea
    );

    if (m_toolsDock) {
        addDockWidget(Qt::LeftDockWidgetArea, m_toolsDock);
    }

    switch (preset) {
        case WorkspacePreset::Subtitling: {
            // Top: Properties | Preview | Subtitle Editor (ToolsDock hidden by default; reclaimed width)
            // Bottom (100% width): Side-by-side Subtitle Grid | Timeline (both visible simultaneously, D2)
            addDockWidget(Qt::TopDockWidgetArea, m_effectDock);
            addDockWidget(Qt::TopDockWidgetArea, m_programMonitorDock);
            addDockWidget(Qt::TopDockWidgetArea, m_rawEditorDock);
            splitDockWidget(m_effectDock, m_programMonitorDock, Qt::Horizontal);
            splitDockWidget(m_programMonitorDock, m_rawEditorDock, Qt::Horizontal);
            addDockWidget(Qt::BottomDockWidgetArea, m_gridDock);
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            splitDockWidget(m_gridDock, m_timelineDock, Qt::Horizontal);
            addDockWidget(Qt::RightDockWidgetArea, m_karaokeDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_qcDock);
            addDockWidget(Qt::RightDockWidgetArea, m_exportDock);
            addDockWidget(Qt::LeftDockWidgetArea, m_luaLibraryDock);
            addDockWidget(Qt::RightDockWidgetArea, m_luaStudioDock);

            if (m_toolsDock) m_toolsDock->hide();
            m_programMonitorDock->show();
            m_effectDock->show();
            m_rawEditorDock->show();
            m_gridDock->show();
            m_timelineDock->show();
            m_karaokeDock->hide();
            m_qcDock->hide();
            m_exportDock->hide();
            if (m_luaLibraryDock) m_luaLibraryDock->hide();
            if (m_luaStudioDock) m_luaStudioDock->hide();

            resizeDocks({m_effectDock, m_programMonitorDock, m_rawEditorDock}, {290, 566, 396}, Qt::Horizontal);
            resizeDocks({m_gridDock, m_timelineDock}, {560, 692}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {360, 230}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Typesetting: {
            // Top: Large Preview (with Visual Tool Rail) + stacked Properties/Editor | Bottom: slim Timeline/Grid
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

            if (m_toolsDock) m_toolsDock->hide();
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

            resizeDocks({m_programMonitorDock, m_effectDock}, {842, 340}, Qt::Horizontal);
            resizeDocks({m_effectDock, m_rawEditorDock}, {340, 175}, Qt::Vertical);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {410, 185}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::AudioSync: {
            // Top: Preview | Tabbed Audio & Sync + Subtitle Editor | Bottom: Timeline/Grid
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

            if (m_toolsDock) m_toolsDock->hide();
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

            resizeDocks({m_programMonitorDock, m_karaokeDock}, {542, 660}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {365, 220}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Lua: {
            // Top: Lua Library | Preview | Right (Full Height): Lua Studio | Bottom: Timeline/Grid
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

            if (m_toolsDock) m_toolsDock->hide();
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

            resizeDocks({m_luaLibraryDock, m_programMonitorDock, m_luaStudioDock}, {240, 502, 560}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_timelineDock}, {385, 180}, Qt::Vertical);
            break;
        }
        case WorkspacePreset::Review: {
            // Top: QC Auditor | Preview | Export Hub | Bottom: Grid/Timeline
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

            if (m_toolsDock) m_toolsDock->hide();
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

            resizeDocks({m_qcDock, m_programMonitorDock, m_exportDock}, {320, 562, 300}, Qt::Horizontal);
            resizeDocks({m_programMonitorDock, m_gridDock}, {395, 185}, Qt::Vertical);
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
    settings.setValue(QStringLiteral("workspaces/v7/%1/state").arg(workspacePresetKey(m_workspace)), saveState());
}

bool MainWindow::restoreWorkspaceState(WorkspacePreset preset) {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return false;
    }
    QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
    const QByteArray state = settings.value(QStringLiteral("workspaces/v7/%1/state").arg(workspacePresetKey(preset))).toByteArray();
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
    const int64_t savedDur = settings.value(QStringLiteral("timing/defaultDurationMs"), 3000).toLongLong();
    m_defaultLineDurationMs = std::clamp<int64_t>(savedDur, 100, 3'600'000);
    setAutoPlayNextOnCommit(settings.value(QStringLiteral("timing/autoPlayNextOnCommit"), false).toBool());
    setTranslationSkipCommentsAndEmpty(settings.value(QStringLiteral("translation/skipCommentsAndEmpty"), true).toBool());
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
    settings.setValue(QStringLiteral("timing/defaultDurationMs"), static_cast<qlonglong>(m_defaultLineDurationMs));
    settings.setValue(QStringLiteral("timing/autoPlayNextOnCommit"), m_autoPlayNextOnCommit);
    settings.setValue(QStringLiteral("translation/skipCommentsAndEmpty"), m_translationSkipCommentsAndEmpty);
    saveWorkspaceState();
}

void MainWindow::toggleMaximizePanelUnderCursor() {
    if (m_panelMaximized) {
        for (const auto& entry : m_dockEntries) {
            if (entry.dock) {
                entry.dock->setVisible(entry.preMaxVisible);
            }
        }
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

    QDockWidget* target = nullptr;
    for (const auto& entry : m_dockEntries) {
        if (entry.dock != m_toolsDock && underCursor(entry.dock)) {
            target = entry.dock;
            break;
        }
    }
    if (!target) {
        // Fallback to focused panel when cursor is outside or in headless tests
        QWidget* fw = QApplication::focusWidget();
        if (!fw) fw = focusWidget();
        if (fw) {
            for (const auto& entry : m_dockEntries) {
                if (entry.dock && entry.dock != m_toolsDock &&
                    (fw == entry.dock || entry.dock->isAncestorOf(fw))) {
                    target = entry.dock;
                    break;
                }
            }
        }
    }
    if (!target) {
        target = m_programMonitorDock;
    }

    m_preMaximizeState = saveState();
    for (auto& entry : m_dockEntries) {
        entry.preMaxVisible = entry.dock && entry.dock->isVisible();
        if (entry.dock) {
            entry.dock->setVisible(entry.dock == target);
        }
    }

    m_panelMaximized = true;
    statusBar()->showMessage(QStringLiteral("Maximized panel (press ` again to restore)"), 1800);
}

} // namespace aegicut::ui

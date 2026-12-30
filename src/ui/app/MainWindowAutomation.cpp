#include "ui/app/MainWindow.hpp"

#include "automation/LuaScriptEngine.hpp"
#include "automation/VisualLuaRecipe.hpp"
#include "core/KaraokeEngine.hpp"
#include "ui/dialogs/AutomationManagerDialog.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMap>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>

#include <algorithm>
#include <set>

namespace aegicut::ui {

QString MainWindow::userLuaScriptsDir() const {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base.isEmpty() ? QDir::temp().filePath(QStringLiteral("Takari/scripts"))
                          : QDir(base).filePath(QStringLiteral("scripts"));
}

void MainWindow::initAutomationSubsystem() {
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        m_libassMetrics = std::make_shared<media::LibassTextMetrics>();
    }
    m_luaWorker = new LuaWorkerRunner(this, this);
    m_luaPreviewTimer = new QTimer(this);
    m_luaPreviewTimer->setSingleShot(true);
    m_luaPreviewTimer->setInterval(120);
    connect(m_luaPreviewTimer, &QTimer::timeout, this, [this]() {
        if (m_workspace == WorkspacePreset::AudioSync && m_audioSyncWorkbench &&
            m_audioSyncWorkbench->isQuickFxLivePreviewEnabled()) {
            runQuickFxLua(true, 0);
        } else {
            runLuaStudioScript(true, false);
        }
    });

    const QString scriptsDir = userLuaScriptsDir();
    const QString autoloadDir = QDir(scriptsDir).filePath(QStringLiteral("autoload"));
    const QString karaokeDir = QDir(scriptsDir).filePath(QStringLiteral("karaoke"));
    const QString fxDir = QDir(scriptsDir).filePath(QStringLiteral("fx"));
    const QString includeDir = QDir(scriptsDir).filePath(QStringLiteral("include"));
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString appAutoload = QDir(appDir).filePath(QStringLiteral("automation/autoload"));
    const QString appInclude = QDir(appDir).filePath(QStringLiteral("automation/include"));

    const bool isOffscreen = (QGuiApplication::platformName() == QLatin1String("offscreen"));
    if (!isOffscreen) {
        QDir().mkpath(scriptsDir);
        QDir().mkpath(autoloadDir);
        QDir().mkpath(karaokeDir);
        QDir().mkpath(fxDir);
        QDir().mkpath(includeDir);
    }

    m_luaRegistry.setSearchDirectories(
        {autoloadDir.toStdString(), appAutoload.toStdString()},
        {scriptsDir.toStdString(), karaokeDir.toStdString(), fxDir.toStdString()},
        {includeDir.toStdString(), appInclude.toStdString()}
    );
    m_luaRegistry.rescanAll();
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->refreshLuaFxCatalog(m_luaRegistry);
    }

    // Hot-reload watcher for disk scripts (disabled in headless offscreen CTest)
    if (!isOffscreen) {
        m_luaWatcher = new QFileSystemWatcher(this);
        for (const QString& d : {scriptsDir, autoloadDir, includeDir}) {
            if (QDir(d).exists()) {
                m_luaWatcher->addPath(d);
            }
        }
        connect(m_luaWatcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString&) {
            rescanAutomationScripts();
        });
        connect(m_luaWatcher, &QFileSystemWatcher::fileChanged, this, [this](const QString& path) {
            if (QFileInfo::exists(path)) {
                (void)m_luaRegistry.loadOrReloadFile(path.toStdString(), automation::ScriptOrigin::UserScript);
                if (m_luaWatcher && !m_luaWatcher->files().contains(path)) {
                    m_luaWatcher->addPath(path);
                }
                if (m_luaLibraryPanel) m_luaLibraryPanel->refreshLibrary(m_luaRegistry);
                rebuildAutomationMenu();
                // Hot-reload active editor if user modified the same file externally (without clobbering unsaved edits)
                if (m_luaStudioPanel && !m_luaStudioPanel->activeFilePath().isEmpty() &&
                    m_luaStudioPanel->activeFilePath() == path) {
                    if (m_luaStudioPanel->isDirty()) {
                        statusBar()->showMessage(
                            QStringLiteral("External change detected on %1 (kept unsaved edits in Lua Studio)")
                                .arg(QFileInfo(path).fileName()),
                            4000
                        );
                        return;
                    }
                    if (const auto* s = m_luaRegistry.findByPath(path.toStdString())) {
                        m_luaStudioPanel->openScriptSource(
                            QString::fromStdString(s->id),
                            QString::fromStdString(s->metadata.scriptName),
                            path,
                            QString::fromStdString(s->sourceCode),
                            false,
                            false
                        );
                    }
                }
                statusBar()->showMessage(QStringLiteral("Hot-reloaded Lua script: %1").arg(QFileInfo(path).fileName()), 2500);
            }
        });
    }

    // Wire LuaWorkerRunner signals
    connect(m_luaWorker, &LuaWorkerRunner::progressUpdated, this, [this](double pct, const QString& task) {
        if (m_luaStudioPanel) {
            m_luaStudioPanel->setRunningState(
                true,
                QStringLiteral("Running %1% %2").arg(static_cast<int>(pct)).arg(task)
            );
        }
    });
    connect(m_luaWorker, &LuaWorkerRunner::statusTextRequested, this, [this](const QString& text) {
        statusBar()->showMessage(text, 3000);
    });
    connect(m_luaWorker, &LuaWorkerRunner::finished, this, &MainWindow::handleLuaWorkerFinished);

    // Wire LuaLibraryPanel & LuaStudioPanel
    if (m_luaLibraryPanel) {
        m_luaLibraryPanel->refreshLibrary(m_luaRegistry);
        connect(m_luaLibraryPanel, &LuaLibraryPanel::scriptSelected, this, [this](const QString& id, const QString& path) {
            const automation::LoadedLuaScript* s = !path.isEmpty()
                ? m_luaRegistry.findByPath(path.toStdString())
                : m_luaRegistry.findById(id.toStdString());
            if (!s || !m_luaStudioPanel) return;
            const QString resolvedId = QString::fromStdString(s->id);
            m_luaActiveParams.clear();
            m_luaStudioPanel->openScriptSource(
                resolvedId,
                QString::fromStdString(s->metadata.scriptName.empty() ? s->id : s->metadata.scriptName),
                QString::fromStdString(s->filePath),
                QString::fromStdString(s->sourceCode),
                true,
                false
            );
            m_luaLibraryPanel->setActiveScriptParams(resolvedId, s->metadata.params);
            m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
            if (m_luaStudioPanel->isLivePreviewEnabled() && m_workspace == WorkspacePreset::Lua) {
                scheduleLuaLivePreview();
            }
        });
        connect(m_luaLibraryPanel, &LuaLibraryPanel::visualRecipeSelected, this, [this](int idx) {
            const auto recipes = automation::builtinVisualRecipes();
            if (idx < 0 || static_cast<size_t>(idx) >= recipes.size() || !m_luaStudioPanel) return;
            const auto& recipe = recipes[static_cast<size_t>(idx)];
            m_luaActiveParams.clear();
            m_luaStudioPanel->openVisualRecipe(recipe, false);
            m_luaLibraryPanel->setActiveScriptParams(QString::fromStdString(recipe.id), recipe.params);
            m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
            if (m_luaStudioPanel->isLivePreviewEnabled() && m_workspace == WorkspacePreset::Lua) {
                scheduleLuaLivePreview();
            }
        });
        connect(m_luaLibraryPanel, &LuaLibraryPanel::newScriptRequested, this, [this]() {
            if (m_luaStudioPanel) m_luaStudioPanel->createNewScript();
        });
        connect(m_luaLibraryPanel, &LuaLibraryPanel::loadFileRequested, this, [this]() {
            const QString path = QFileDialog::getOpenFileName(
                this,
                QStringLiteral("Open Lua Automation Script"),
                userLuaScriptsDir(),
                QStringLiteral("Lua Script (*.lua);;All Files (*.*)")
            );
            if (path.isEmpty()) return;
            if (const auto* s = m_luaRegistry.loadOrReloadFile(path.toStdString(), automation::ScriptOrigin::UserScript)) {
                if (m_luaWatcher && !m_luaWatcher->files().contains(path)) {
                    m_luaWatcher->addPath(path);
                }
                m_luaLibraryPanel->refreshLibrary(m_luaRegistry);
                rebuildAutomationMenu();
                if (m_luaStudioPanel) {
                    const QString resolvedId = QString::fromStdString(s->id);
                    m_luaActiveParams.clear();
                    m_luaStudioPanel->openScriptSource(
                        resolvedId,
                        QString::fromStdString(s->metadata.scriptName),
                        path,
                        QString::fromStdString(s->sourceCode),
                        true,
                        false
                    );
                    m_luaLibraryPanel->setActiveScriptParams(resolvedId, s->metadata.params);
                    m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
                    if (m_luaStudioPanel->isLivePreviewEnabled() && m_workspace == WorkspacePreset::Lua) {
                        scheduleLuaLivePreview();
                    }
                }
            }
        });
        connect(m_luaLibraryPanel, &LuaLibraryPanel::rescanRequested, this, &MainWindow::rescanAutomationScripts);
        connect(m_luaLibraryPanel, &LuaLibraryPanel::managerRequested, this, &MainWindow::openAutomationManagerDialog);
        connect(m_luaLibraryPanel, &LuaLibraryPanel::quickApplyRequested, this, [this]() {
            runLuaStudioScript(false, false);
        });
        connect(m_luaLibraryPanel, &LuaLibraryPanel::paramsChanged, this, [this](const automation::LuaParamMap& vals) {
            m_luaActiveParams = vals;
            if (m_luaStudioPanel && m_luaStudioPanel->isLivePreviewEnabled() && m_workspace == WorkspacePreset::Lua) {
                scheduleLuaLivePreview();
            }
        });
        connect(m_luaLibraryPanel, &LuaLibraryPanel::insertParamsSnippetRequested, this, [this]() {
            if (m_luaStudioPanel) m_luaStudioPanel->insertParamsBoilerplate();
        });
    }

    if (m_luaStudioPanel) {
        connect(m_luaStudioPanel, &LuaStudioPanel::sourceEdited, this, [this](const QString& src, const QString& scriptId) {
            // Re-inspect takari.params() live when code or visual recipe changes
            automation::LuaRunOptions opt;
            opt.includePaths = m_luaRegistry.includeDirs();
            opt.scriptId = scriptId.toStdString();
            const auto meta = automation::inspectLuaScript(src.toStdString(), opt);
            if (meta.ok && m_luaLibraryPanel) {
                m_luaLibraryPanel->setActiveScriptParams(scriptId, meta.params, m_luaActiveParams);
                m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
            }
            if (m_luaStudioPanel->isLivePreviewEnabled() && m_workspace == WorkspacePreset::Lua) {
                scheduleLuaLivePreview();
            }
        });
        connect(m_luaStudioPanel, &LuaStudioPanel::livePreviewToggled, this, [this](bool enabled) {
            if (!enabled) {
                clearLuaLivePreview();
            } else {
                scheduleLuaLivePreview();
            }
        });
        connect(m_luaStudioPanel, &LuaStudioPanel::bypassPreviewToggled, this, [this](bool bypassed) {
            m_luaPreviewBypass = bypassed;
            syncLiveAssToPlayer();
        });
        connect(m_luaStudioPanel, &LuaStudioPanel::previewRequested, this, [this]() {
            runLuaStudioScript(true, false);
        });
        connect(m_luaStudioPanel, &LuaStudioPanel::applyRequested, this, [this](bool allLines) {
            runLuaStudioScript(false, allLines);
        });
        connect(m_luaStudioPanel, &LuaStudioPanel::revertScriptFxRequested, this, &MainWindow::revertActiveLuaScriptFx);
        connect(m_luaStudioPanel, &LuaStudioPanel::saveScriptRequested, this, &MainWindow::saveLuaStudioScript);
        connect(m_luaStudioPanel, &LuaStudioPanel::cancelRunRequested, this, [this]() {
            if (m_luaWorker) m_luaWorker->cancelActive();
            if (m_luaStudioPanel) m_luaStudioPanel->setRunningState(false, QStringLiteral("Cancelling..."));
        });

        // Preload beginner-friendly Neon Dual-Layer Glow visual recipe (works immediately on any subtitle)
        const auto starterRecipes = automation::builtinVisualRecipes();
        if (!starterRecipes.empty()) {
            m_luaStudioPanel->openVisualRecipe(starterRecipes.front());
            if (m_luaLibraryPanel) {
                m_luaLibraryPanel->setActiveScriptParams(starterRecipes.front().params);
                m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
            }
        } else if (!m_luaRegistry.scripts().empty()) {
            const auto& first = m_luaRegistry.scripts().front();
            m_luaStudioPanel->openScriptSource(
                QString::fromStdString(first.id),
                QString::fromStdString(first.metadata.scriptName),
                QString::fromStdString(first.filePath),
                QString::fromStdString(first.sourceCode),
                false
            );
            if (m_luaLibraryPanel) {
                m_luaLibraryPanel->setActiveScriptParams(first.metadata.params);
                m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
            }
        }
    }

    updateLuaTargetSummary();
    rebuildAutomationMenu();
}

void MainWindow::updateLuaTargetSummary() {
    if (!m_luaStudioPanel || !m_model) return;
    const auto sel = selectedRows();
    if (sel.empty()) {
        m_luaStudioPanel->setTargetSummary(
            QStringLiteral("Target: No lines selected — select clip(s) on Timeline/Grid or click Apply All"),
            true
        );
        return;
    }

    size_t totalKaraSyls = 0;
    size_t nonEmptyCount = 0;
    QString activePreview;
    const int active = currentGridSourceRow();

    for (const int r : sel) {
        if (const auto* ev = m_model->eventAt(r)) {
            const std::string plain = ev->visibleText();
            if (!plain.empty()) ++nonEmptyCount;
            if (core::eventHasKaraokeTags(ev->text)) {
                totalKaraSyls += core::parseKaraokeSyllables(ev->text).size();
            }
            if (r == active || activePreview.isEmpty()) {
                activePreview = QString::fromStdString(plain).simplified();
                if (activePreview.size() > 34) {
                    activePreview = activePreview.left(33) + QStringLiteral("…");
                }
            }
        }
    }

    QString summary;
    if (sel.size() == 1) {
        summary = QStringLiteral("Target: Line #%1%2 • %3 karaoke syl(s)")
                      .arg(sel.front() + 1)
                      .arg(activePreview.isEmpty() ? QStringLiteral(" (empty text)")
                                                   : QStringLiteral(" (\"%1\")").arg(activePreview))
                      .arg(totalKaraSyls);
    } else {
        summary = QStringLiteral("Target: %1 selected lines • %2 karaoke syl(s)")
                      .arg(sel.size())
                      .arg(totalKaraSyls);
    }
    m_luaStudioPanel->setTargetSummary(summary, nonEmptyCount == 0);
}

QtAutomationSnapshot MainWindow::captureAutomationSnapshot() const {
    QtAutomationSnapshot snap;
    if (m_programMonitor && m_programMonitor->videoWidget()) {
        auto* vw = m_programMonitor->videoWidget();
        snap.frameIndex = vw->frameTimeIndex();
        snap.hasMedia = vw->isMediaLoaded();
        snap.fps = vw->fps();
    }
    snap.videoWidth = m_lastVideoWidth;
    snap.videoHeight = m_lastVideoHeight;
    snap.keyframesMs = m_keyframeTimesMs;
    snap.fileName = m_currentFilePath.isEmpty() ? std::string{} : QFileInfo(m_currentFilePath).fileName().toStdString();
    snap.scriptDirPath = m_currentFilePath.isEmpty() ? std::string{} : QFileInfo(m_currentFilePath).path().toStdString();
    snap.userDataDirPath = userLuaScriptsDir().toStdString();
    snap.projectProps.videoFile = m_currentMediaPath.toStdString();
    snap.projectProps.activeRow = currentGridSourceRow();
    if (m_loopInMs >= 0 && m_loopOutMs > m_loopInMs) {
        snap.audioSelection = automation::AudioSelection{m_loopInMs, m_loopOutMs};
    }
    snap.audioFeatures = m_audioFeaturesSnapshot;
    snap.libassMetrics = m_libassMetrics;
    return snap;
}

void MainWindow::rescanAutomationScripts() {
    m_luaRegistry.rescanAll();
    if (m_luaLibraryPanel) {
        m_luaLibraryPanel->refreshLibrary(m_luaRegistry);
    }
    if (m_audioSyncWorkbench) {
        m_audioSyncWorkbench->refreshLuaFxCatalog(m_luaRegistry);
    }
    rebuildAutomationMenu();
    statusBar()->showMessage(
        QStringLiteral("Rescanned Lua automation scripts (%1 loaded)").arg(m_luaRegistry.scripts().size()),
        2500
    );
}

void MainWindow::rebuildAutomationMenu() {
    if (!m_automationMenu) return;
    m_automationMenu->clear();

    m_automationMenu->addAction(
        QStringLiteral("Open &Lua Studio Workspace"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L),
        this,
        [this]() { setWorkspacePreset(WorkspacePreset::Lua, true); }
    );
    m_automationMenu->addAction(
        QStringLiteral("Automation &Manager..."),
        this,
        &MainWindow::openAutomationManagerDialog
    );
    m_automationMenu->addAction(
        QStringLiteral("&Rescan Autoload Scripts"),
        this,
        &MainWindow::rescanAutomationScripts
    );
    m_automationMenu->addSeparator();

    const auto macros = m_luaRegistry.allEnabledMacros();
    if (macros.empty()) {
        auto* noneAct = m_automationMenu->addAction(QStringLiteral("(No Registered Macros)"));
        noneAct->setEnabled(false);
        return;
    }

    QMap<QString, QMenu*> subMenus;
    for (const auto& entry : macros) {
        const QString fullName = QString::fromStdString(entry.macro.name);
        const QStringList parts = fullName.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QMenu* targetMenu = m_automationMenu;
        QString leafTitle = fullName;
        if (parts.size() > 1) {
            QString pathKey;
            for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
                if (!pathKey.isEmpty()) pathKey += QLatin1Char('/');
                pathKey += parts[i];
                if (!subMenus.contains(pathKey)) {
                    subMenus.insert(pathKey, targetMenu->addMenu(parts[i]));
                }
                targetMenu = subMenus.value(pathKey);
            }
            leafTitle = parts.last();
        }

        const QString scriptId = QString::fromStdString(entry.scriptId);
        const QString scriptPath = QString::fromStdString(entry.scriptPath);
        const QString macroName = QString::fromStdString(entry.macro.name);
        auto* act = targetMenu->addAction(leafTitle, this, [this, scriptId, scriptPath, macroName]() {
            runAutomationMacro(scriptId, scriptPath, macroName);
        });
        if (!entry.macro.description.empty()) {
            act->setStatusTip(QString::fromStdString(entry.macro.description));
        }
    }
}

void MainWindow::openAutomationManagerDialog() {
    AutomationManagerDialog dlg(&m_luaRegistry, userLuaScriptsDir(), this);
    dlg.setOnRegistryChanged([this]() {
        if (m_luaLibraryPanel) m_luaLibraryPanel->refreshLibrary(m_luaRegistry);
        rebuildAutomationMenu();
    });
    dlg.exec();
}

void MainWindow::runAutomationMacro(const QString& scriptId, const QString& scriptPath, const QString& macroName) {
    const automation::LoadedLuaScript* s = !scriptPath.isEmpty()
        ? m_luaRegistry.findByPath(scriptPath.toStdString())
        : m_luaRegistry.findById(scriptId.toStdString());
    if (!s || !m_model || !m_undoStack) return;

    const auto sel = selectedRows();
    std::vector<size_t> selIndices;
    selIndices.reserve(sel.size());
    for (const int r : sel) {
        if (r >= 0) selIndices.push_back(static_cast<size_t>(r));
    }

    QtAutomationHost host(this, captureAutomationSnapshot());
    automation::LuaRunOptions opt;
    opt.host = &host;
    opt.includePaths = m_luaRegistry.includeDirs();
    if (!s->filePath.empty()) {
        const QString dir = QFileInfo(QString::fromStdString(s->filePath)).path();
        if (!dir.isEmpty()) opt.includePaths.insert(opt.includePaths.begin(), dir.toStdString());
    }
    opt.scriptId = s->id;
    opt.chunkName = s->filePath.empty() ? (s->id + ".lua") : QFileInfo(QString::fromStdString(s->filePath)).fileName().toStdString();
    opt.macroName = macroName.toStdString();
    opt.timeoutMs = 20000;

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = automation::runLuaScript(after, selIndices, currentGridSourceRow(), s->sourceCode, opt);
    if (m_luaStudioPanel) {
        m_luaStudioPanel->displayExecutionResult(res, false);
    }
    if (!res.ok) {
        statusBar()->showMessage(QStringLiteral("Lua Error: %1").arg(QString::fromStdString(res.errorMessage)), 5000);
        return;
    }
    if (res.cancelled) {
        statusBar()->showMessage(QStringLiteral("Lua macro cancelled"), 2000);
        return;
    }
    if (res.changed) {
        clearLuaLivePreview();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QString::fromStdString(res.undoDescription)
        ));
        if (m_effectControls) m_effectControls->refreshStyleOptions();
        if (m_gridPanel) m_gridPanel->refreshStyleOptions();
        if (m_rawAssEditor) m_rawAssEditor->refreshStyleOptions();
    }
    if (res.newSelectedRows.has_value() && !res.newSelectedRows->empty()) {
        std::set<int> nextSel;
        for (const size_t r : *res.newSelectedRows) {
            if (static_cast<int>(r) < m_model->rowCount()) nextSel.insert(static_cast<int>(r));
        }
        if (!nextSel.empty()) {
            const int primary = (res.newActiveRow && nextSel.contains(*res.newActiveRow))
                ? *res.newActiveRow
                : *nextSel.begin();
            selectRows(nextSel, primary);
        }
    }
    statusBar()->showMessage(
        QStringLiteral("%1 (%2 ms)").arg(QString::fromStdString(res.undoDescription)).arg(res.elapsedMs, 0, 'f', 1),
        3500
    );
}

void MainWindow::scheduleLuaLivePreview() {
    if (m_luaPreviewTimer) {
        m_luaPreviewTimer->start();
    }
}

void MainWindow::clearLuaLivePreview() {
    if (m_luaPreviewTimer && m_luaPreviewTimer->isActive()) {
        m_luaPreviewTimer->stop();
    }
    if (m_luaWorker) {
        m_luaWorker->cancelActive();
    }
    if (m_luaPreviewDoc.has_value()) {
        m_luaPreviewDoc.reset();
        syncLiveAssToPlayer();
    }
}

void MainWindow::runLuaStudioScript(bool isPreview, bool allLines) {
    if (!m_luaStudioPanel || !m_model) return;
    const QString src = m_luaStudioPanel->currentSourceCode();
    if (src.trimmed().isEmpty()) return;

    std::vector<size_t> targetRows;
    if (allLines) {
        targetRows.reserve(static_cast<size_t>(m_model->rowCount()));
        for (int i = 0; i < m_model->rowCount(); ++i) {
            targetRows.push_back(static_cast<size_t>(i));
        }
    } else {
        const auto sel = selectedRows();
        targetRows.reserve(sel.size());
        for (const int r : sel) {
            if (r >= 0) targetRows.push_back(static_cast<size_t>(r));
        }
    }

    LuaAsyncRequest req;
    req.isPreview = isPreview;
    req.document = m_model->document();
    req.selectedRows = std::move(targetRows);
    req.activeRow = currentGridSourceRow();
    req.scriptSource = src.toStdString();
    req.scriptId = m_luaStudioPanel->activeScriptId().toStdString();
    req.chunkName = m_luaStudioPanel->activeFilePath().isEmpty()
        ? (req.scriptId + ".lua")
        : QFileInfo(m_luaStudioPanel->activeFilePath()).fileName().toStdString();
    req.includePaths = m_luaRegistry.includeDirs();
    if (!m_luaStudioPanel->activeFilePath().isEmpty()) {
        const QString dir = QFileInfo(m_luaStudioPanel->activeFilePath()).path();
        if (!dir.isEmpty()) req.includePaths.insert(req.includePaths.begin(), dir.toStdString());
    }
    req.paramValues = m_luaActiveParams;
    req.hostSnapshot = captureAutomationSnapshot();
    req.timeoutMs = isPreview ? 3000 : 20000;

    // In headless offscreen tests, execute synchronously for deterministic immediate verification
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        QtAutomationHost host(this, req.hostSnapshot);
        automation::LuaRunOptions opt;
        opt.host = &host;
        opt.paramValues = req.paramValues;
        opt.includePaths = req.includePaths;
        opt.scriptId = req.scriptId;
        opt.chunkName = req.chunkName;
        opt.timeoutMs = req.timeoutMs;
        opt.previewMode = isPreview;

        core::AssDocument working = req.document;
        const auto res = automation::runLuaScript(working, req.selectedRows, req.activeRow, req.scriptSource, opt);
        handleLuaWorkerFinished(0, isPreview, working, res);
        return;
    }

    m_luaStudioPanel->setRunningState(true, isPreview ? QStringLiteral("Previewing...") : QStringLiteral("Running..."));
    if (m_luaWorker) {
        m_luaWorker->runAsync(std::move(req));
    }
}

void MainWindow::handleLuaWorkerFinished(
    quint64 /*requestId*/,
    bool isPreview,
    const core::AssDocument& resultDocument,
    const automation::LuaExecutionResult& res
) {
    if (m_luaStudioPanel) {
        m_luaStudioPanel->displayExecutionResult(res, isPreview);
    }
    if (!res.ok || res.cancelled) {
        return;
    }

    if (isPreview) {
        m_luaPreviewDoc = resultDocument;
        syncLiveAssToPlayer();
        return;
    }

    // Commit Apply atomically to QUndoStack
    if (res.changed && m_model && m_undoStack) {
        m_luaPreviewDoc.reset();
        core::AssDocument before = m_model->document();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model,
            std::move(before),
            resultDocument,
            QString::fromStdString(res.undoDescription)
        ));
        if (m_effectControls) m_effectControls->refreshStyleOptions();
        if (m_gridPanel) m_gridPanel->refreshStyleOptions();
        if (m_rawAssEditor) m_rawAssEditor->refreshStyleOptions();
        statusBar()->showMessage(QStringLiteral("Applied %1").arg(QString::fromStdString(res.undoDescription)), 3500);
    }
    if (res.newSelectedRows.has_value() && !res.newSelectedRows->empty() && m_model) {
        std::set<int> nextSel;
        for (const size_t r : *res.newSelectedRows) {
            if (static_cast<int>(r) < m_model->rowCount()) nextSel.insert(static_cast<int>(r));
        }
        if (!nextSel.empty()) {
            const int primary = (res.newActiveRow && nextSel.contains(*res.newActiveRow))
                ? *res.newActiveRow
                : *nextSel.begin();
            selectRows(nextSel, primary);
        }
    }
}

void MainWindow::revertActiveLuaScriptFx(const QString& scriptId) {
    if (!m_model || !m_undoStack) return;
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const size_t touched = automation::revertLuaScriptFx(after, scriptId.toStdString());
    if (touched == 0) {
        statusBar()->showMessage(QStringLiteral("No generated Lua FX lines found for '%1'").arg(scriptId), 2500);
        return;
    }
    clearLuaLivePreview();
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model,
        std::move(before),
        std::move(after),
        QStringLiteral("Revert Lua FX (%1)").arg(scriptId)
    ));
    statusBar()->showMessage(QStringLiteral("Reverted %1 Lua FX line(s)").arg(touched), 3000);
}

void MainWindow::saveLuaStudioScript(const QString& suggestedPath, const QString& sourceCode, bool forceSaveAs) {
    QString targetPath = forceSaveAs ? QString() : suggestedPath;
    if (targetPath.isEmpty()) {
        const QString dir = userLuaScriptsDir();
        QDir().mkpath(dir);
        const QString defName = suggestedPath.isEmpty()
            ? ((m_luaStudioPanel ? m_luaStudioPanel->activeScriptId() : QStringLiteral("takari_script"))
               + QStringLiteral(".lua"))
            : QFileInfo(suggestedPath).fileName();
        targetPath = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Save Lua Script"),
            QDir(dir).filePath(defName),
            QStringLiteral("Lua Script (*.lua)")
        );
        if (targetPath.isEmpty()) return;
    }

    QFile f(targetPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        statusBar()->showMessage(QStringLiteral("Failed to write Lua script: %1").arg(targetPath), 4000);
        return;
    }
    f.write(sourceCode.toUtf8());
    f.close();
    if (m_luaStudioPanel) {
        m_luaStudioPanel->markSaved();
    }

    (void)m_luaRegistry.loadOrReloadFile(targetPath.toStdString(), automation::ScriptOrigin::UserScript);
    if (m_luaWatcher && !m_luaWatcher->files().contains(targetPath)) {
        m_luaWatcher->addPath(targetPath);
    }
    if (m_luaLibraryPanel) m_luaLibraryPanel->refreshLibrary(m_luaRegistry);
    if (m_audioSyncWorkbench) m_audioSyncWorkbench->refreshLuaFxCatalog(m_luaRegistry);
    rebuildAutomationMenu();
    statusBar()->showMessage(QStringLiteral("Saved Lua script: %1").arg(QFileInfo(targetPath).fileName()), 3000);
}

void MainWindow::runQuickFxLua(bool isPreview, int scopeMode) {
    if (!m_audioSyncWorkbench || !m_model) {
        return;
    }
    const QString src = m_audioSyncWorkbench->selectedQuickFxSourceCode();
    if (src.trimmed().isEmpty()) {
        return;
    }

    std::vector<size_t> targetRows;
    const int n = m_model->rowCount();
    if (scopeMode == 2) {
        // Apply to all timed karaoke lines (or all non-comment lines if none have \k)
        for (int i = 0; i < n; ++i) {
            if (const auto* ev = m_model->eventAt(i);
                ev && ev->type == core::AssEventType::Dialogue && core::eventHasKaraokeTags(ev->text)) {
                targetRows.push_back(static_cast<size_t>(i));
            }
        }
        if (targetRows.empty()) {
            for (int i = 0; i < n; ++i) {
                if (const auto* ev = m_model->eventAt(i); ev && ev->type == core::AssEventType::Dialogue) {
                    targetRows.push_back(static_cast<size_t>(i));
                }
            }
        }
    } else if (scopeMode == 1) {
        // Apply to all lines sharing the active row's Style
        const auto* activeEv = m_model->eventAt(currentGridSourceRow());
        const std::string targetStyle = activeEv ? activeEv->style : std::string{};
        for (int i = 0; i < n; ++i) {
            if (const auto* ev = m_model->eventAt(i);
                ev && ev->type == core::AssEventType::Dialogue && ev->style == targetStyle) {
                targetRows.push_back(static_cast<size_t>(i));
            }
        }
    } else {
        const auto sel = selectedRows();
        targetRows.reserve(sel.size());
        for (const int r : sel) {
            if (r >= 0) targetRows.push_back(static_cast<size_t>(r));
        }
    }

    if (targetRows.empty()) {
        if (!isPreview) {
            statusBar()->showMessage(QStringLiteral("Select at least one subtitle line to apply Quick FX (Lua)"), 2500);
        }
        return;
    }

    LuaAsyncRequest req;
    req.isPreview = isPreview;
    req.document = m_model->document();
    req.selectedRows = std::move(targetRows);
    req.activeRow = currentGridSourceRow();
    req.scriptSource = src.toStdString();
    req.scriptId = m_audioSyncWorkbench->selectedQuickFxId().toStdString();
    const QString fp = m_audioSyncWorkbench->selectedQuickFxFilePath();
    req.chunkName = fp.isEmpty() ? (req.scriptId + ".lua") : QFileInfo(fp).fileName().toStdString();
    req.includePaths = m_luaRegistry.includeDirs();
    if (!fp.isEmpty()) {
        const QString dir = QFileInfo(fp).path();
        if (!dir.isEmpty()) req.includePaths.insert(req.includePaths.begin(), dir.toStdString());
    }
    req.paramValues = m_audioSyncWorkbench->currentQuickFxParams();
    req.hostSnapshot = captureAutomationSnapshot();
    req.timeoutMs = isPreview ? 3000 : 20000;

    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        QtAutomationHost host(this, req.hostSnapshot);
        automation::LuaRunOptions opt;
        opt.host = &host;
        opt.paramValues = req.paramValues;
        opt.includePaths = req.includePaths;
        opt.scriptId = req.scriptId;
        opt.chunkName = req.chunkName;
        opt.timeoutMs = req.timeoutMs;
        opt.previewMode = isPreview;

        core::AssDocument working = req.document;
        const auto res = automation::runLuaScript(working, req.selectedRows, req.activeRow, req.scriptSource, opt);
        handleLuaWorkerFinished(0, isPreview, working, res);
        return;
    }

    if (m_luaWorker) {
        m_luaWorker->runAsync(std::move(req));
    }
}

void MainWindow::runBuiltInKaraTemplater() {
    if (const auto* s = m_luaRegistry.findById("aegisub_kara_templater")) {
        const QString macroName = s->metadata.macros.empty()
                                      ? QString()
                                      : QString::fromStdString(s->metadata.macros.front().name);
        runAutomationMacro(QString::fromStdString(s->id), QString::fromStdString(s->filePath), macroName);
    }
}

void MainWindow::customizeQuickFxInLuaWorkspace() {
    if (!m_audioSyncWorkbench || !m_luaStudioPanel) {
        setWorkspacePreset(WorkspacePreset::Lua, true);
        return;
    }
    const bool isRecipe = m_audioSyncWorkbench->selectedQuickFxIsVisualRecipe();
    const int recipeIdx = m_audioSyncWorkbench->selectedQuickFxVisualRecipeIndex();
    const QString id = m_audioSyncWorkbench->selectedQuickFxId();
    const QString path = m_audioSyncWorkbench->selectedQuickFxFilePath();
    const QString src = m_audioSyncWorkbench->selectedQuickFxSourceCode();
    const auto params = m_audioSyncWorkbench->currentQuickFxParams();

    setWorkspacePreset(WorkspacePreset::Lua, true);
    if (isRecipe && recipeIdx >= 0) {
        const auto recipes = automation::builtinVisualRecipes();
        if (static_cast<size_t>(recipeIdx) < recipes.size()) {
            const auto& recipe = recipes[static_cast<size_t>(recipeIdx)];
            m_luaStudioPanel->openVisualRecipe(recipe, false);
            if (m_luaLibraryPanel) {
                m_luaLibraryPanel->setActiveScriptParams(QString::fromStdString(recipe.id), recipe.params, params, true);
                m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
            }
            return;
        }
    }
    m_luaStudioPanel->openScriptSource(id, id, path, src, true, false);
    if (m_luaLibraryPanel) {
        automation::LuaRunOptions opt;
        opt.includePaths = m_luaRegistry.includeDirs();
        opt.scriptId = id.toStdString();
        const auto meta = automation::inspectLuaScript(src.toStdString(), opt);
        if (meta.ok) {
            m_luaLibraryPanel->setActiveScriptParams(id, meta.params, params, true);
            m_luaActiveParams = m_luaLibraryPanel->paramsWidget()->currentValues();
        }
    }
}

} // namespace aegicut::ui

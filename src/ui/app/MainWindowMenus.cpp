#include "ui/app/MainWindow.hpp"
#include "ui/dialogs/EcosystemDialogs.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QMenuBar>
#include <QSettings>
#include <QSizePolicy>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>

#include <cmath>
#include <set>

namespace aegicut::ui {

void MainWindow::addRecentFile(const QString& filePath) {
    const QString cleaned = QDir::toNativeSeparators(QFileInfo(filePath).absoluteFilePath());
    if (cleaned.isEmpty()) {
        return;
    }
    m_recentFiles.removeAll(cleaned);
    m_recentFiles.prepend(cleaned);
    while (m_recentFiles.size() > 10) {
        m_recentFiles.removeLast();
    }
    rebuildRecentFilesMenu();
    if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
        QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
        settings.setValue(QStringLiteral("files/recent"), m_recentFiles);
    }
}

void MainWindow::rebuildRecentFilesMenu() {
    if (!m_recentFilesMenu) {
        return;
    }
    m_recentFilesMenu->clear();
    if (m_recentFiles.isEmpty()) {
        auto* emptyAct = m_recentFilesMenu->addAction(QStringLiteral("(No Recent Files)"));
        emptyAct->setEnabled(false);
        return;
    }
    for (const QString& path : m_recentFiles) {
        const QFileInfo fi(path);
        const QString label = QStringLiteral("%1  (%2)").arg(fi.fileName(), fi.path());
        m_recentFilesMenu->addAction(label, this, [this, path]() {
            const QString ext = QFileInfo(path).suffix().toLower();
            if (isProjectExtension(ext) || isSubtitleExtension(ext)) {
                if (maybeSaveBeforeDiscard()) {
                    openFile(path);
                }
            } else if (isMediaExtension(ext)) {
                openMediaFile(path);
            }
        });
    }
    m_recentFilesMenu->addSeparator();
    m_recentFilesMenu->addAction(QStringLiteral("Clear Recent Files"), this, [this]() {
        m_recentFiles.clear();
        rebuildRecentFilesMenu();
        if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
            QSettings settings(QStringLiteral("Takari"), QStringLiteral("Takari"));
            settings.remove(QStringLiteral("files/recent"));
        }
    });
}

void MainWindow::setupMenusAndToolbar() {
    // 1. &File
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    auto* newAct = fileMenu->addAction(QIcon(QStringLiteral(":/icons/new.svg")), QStringLiteral("&New Project"), QKeySequence::New, this, [this]() {
        if (maybeSaveBeforeDiscard()) {
            newDocument();
        }
    });
    auto* openAct = fileMenu->addAction(QIcon(QStringLiteral(":/icons/open.svg")), QStringLiteral("&Open Project / Subtitle..."), QKeySequence::Open, this, &MainWindow::openSubtitleFileDialog);
    auto* openMediaAct = fileMenu->addAction(
        QIcon(QStringLiteral(":/icons/open-media.svg")),
        QStringLiteral("Open &Video / Audio..."),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O),
        this,
        &MainWindow::openMediaFileDialog
    );
    m_recentFilesMenu = fileMenu->addMenu(QStringLiteral("Open &Recent"));
    rebuildRecentFilesMenu();
    auto* saveAct = fileMenu->addAction(QIcon(QStringLiteral(":/icons/save.svg")), QStringLiteral("&Save"), QKeySequence::Save, this, [this]() {
        if (m_currentFilePath.isEmpty()) {
            const bool isProject = (m_documentMode == DocumentMode::Project);
            const QString path = QFileDialog::getSaveFileName(
                this,
                isProject ? QStringLiteral("Save Takari Project") : QStringLiteral("Save Subtitle Script"),
                isProject ? QStringLiteral("untitled.takari") : QStringLiteral("untitled.ass"),
                isProject
                    ? QStringLiteral("Takari Project (*.takari);;ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
                    : QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa);;Takari Project (*.takari)")
            );
            if (!path.isEmpty()) {
                saveFile(path);
            }
        } else {
            saveFile(m_currentFilePath);
        }
    });
    fileMenu->addAction(QStringLiteral("Save &As..."), QKeySequence::SaveAs, this, [this]() {
        const bool isProject = (m_documentMode == DocumentMode::Project);
        const QString defaultPath = m_currentFilePath.isEmpty()
                                        ? (isProject ? QStringLiteral("untitled.takari") : QStringLiteral("untitled.ass"))
                                        : m_currentFilePath;
        const QString path = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Save As"),
            defaultPath,
            isProject
                ? QStringLiteral("Takari Project (*.takari);;ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
                : QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa);;Takari Project (*.takari)")
        );
        if (!path.isEmpty()) {
            saveFile(path);
        }
    });
    fileMenu->addAction(QStringLiteral("Save As &Project (.takari)..."), this, &MainWindow::saveProjectAsDialog);
    fileMenu->addSeparator();
    auto* importMenu = fileMenu->addMenu(QStringLiteral("&Import"));
    importMenu->addAction(QStringLiteral("Extract Subtitle from Video (.mkv / .mp4)..."), this, &MainWindow::extractSubtitleFromMediaDialog);
    importMenu->addAction(QStringLiteral("Subtitle File (.srt, .vtt, .sbv, .sub, .lrc, .ttml)..."), this, &MainWindow::importAnySubtitleFileDialog);
    importMenu->addAction(QStringLiteral("SubRip Subtitle (.srt)..."), this, &MainWindow::importSrtFileDialog);
    importMenu->addAction(QStringLiteral("Plain Text Lyrics / Transcript (.txt)..."), this, &MainWindow::importPlainTextDialog);

    auto* exportMenu = fileMenu->addMenu(QStringLiteral("&Export"));
    exportMenu->addAction(QStringLiteral("ASS Subtitle (.ass)..."), this, &MainWindow::exportAssFileDialog);
    exportMenu->addSeparator();
    exportMenu->addAction(QStringLiteral("Render Hardsub / Mux MKV Video (FFmpeg)..."), this, &MainWindow::openVideoExportDialog);
    exportMenu->addSeparator();
    exportMenu->addAction(QStringLiteral("YouTube Stylish (.ytt / .srv3)..."), this, &MainWindow::exportYttFileDialog);
    exportMenu->addAction(QStringLiteral("SubRip (.srt)..."), this, &MainWindow::exportSrtFileDialog);
    exportMenu->addAction(QStringLiteral("WebVTT (.vtt)..."), this, &MainWindow::exportVttFileDialog);
    exportMenu->addAction(QStringLiteral("YouTube SubViewer (.sbv)..."), this, &MainWindow::exportSbvFileDialog);
    exportMenu->addAction(QStringLiteral("Synchronized Lyrics (.lrc)..."), this, &MainWindow::exportLrcFileDialog);
    exportMenu->addAction(QStringLiteral("TTML / DFXP TimedText (.ttml)..."), this, &MainWindow::exportTtmlFileDialog);
    exportMenu->addAction(QStringLiteral("Plain Text Transcript (.txt)..."), this, &MainWindow::exportTxtFileDialog);

    fileMenu->addAction(QStringLiteral("Script &Properties && Resample..."), this, &MainWindow::openScriptPropertiesDialog);
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    // 2. &Edit (Premiere Pro Undo Ctrl+Z & Redo Ctrl+Shift+Z / Ctrl+Y)
    auto* editMenu = menuBar()->addMenu(QStringLiteral("&Edit"));
    auto* undoAct = m_undoStack->createUndoAction(this, QStringLiteral("&Undo"));
    undoAct->setIcon(QIcon(QStringLiteral(":/icons/undo.svg")));
    undoAct->setShortcut(QKeySequence::Undo);
    undoAct->setToolTip(QStringLiteral("Undo (Ctrl+Z)"));
    auto* redoAct = m_undoStack->createRedoAction(this, QStringLiteral("&Redo"));
    redoAct->setIcon(QIcon(QStringLiteral(":/icons/redo.svg")));
    redoAct->setShortcuts({
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z),
        QKeySequence(Qt::CTRL | Qt::Key_Y)
    });
    redoAct->setToolTip(QStringLiteral("Redo (Ctrl+Shift+Z / Ctrl+Y)"));
    editMenu->addAction(undoAct);
    editMenu->addAction(redoAct);
    editMenu->addSeparator();

    // Note: Ctrl+A & Delete are dispatched via eventFilter so they never hijack text editing
    editMenu->addAction(QStringLiteral("Select &All\tCtrl+A"), this, [this]() { dispatchCommand("grid/select/all"); });
    editMenu->addAction(QStringLiteral("Dese&lect All"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A),
                        this, [this]() { dispatchCommand("grid/select/none"); });
    editMenu->addAction(QStringLiteral("&Filter Subtitle Grid..."), QKeySequence::Find,
                        this, &MainWindow::focusGridFilter);
    editMenu->addAction(QStringLiteral("Find && &Replace..."), QKeySequence(Qt::CTRL | Qt::Key_H),
                        this, &MainWindow::openFindReplaceDialog);
    editMenu->addSeparator();

    auto* insertAtPlayheadAct = editMenu->addAction(
        QIcon(QStringLiteral(":/icons/insert.svg")),
        QStringLiteral("&Insert Subtitle at Playhead"),
        QKeySequence(Qt::CTRL | Qt::Key_I),
        this,
        [this]() { dispatchCommand("edit/line/insert/playhead"); }
    );
    insertAtPlayheadAct->setToolTip(QStringLiteral("Insert Subtitle at Playhead (Ctrl+I)"));
    auto* insertAfterAct = editMenu->addAction(
        QStringLiteral("Insert Subtitle &After Selected"),
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I),
        this,
        [this]() { dispatchCommand("edit/line/insert/after"); }
    );
    auto* insertLoopAct = editMenu->addAction(
        QStringLiteral("Insert Subtitle for &Loop Range (I..O)"),
        this,
        &MainWindow::insertLineForLoopRange
    );
    editMenu->addAction(QStringLiteral("Du&plicate Selected"), QKeySequence(Qt::CTRL | Qt::Key_D),
                        this, [this]() { dispatchCommand("edit/line/duplicate"); });
    auto* deleteAct = editMenu->addAction(QIcon(QStringLiteral(":/icons/delete.svg")), QStringLiteral("&Delete Selected\tDel"), this, [this]() { dispatchCommand("edit/line/delete"); });
    editMenu->addAction(QStringLiteral("Ripple De&lete Selected\tShift+Del"), this, &MainWindow::rippleDeleteSelectedLines);
    editMenu->addSeparator();

    auto* keymapMenu = editMenu->addMenu(QStringLiteral("&Keymap Profile"));
    auto* keymapGroup = new QActionGroup(this);
    keymapGroup->setExclusive(true);
    m_premiereProfileAction = keymapMenu->addAction(QStringLiteral("&Premiere Pro (Default)"));
    m_premiereProfileAction->setCheckable(true);
    m_premiereProfileAction->setChecked(m_keymap.profile() == KeymapProfile::PremiereDefault);
    keymapGroup->addAction(m_premiereProfileAction);
    connect(m_premiereProfileAction, &QAction::triggered, this, [this]() {
        setKeymapProfile(KeymapProfile::PremiereDefault);
    });
    m_aegisubProfileAction = keymapMenu->addAction(QStringLiteral("&Aegisub Classic (S/Q/W/G Audio Timing)"));
    m_aegisubProfileAction->setCheckable(true);
    m_aegisubProfileAction->setChecked(m_keymap.profile() == KeymapProfile::AegisubClassic);
    keymapGroup->addAction(m_aegisubProfileAction);
    connect(m_aegisubProfileAction, &QAction::triggered, this, [this]() {
        setKeymapProfile(KeymapProfile::AegisubClassic);
    });

    // 3. &Subtitle (Premiere Pro Clip menu equivalent)
    auto* subtitleMenu = menuBar()->addMenu(QStringLiteral("&Subtitle"));
    subtitleMenu->addAction(QStringLiteral("&Enable / Disable (Comment)\tShift+E"), this, [this]() { dispatchCommand("edit/line/comment/toggle"); });
    subtitleMenu->addAction(QStringLiteral("Select Clip at &Playhead\tD"), this, [this]() { dispatchCommand("grid/select/at_playhead"); });
    subtitleMenu->addAction(QStringLiteral("&Edit Subtitle Text\tEnter"), this, [this]() {
        m_rawAssEditor->focusTextEditor(false);
    });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Next Subtitle\tTab"), this, [this]() { dispatchCommand("grid/line/next"); });
    subtitleMenu->addAction(QStringLiteral("Pre&vious Subtitle\tShift+Tab"), this, [this]() { dispatchCommand("grid/line/prev"); });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Nudge &Left 1 Frame\tAlt+Left"), this, [this]() { dispatchCommand("time/nudge/left_1"); });
    subtitleMenu->addAction(QStringLiteral("Nudge &Right 1 Frame\tAlt+Right"), this, [this]() { dispatchCommand("time/nudge/right_1"); });
    subtitleMenu->addAction(QStringLiteral("Nudge Left 5 Frames\tShift+Alt+Left"), this, [this]() { dispatchCommand("time/nudge/left_5"); });
    subtitleMenu->addAction(QStringLiteral("Nudge Right 5 Frames\tShift+Alt+Right"), this, [this]() { dispatchCommand("time/nudge/right_5"); });
    subtitleMenu->addAction(QStringLiteral("Move to Layer &Up\tAlt+Up"), this, [this]() { changeSelectedLayer(1); });
    subtitleMenu->addAction(QStringLiteral("Move to Layer &Down\tAlt+Down"), this, [this]() { changeSelectedLayer(-1); });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Commit Timing && Next Line\tG / Ctrl+G"), this, [this]() { dispatchCommand("audio/commit"); });
    m_autoPlayNextOnCommitAct = subtitleMenu->addAction(QStringLiteral("Auto-Play Next Line on Commit"));
    m_autoPlayNextOnCommitAct->setCheckable(true);
    m_autoPlayNextOnCommitAct->setChecked(m_autoPlayNextOnCommit);
    connect(m_autoPlayNextOnCommitAct, &QAction::toggled, this, &MainWindow::setAutoPlayNextOnCommit);
    subtitleMenu->addSeparator();
    m_translationModeAct = subtitleMenu->addAction(QStringLiteral("&Translation Mode (Lock Timing && Style)"));
    m_translationModeAct->setCheckable(true);
    m_translationModeAct->setChecked(isTranslationMode());
    connect(m_translationModeAct, &QAction::toggled, this, &MainWindow::setTranslationMode);
    m_translationSkipCommentsAct = subtitleMenu->addAction(QStringLiteral("Translation: Skip Comments && Empty Lines"));
    m_translationSkipCommentsAct->setCheckable(true);
    m_translationSkipCommentsAct->setChecked(m_translationSkipCommentsAndEmpty);
    connect(m_translationSkipCommentsAct, &QAction::toggled, this, &MainWindow::setTranslationSkipCommentsAndEmpty);
    subtitleMenu->addAction(QStringLiteral("Commit Translation && Next Line"), this, [this]() {
        dispatchCommand("tool/translation_assistant/commit");
    });
    subtitleMenu->addAction(QStringLiteral("Insert Original Reference Text"), this, [this]() {
        dispatchCommand("tool/translation_assistant/insert_original");
    });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Snap Start to Video Frame\tCtrl+3"), this, [this]() { dispatchCommand("time/snap/start_video"); });
    subtitleMenu->addAction(QStringLiteral("Snap End to Video Frame\tCtrl+4"), this, [this]() { dispatchCommand("time/snap/end_video"); });
    subtitleMenu->addAction(QStringLiteral("Snap to Scene (Keyframes)\tCtrl+5"), this, [this]() { dispatchCommand("time/snap/scene"); });
    subtitleMenu->addAction(QStringLiteral("Snap Start to Nearest Keyframe\tCtrl+6"), this, [this]() { dispatchCommand("time/snap/start_keyframe"); });
    subtitleMenu->addAction(QStringLiteral("Snap End to Nearest Keyframe\tCtrl+7"), this, [this]() { dispatchCommand("time/snap/end_keyframe"); });
    subtitleMenu->addAction(QStringLiteral("Make Times Continuous (Change Start)\tCtrl+8"), this, [this]() { dispatchCommand("time/continuous/start"); });
    subtitleMenu->addAction(QStringLiteral("Make Times Continuous (Change End)\tCtrl+9"), this, [this]() { dispatchCommand("time/continuous/end"); });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Join Selected Lines (\\N)"), QKeySequence(Qt::CTRL | Qt::Key_J),
                            this, [this]() { joinSelectedLines(QStringLiteral("\\N")); });
    subtitleMenu->addAction(QStringLiteral("&Sort Script by Start Time"), this, [this]() { dispatchCommand("grid/sort/start"); });
    subtitleMenu->addAction(QStringLiteral("Copy &Plain Text"), this, &MainWindow::copySelectedPlainText);
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Style Manager..."), this, &MainWindow::openStyleManagerDialog);
    subtitleMenu->addAction(QStringLiteral("&Lua Studio && Automation..."), this, &MainWindow::openLuaScriptsDialog);
    subtitleMenu->addAction(QStringLiteral("S&hift Times..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), this, [this]() {
        openTimingToolsDialog(TimingToolsDialog::ModeTab::ShiftTimes);
    });
    subtitleMenu->addAction(QStringLiteral("Timing &Post-Processor..."), this, [this]() {
        openTimingToolsDialog(TimingToolsDialog::ModeTab::PostProcessor);
    });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("Select &Lines..."), this, [this]() {
        if (!m_model) return;
        const auto curSelInt = selectedRows();
        std::vector<size_t> curSel;
        curSel.reserve(curSelInt.size());
        for (const int r : curSelInt) {
            if (r >= 0) curSel.push_back(static_cast<size_t>(r));
        }
        SelectLinesDialog dlg(m_model->document(), curSel, this);
        if (dlg.exec() == QDialog::Accepted) {
            const auto matched = dlg.matchedRows();
            std::set<int> rowSet;
            int primary = -1;
            for (const size_t idx : matched) {
                const int ri = static_cast<int>(idx);
                rowSet.insert(ri);
                if (primary < 0) primary = ri;
            }
            if (!rowSet.empty()) {
                selectRows(rowSet, primary);
            } else {
                deselectAllLines();
            }
            statusBar()->showMessage(QStringLiteral("Selected %1 line(s)").arg(matched.size()), 2500);
        }
    });
    subtitleMenu->addAction(QStringLiteral("Paste Lines &Over..."), this, [this]() {
        if (!m_model) return;
        const auto sel = selectedRows();
        if (sel.empty()) {
            statusBar()->showMessage(QStringLiteral("Paste Over: select at least one line"), 2000);
            return;
        }
        const auto* cb = QApplication::clipboard();
        const QString clipText = cb ? cb->text() : QString();
        if (clipText.trimmed().isEmpty()) {
            statusBar()->showMessage(QStringLiteral("Paste Over: clipboard is empty"), 2000);
            return;
        }
        PasteOverDialog dlg(this);
        if (dlg.exec() != QDialog::Accepted) return;
        const PasteOverFieldMask mask = dlg.fieldMask();
        const QStringList clipLines = clipText.split(QLatin1Char('\n'));
        core::AssDocument before = m_model->document();
        core::AssDocument after = before;
        const auto fmt = core::AssEvent::defaultV4PlusFormat();
        size_t applied = 0;
        for (size_t i = 0; i < sel.size() && i < static_cast<size_t>(clipLines.size()); ++i) {
            const int row = sel[i];
            if (row < 0 || static_cast<size_t>(row) >= after.eventCount()) continue;
            const QString raw = clipLines[static_cast<qsizetype>(i)].trimmed();
            if (raw.isEmpty()) continue;
            core::AssEvent dst = after.eventAt(static_cast<size_t>(row));
            if (raw.startsWith(QLatin1String("Dialogue:")) || raw.startsWith(QLatin1String("Comment:"))) {
                const core::AssEvent src = core::AssEvent::parseLine(raw.toStdString(), fmt);
                if (mask.layer) dst.layer = src.layer;
                if (mask.start) dst.start = src.start;
                if (mask.end) dst.end = src.end;
                if (mask.style) dst.style = src.style;
                if (mask.actor) dst.actor = src.actor;
                if (mask.margins) {
                    dst.marginL = src.marginL;
                    dst.marginR = src.marginR;
                    dst.marginV = src.marginV;
                }
                if (mask.effect) dst.effect = src.effect;
                if (mask.text) dst.text = src.text;
            } else if (mask.text) {
                dst.text = raw.toStdString();
            }
            after.setEvent(static_cast<size_t>(row), std::move(dst));
            ++applied;
        }
        if (applied > 0) {
            m_undoStack->push(new DocumentSnapshotCommand(
                m_model, std::move(before), std::move(after),
                QStringLiteral("Paste Over (%1 lines)").arg(applied)
            ));
            statusBar()->showMessage(QStringLiteral("Pasted over %1 line(s)").arg(applied), 2500);
        }
    });
    subtitleMenu->addAction(QStringLiteral("&Fonts Collector..."), this, [this]() {
        if (!m_model) return;
        FontsCollectorDialog dlg(m_model->document(), this);
        dlg.exec();
    });
    subtitleMenu->addAction(QStringLiteral("&Attachments..."), this, [this]() {
        if (!m_model) return;
        AttachmentsDialog dlg(m_model->document(), this);
        dlg.exec();
    });
    subtitleMenu->addAction(QStringLiteral("View Raw ASS &Source..."), this, [this]() {
        if (!m_model) return;
        SourceViewDialog dlg(m_model->document(), this);
        dlg.exec();
    });
    subtitleMenu->addAction(QStringLiteral("Script S&tatistics..."), this, [this]() {
        if (!m_model) return;
        StatisticsDialog dlg(m_model->document(), this);
        dlg.exec();
    });
    subtitleMenu->addSeparator();
    subtitleMenu->addAction(QStringLiteral("&Tap Karaoke Syllable\tT"), this, &MainWindow::tapKaraokeSyllable);
    subtitleMenu->addAction(QStringLiteral("&Finalize Karaoke Line\tShift+T"), this, &MainWindow::finalizeKaraokeTap);
    subtitleMenu->addAction(QStringLiteral("Remove &Karaoke Tags (\\k/\\kf/\\ko)"), this, &MainWindow::stripKaraokeFromSelected);

    // 4. &Sequence (Premiere Pro Sequence menu equivalent)
    auto* sequenceMenu = menuBar()->addMenu(QStringLiteral("Se&quence"));
    auto* addEditAct = sequenceMenu->addAction(QIcon(QStringLiteral(":/icons/split.svg")), QStringLiteral("&Add Edit (Split at Playhead)"), QKeySequence(Qt::CTRL | Qt::Key_K),
                                               this, [this]() { dispatchCommand("edit/line/split/playhead"); });
    sequenceMenu->addAction(QStringLiteral("Add Edit to All &Tracks"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K),
                            this, &MainWindow::liveSplitAllTracksAtPlayhead);
    m_trimStartAct = sequenceMenu->addAction(QStringLiteral("Trim &Start && Cut Previous Overlap"), this, [this]() { dispatchCommand("time/trim/start"); });
    m_trimEndAct = sequenceMenu->addAction(QStringLiteral("Trim &End (Discard Right Tail)"), this, [this]() { dispatchCommand("time/trim/end"); });
    sequenceMenu->addSeparator();

    m_followPlayheadAction = sequenceMenu->addAction(QStringLiteral("Selection &Follows Playhead (Auto-Select)"));
    m_followPlayheadAction->setCheckable(true);
    m_followPlayheadAction->setChecked(m_selectionFollowsPlayhead);
    connect(m_followPlayheadAction, &QAction::toggled, this, &MainWindow::setSelectionFollowsPlayhead);

    m_toggleSnapAct = sequenceMenu->addAction(QStringLiteral("Toggle S&napping"), this, [this]() { m_timeline->toggleSnapping(); });

    auto* collisionMenu = sequenceMenu->addMenu(QStringLiteral("Clip &Collision Behavior"));
    auto* collisionGroup = new QActionGroup(this);
    collisionGroup->setExclusive(true);
    m_collisionMoveTrackAct = collisionMenu->addAction(QStringLiteral("Move Colliding Clip to Another &Track (Non-Destructive)"));
    m_collisionMoveTrackAct->setCheckable(true);
    m_collisionMoveTrackAct->setChecked(m_collisionMode == core::ClipCollisionMode::MoveToOtherTrack);
    collisionGroup->addAction(m_collisionMoveTrackAct);
    connect(m_collisionMoveTrackAct, &QAction::triggered, this, [this]() {
        setClipCollisionMode(core::ClipCollisionMode::MoveToOtherTrack);
    });
    m_collisionOverwriteAct = collisionMenu->addAction(QStringLiteral("&Overwrite && Trim Colliding Subtitles (Premiere Style)"));
    m_collisionOverwriteAct->setCheckable(true);
    m_collisionOverwriteAct->setChecked(m_collisionMode == core::ClipCollisionMode::OverwriteTrim);
    collisionGroup->addAction(m_collisionOverwriteAct);
    connect(m_collisionOverwriteAct, &QAction::triggered, this, [this]() {
        setClipCollisionMode(core::ClipCollisionMode::OverwriteTrim);
    });
    sequenceMenu->addSeparator();
    sequenceMenu->addAction(QStringLiteral("Selection Tool\tV"), this, [this]() { setActiveTool(AppTool::Select); });
    sequenceMenu->addAction(QStringLiteral("Track Select &Forward Tool\tA"), this, [this]() { setActiveTool(AppTool::TrackSelectForward); });
    sequenceMenu->addAction(QStringLiteral("Track Select &Backward Tool\tShift+A"), this, [this]() { setActiveTool(AppTool::TrackSelectBackward); });
    sequenceMenu->addAction(QStringLiteral("R&ipple Edit Tool\tB"), this, [this]() { setActiveTool(AppTool::RippleEdit); });
    sequenceMenu->addAction(QStringLiteral("Rolling &Edit Tool\tN"), this, [this]() { setActiveTool(AppTool::RollingEdit); });
    sequenceMenu->addAction(QStringLiteral("&Razor Tool\tC"), this, [this]() { setActiveTool(AppTool::Razor); });
    sequenceMenu->addAction(QStringLiteral("S&lide Tool\tU"), this, [this]() { setActiveTool(AppTool::Slide); });
    sequenceMenu->addAction(QStringLiteral("Visual &Position / Move Tool\tP"), this, [this]() { setActiveTool(AppTool::VisualPosition); });
    sequenceMenu->addAction(QStringLiteral("Visual Sc&ale Tool\tY"), this, [this]() { setActiveTool(AppTool::VisualScale); });
    sequenceMenu->addAction(QStringLiteral("Visual R&otate / Origin Tool\tR"), this, [this]() { setActiveTool(AppTool::VisualRotateOrigin); });
    sequenceMenu->addAction(QStringLiteral("Visual Rect Cl&ip Tool\tShift+C"), this, [this]() { setActiveTool(AppTool::VisualRectClip); });
    sequenceMenu->addAction(QStringLiteral("Visual &Eyedropper Tool\tE"), this, [this]() { setActiveTool(AppTool::VisualEyedropper); });
    sequenceMenu->addAction(QStringLiteral("&Hand (Pan) Tool\tH"), this, [this]() { setActiveTool(AppTool::Hand); });
    sequenceMenu->addAction(QStringLiteral("&Zoom Tool\tZ"), this, [this]() { setActiveTool(AppTool::Zoom); });
    sequenceMenu->addSeparator();
    sequenceMenu->addAction(QStringLiteral("Zoom &In\t="), this, [this]() { m_timeline->zoomIn(); });
    sequenceMenu->addAction(QStringLiteral("Zoom &Out\t-"), this, [this]() { m_timeline->zoomOut(); });
    sequenceMenu->addAction(QStringLiteral("Zoom to &Fit\t\\"), this, [this]() { m_timeline->zoomToFit(); });

    // 5. &Markers (Premiere Pro Markers menu)
    auto* markersMenu = menuBar()->addMenu(QStringLiteral("&Markers"));
    markersMenu->addAction(QStringLiteral("&Add Marker at Playhead\tM"), this, &MainWindow::addTimelineMarker);
    markersMenu->addAction(QStringLiteral("Go to &Next Marker\tShift+M"), this, [this]() { jumpToAdjacentMarker(1); });
    markersMenu->addAction(QStringLiteral("Go to &Previous Marker"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M),
                           this, [this]() { jumpToAdjacentMarker(-1); });
    markersMenu->addSeparator();
    markersMenu->addAction(QStringLiteral("&Split Selected Clip at Markers"), this, &MainWindow::splitSelectedAtMarkers);
    markersMenu->addAction(QStringLiteral("&Delete Marker at Playhead"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_M),
                           this, &MainWindow::deleteMarkerAtPlayhead);
    markersMenu->addAction(QStringLiteral("&Clear All Markers"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_M),
                           this, [this]() {
                               m_timeline->clearMarkers();
                               statusBar()->showMessage(QStringLiteral("Cleared all markers"), 2000);
                           });

    // 6. &Playback
    auto* playbackMenu = menuBar()->addMenu(QStringLiteral("&Playback"));
    playbackMenu->addAction(QStringLiteral("&Play / Pause\tSpace"), this, [this]() { dispatchCommand("video/play/toggle"); });
    playbackMenu->addAction(QStringLiteral("Step Back 1 Frame\tLeft"), this, [this]() { m_programMonitor->stepFrames(-1); });
    playbackMenu->addAction(QStringLiteral("Step Forward 1 Frame\tRight"), this, [this]() { m_programMonitor->stepFrames(1); });
    playbackMenu->addAction(QStringLiteral("Previous &Edit Point\tUp"), this, [this]() { jumpToAdjacentEditPoint(-1); });
    playbackMenu->addAction(QStringLiteral("Next Edit &Point\tDown"), this, [this]() { jumpToAdjacentEditPoint(1); });
    playbackMenu->addAction(QStringLiteral("Previous &Keyframe"), QKeySequence(Qt::CTRL | Qt::Key_Left),
                            this, [this]() { jumpToAdjacentKeyframe(-1); });
    playbackMenu->addAction(QStringLiteral("Next Key&frame"), QKeySequence(Qt::CTRL | Qt::Key_Right),
                            this, [this]() { jumpToAdjacentKeyframe(1); });
    playbackMenu->addAction(QStringLiteral("Jump to Active Line Start\tCtrl+1"), this, [this]() { dispatchCommand("video/jump/start"); });
    playbackMenu->addAction(QStringLiteral("Jump to Active Line End\tCtrl+2"), this, [this]() { dispatchCommand("video/jump/end"); });
    playbackMenu->addSeparator();
    playbackMenu->addAction(QStringLiteral("Re-Listen: Play Before Start\tF3"), this, [this]() { dispatchCommand("audio/play/selection/before"); });
    playbackMenu->addAction(QStringLiteral("Re-Listen: Play Selection Begin\tF4"), this, [this]() { dispatchCommand("audio/play/selection/begin"); });
    playbackMenu->addAction(QStringLiteral("Re-Listen: Play Active Line\tF5"), this, [this]() { dispatchCommand("audio/play/line"); });
    playbackMenu->addAction(QStringLiteral("Re-Listen: Play Selection End\tF6"), this, [this]() { dispatchCommand("audio/play/selection/end"); });
    playbackMenu->addAction(QStringLiteral("Re-Listen: Play After End\tF7"), this, [this]() { dispatchCommand("audio/play/selection/after"); });
    playbackMenu->addAction(QStringLiteral("Re-Listen: Play Active Selection\tF8"), this, [this]() { dispatchCommand("audio/play/selection"); });
    playbackMenu->addSeparator();
    playbackMenu->addAction(QStringLiteral("Go to &Start\tHome"), this, [this]() { setPlayheadMs(0); });
    playbackMenu->addAction(QStringLiteral("Go to En&d\tEnd"), this, [this]() {
        setPlayheadMs(static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0)));
    });
    playbackMenu->addSeparator();
    playbackMenu->addAction(QStringLiteral("Set Loop &In\tI"), this, [this]() {
        m_loopInMs = m_playheadMs;
        m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
        m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
    });
    playbackMenu->addAction(QStringLiteral("Set Loop &Out\tO"), this, [this]() {
        m_loopOutMs = m_playheadMs;
        m_timeline->setLoopRange(m_loopInMs, m_loopOutMs);
        m_programMonitor->setLoopRangeBadge(m_loopInMs, m_loopOutMs);
    });
    playbackMenu->addAction(QStringLiteral("Clear Loop In / Out\tAlt+X"), this, &MainWindow::clearLoopRange);
    playbackMenu->addSeparator();

    m_audioScrubAction = playbackMenu->addAction(QStringLiteral("&Audio Scrubbing While Dragging\tShift+S"));
    m_audioScrubAction->setCheckable(true);
    m_audioScrubAction->setChecked(m_audioScrubbingEnabled);
    connect(m_audioScrubAction, &QAction::toggled, this, &MainWindow::setAudioScrubbingEnabled);
    playbackMenu->addSeparator();

    auto* hwDecMenu = playbackMenu->addMenu(QStringLiteral("&Hardware Decoding"));
    auto* hwDecGroup = new QActionGroup(this);
    hwDecGroup->setExclusive(true);

    auto* hwAutoCopy = hwDecMenu->addAction(QStringLiteral("Auto &Copy (Recommended — 10-bit Safe)"));
    hwAutoCopy->setCheckable(true);
    hwAutoCopy->setChecked(true);
    hwDecGroup->addAction(hwAutoCopy);
    connect(hwAutoCopy, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::AutoCopy);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Auto Copy (recommended for Windows/10-bit)"), 3000);
    });

    auto* hwAutoSafe = hwDecMenu->addAction(QStringLiteral("Auto &Safe (Zero-Copy GPU)"));
    hwAutoSafe->setCheckable(true);
    hwDecGroup->addAction(hwAutoSafe);
    connect(hwAutoSafe, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::AutoSafe);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Auto Safe"), 3000);
    });

    auto* hwSoftware = hwDecMenu->addAction(QStringLiteral("Software &CPU (Fallback)"));
    hwSoftware->setCheckable(true);
    hwDecGroup->addAction(hwSoftware);
    connect(hwSoftware, &QAction::triggered, this, [this]() {
        m_programMonitor->setHwDecMode(media::HwDecMode::Software);
        statusBar()->showMessage(QStringLiteral("Hardware Decoding: Software CPU Fallback"), 3000);
    });

    // 7. &Automation (Dynamic Aegisub Automation 4 + Takari LuaJIT macros & manager)
    m_automationMenu = menuBar()->addMenu(QStringLiteral("&Automation"));

    // 8. &Window
    auto* windowMenu = menuBar()->addMenu(QStringLiteral("&Window"));
    auto* wsMenu = windowMenu->addMenu(QStringLiteral("&Workspaces"));
    wsMenu->addAction(QStringLiteral("&Subtitling (Default)"), this, [this]() { setWorkspacePreset(WorkspacePreset::Subtitling); });
    wsMenu->addAction(QStringLiteral("&Audio && Sync"), this, [this]() { setWorkspacePreset(WorkspacePreset::AudioSync); });
    wsMenu->addAction(QStringLiteral("&Typesetting"), this, [this]() { setWorkspacePreset(WorkspacePreset::Typesetting); });
    wsMenu->addAction(QStringLiteral("&Lua && FX"), this, [this]() { setWorkspacePreset(WorkspacePreset::Lua); });
    wsMenu->addAction(QStringLiteral("&Review && Export"), this, [this]() { setWorkspacePreset(WorkspacePreset::Review); });
    windowMenu->addSeparator();
    auto addDockToggleAction = [windowMenu](QDockWidget* dock) {
        if (!dock) return;
        QAction* act = dock->toggleViewAction();
        QString label = dock->windowTitle();
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        act->setText(label);
        windowMenu->addAction(act);
    };
    for (const auto& entry : m_dockEntries) {
        addDockToggleAction(entry.dock);
    }
    windowMenu->addSeparator();
    auto* cmdPaletteAct = windowMenu->addAction(QStringLiteral("Command &Palette..."), this, &MainWindow::openCommandPalette);
    cmdPaletteAct->setShortcuts({
        QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P),
        QKeySequence(Qt::Key_F1)
    });
    cmdPaletteAct->setShortcutContext(Qt::WindowShortcut);
    m_hoverMaximizeAct = windowMenu->addAction(QStringLiteral("&Maximize / Restore Panel Under Cursor"), this, &MainWindow::toggleMaximizePanelUnderCursor);
    windowMenu->addAction(QStringLiteral("&Reset Current Workspace Layout"), this, &MainWindow::resetActiveWorkspaceLayout);

    // Main Toolbar — monochrome tool actions left, flat NLE Workspace Switcher centered
    auto* toolbar = addToolBar(QStringLiteral("Main"));
    toolbar->setObjectName(QStringLiteral("MainToolBar"));
    toolbar->setMovable(false);
    toolbar->setIconSize(QSize(15, 15));
    toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar->addAction(newAct);
    toolbar->addAction(openAct);
    toolbar->addAction(openMediaAct);
    toolbar->addAction(saveAct);
    toolbar->addSeparator();
    toolbar->addAction(undoAct);
    toolbar->addAction(redoAct);
    toolbar->addSeparator();
    auto* insertMenu = new QMenu(this);
    insertMenu->addAction(insertAtPlayheadAct);
    insertMenu->addAction(insertAfterAct);
    insertMenu->addAction(insertLoopAct);
    auto* insertToolBtn = new QToolButton(toolbar);
    insertToolBtn->setDefaultAction(insertAtPlayheadAct);
    insertToolBtn->setMenu(insertMenu);
    insertToolBtn->setPopupMode(QToolButton::MenuButtonPopup);
    insertToolBtn->setProperty("splitMenu", true);
    insertToolBtn->setMinimumWidth(42);
    toolbar->addWidget(insertToolBtn);
    toolbar->addAction(deleteAct);
    toolbar->addAction(addEditAct);

    auto* leftSpacer = new QWidget(toolbar);
    leftSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(leftSpacer);

    m_workspaceBar = new WorkspaceSwitcherBar(toolbar);
    m_workspaceBar->setActiveWorkspace(m_workspace);
    connect(m_workspaceBar, &WorkspaceSwitcherBar::workspaceSelected, this, [this](WorkspacePreset preset) {
        setWorkspacePreset(preset, true);
    });
    connect(m_workspaceBar, &WorkspaceSwitcherBar::workspaceResetRequested, this, [this](WorkspacePreset preset) {
        if (m_workspace != preset) {
            setWorkspacePreset(preset, false);
        }
        resetActiveWorkspaceLayout();
    });
    toolbar->addWidget(m_workspaceBar);

    auto* rightSpacer = new QWidget(toolbar);
    rightSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(rightSpacer);

    updateMenuShortcutHints();
}

void MainWindow::updateMenuShortcutHints() {
    auto applyHint = [this](QAction* act, const QString& baseText, ShortcutAction shortcut) {
        if (!act) return;
        const QString hint = m_keymap.shortcutHint(shortcut);
        act->setText(hint.isEmpty() ? baseText : QStringLiteral("%1\t%2").arg(baseText, hint));
    };
    applyHint(m_trimStartAct, QStringLiteral("Trim &Start && Cut Previous Overlap"), ShortcutAction::TrimStart);
    applyHint(m_trimEndAct, QStringLiteral("Trim &End (Discard Right Tail)"), ShortcutAction::TrimEnd);
    applyHint(m_toggleSnapAct, QStringLiteral("Toggle S&napping"), ShortcutAction::ToggleSnap);
    applyHint(m_hoverMaximizeAct, QStringLiteral("&Maximize / Restore Panel Under Cursor"), ShortcutAction::HoverMaximizePanel);
}

} // namespace aegicut::ui

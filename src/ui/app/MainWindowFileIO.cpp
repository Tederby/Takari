#include "ui/app/MainWindow.hpp"

#include "core/SubtitleFormats.hpp"
#include "media/MkvSubtitleExtractor.hpp"
#include "ui/dialogs/VideoExportDialog.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QMimeData>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

bool MainWindow::isProjectExtension(const QString& suffixLower) {
    return suffixLower == QLatin1String("takari");
}

bool MainWindow::isSubtitleExtension(const QString& suffixLower) {
    static const QStringList kSubExts = {
        QStringLiteral("ass"), QStringLiteral("ssa"),
        QStringLiteral("srt"), QStringLiteral("vtt"),
        QStringLiteral("sbv"), QStringLiteral("sub"),
        QStringLiteral("lrc"), QStringLiteral("ttml"),
        QStringLiteral("dfxp")
    };
    return kSubExts.contains(suffixLower);
}

bool MainWindow::isMediaExtension(const QString& suffixLower) {
    static const QStringList kExts = {
        QStringLiteral("mkv"), QStringLiteral("mp4"), QStringLiteral("webm"),
        QStringLiteral("mov"), QStringLiteral("avi"), QStringLiteral("ts"),
        QStringLiteral("m2ts"), QStringLiteral("flv"), QStringLiteral("wmv"),
        QStringLiteral("mp3"), QStringLiteral("flac"), QStringLiteral("wav"),
        QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("m4a"),
        QStringLiteral("aac"), QStringLiteral("ac3")
    };
    return kExts.contains(suffixLower);
}

void MainWindow::openSubtitleFileDialog() {
    if (!maybeSaveBeforeDiscard()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Open Takari Project or Subtitle File"),
        QString(),
        QStringLiteral(
            "Takari Projects & Subtitles (*.takari *.ass *.ssa *.srt *.vtt *.sbv *.sub *.lrc *.ttml *.dfxp);;"
            "Takari Project (*.takari);;"
            "ASS/SSA Subtitles (*.ass *.ssa);;"
            "SubRip (*.srt);;WebVTT (*.vtt);;YouTube SubViewer (*.sbv);;"
            "MicroDVD (*.sub);;Synchronized Lyrics (*.lrc);;TTML/DFXP (*.ttml *.dfxp);;All Files (*)"
        )
    );
    if (!path.isEmpty() && !openFile(path)) {
        if (QFileInfo(path).suffix().toLower() != QLatin1String("takari")) {
            QMessageBox::warning(this, QStringLiteral("Open Failed"), QStringLiteral("Could not open subtitle file."));
        }
    }
}

void MainWindow::openMediaFileDialog() {
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Open Video or Audio Media"),
        QString(),
        QStringLiteral("Media Files (*.mkv *.mp4 *.webm *.mov *.avi *.ts *.m2ts *.mp3 *.flac *.wav *.ogg *.opus *.m4a);;All Files (*)")
    );
    if (!path.isEmpty() && !openMediaFile(path)) {
        QMessageBox::warning(this, QStringLiteral("Media Failed"), QStringLiteral("Could not load media file."));
    }
}

void MainWindow::updateDocumentModeBadge() {
    if (!m_documentModeBadge) {
        return;
    }
    if (m_documentMode == DocumentMode::Project) {
        m_documentModeBadge->setText(QStringLiteral("PROJECT"));
        m_documentModeBadge->setToolTip(
            QStringLiteral("Project Mode (.takari): Ctrl+S saves full project state (script, media links, markers, view state). Use File -> Export -> ASS Subtitle (.ass) to export standalone ASS.")
        );
        m_documentModeBadge->setStyleSheet(QStringLiteral(
            "QLabel#DocumentModeBadge { padding: 1px 7px; font-size: 11px; font-weight: 600; "
            "color: #9ecbff; background-color: #1f3348; border: 1px solid #355a80; border-radius: 3px; }"
        ));
    } else {
        m_documentModeBadge->setText(QStringLiteral("DIRECT ASS"));
        m_documentModeBadge->setToolTip(
            QStringLiteral("Direct ASS Mode: Ctrl+S writes .ass/.ssa directly with lossless round-trip. Use File -> Save As Project (.takari) to upgrade.")
        );
        m_documentModeBadge->setStyleSheet(QStringLiteral(
            "QLabel#DocumentModeBadge { padding: 1px 7px; font-size: 11px; font-weight: 600; "
            "color: #f0d084; background-color: #38301e; border: 1px solid #6b5a34; border-radius: 3px; }"
        ));
    }
}

void MainWindow::clearProjectEnvelopeState() {
    m_preservedProjectRoot = QJsonObject{};
    m_preservedReferenceTracks.clear();
    m_projectReferenceTracks.clear();
    m_pendingVideoMediaLink = core::ProjectMediaLink{};
    m_audioMediaLink = core::ProjectMediaLink{};
    m_missingMediaPath.clear();
    m_projectMetadataDirty = false;
    if (m_model) {
        m_model->setTranslatorMode(false);
        m_model->clearReferenceMap();
    }
}

TakariProjectDocument MainWindow::captureProjectDocument(const QString& targetProjectPath) const {
    TakariProjectDocument out;
    out.preservedRoot = m_preservedProjectRoot;
    out.preservedReferenceTracks = m_preservedReferenceTracks;

    out.project.format = std::string(core::kTakariProjectFormat);
    out.project.schemaVersion = core::kTakariProjectSchemaVersion;
    const QString appVer = QCoreApplication::applicationVersion();
    out.project.appVersion = appVer.isEmpty() ? std::string(core::kTakariAppVersion) : appVer.toStdString();

    if (m_model) {
        out.project.script = core::embedAssDocument(m_model->document());
    }

    if (!m_currentMediaPath.isEmpty()) {
        out.project.videoMedia = makeProjectMediaLink(m_currentMediaPath, targetProjectPath);
    } else {
        out.project.videoMedia = m_pendingVideoMediaLink;
    }
    out.project.audioMedia = m_audioMediaLink;

    if (m_timeline) {
        const auto& markers = m_timeline->markers();
        out.project.markers.reserve(markers.size());
        for (const auto& m : markers) {
            core::ProjectMarker pm;
            pm.timeMs = std::max<int64_t>(0, m.timeMs);
            pm.label = m.label.toStdString();
            pm.comment = m.comment.toStdString();
            pm.color = (m.color.isValid() ? m.color : QColor(88, 206, 138)).name(QColor::HexRgb).toStdString();
            out.project.markers.push_back(std::move(pm));
        }
    }

    out.project.referenceTracks = m_projectReferenceTracks;
    if (m_model && m_model->hasReferenceEntries()) {
        auto entries = core::buildReferenceTrackEntries(m_model->document(), m_model->referenceMap());
        auto it = std::find_if(
            out.project.referenceTracks.begin(),
            out.project.referenceTracks.end(),
            [](const core::ProjectReferenceTrack& t) { return t.id == core::kOriginalReferenceTrackId; }
        );
        if (it != out.project.referenceTracks.end()) {
            it->entries = std::move(entries);
        } else {
            core::ProjectReferenceTrack origTrack;
            origTrack.id = std::string(core::kOriginalReferenceTrackId);
            origTrack.label = "Original";
            origTrack.entries = std::move(entries);
            out.project.referenceTracks.push_back(std::move(origTrack));
        }
    }

    out.project.viewState.activeRow = currentGridSourceRow();
    out.project.viewState.playheadMs = std::max<int64_t>(0, m_playheadMs);
    if (m_timeline && m_timeline->canvas()) {
        const double viewStart = m_timeline->canvas()->viewStartSeconds();
        const double visibleSec = m_timeline->canvas()->visibleTimelineSeconds();
        out.project.viewState.timelineViewStartSec = std::isfinite(viewStart) ? std::max(0.0, viewStart) : 0.0;
        out.project.viewState.timelineVisibleSec = (std::isfinite(visibleSec) && visibleSec > 0.0) ? visibleSec : 30.0;
    }

    return out;
}

void MainWindow::applyLoadedProjectDocument(
    const TakariProjectDocument& projDoc,
    const QString& projectFilePath,
    bool isRecovery
) {
    struct LoadingGuard {
        bool& flag;
        explicit LoadingGuard(bool& f) : flag(f) { flag = true; }
        ~LoadingGuard() { flag = false; }
    } guard(m_loadingProject);

    m_model->setDocument(core::extractAssDocument(projDoc.project.script));
    m_undoStack->clear();
    m_documentMode = DocumentMode::Project;
    m_currentFilePath = projectFilePath;
    m_recoveredUnsaved = isRecovery;
    m_projectMetadataDirty = false;
    m_preservedProjectRoot = projDoc.preservedRoot;
    m_preservedReferenceTracks = projDoc.preservedReferenceTracks;
    m_projectReferenceTracks = projDoc.project.referenceTracks;
    m_pendingVideoMediaLink = projDoc.project.videoMedia;
    m_audioMediaLink = projDoc.project.audioMedia;
    m_missingMediaPath.clear();
    m_karaokeSession.reset();

    // Reconcile persisted reference track onto loaded AssEvent runtime stableIds (G5)
    m_model->clearReferenceMap();
    const core::ProjectReferenceTrack* origRefTrack = nullptr;
    for (const auto& track : projDoc.project.referenceTracks) {
        if (track.id == core::kOriginalReferenceTrackId) {
            origRefTrack = &track;
            break;
        }
    }
    if (!origRefTrack) {
        for (const auto& track : projDoc.project.referenceTracks) {
            if (!track.entries.empty()) {
                origRefTrack = &track;
                break;
            }
        }
    }
    if (origRefTrack && !origRefTrack->entries.empty()) {
        const auto reconciled = core::reconcileReferenceTrack(m_model->document(), *origRefTrack);
        QString warnMsg;
        if (reconciled.identityWarning) {
            warnMsg = QStringLiteral("Reference identity warning: %1 unmatched, %2 ambiguous line(s)")
                          .arg(reconciled.unmatchedEntryCount)
                          .arg(reconciled.ambiguousEntryCount);
            statusBar()->showMessage(warnMsg, 6000);
        }
        m_model->setReferenceMap(reconciled.matchedByStableId, reconciled.identityWarning, warnMsg);
    }

    if (m_timeline) {
        std::vector<TimelineMarker> restoredMarkers;
        restoredMarkers.reserve(projDoc.project.markers.size());
        for (const auto& pm : projDoc.project.markers) {
            TimelineMarker tm;
            tm.timeMs = std::max<int64_t>(0, pm.timeMs);
            tm.label = QString::fromStdString(pm.label);
            tm.comment = QString::fromStdString(pm.comment);
            const QColor col(QString::fromStdString(pm.color));
            tm.color = col.isValid() ? col : QColor(88, 206, 138);
            restoredMarkers.push_back(std::move(tm));
        }
        m_timeline->setMarkers(std::move(restoredMarkers));
    }

    syncScriptResolutionToOverlay();

    const int rowCount = m_model->rowCount();
    const int targetRow = (rowCount > 0)
                              ? std::clamp(projDoc.project.viewState.activeRow, 0, rowCount - 1)
                              : -1;
    selectRow(targetRow);
    setPlayheadMs(std::max<int64_t>(0, projDoc.project.viewState.playheadMs));
    if (m_timeline && m_timeline->canvas() &&
        std::isfinite(projDoc.project.viewState.timelineVisibleSec) &&
        projDoc.project.viewState.timelineVisibleSec > 0.0) {
        m_timeline->canvas()->setViewRange(
            std::max(0.0, projDoc.project.viewState.timelineViewStartSec),
            projDoc.project.viewState.timelineVisibleSec
        );
    }

    if (!projDoc.project.videoMedia.isEmpty()) {
        const QString resolved = resolveExistingMediaPath(projDoc.project.videoMedia, projectFilePath);
        if (!resolved.isEmpty()) {
            openMediaFile(resolved);
        } else {
            m_missingMediaPath = !projDoc.project.videoMedia.absolutePath.empty()
                                     ? QString::fromStdString(projDoc.project.videoMedia.absolutePath)
                                     : QString::fromStdString(projDoc.project.videoMedia.relativePath);
            if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
                const auto reply = QMessageBox::question(
                    this,
                    QStringLiteral("Missing Media File"),
                    QStringLiteral("The linked media file could not be found:\n%1\n\nWould you like to locate and relink it now?")
                        .arg(m_missingMediaPath),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::Yes
                );
                if (reply == QMessageBox::Yes) {
                    const QString picked = QFileDialog::getOpenFileName(
                        this,
                        QStringLiteral("Relink Missing Media File"),
                        projectFilePath.isEmpty() ? QString() : QFileInfo(projectFilePath).absolutePath(),
                        QStringLiteral("Media Files (*.mkv *.mp4 *.webm *.mov *.avi *.ts *.m2ts *.mp3 *.flac *.wav *.ogg *.opus *.m4a);;All Files (*)")
                    );
                    if (!picked.isEmpty() && openMediaFile(picked)) {
                        m_projectMetadataDirty = true;
                    }
                }
            }
        }
    }

    updateDocumentModeBadge();
    updateWindowTitle();
    scheduleLiveAssSync();
}

bool MainWindow::hasUnsavedChanges() const noexcept {
    return (m_undoStack && !m_undoStack->isClean()) || m_recoveredUnsaved || m_projectMetadataDirty;
}

QString MainWindow::recoveryDirectoryPath() const {
    if (!m_recoveryDirOverride.isEmpty()) {
        return m_recoveryDirOverride;
    }
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return appData + QStringLiteral("/autosave");
}

QString MainWindow::recoveryTakariPath() const {
    return recoveryDirectoryPath() + QStringLiteral("/recovery.takari");
}

QString MainWindow::recoveryAssPath() const {
    return recoveryDirectoryPath() + QStringLiteral("/recovery.ass");
}

QString MainWindow::recoveryMetaPath() const {
    return recoveryDirectoryPath() + QStringLiteral("/recovery.meta");
}

void MainWindow::setRecoveryDirectoryOverride(const QString& dirPath) {
    m_recoveryDirOverride = dirPath;
}

bool MainWindow::performAutosave() {
    if (!hasUnsavedChanges() || !m_model) {
        return false;
    }
    QDir dir(recoveryDirectoryPath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }

    if (m_documentMode == DocumentMode::Project) {
        const TakariProjectDocument projDoc = captureProjectDocument(m_currentFilePath);
        if (!saveTakariProjectToFile(recoveryTakariPath(), projDoc)) {
            return false;
        }
        QFile::remove(recoveryAssPath());

        QSaveFile meta(recoveryMetaPath());
        if (meta.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            const QString payload = QStringLiteral("mode=project\n") + m_currentFilePath;
            meta.write(payload.toUtf8());
            meta.commit();
        }
        return true;
    }

    const std::string serialized = m_model->document().serialize();
    QSaveFile assFile(recoveryAssPath());
    if (!assFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    if (assFile.write(serialized.data(), static_cast<qint64>(serialized.size())) !=
            static_cast<qint64>(serialized.size()) ||
        !assFile.commit()) {
        assFile.cancelWriting();
        return false;
    }
    QFile::remove(recoveryTakariPath());

    QSaveFile meta(recoveryMetaPath());
    if (meta.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        meta.write(m_currentFilePath.toUtf8());
        meta.commit();
    }
    return true;
}

void MainWindow::clearRecoveryFiles() {
    QFile::remove(recoveryTakariPath());
    QFile::remove(recoveryAssPath());
    QFile::remove(recoveryMetaPath());
}

bool MainWindow::hasRecoveryFile() const {
    const QFileInfo takariFi(recoveryTakariPath());
    if (takariFi.exists() && takariFi.size() > 0) {
        return true;
    }
    const QFileInfo assFi(recoveryAssPath());
    return assFi.exists() && assFi.size() > 0;
}

bool MainWindow::restoreRecoveryFile() {
    if (!hasRecoveryFile()) {
        return false;
    }

    QString originalPath;
    QFile meta(recoveryMetaPath());
    if (meta.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QString rawMeta = QString::fromUtf8(meta.readAll());
        meta.close();
        if (rawMeta.startsWith(QLatin1String("mode=project\n"))) {
            originalPath = rawMeta.mid(13).trimmed();
        } else {
            originalPath = rawMeta.trimmed();
        }
    }

    const QFileInfo takariFi(recoveryTakariPath());
    if (takariFi.exists() && takariFi.size() > 0) {
        const TakariProjectLoadResult loaded = loadTakariProjectFromFile(recoveryTakariPath());
        if (!loaded.ok()) {
            statusBar()->showMessage(QStringLiteral("Recovery failed: %1").arg(loaded.errorMessage), 5000);
            return false;
        }
        applyLoadedProjectDocument(*loaded.document, originalPath, true);
        statusBar()->showMessage(
            QStringLiteral("Recovered unsaved project from auto-save backup. Press Ctrl+S to save."),
            6000
        );
        return true;
    }

    QFile assFile(recoveryAssPath());
    if (!assFile.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage(QStringLiteral("Recovery failed: cannot open backup file."), 5000);
        return false;
    }
    const QByteArray rawBytes = assFile.readAll();
    assFile.close();
    auto doc = core::AssDocument::parse(std::string_view(rawBytes.constData(), static_cast<size_t>(rawBytes.size())));

    m_model->setDocument(std::move(doc));
    m_undoStack->clear();
    m_documentMode = DocumentMode::DirectAss;
    clearProjectEnvelopeState();
    m_currentFilePath = originalPath;
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateDocumentModeBadge();
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Recovered unsaved session from auto-save backup. Press Ctrl+S to save."), 6000);
    return true;
}

void MainWindow::checkCrashRecovery() {
    if (!hasRecoveryFile()) {
        return;
    }
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return;
    }
    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("Recover Unsaved Session"),
        QStringLiteral("An auto-saved backup from a previous session was found.\nDo you want to restore it?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes
    );
    if (reply == QMessageBox::Yes) {
        restoreRecoveryFile();
    } else {
        clearRecoveryFiles();
    }
}

bool MainWindow::maybeSaveBeforeDiscard() {
    if (!hasUnsavedChanges()) {
        return true;
    }
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        return true;
    }
    const bool isProject = (m_documentMode == DocumentMode::Project);
    const QString docName = m_currentFilePath.isEmpty()
                                ? (isProject ? QStringLiteral("Untitled.takari") : QStringLiteral("Untitled.ass"))
                                : QFileInfo(m_currentFilePath).fileName();
    const auto choice = QMessageBox::warning(
        this,
        QStringLiteral("Unsaved Changes"),
        QStringLiteral("\"%1\" has unsaved changes.\nDo you want to save before continuing?").arg(docName),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save
    );
    if (choice == QMessageBox::Save) {
        QString targetPath = m_currentFilePath;
        if (targetPath.isEmpty()) {
            targetPath = QFileDialog::getSaveFileName(
                this,
                isProject ? QStringLiteral("Save Takari Project") : QStringLiteral("Save Subtitle Script"),
                isProject ? QStringLiteral("untitled.takari") : QStringLiteral("untitled.ass"),
                isProject
                    ? QStringLiteral("Takari Project (*.takari);;ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
                    : QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa);;Takari Project (*.takari)")
            );
            if (targetPath.isEmpty()) {
                return false;
            }
        }
        return saveFile(targetPath);
    }
    return choice == QMessageBox::Discard;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!event || !event->mimeData() || !event->mimeData()->hasUrls()) {
        return;
    }
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString ext = QFileInfo(url.toLocalFile()).suffix().toLower();
        if (isProjectExtension(ext) || isSubtitleExtension(ext) || isMediaExtension(ext)) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (!event || !event->mimeData() || !event->mimeData()->hasUrls()) {
        return;
    }

    QString subtitlePath;
    QString mediaPath;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString localPath = url.toLocalFile();
        const QString ext = QFileInfo(localPath).suffix().toLower();
        if (subtitlePath.isEmpty() && (isProjectExtension(ext) || isSubtitleExtension(ext))) {
            subtitlePath = localPath;
        } else if (mediaPath.isEmpty() && isMediaExtension(ext)) {
            mediaPath = localPath;
        }
    }

    if (subtitlePath.isEmpty() && mediaPath.isEmpty()) {
        return;
    }

    if (!subtitlePath.isEmpty()) {
        if (maybeSaveBeforeDiscard()) {
            openFile(subtitlePath);
        }
    }
    if (!mediaPath.isEmpty()) {
        openMediaFile(mediaPath);
    }
    event->acceptProposedAction();
}

void MainWindow::newDocument() {
    m_model->setDocument(core::AssDocument::createDefault());
    m_undoStack->clear();
    m_documentMode = DocumentMode::Project;
    clearProjectEnvelopeState();
    m_currentFilePath.clear();
    m_recoveredUnsaved = false;
    m_timeline->clearMarkers();
    m_karaokeSession.reset();
    clearRecoveryFiles();
    syncScriptResolutionToOverlay();
    selectRow(0);
    updateDocumentModeBadge();
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("New Takari project created"), 3000);
}

bool MainWindow::openFile(const QString& filePath) {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    std::string err;

    if (isProjectExtension(ext)) {
        const TakariProjectLoadResult loaded = loadTakariProjectFromFile(filePath);
        if (!loaded.ok()) {
            statusBar()->showMessage(loaded.errorMessage, 6000);
            if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
                QMessageBox::warning(
                    this,
                    loaded.unsupportedFutureVersion
                        ? QStringLiteral("Unsupported Project Version")
                        : QStringLiteral("Failed to Open Project"),
                    loaded.errorMessage
                );
            }
            return false;
        }

        clearRecoveryFiles();
        applyLoadedProjectDocument(*loaded.document, filePath, false);
        addRecentFile(filePath);
        if (!m_missingMediaPath.isEmpty()) {
            statusBar()->showMessage(
                QStringLiteral("Opened project %1 (%2 lines) — linked media missing: %3")
                    .arg(QFileInfo(filePath).fileName())
                    .arg(m_model->rowCount())
                    .arg(m_missingMediaPath),
                6000
            );
        } else {
            statusBar()->showMessage(
                QStringLiteral("Opened project %1 (%2 lines)")
                    .arg(QFileInfo(filePath).fileName())
                    .arg(m_model->rowCount()),
                4000
            );
        }
        return true;
    }

    if (ext == QLatin1String("ass") || ext == QLatin1String("ssa")) {
        auto doc = core::AssDocument::loadFromFile(filePath.toStdString(), &err);
        if (!doc) {
            statusBar()->showMessage(QString::fromStdString(err), 5000);
            return false;
        }
        m_model->setDocument(std::move(*doc));
        m_undoStack->clear();
        m_documentMode = DocumentMode::DirectAss;
        clearProjectEnvelopeState();
        m_currentFilePath = filePath;
        m_recoveredUnsaved = false;
        clearRecoveryFiles();
        syncScriptResolutionToOverlay();
        selectRow(m_model->rowCount() > 0 ? 0 : -1);
        addRecentFile(filePath);
        updateDocumentModeBadge();
        updateWindowTitle();
        scheduleLiveAssSync();
        statusBar()->showMessage(QStringLiteral("Opened %1 (%2 lines — Direct ASS Mode)")
                                     .arg(QFileInfo(filePath).fileName())
                                     .arg(m_model->rowCount()), 4000);
        return true;
    }

    // Non-ASS subtitle format: import into Project Mode without overwriting original source
    const auto raw = core::readUtf8TextFile(filePath.toStdString(), &err);
    if (!raw) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }
    const double fps = (m_programMonitor && m_programMonitor->videoWidget() &&
                        m_programMonitor->videoWidget()->fps() > 1.0)
                           ? m_programMonitor->videoWidget()->fps()
                           : 23.976;
    m_model->setDocument(core::importSubtitleByExtension(*raw, ext.toStdString(), fps));
    m_undoStack->clear();
    m_documentMode = DocumentMode::Project;
    clearProjectEnvelopeState();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    addRecentFile(filePath);
    updateDocumentModeBadge();
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(
        QStringLiteral("Imported %1 (%2 lines, %3) — Save (Ctrl+S) will write .takari")
            .arg(QFileInfo(filePath).fileName())
            .arg(m_model->rowCount())
            .arg(ext.toUpper()),
        5000
    );
    return true;
}

bool MainWindow::saveFile(const QString& filePath) {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (isProjectExtension(ext)) {
        const TakariProjectDocument projDoc = captureProjectDocument(filePath);
        QString projErr;
        if (!saveTakariProjectToFile(filePath, projDoc, &projErr)) {
            statusBar()->showMessage(projErr, 5000);
            if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
                QMessageBox::warning(this, QStringLiteral("Save Project Failed"), projErr);
            }
            return false;
        }
        m_documentMode = DocumentMode::Project;
        m_currentFilePath = filePath;
        m_undoStack->setClean();
        m_recoveredUnsaved = false;
        m_projectMetadataDirty = false;
        clearRecoveryFiles();
        addRecentFile(filePath);
        updateDocumentModeBadge();
        updateWindowTitle();
        statusBar()->showMessage(QStringLiteral("Saved project %1").arg(QFileInfo(filePath).fileName()), 3000);
        return true;
    }

    std::string err;
    if (!m_model->document().saveToFile(filePath.toStdString(), &err)) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }
    m_documentMode = DocumentMode::DirectAss;
    m_currentFilePath = filePath;
    m_undoStack->setClean();
    m_recoveredUnsaved = false;
    m_projectMetadataDirty = false;
    clearRecoveryFiles();
    addRecentFile(filePath);
    updateDocumentModeBadge();
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(filePath).fileName()), 3000);
    return true;
}

bool MainWindow::saveProjectAsDialog() {
    QString suggested = QStringLiteral("untitled.takari");
    if (!m_currentFilePath.isEmpty()) {
        const QFileInfo fi(m_currentFilePath);
        suggested = QDir(fi.absolutePath()).filePath(fi.completeBaseName() + QStringLiteral(".takari"));
    }
    QString path = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Save As Takari Project"),
        suggested,
        QStringLiteral("Takari Project (*.takari)")
    );
    if (path.isEmpty()) {
        return false;
    }
    if (QFileInfo(path).suffix().toLower() != QLatin1String("takari")) {
        path += QStringLiteral(".takari");
    }
    return saveFile(path);
}

bool MainWindow::exportAssFile(const QString& filePath) {
    if (filePath.isEmpty() || !m_model) {
        return false;
    }
    std::string err;
    if (!m_model->document().saveToFile(filePath.toStdString(), &err)) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        if (QGuiApplication::platformName() != QLatin1String("offscreen")) {
            QMessageBox::warning(this, QStringLiteral("Export ASS Failed"), QString::fromStdString(err));
        }
        return false;
    }
    statusBar()->showMessage(QStringLiteral("Exported ASS: %1").arg(QFileInfo(filePath).fileName()), 3500);
    return true;
}

void MainWindow::exportAssFileDialog() {
    QString suggested = QStringLiteral("subtitles.ass");
    if (!m_currentFilePath.isEmpty()) {
        const QFileInfo fi(m_currentFilePath);
        suggested = QDir(fi.absolutePath()).filePath(fi.completeBaseName() + QStringLiteral(".ass"));
    }
    const QString path = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export ASS Subtitle (.ass)"),
        suggested,
        QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
    );
    if (path.isEmpty()) {
        return;
    }
    exportAssFile(path);
}

void MainWindow::importAnySubtitleFileDialog() {
    if (!maybeSaveBeforeDiscard()) return;
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Import Subtitle File"),
        QString(),
        QStringLiteral(
            "Supported Subtitles (*.srt *.vtt *.sbv *.sub *.lrc *.ttml *.dfxp *.xml *.txt);;"
            "SubRip (*.srt);;WebVTT (*.vtt);;YouTube SubViewer (*.sbv);;"
            "MicroDVD (*.sub);;Lyrics (*.lrc);;TTML/DFXP (*.ttml *.dfxp *.xml);;Plain Text (*.txt);;All Files (*)"
        )
    );
    if (path.isEmpty()) return;
    if (!openFile(path)) {
        QMessageBox::warning(this, QStringLiteral("Import Failed"), QStringLiteral("Could not import subtitle file."));
    }
}

void MainWindow::importSrtFileDialog() {
    if (!maybeSaveBeforeDiscard()) return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import SubRip Subtitle (.srt)"), QString(),
        QStringLiteral("SubRip Subtitles (*.srt);;All Files (*)")
    );
    if (path.isEmpty()) return;
    std::string err;
    const auto raw = core::readUtf8TextFile(path.toStdString(), &err);
    if (!raw) {
        QMessageBox::warning(this, QStringLiteral("Import Failed"), QString::fromStdString(err));
        return;
    }
    m_model->setDocument(core::importFromSrt(*raw));
    m_undoStack->clear();
    m_documentMode = DocumentMode::Project;
    clearProjectEnvelopeState();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateDocumentModeBadge();
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Imported %1 lines from SRT").arg(m_model->rowCount()), 4000);
}

void MainWindow::importPlainTextDialog() {
    if (!maybeSaveBeforeDiscard()) return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import Plain Text Lyrics / Script (.txt)"), QString(),
        QStringLiteral("Text Files (*.txt);;All Files (*)")
    );
    if (path.isEmpty()) return;
    std::string err;
    const auto raw = core::readUtf8TextFile(path.toStdString(), &err);
    if (!raw) {
        QMessageBox::warning(this, QStringLiteral("Import Failed"), QString::fromStdString(err));
        return;
    }
    m_model->setDocument(core::importFromPlainText(*raw, 3000, 0));
    m_undoStack->clear();
    m_documentMode = DocumentMode::Project;
    clearProjectEnvelopeState();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateDocumentModeBadge();
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(QStringLiteral("Imported %1 lines from plain text").arg(m_model->rowCount()), 4000);
}

void MainWindow::exportSrtFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export SubRip (.srt)"), QStringLiteral("subtitles.srt"),
        QStringLiteral("SubRip Subtitle (*.srt)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToSrt(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported SRT: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportVttFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export WebVTT (.vtt)"), QStringLiteral("subtitles.vtt"),
        QStringLiteral("WebVTT Subtitle (*.vtt)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToVtt(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported WebVTT: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportSbvFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export YouTube SubViewer (.sbv)"), QStringLiteral("subtitles.sbv"),
        QStringLiteral("SubViewer Subtitle (*.sbv)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToSbv(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported SBV: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportLrcFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Synchronized Lyrics (.lrc)"), QStringLiteral("lyrics.lrc"),
        QStringLiteral("LRC Lyrics (*.lrc)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToLrc(m_model->document(), true), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported LRC: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportTtmlFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export TTML / DFXP TimedText (.ttml)"), QStringLiteral("subtitles.ttml"),
        QStringLiteral("TTML TimedText (*.ttml *.dfxp *.xml)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToTtml(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported TTML: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::exportYttFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export YouTube Stylish Subtitles (.ytt / .srv3)"), QStringLiteral("subtitles.ytt"),
        QStringLiteral("YouTube TimedText (*.ytt *.srv3)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToYouTubeYtt(m_model->document()), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported YouTube YTT: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

void MainWindow::extractSubtitleFromMediaDialog() {
    if (!maybeSaveBeforeDiscard()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Extract Embedded Subtitle Track from Video"),
        m_currentMediaPath,
        QStringLiteral("Video Containers (*.mkv *.mp4 *.webm *.mov *.ts *.m2ts);;All Files (*)")
    );
    if (path.isEmpty()) {
        return;
    }
    extractSubtitleFromMedia(path);
}

bool MainWindow::extractSubtitleFromMedia(const QString& mediaPath) {
    QString err;
    const auto tracks = media::probeEmbeddedSubtitles(mediaPath, &err);
    if (tracks.isEmpty()) {
        QMessageBox::information(
            this,
            QStringLiteral("No Embedded Subtitles Found"),
            err.isEmpty()
                ? QStringLiteral("No embedded subtitle tracks were found inside %1.").arg(QFileInfo(mediaPath).fileName())
                : err
        );
        return false;
    }

    QVector<media::EmbeddedSubtitleTrackInfo> textTracks;
    for (const auto& t : tracks) {
        if (t.isTextBased) {
            textTracks.push_back(t);
        }
    }
    if (textTracks.isEmpty()) {
        QMessageBox::warning(
            this,
            QStringLiteral("Bitmap Subtitles Only"),
            QStringLiteral("Found %1 embedded subtitle track(s), but all are image/bitmap-based (e.g. PGS/VobSub) and require OCR before editing as ASS text.")
                .arg(tracks.size())
        );
        return false;
    }

    media::EmbeddedSubtitleTrackInfo chosen = textTracks.front();
    if (textTracks.size() > 1) {
        QStringList labels;
        labels.reserve(textTracks.size());
        for (const auto& t : textTracks) {
            QString desc = QStringLiteral("Track #%1 [%2]").arg(t.subtitleOrder).arg(t.codecName.toUpper());
            if (!t.language.isEmpty()) {
                desc += QStringLiteral(" (%1)").arg(t.language);
            }
            if (!t.title.isEmpty()) {
                desc += QStringLiteral(" — %1").arg(t.title);
            }
            if (t.isDefault) {
                desc += QStringLiteral(" [Default]");
            }
            labels.push_back(desc);
        }
        bool ok = false;
        const QString picked = QInputDialog::getItem(
            this,
            QStringLiteral("Select Embedded Subtitle Track"),
            QStringLiteral("Multiple text subtitle tracks found in %1:").arg(QFileInfo(mediaPath).fileName()),
            labels,
            0,
            false,
            &ok
        );
        if (!ok) {
            return false;
        }
        const qsizetype idx = labels.indexOf(picked);
        if (idx >= 0 && idx < textTracks.size()) {
            chosen = textTracks[idx];
        }
    }

    statusBar()->showMessage(QStringLiteral("Extracting subtitle track #%1 from %2...")
                                 .arg(chosen.subtitleOrder)
                                 .arg(QFileInfo(mediaPath).fileName()));
    auto extracted = media::extractSubtitleTrackToAss(mediaPath, chosen.ffStreamIndex, &err);
    if (!extracted) {
        QMessageBox::warning(
            this,
            QStringLiteral("Subtitle Extraction Failed"),
            err.isEmpty() ? QStringLiteral("Could not extract subtitle track.") : err
        );
        return false;
    }

    m_model->setDocument(std::move(*extracted));
    m_undoStack->clear();
    m_documentMode = DocumentMode::Project;
    clearProjectEnvelopeState();
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateDocumentModeBadge();
    updateWindowTitle();
    scheduleLiveAssSync();

    if (m_currentMediaPath.isEmpty()) {
        openMediaFile(mediaPath);
    }

    statusBar()->showMessage(
        QStringLiteral("Extracted %1 lines (%2) from %3")
            .arg(m_model->rowCount())
            .arg(chosen.codecName.toUpper(), QFileInfo(mediaPath).fileName()),
        5000
    );
    return true;
}

void MainWindow::openVideoExportDialog() {
    int64_t durMs = 0;
    if (m_programMonitor && m_programMonitor->scrubBar()) {
        durMs = m_programMonitor->scrubBar()->durationMs();
    }
    if (durMs <= 0 && m_timeline && m_timeline->canvas()) {
        durMs = static_cast<int64_t>(std::llround(m_timeline->canvas()->totalTimelineSeconds() * 1000.0));
    }
    VideoExportDialog dlg(m_model->document(), m_currentMediaPath, durMs, this);
    if (m_audioAnalysis && !m_audioAnalysis->embeddedFonts.empty()) {
        dlg.setEmbeddedFonts(m_audioAnalysis->embeddedFonts);
    }
    dlg.exec();
}

void MainWindow::exportTxtFileDialog() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Plain Text Transcript (.txt)"), QStringLiteral("transcript.txt"),
        QStringLiteral("Text File (*.txt)")
    );
    if (path.isEmpty()) return;
    std::string err;
    if (core::writeUtf8TextFile(path.toStdString(), core::exportToPlainText(m_model->document(), false), &err)) {
        statusBar()->showMessage(QStringLiteral("Exported Transcript: %1").arg(QFileInfo(path).fileName()), 3500);
    } else {
        QMessageBox::warning(this, QStringLiteral("Export Failed"), QString::fromStdString(err));
    }
}

} // namespace aegicut::ui

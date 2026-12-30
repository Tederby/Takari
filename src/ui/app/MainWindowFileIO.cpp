#include "ui/app/MainWindow.hpp"

#include "core/SubtitleFormats.hpp"
#include "media/MkvSubtitleExtractor.hpp"
#include "ui/dialogs/VideoExportDialog.hpp"
#include "ui/models/UndoCommands.hpp"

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

#include <cmath>

namespace aegicut::ui {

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
        QStringLiteral("Open Subtitle File"),
        QString(),
        QStringLiteral(
            "All Supported Subtitles (*.ass *.ssa *.srt *.vtt *.sbv *.sub *.lrc *.ttml *.dfxp);;"
            "ASS/SSA Subtitles (*.ass *.ssa);;"
            "SubRip (*.srt);;WebVTT (*.vtt);;YouTube SubViewer (*.sbv);;"
            "MicroDVD (*.sub);;Synchronized Lyrics (*.lrc);;TTML/DFXP (*.ttml *.dfxp);;All Files (*)"
        )
    );
    if (!path.isEmpty() && !openFile(path)) {
        QMessageBox::warning(this, QStringLiteral("Open Failed"), QStringLiteral("Could not open subtitle file."));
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

bool MainWindow::hasUnsavedChanges() const noexcept {
    return (m_undoStack && !m_undoStack->isClean()) || m_recoveredUnsaved;
}

QString MainWindow::recoveryDirectoryPath() const {
    if (!m_recoveryDirOverride.isEmpty()) {
        return m_recoveryDirOverride;
    }
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return appData + QStringLiteral("/autosave");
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

    QSaveFile meta(recoveryMetaPath());
    if (meta.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        meta.write(m_currentFilePath.toUtf8());
        meta.commit();
    }
    return true;
}

void MainWindow::clearRecoveryFiles() {
    QFile::remove(recoveryAssPath());
    QFile::remove(recoveryMetaPath());
}

bool MainWindow::hasRecoveryFile() const {
    const QFileInfo fi(recoveryAssPath());
    return fi.exists() && fi.size() > 0;
}

bool MainWindow::restoreRecoveryFile() {
    if (!hasRecoveryFile()) {
        return false;
    }
    QFile assFile(recoveryAssPath());
    if (!assFile.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage(QStringLiteral("Recovery failed: cannot open backup file."), 5000);
        return false;
    }
    const QByteArray rawBytes = assFile.readAll();
    assFile.close();
    auto doc = core::AssDocument::parse(std::string_view(rawBytes.constData(), static_cast<size_t>(rawBytes.size())));

    QString originalPath;
    QFile meta(recoveryMetaPath());
    if (meta.open(QIODevice::ReadOnly | QIODevice::Text)) {
        originalPath = QString::fromUtf8(meta.readAll()).trimmed();
        meta.close();
    }

    m_model->setDocument(std::move(doc));
    m_undoStack->clear();
    m_currentFilePath = originalPath;
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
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
        QStringLiteral("An auto-saved subtitle backup from a previous session was found.\nDo you want to restore it?"),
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
    const QString docName = m_currentFilePath.isEmpty()
                                ? QStringLiteral("Untitled.ass")
                                : QFileInfo(m_currentFilePath).fileName();
    const auto choice = QMessageBox::warning(
        this,
        QStringLiteral("Unsaved Changes"),
        QStringLiteral("The subtitle script \"%1\" has unsaved changes.\nDo you want to save before continuing?").arg(docName),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save
    );
    if (choice == QMessageBox::Save) {
        QString targetPath = m_currentFilePath;
        if (targetPath.isEmpty()) {
            targetPath = QFileDialog::getSaveFileName(
                this,
                QStringLiteral("Save Subtitle Script"),
                QStringLiteral("untitled.ass"),
                QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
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
        if (isSubtitleExtension(ext) || isMediaExtension(ext)) {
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
        if (subtitlePath.isEmpty() && isSubtitleExtension(ext)) {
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
    m_currentFilePath.clear();
    m_recoveredUnsaved = false;
    m_timeline->clearMarkers();
    m_karaokeSession.reset();
    clearRecoveryFiles();
    syncScriptResolutionToOverlay();
    selectRow(0);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("New ASS document created"), 3000);
}

bool MainWindow::openFile(const QString& filePath) {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    std::string err;

    if (ext == QLatin1String("ass") || ext == QLatin1String("ssa")) {
        auto doc = core::AssDocument::loadFromFile(filePath.toStdString(), &err);
        if (!doc) {
            statusBar()->showMessage(QString::fromStdString(err), 5000);
            return false;
        }
        m_model->setDocument(std::move(*doc));
        m_undoStack->clear();
        m_currentFilePath = filePath;
        m_recoveredUnsaved = false;
        clearRecoveryFiles();
        syncScriptResolutionToOverlay();
        selectRow(m_model->rowCount() > 0 ? 0 : -1);
        addRecentFile(filePath);
        updateWindowTitle();
        scheduleLiveAssSync();
        statusBar()->showMessage(QStringLiteral("Opened %1 (%2 lines)")
                                     .arg(QFileInfo(filePath).fileName())
                                     .arg(m_model->rowCount()), 4000);
        return true;
    }

    // Non-ASS subtitle format: auto-convert into an editable ASS script without overwriting original source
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
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    addRecentFile(filePath);
    updateWindowTitle();
    scheduleLiveAssSync();
    statusBar()->showMessage(
        QStringLiteral("Imported %1 (%2 lines, %3) — Save (Ctrl+S) will write .ass")
            .arg(QFileInfo(filePath).fileName())
            .arg(m_model->rowCount())
            .arg(ext.toUpper()),
        5000
    );
    return true;
}

bool MainWindow::saveFile(const QString& filePath) {
    std::string err;
    if (!m_model->document().saveToFile(filePath.toStdString(), &err)) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }
    m_currentFilePath = filePath;
    m_undoStack->setClean();
    m_recoveredUnsaved = false;
    clearRecoveryFiles();
    addRecentFile(filePath);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(filePath).fileName()), 3000);
    return true;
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
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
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
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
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
    m_currentFilePath.clear();
    m_recoveredUnsaved = true;
    syncScriptResolutionToOverlay();
    selectRow(m_model->rowCount() > 0 ? 0 : -1);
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

#include "automation/LuaScriptEngine.hpp"
#include "automation/VisualLuaRecipe.hpp"
#include "core/AssDocument.hpp"
#include "core/FrameTimeIndex.hpp"
#include "media/MkvSubtitleExtractor.hpp"
#include "ui/app/MainWindow.hpp"
#include "ui/dialogs/StyleManagerDialog.hpp"
#include "ui/dialogs/VideoExportDialog.hpp"
#include "ui/models/TakariProjectIO.hpp"

#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>
#include <cstdint>

using namespace aegicut::ui;
using namespace aegicut::core;

class TestUiShell : public QObject {
    Q_OBJECT

private slots:
    void testMainWindowBootAndQssResource() {
        const QString qss = loadPremiereDarkStyleSheet();
        QVERIFY(qss.size() > 500);
        QVERIFY(qss.contains(QStringLiteral("#ffb224")));
        QVERIFY(qss.contains(QStringLiteral("#3b8eea")));

        MainWindow win;
        win.show();
        QVERIFY(win.isVisible());
        QVERIFY(win.windowTitle().contains(QStringLiteral("Takari")));
        QVERIFY(win.model() != nullptr);
        QVERIFY(win.undoStack() != nullptr);
        QCOMPARE(win.model()->rowCount(), 1);
    }

    void testTwoWaySyncInspectorToRawAss() {
        MainWindow win;
        win.selectRow(0);

        // Edit in Effect Controls -> verify Raw ASS Editor & Model update
        win.effectControls()->alignmentButton(8)->click();
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\an8")));

        win.effectControls()->posXSpin()->setValue(640.0);
        win.effectControls()->posYSpin()->setValue(360.0);
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\pos(640,360)")));

        win.effectControls()->rotationZSpin()->setValue(-15.0);
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\frz-15")));

        // Verify granular mutation: changing Font Size must NOT inject \bord or \shad
        win.effectControls()->fontSizeSpin()->setValue(64.0);
        const QString afterFs = win.rawAssEditor()->textEdit()->toPlainText();
        QVERIFY(afterFs.contains(QStringLiteral("\\fs64")));
        QVERIFY(!afterFs.contains(QStringLiteral("\\bord")));
        QVERIFY(!afterFs.contains(QStringLiteral("\\shad")));
    }

    void testTwoWaySyncRawAssToInspectorAndValidation() {
        MainWindow win;
        win.selectRow(0);

        // Edit in Raw ASS Editor -> verify Effect Controls update
        win.rawAssEditor()->textEdit()->setPlainText(
            QStringLiteral("{\\an5\\pos(120,240)\\fscx125\\bord4.5}Hello Premiere")
        );

        QVERIFY(win.effectControls()->alignmentButton(5)->isChecked());
        QVERIFY(win.effectControls()->posEnabledCheck()->isChecked());
        QCOMPARE(win.effectControls()->posXSpin()->value(), 120.0);
        QCOMPARE(win.effectControls()->posYSpin()->value(), 240.0);
        QCOMPARE(win.effectControls()->scaleXSpin()->value(), 125.0);
        QCOMPARE(win.effectControls()->borderSpin()->value(), 4.5);
        QCOMPARE(win.rawAssEditor()->validationLabel()->text(), QStringLiteral("Tags OK"));

        // Verify unclosed brace detection
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\an5Unclosed tag"));
        QCOMPARE(win.rawAssEditor()->validationLabel()->text(), QStringLiteral("Unclosed '{'"));
    }

    void testUndoRedoAndInsertDelete() {
        MainWindow win;
        win.selectRow(0);
        QCOMPARE(win.model()->rowCount(), 1);

        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("First edited line"));
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("First edited line"));

        win.insertLineAfterSelected();
        QCOMPARE(win.model()->rowCount(), 2);

        win.deleteSelectedLine();
        QCOMPARE(win.model()->rowCount(), 1);

        // Undo delete -> back to 2 rows
        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), 2);

        // Undo insert -> back to 1 row
        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), 1);

        // Undo text edit -> back to empty initial text
        win.undoStack()->undo();
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QString());

        // Redo text edit
        win.undoStack()->redo();
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("First edited line"));
    }

    void testOpenAndSaveAssRoundTrip() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString filePath = tempDir.filePath(QStringLiteral("roundtrip.ass"));

        MainWindow win;
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\an8\\pos(960,100)}Opening Title"));
        QVERIFY(win.saveFile(filePath));
        QVERIFY(win.undoStack()->isClean());

        MainWindow win2;
        QVERIFY(win2.openFile(filePath));
        QCOMPARE(win2.model()->rowCount(), 1);
        QCOMPARE(win2.rawAssEditor()->textEdit()->toPlainText(), QStringLiteral("{\\an8\\pos(960,100)}Opening Title"));
        QVERIFY(win2.effectControls()->alignmentButton(8)->isChecked());
    }

    void testVirtualizedGridTenThousandLines() {
        std::string script =
            "[Script Info]\n"
            "ScriptType: v4.00+\n"
            "\n"
            "[Events]\n"
            "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
        script.reserve(size_t{10500} * 64);
        for (int i = 0; i < 10500; ++i) {
            script += "Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,Row " + std::to_string(i) + "\n";
        }

        MainWindow win;
        win.model()->setDocument(AssDocument::parse(script));
        QCOMPARE(win.model()->rowCount(), 10500);

        win.selectRow(10499);
        QCOMPARE(win.rawAssEditor()->textEdit()->toPlainText(), QStringLiteral("Row 10499"));
    }

    void testPremiereLiveCutMarkersAndKaraokeTapWorkflow() {
        MainWindow win;
        win.selectRow(0);

        // Stretch clip to [0..10s]
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:00.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:10.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Fukeba ao arashi"));

        // Ctrl+K (Split at 4.00s) -> 2 clips
        win.setPlayheadMs(4000);
        win.liveSplitAtPlayhead();
        QCOMPARE(win.model()->rowCount(), 2);
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), 4000);
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), 4000);

        // ] (Trim right tail at 7.50s on clip 1)
        win.setPlayheadMs(7500);
        win.liveTrimEndAtPlayhead();
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), 7500);

        // Karaoke Tap Mode (Tap-Sets-Line-Start mode) on clip 0 ("Fukeba ao arashi" -> 8 syllables)
        win.selectRow(0);
        win.audioSyncWorkbench()->setAnchorStartEnabled(false);
        win.setKaraokeTapMode(true);
        win.setPlayheadMs(500);
        win.addMarkerOrTapKaraoke(); // Fu
        win.setPlayheadMs(800);
        win.addMarkerOrTapKaraoke(); // ke (Fu=30cs)
        win.setPlayheadMs(1200);
        win.finalizeKaraokeTap();

        const QString kText = QString::fromStdString(win.model()->eventAt(0)->text);
        QVERIFY(kText.contains(QStringLiteral("\\kf30}Fu")));
    }

    void testPriority1MediaControlsVfrSteppingAndCrashRecovery() {
        QTemporaryDir recoveryDir;
        QVERIFY(recoveryDir.isValid());

        MainWindow win;
        win.setRecoveryDirectoryOverride(recoveryDir.path());

        // 1. Default hardware decode mode must be AutoCopy, switchable to Software
        QCOMPARE(win.programMonitor()->videoWidget()->hwDecMode(), aegicut::media::HwDecMode::AutoCopy);
        win.programMonitor()->setHwDecMode(aegicut::media::HwDecMode::Software);
        QCOMPARE(win.programMonitor()->videoWidget()->hwDecMode(), aegicut::media::HwDecMode::Software);

        // 2. Diagnostic error banner visibility & clearing
        win.programMonitor()->showMediaError(QStringLiteral("Test decoder error"));
        QVERIFY(!win.programMonitor()->errorBanner()->isHidden());
        QVERIFY(win.programMonitor()->errorBanner()->text().contains(QStringLiteral("Test decoder error")));
        win.programMonitor()->clearMediaError();
        QVERIFY(win.programMonitor()->errorBanner()->isHidden());

        // 3. Offscreen media load + VFR FrameTimeIndex stepping + MKV font & audio track HUD
        QVERIFY(win.programMonitor()->loadMedia(QStringLiteral("dummy_anime.mkv")));
        FrameTimeIndex vfr({0, 42, 83, 125, 167, 200, 234, 267}, {0, 167});
        win.programMonitor()->setFrameTimeIndex(vfr);
        QVERIFY(win.programMonitor()->frameBadge()->text().contains(QStringLiteral("VFR")));

        win.programMonitor()->seekMs(167);
        win.programMonitor()->stepFrames(1);
        QCOMPARE(win.programMonitor()->positionMs(), int64_t{200});
        win.programMonitor()->stepFrames(2);
        QCOMPARE(win.programMonitor()->positionMs(), int64_t{267});
        win.jumpToAdjacentKeyframe(-1);
        QCOMPARE(win.playheadMs(), int64_t{167});

        QVector<aegicut::media::AudioTrackInfo> tracks;
        aegicut::media::AudioTrackInfo t1;
        t1.mpvTrackId = 1;
        t1.language = QStringLiteral("jpn");
        t1.title = QStringLiteral("Japanese");
        t1.codecName = QStringLiteral("flac");
        t1.channels = 2;
        aegicut::media::AudioTrackInfo t2;
        t2.mpvTrackId = 2;
        t2.language = QStringLiteral("eng");
        t2.title = QStringLiteral("English");
        t2.codecName = QStringLiteral("aac");
        t2.channels = 2;
        tracks.push_back(t1);
        tracks.push_back(t2);
        win.programMonitor()->setAudioTracks(tracks, 1);
        QCOMPARE(win.programMonitor()->audioTrackCombo()->count(), 2);
        QVERIFY(!win.programMonitor()->audioTrackCombo()->isHidden());

        win.programMonitor()->setEmbeddedFontCount(6);
        QCOMPARE(win.programMonitor()->fontsBadge()->text(), QStringLiteral("6 MKV Fonts"));

        // 4. Auto-save & crash recovery round-trip
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Recovered line text"));
        QVERIFY(win.hasUnsavedChanges());
        QVERIFY(win.performAutosave());
        QVERIFY(win.hasRecoveryFile());

        MainWindow win2;
        win2.setRecoveryDirectoryOverride(recoveryDir.path());
        QVERIFY(win2.hasRecoveryFile());
        QVERIFY(win2.restoreRecoveryFile());
        QVERIFY(win2.hasUnsavedChanges());
        QCOMPARE(win2.rawAssEditor()->textEdit()->toPlainText(), QStringLiteral("Recovered line text"));

        const QString savedPath = recoveryDir.filePath(QStringLiteral("saved_final.ass"));
        QVERIFY(win2.saveFile(savedPath));
        QVERIFY(!win2.hasUnsavedChanges());
        QVERIFY(!win2.hasRecoveryFile());
    }

    void testPremiereMultiSelectFollowPlayheadTabEscAndShortcuts() {
        MainWindow win;
        win.show();
        win.selectRow(0);

        // Create 3 contiguous subtitle clips: [0..2s], [2..4s], [4..6s]
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:00.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:02.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Line One"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:02.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:04.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Line Two"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:04.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:06.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Line Three"));
        QCOMPARE(win.model()->rowCount(), 3);

        // 1. Selection Follows Playhead (auto-select under playhead)
        win.setSelectionFollowsPlayhead(true);
        win.setPlayheadMs(2500);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 1);
        win.setPlayheadMs(4500);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 2);
        win.setPlayheadMs(500);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 0);
        win.setSelectionFollowsPlayhead(false);

        // 2. Tab / Shift+Tab navigation (including while typing in Raw ASS Editor) & Esc exit
        win.activateWindow();
        QCoreApplication::processEvents();
        win.rawAssEditor()->focusTextEditor(false);
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_Tab);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 1);
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_Backtab);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 0);

        // Esc must release text input focus back to Timeline
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_Escape);
        QVERIFY(win.focusWidget() != win.rawAssEditor()->textEdit());

        // 3. Multi-select (Grid <-> Timeline) + Shift+E toggle comment + Alt+Right nudge + Undo/Redo
        win.selectRows({0, 1}, 0);
        QCOMPARE(win.selectedRows().size(), size_t{2});
        QCOMPARE(win.timeline()->canvas()->selectedRows().size(), size_t{2});

        win.toggleSelectedComment();
        QCOMPARE(win.model()->eventAt(0)->type, AssEventType::Comment);
        QCOMPARE(win.model()->eventAt(1)->type, AssEventType::Comment);
        QCOMPARE(win.model()->eventAt(2)->type, AssEventType::Dialogue);

        win.undoStack()->undo();
        QCOMPARE(win.model()->eventAt(0)->type, AssEventType::Dialogue);
        win.undoStack()->redo();
        QCOMPARE(win.model()->eventAt(0)->type, AssEventType::Comment);

        // 4. Multi-delete atomically deletes both selected rows and Undo restores both
        win.selectRows({0, 1}, 0);
        win.deleteSelectedLine();
        QCOMPARE(win.model()->rowCount(), 1);
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("Line Three"));

        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), 3);
    }

    void testP0FixesDragThresholdAltWheelFollowScrubAndDiagnostics() {
        MainWindow win;
        win.resize(1280, 800);
        win.show();
        QCoreApplication::processEvents();

        // 1. Non-fatal renderer diagnostics must NOT trigger the red blocking error banner
        win.programMonitor()->clearMediaError();
        win.programMonitor()->showMediaDiagnostic(
            QStringLiteral("[libmpv_render] after creating texture: OpenGL error INVALID_ENUM.")
        );
        QVERIFY(win.programMonitor()->errorBanner()->isHidden());
        QVERIFY(win.programMonitor()->lastDiagnosticMessage().contains(QStringLiteral("INVALID_ENUM")));

        // 2. Windows Alt+Wheel swaps deltaY into angleDelta().x() -> must still zoom horizontally
        auto* canvas = win.timeline()->canvas();
        const double beforePxPerSec = canvas->pixelsPerSecond();
        QWheelEvent altWheelIn(
            QPointF(260.0, 60.0),
            QPointF(260.0, 60.0),
            QPoint(0, 0),
            QPoint(120, 0), // Windows Alt+Wheel puts scroll delta in X
            Qt::NoButton,
            Qt::AltModifier,
            Qt::NoScrollPhase,
            false
        );
        QApplication::sendEvent(canvas, &altWheelIn);
        QVERIFY(canvas->pixelsPerSecond() > beforePxPerSec);

        // Releasing Alt after Alt+Wheel must be consumed so QMenuBar does not steal focus
        QKeyEvent altRelease(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier);
        QVERIFY(QApplication::sendEvent(canvas, &altRelease));

        // 3. Follow (Selection Follows Playhead) must work DURING ruler ScrubPlayhead drag
        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:00.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:02.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Clip A"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:02.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:04.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Clip B"));

        win.setSelectionFollowsPlayhead(true);
        canvas->setViewStartSeconds(0.0);
        canvas->setPixelsPerSecond(60.0);
        const int hdrW = TimelineCanvasWidget::headerWidth();
        const int rulH = TimelineCanvasWidget::rulerHeight();
        // x = hdrW + 180 is t = 3.0s (Clip B)
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(hdrW + 180, 12));
        QVERIFY(win.timeline()->isScrubbingPlayhead());
        QVERIFY(!win.timeline()->isDraggingClipsOrMarquee());
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 1);
        // Drag ruler into empty gap at t = 6.0s (x = hdrW + 360) -> clears selection
        const QPointF gapPos(static_cast<qreal>(hdrW + 360), 12.0);
        QMouseEvent scrubMove(
            QEvent::MouseMove, gapPos, canvas->mapToGlobal(gapPos),
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier
        );
        QApplication::sendEvent(canvas, &scrubMove);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), -1);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(hdrW + 360, 12));
        win.setSelectionFollowsPlayhead(false);

        // 4. Clicking a clip with micro-jitter (<6px) must NOT move the clip or push Undo
        win.selectRow(0);
        const int64_t origStart = win.model()->eventAt(0)->start.milliseconds();
        const int undoBefore = win.undoStack()->index();
        const QPoint clipCenter(hdrW + 60, rulH + 14); // t=1.0s on S1 Layer 0
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, clipCenter);
        const QPointF jitterPos(static_cast<qreal>(clipCenter.x() + 2), static_cast<qreal>(clipCenter.y() + 1));
        QMouseEvent microJitter(
            QEvent::MouseMove, jitterPos, canvas->mapToGlobal(jitterPos),
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier
        );
        QApplication::sendEvent(canvas, &microJitter);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(clipCenter.x() + 2, clipCenter.y() + 1));
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), origStart);
        QCOMPARE(win.undoStack()->index(), undoBefore);
    }

    void testP1KaraokeOverhaulZoomBarAndOverlapSubLanes() {
        MainWindow win;
        win.resize(1280, 800);
        win.show();
        QCoreApplication::processEvents();

        // Set up 2 lines for Karaoke auto-advance + overlap test
        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:01.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:04.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Fukeba ao"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:02.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:05.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Arashi"));

        // 1. Overlapping clips on Layer 0 stack into separate visual sub-lanes
        win.timeline()->canvas()->repaint();
        const auto& layout = win.timeline()->canvas()->laneLayout();
        QCOMPARE(layout.rowVisualLane.size(), size_t{2});
        QVERIFY(layout.rowVisualLane[0] != layout.rowVisualLane[1]);
        QVERIFY(layout.rowHasOverlap[0]);
        QVERIFY(layout.rowHasOverlap[1]);

        // Layer move (Alt+Up) moves row 1 to Layer 1
        win.selectRow(1);
        win.changeSelectedLayer(1);
        QCOMPARE(win.model()->eventAt(1)->layer, 1);

        // 2. Karaoke Mode: Anchor-Start default, Undo Tap syncs model, Custom '|', Auto-Advance, Follow indicator
        win.selectRow(0);
        QVERIFY(win.audioSyncWorkbench()->isAnchorStartEnabled());
        win.setKaraokeTapMode(true);
        QVERIFY(!win.timeline()->followPlayheadButton()->isEnabled());
        QVERIFY(win.timeline()->followPlayheadButton()->text().contains(QStringLiteral("Karaoke")));

        // Tap 1 at 1400ms on line [1000..4000] -> Fu = 40cs immediately!
        win.setPlayheadMs(1400);
        win.addMarkerOrTapKaraoke();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\kf40}Fu")));

        // Undo Tap -> reverts Fu timing in model immediately
        win.undoKaraokeTap();
        QVERIFY(!QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\kf40}Fu")));

        // Custom '|' split + tap + finalize -> auto-advances to row 1
        win.applyKaraokeCustomSplit(QStringLiteral("Fu|ke|ba |ao"));
        win.setPlayheadMs(1300);
        win.addMarkerOrTapKaraoke(); // Fu = 30cs
        win.setPlayheadMs(2500);
        win.finalizeKaraokeTap();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\kf30}Fu")));
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 1);

        // Exiting Karaoke Mode restores Follow button
        win.setKaraokeTapMode(false);
        QVERIFY(win.timeline()->followPlayheadButton()->isEnabled());
        QCOMPARE(win.timeline()->followPlayheadButton()->text(), QStringLiteral("Follow"));

        // 3. TimelineZoomScrollBar exists and updates canvas range
        QVERIFY(win.timeline()->zoomScrollBar() != nullptr);
        win.timeline()->canvas()->setViewRange(2.0, 10.0);
        QCOMPARE(win.timeline()->canvas()->viewStartSeconds(), 2.0);
    }

    void testP2UxBridgeMultiClipKeymapHoverMaxAndAegisubSync() {
        MainWindow win;
        win.resize(1280, 800);
        win.show();
        QCoreApplication::processEvents();

        // Prepare 2 clips on Layer 0: [1..3s] (\fs40) and [3..5s] (\fs60)
        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:01.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:03.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\fs40}First"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:03.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:05.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\fs60}Second"));

        // 1. Multi-clip Effect Controls: detects mixed font size and applies edit atomically to both
        win.selectRows({0, 1}, 0);
        QVERIFY(!win.effectControls()->multiClipBanner()->isHidden());
        QCOMPARE(win.effectControls()->fontSizeSpin()->specialValueText(), QStringLiteral("—"));

        win.effectControls()->fontSizeSpin()->setValue(52.0);
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\fs52")));
        QVERIFY(QString::fromStdString(win.model()->eventAt(1)->text).contains(QStringLiteral("\\fs52")));
        win.undoStack()->undo();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\fs40")));
        QVERIFY(QString::fromStdString(win.model()->eventAt(1)->text).contains(QStringLiteral("\\fs60")));

        // 2. Aegisub Ctrl+1..4 video sync shortcuts work even while Raw ASS Editor has focus
        win.selectRow(0);
        win.rawAssEditor()->focusTextEditor(false);
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_2, Qt::ControlModifier);
        QCOMPARE(win.playheadMs(), int64_t{3000});
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(win.playheadMs(), int64_t{1000});

        win.setPlayheadMs(1500);
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_3, Qt::ControlModifier);
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1500});

        // Ctrl+Enter advances to next subtitle while typing
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 1);

        // 3. Hover-maximize panel toggle & restore
        QVERIFY(!win.isPanelMaximized());
        win.toggleMaximizePanelUnderCursor();
        QVERIFY(win.isPanelMaximized());
        win.toggleMaximizePanelUnderCursor();
        QVERIFY(!win.isPanelMaximized());

        // 4. Keymap profile switching
        win.setKeymapProfile(KeymapProfile::AegisubClassic);
        QCOMPARE(win.keymapProfile(), KeymapProfile::AegisubClassic);
        win.setKeymapProfile(KeymapProfile::PremiereDefault);
        QCOMPARE(win.keymapProfile(), KeymapProfile::PremiereDefault);

        // 5. Explicit Ripple Delete (Shift+Delete) shifts downstream clip earlier & undoes cleanly
        win.selectRow(0); // [1500..3000] dur=1500ms; row 1 is [3000..5000]
        win.rippleDeleteSelectedLines();
        QCOMPARE(win.model()->rowCount(), 1);
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1500});
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{3500});
        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), 2);
    }

    void testM5MonitorTimecodeScrubGridInlineAndCleanTextEditor() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        // 1. Editable Program Monitor timecode jumps playhead on Enter (supports flexible MM:SS & SS.cc)
        win.programMonitor()->timecodeEdit()->setText(QStringLiteral("1:05.50"));
        emit win.programMonitor()->timecodeEdit()->returnPressed();
        QCOMPARE(win.playheadMs(), int64_t{65500});

        // 2. Insert Subtitle at Playhead places clip at playhead (not after previous end)
        win.setPlayheadMs(12000);
        win.insertLineAtPlayhead();
        QCOMPARE(win.model()->rowCount(), 2);
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), int64_t{12000});
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{15000});

        // 3. Inline Subtitle Grid editing (Start, Duration, Layer, Text) with Undo support
        QVERIFY(win.model()->flags(win.model()->index(1, SubtitleTableModel::ColStart)) & Qt::ItemIsEditable);
        QVERIFY(win.model()->setData(win.model()->index(1, SubtitleTableModel::ColStart), QStringLiteral("0:10.00")));
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), int64_t{10000});
        QVERIFY(win.model()->setData(win.model()->index(1, SubtitleTableModel::ColDuration), QStringLiteral("2.5s")));
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{12500});
        win.undoStack()->undo();
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{15000});

        // 4. Clean Text editor hides {...} tags and preserves leading override block on edit
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\an8\\pos(960,120)}Original Text"));
        QCOMPARE(win.rawAssEditor()->cleanTextEdit()->toPlainText(), QStringLiteral("Original Text"));
        win.rawAssEditor()->cleanTextEdit()->setPlainText(QStringLiteral("Edited Clean"));
        QCOMPARE(
            QString::fromStdString(win.model()->eventAt(0)->text),
            QStringLiteral("{\\an8\\pos(960,120)}Edited Clean")
        );

        // 5. Program Monitor independent scrub bar exists and seeks
        QVERIFY(win.programMonitor()->scrubBar() != nullptr);
        win.programMonitor()->setTimelineDurationMs(120000);
        emit win.programMonitor()->scrubBar()->seekRequested(42000);
        QCOMPARE(win.playheadMs(), int64_t{42000});
    }

    void testM6TracksManagementAndInteractiveMarkers() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        // 1. Add empty subtitle track & delete empty tracks
        auto* canvas = win.timeline()->canvas();
        const int addedLayer = canvas->addNewSubtitleTrack();
        QVERIFY(addedLayer >= 2);
        QVERIFY(std::find(canvas->laneLayout().layers.begin(), canvas->laneLayout().layers.end(), addedLayer) !=
                canvas->laneLayout().layers.end());
        canvas->deleteEmptyTracks();
        QVERIFY(std::find(canvas->laneLayout().layers.begin(), canvas->laneLayout().layers.end(), addedLayer) ==
                canvas->laneLayout().layers.end());

        // 2. Interactive markers: add, rename, move, delete near playhead
        win.timeline()->addMarkerAt(2000, QStringLiteral("Chorus"));
        win.timeline()->addMarkerAt(5000, QStringLiteral("Bridge"));
        QCOMPARE(win.timeline()->markers().size(), size_t{2});
        win.timeline()->renameMarker(0, QStringLiteral("Intro Beat"));
        QCOMPARE(win.timeline()->markers()[0].label, QStringLiteral("Intro Beat"));
        win.timeline()->moveMarker(0, 2500);
        QCOMPARE(win.timeline()->markers()[0].timeMs, int64_t{2500});

        win.setPlayheadMs(2550);
        win.deleteMarkerAtPlayhead();
        QCOMPARE(win.timeline()->markers().size(), size_t{1});
        QCOMPARE(win.timeline()->markers()[0].timeMs, int64_t{5000});
    }

    void testM7KaraokeWorkbenchLiveStyleSwitchClearStripAndBackwardTap() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:01.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:04.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\an2}Fukeba ao"));

        win.setKaraokeTapMode(true);
        QVERIFY(win.audioSyncWorkbench()->syllableStrip() != nullptr);
        QCOMPARE(win.audioSyncWorkbench()->syllableStrip()->chipCount(), size_t{5});

        // Tap syllables forward, then switch animation style live (\kf -> \ko)
        win.setPlayheadMs(1400);
        win.addMarkerOrTapKaraoke();
        win.setPlayheadMs(1800);
        win.addMarkerOrTapKaraoke();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\kf40}Fu")));

        win.changeKaraokeTagType(KaraokeTagType::Ko);
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\ko40}Fu")));

        // Tap backward (at 1250ms < 1400ms) -> cleanly rewinds instead of jamming \kf1
        win.setPlayheadMs(1250);
        win.addMarkerOrTapKaraoke();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\ko25}Fu")));

        // Clear Taps strips karaoke timing and keeps session ready
        win.clearKaraokeTaps();
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("{\\an2}Fukeba ao"));

        // Re-tap then Remove Karaoke strips tags cleanly
        win.setPlayheadMs(1500);
        win.addMarkerOrTapKaraoke();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\ko50}Fu")));
        win.stripKaraokeFromSelected();
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("{\\an2}Fukeba ao"));
    }

    void testM8ProEffectControlsTypographyFadeOpacityBlurAndUniformScale() {
        MainWindow win;
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Title Card"));

        win.effectControls()->boldButton()->setChecked(true);
        win.effectControls()->blurSpin()->setValue(2.5);
        win.effectControls()->fadeInSpin()->setValue(250);
        win.effectControls()->fadeOutSpin()->setValue(400);
        win.effectControls()->opacitySpin()->setValue(50);
        win.effectControls()->rotationXSpin()->setValue(12.0);
        win.effectControls()->uniformScaleButton()->setChecked(true);
        win.effectControls()->scaleXSpin()->setValue(135.0);

        const QString raw = QString::fromStdString(win.model()->eventAt(0)->text);
        QVERIFY(raw.contains(QStringLiteral("\\b1")));
        QVERIFY(raw.contains(QStringLiteral("\\blur2.5")));
        QVERIFY(raw.contains(QStringLiteral("\\fad(250,400)")));
        QVERIFY(raw.contains(QStringLiteral("\\alpha&H80&")));
        QVERIFY(raw.contains(QStringLiteral("\\frx12")));
        QVERIFY(raw.contains(QStringLiteral("\\fscx135")));
        QVERIFY(raw.contains(QStringLiteral("\\fscy135")));
    }

    void testZeroLayoutReflowOnFocusAndSubtitleSelection() {
        MainWindow win;
        win.resize(1366, 800);
        win.show();
        QCoreApplication::processEvents();

        // Create 3 lines with drastically different CPS (0.0 vs 45.0) and tag validity
        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:00.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:05.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Hi"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:05.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:06.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(
            QStringLiteral("This is a very fast 45 CPS subtitle line that turns red!")
        );

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:06.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:08.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\an8Unclosed brace test"));

        QCoreApplication::processEvents();
        const QRect monitorRectBefore = win.programMonitor()->geometry();
        const QRect editorRectBefore = win.rawAssEditor()->geometry();
        const QRect gridRectBefore = win.subtitleGrid()->geometry();
        const QRect timelineRectBefore = win.timeline()->geometry();

        // Cycle selections & Follow mode scrubs across all 3 lines + empty gap
        win.setSelectionFollowsPlayhead(true);
        for (const int64_t tMs : {int64_t{1000}, int64_t{5500}, int64_t{7000}, int64_t{9500}, int64_t{5500}}) {
            win.setPlayheadMs(tMs);
            QCoreApplication::processEvents();
            QCOMPARE(win.programMonitor()->geometry(), monitorRectBefore);
            QCOMPARE(win.rawAssEditor()->geometry(), editorRectBefore);
            QCOMPARE(win.subtitleGrid()->geometry(), gridRectBefore);
            QCOMPARE(win.timeline()->geometry(), timelineRectBefore);
        }

        // Cycle focus across panels -> zero pixel shift
        win.timeline()->canvas()->setFocus();
        QCoreApplication::processEvents();
        win.subtitleGrid()->setFocus();
        QCoreApplication::processEvents();
        win.rawAssEditor()->focusTextEditor(false);
        QCoreApplication::processEvents();
        QCOMPARE(win.programMonitor()->geometry(), monitorRectBefore);
        QCOMPARE(win.rawAssEditor()->geometry(), editorRectBefore);
        QCOMPARE(win.subtitleGrid()->geometry(), gridRectBefore);
        QCOMPARE(win.timeline()->geometry(), timelineRectBefore);
    }

    void testPhaseAWorkspacesGridFilterJoinSortAndDetachedKaraoke() {
        MainWindow win;
        win.resize(1440, 900);
        win.show();
        QCoreApplication::processEvents();

        // 1. Default workspace is Subtitling; switching presets updates switcher, audio lane & translation ref
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::Subtitling);
        QVERIFY(win.workspaceSwitcher() != nullptr);
        QVERIFY(win.audioSyncWorkbench() != nullptr);
        QVERIFY(win.gridPanel() != nullptr);

        win.setWorkspacePreset(WorkspacePreset::AudioSync, false);
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::AudioSync);
        QVERIFY(win.timeline()->canvas()->audioLaneHeight() >= 100);
        QVERIFY(win.audioSyncWorkbench()->zoomedAudio() != nullptr);

        win.setWorkspacePreset(WorkspacePreset::Review, false);
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::Review);
        QVERIFY(win.qcPanel() != nullptr);
        QVERIFY(win.exportPanel() != nullptr);

        win.setWorkspacePreset(WorkspacePreset::Typesetting, false);
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::Typesetting);

        win.setWorkspacePreset(WorkspacePreset::Subtitling, false);
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::Subtitling);

        // 2. Populate out-of-order lines -> Sort -> Filter -> Join -> Undo
        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:05.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:08.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Later line"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:01.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:03.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Opening line"));

        win.insertLineAfterSelected();
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:03.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:05.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Second part"));

        win.sortScriptByStartTime();
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("Opening line"));
        QCOMPARE(QString::fromStdString(win.model()->eventAt(1)->text), QStringLiteral("Second part"));
        QCOMPARE(QString::fromStdString(win.model()->eventAt(2)->text), QStringLiteral("Later line"));

        // Follow mode boundary-crossing guarantee: manual selection during playback within same clip is NOT yanked back
        win.setSelectionFollowsPlayhead(true);
        win.setPlayheadMs(1500); // inside row 0 [1..3s]
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 0);
        win.selectRow(2); // user manually clicks row 2 while playhead is still inside row 0
        win.setPlayheadMs(2200); // still inside row 0 -> Follow MUST NOT yank back to row 0!
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 2);
        win.setPlayheadMs(3500); // playhead crosses into row 1 [3..5s] -> Follow advances cleanly!
        QCOMPARE(win.subtitleGrid()->currentIndex().row(), 1);
        win.setSelectionFollowsPlayhead(false);

        // Filter grid by text -> proxy shows 1 matching row, source row still resolves to row 2
        win.gridPanel()->searchEdit()->setText(QStringLiteral("Later"));
        QCOMPARE(win.gridPanel()->proxyModel()->rowCount(), 1);
        QCOMPARE(win.gridPanel()->proxyModel()->mapProxyToSourceRow(0), 2);
        win.gridPanel()->clearFilters();
        QCOMPARE(win.gridPanel()->proxyModel()->rowCount(), 3);

        // Join rows 0 & 1 atomically and verify Undo restores both
        win.selectRows({0, 1}, 0);
        win.joinSelectedLines(QStringLiteral("\\N"));
        QCOMPARE(win.model()->rowCount(), 2);
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("Opening line\\NSecond part"));
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1000});
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{5000});

        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), 3);

        // Style assignment updates event style cleanly
        win.selectRow(0);
        win.assignStyleToSelected(QStringLiteral("Signs"));
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->style), QStringLiteral("Signs"));

        // Non-destructive Karaoke Fansub FX generation + Clean Text karaoke tag protection + Revert FX
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\kf30}Fu{\\kf30}ke{\\kf40}ba"));
        QVERIFY(win.rawAssEditor()->cleanTextEdit()->isReadOnly());
        // Grid Clean mode hides {\kf} clutter by default
        QCOMPARE(
            win.model()->data(win.model()->index(0, SubtitleTableModel::ColText), Qt::DisplayRole).toString(),
            QStringLiteral("Fukeba")
        );

        KaraokeFxConfig fxCfg;
        fxCfg.preset = KaraokeFxPreset::FansubPopBounce;
        win.applyKaraokeFx(true, fxCfg);
        QCOMPARE(win.model()->eventAt(0)->type, AssEventType::Comment);
        QVERIFY(win.model()->rowCount() > 3);

        win.revertKaraokeFx();
        QCOMPARE(win.model()->rowCount(), 3);
        QCOMPARE(win.model()->eventAt(0)->type, AssEventType::Dialogue);
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("{\\kf30}Fu{\\kf30}ke{\\kf40}ba"));
    }

    void testPhaseCVisualOverlayAndVideoExportArgs() {
        MainWindow win;
        win.resize(1440, 900);
        win.show();
        QCoreApplication::processEvents();

        auto* overlay = win.programMonitor()->visualOverlay();
        QVERIFY(overlay != nullptr);
        QCOMPARE(overlay->toolMode(), VisualToolMode::Off);

        // Switching to Typesetting activates Visual Position/Move gizmo; switching back disables it
        win.setWorkspacePreset(WorkspacePreset::Typesetting, false);
        QCOMPARE(overlay->toolMode(), VisualToolMode::PositionMove);

        // Coordinate round-trip verification (1920x1080 script over 1280x720 video at 1.0x and 2.0x zoom)
        overlay->setVideoResolution(1280, 720);
        overlay->setScriptResolution(1920, 1080);
        for (const double z : {1.0, 2.0}) {
            overlay->setZoomFactor(z);
            const QPointF wPt = overlay->scriptToWidget(960.0, 540.0);
            const QPointF sPt = overlay->widgetToScript(wPt);
            QVERIFY(std::abs(sPt.x() - 960.0) < 0.5);
            QVERIFY(std::abs(sPt.y() - 540.0) < 0.5);
        }
        overlay->setZoomFactor(1.0);

        // Position nudge + Undo + \pos <-> \move toggle + \clip <-> \iclip + clearClip
        win.selectRow(0);
        overlay->nudgeActivePosition(12.0, -8.0);
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\pos(")));
        const QString afterNudge = QString::fromStdString(win.model()->eventAt(0)->text);
        win.undoStack()->undo();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text) != afterNudge);
        win.undoStack()->redo();
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), afterNudge);

        overlay->togglePosMoveOnActiveLine();
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\move(")));
        overlay->togglePosMoveOnActiveLine();
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\pos(")));

        overlay->toggleClipInverseOnActiveLine();
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\iclip(")));
        overlay->toggleClipInverseOnActiveLine();
        QVERIFY(win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("\\clip(")));
        overlay->clearClipOnActiveLine();
        QVERIFY(!win.rawAssEditor()->textEdit()->toPlainText().contains(QStringLiteral("clip(")));

        win.setWorkspacePreset(WorkspacePreset::Subtitling, false);
        QCOMPARE(overlay->toolMode(), VisualToolMode::Off);

        // FFmpeg filter path escaping (Windows drive letter, spaces, brackets, apostrophe)
        const QString escaped = VideoExportDialog::escapePathForFfmpegFilter(
            QStringLiteral("C:\\Users\\My User\\clip[1]'s.ass")
        );
        QCOMPARE(escaped, QStringLiteral("C\\:/Users/My\\ User/clip\\[1\\]\\'s.ass"));

        VideoExportDialog dlg(win.model()->document(), QStringLiteral("C:/media/sample.mkv"), 60000);
        const QStringList args = dlg.buildFfmpegArguments(QStringLiteral("C:/tmp/test.ass"));
        QVERIFY(args.contains(QStringLiteral("-vf")));
        QVERIFY(args.contains(QStringLiteral("ass=filename=C\\:/tmp/test.ass")));
    }

    void testOverhaulPersistentMultiSelectToolsKeyframesAudioScrubAndLua() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        // 1. TakariDockTitleBar must advertise non-zero 26px sizeHint so Qt 6 QDockWidgetLayout never overlaps content
        const auto titleBars = win.findChildren<TakariDockTitleBar*>();
        QVERIFY(!titleBars.isEmpty());
        for (const auto* bar : titleBars) {
            QCOMPARE(bar->sizeHint().height(), 26);
            QCOMPARE(bar->minimumSizeHint().height(), 26);
        }

        // 2. ScrubDoubleSpinBox enforces Enter-to-apply (keyboardTracking == false)
        QVERIFY(!win.effectControls()->fontSizeSpin()->keyboardTracking());
        QVERIFY(!win.effectControls()->posXSpin()->keyboardTracking());

        // 3. Persistent multi-select & mixed-position safety (must NOT drop selection or write -4096)
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\pos(100,200)}Line 1"));
        win.insertLineAfterSelected();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\pos(400,200)}Line 2"));
        win.insertLineAfterSelected();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\pos(700,200)}Line 3"));

        win.selectRows({0, 1, 2}, 0);
        QCOMPARE(win.selectedRows().size(), size_t{3});

        // Edit font size across all 3 selected lines -> selection must stay persistent at 3 rows
        win.effectControls()->fontSizeSpin()->setValue(60.0);
        QCOMPARE(win.selectedRows().size(), size_t{3});
        QVERIFY(win.model()->eventAt(0)->text.find("\\fs60") != std::string::npos);
        QVERIFY(win.model()->eventAt(2)->text.find("\\fs60") != std::string::npos);

        // Edit Y when X is mixed -> each clip keeps its own X (never -4096!) and updates Y to 350
        win.effectControls()->posYSpin()->setValue(350.0);
        QCOMPARE(win.selectedRows().size(), size_t{3});
        QVERIFY(win.model()->eventAt(0)->text.find("\\pos(100,350)") != std::string::npos);
        QVERIFY(win.model()->eventAt(1)->text.find("\\pos(400,350)") != std::string::npos);
        QVERIFY(win.model()->eventAt(2)->text.find("\\pos(700,350)") != std::string::npos);

        // 4. Raw ASS editing on karaoke lines must commit (never silently dropped)
        win.selectRow(0);
        win.rawAssEditor()->setEditorMode(SubtitleEditorMode::RawAss);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\kf30}Fu{\\kf30}ke"));
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("{\\kf30}Fu{\\kf30}ke"));
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\kf40}Fu{\\kf30}ke"));
        QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("{\\kf40}Fu{\\kf30}ke"));

        // 5. KeymapRegistry: Shift+A (TrackSelectBackward), B (Ripple), U (Slide), M (Marker) vs T (KaraokeTap), Shift+S (AudioScrub)
        KeymapRegistry km;
        QKeyEvent shiftA(QEvent::KeyPress, Qt::Key_A, Qt::ShiftModifier);
        QCOMPARE(km.resolve(&shiftA, false, false, false), std::optional<ShortcutAction>(ShortcutAction::ToolTrackSelectBackward));
        QKeyEvent keyB(QEvent::KeyPress, Qt::Key_B, Qt::NoModifier);
        QCOMPARE(km.resolve(&keyB, false, false, false), std::optional<ShortcutAction>(ShortcutAction::ToolRippleEdit));
        QKeyEvent keyU(QEvent::KeyPress, Qt::Key_U, Qt::NoModifier);
        QCOMPARE(km.resolve(&keyU, false, false, false), std::optional<ShortcutAction>(ShortcutAction::ToolSlide));
        QKeyEvent keyM(QEvent::KeyPress, Qt::Key_M, Qt::NoModifier);
        QCOMPARE(km.resolve(&keyM, false, false, false), std::optional<ShortcutAction>(ShortcutAction::AddMarker));
        QKeyEvent keyT(QEvent::KeyPress, Qt::Key_T, Qt::NoModifier);
        QCOMPARE(km.resolve(&keyT, false, false, false), std::optional<ShortcutAction>(ShortcutAction::KaraokeTap));
        QKeyEvent shiftT(QEvent::KeyPress, Qt::Key_T, Qt::ShiftModifier);
        QCOMPARE(km.resolve(&shiftT, false, false, false), std::optional<ShortcutAction>(ShortcutAction::KaraokeFinalize));
        QKeyEvent shiftS(QEvent::KeyPress, Qt::Key_S, Qt::ShiftModifier);
        QCOMPARE(km.resolve(&shiftS, false, false, false), std::optional<ShortcutAction>(ShortcutAction::ToggleAudioScrubbing));

        // 6. Audio Scrubbing toggle stays synchronized across MainWindow, TimelinePanel & ProgramMonitor
        QVERIFY(!win.isAudioScrubbingEnabled());
        win.setAudioScrubbingEnabled(true);
        QVERIFY(win.isAudioScrubbingEnabled());
        QVERIFY(win.timeline()->isAudioScrubbingEnabled());
        QVERIFY(win.programMonitor()->isAudioScrubbingEnabled());

        // 7. LuaJIT Style/FX script execution (built-in Anime Style Pack template)
        const auto templates = aegicut::automation::builtinLuaScriptTemplates();
        QVERIFY(!templates.empty());
        AssDocument luaDoc = win.model()->document();
        const auto luaRes = aegicut::automation::runLuaScript(luaDoc, {0}, 0, templates.front().sourceCode);
        QVERIFY2(luaRes.ok, luaRes.errorMessage.c_str());
        QVERIFY(luaRes.changed);
        QVERIFY(luaDoc.findStyle("Dialogue_Anime") != nullptr);
        QCOMPARE(QString::fromStdString(luaDoc.eventAt(0).style), QStringLiteral("Dialogue_Anime"));

        // 8. Issues Overhaul & G2 Side-by-Side checks:
        //    - Subtitling workspace shows Subtitle Grid & Timeline side-by-side (not tabified together)
        //    - Karaoke button removed from Timeline header
        //    - Dynamic minPixelsPerSecond() scales below 8.0 for long sequences
        //    - Track-targeted Follow & Premiere-style Ctrl+K track targeting
        //    - Collision mode toggle & ProgramMonitor media filename badge
        win.setWorkspacePreset(WorkspacePreset::Subtitling, false);
        auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
        auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
        QVERIFY(gridDock != nullptr);
        QVERIFY(timelineDock != nullptr);
        QVERIFY(!gridDock->isHidden());
        QVERIFY(!timelineDock->isHidden());
        QVERIFY(!win.tabifiedDockWidgets(timelineDock).contains(gridDock));
        QVERIFY(!win.tabifiedDockWidgets(gridDock).contains(timelineDock));
        QVERIFY(win.timeline()->findChild<QPushButton*>(QStringLiteral("karaokeToggleBtn")) == nullptr);

        // Long sequence -> zoomToFit can scale below 8.0 px/s
        win.selectRow(0);
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:10:00.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.timeline()->zoomToFit();
        QVERIFY(win.timeline()->canvas()->minPixelsPerSecond() < 8.0);
        QVERIFY(win.timeline()->canvas()->pixelsPerSecond() < 8.0);

        // Track-targeted Follow pinning
        win.timeline()->setFollowTargetLayer(1);
        QCOMPARE(win.timeline()->followTargetLayer(), 1);
        QCOMPARE(win.timeline()->followPlayheadButton()->text(), QStringLiteral("Follow L1"));
        win.timeline()->setFollowTargetLayer(-1);
        QCOMPARE(win.timeline()->followTargetLayer(), -1);
        QCOMPARE(win.timeline()->followPlayheadButton()->text(), QStringLiteral("Follow"));

        // Collision mode toggle syncs to TimelineCanvasWidget
        win.setClipCollisionMode(ClipCollisionMode::OverwriteTrim);
        QCOMPARE(win.clipCollisionMode(), ClipCollisionMode::OverwriteTrim);
        QCOMPARE(win.timeline()->clipCollisionMode(), ClipCollisionMode::OverwriteTrim);
        win.setClipCollisionMode(ClipCollisionMode::MoveToOtherTrack);
        QCOMPARE(win.timeline()->clipCollisionMode(), ClipCollisionMode::MoveToOtherTrack);

        // ProgramMonitor media filename badge exists
        QVERIFY(win.programMonitor()->mediaNameBadge() != nullptr);

        // 9. Dual-Mode Lua Workspace (Code Mode + Visual Pipeline Builder + Non-Destructive Live Preview)
        win.setWorkspacePreset(WorkspacePreset::Lua, false);
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::Lua);
        QVERIFY(win.luaLibraryPanel() != nullptr);
        QVERIFY(win.luaStudioPanel() != nullptr);
        QVERIFY(win.luaLibraryPanel()->paramsWidget()->paramCount() >= 1u);
        QVERIFY(!win.luaRegistry().allEnabledMacros().empty());

        // Non-destructive Live Preview must NOT mutate model or undo stack
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\kf50}Ta{\\kf50}ka{\\kf100}ri"));
        const int undoBeforePreview = win.undoStack()->index();
        const int rowsBeforePreview = win.model()->rowCount();

        const auto visualRecipes = aegicut::automation::builtinVisualRecipes();
        QVERIFY(!visualRecipes.empty());
        win.luaStudioPanel()->openVisualRecipe(visualRecipes.front());
        QCOMPARE(win.luaStudioPanel()->activeModeTab(), 1);
        win.runLuaStudioScript(true, false);
        QVERIFY(win.hasActiveLuaPreview());
        QCOMPARE(win.model()->rowCount(), rowsBeforePreview);
        QCOMPARE(win.undoStack()->index(), undoBeforePreview);

        // Apply commits atomically to QUndoStack and clears preview
        win.runLuaStudioScript(false, false);
        QVERIFY(!win.hasActiveLuaPreview());
        QVERIFY(win.model()->rowCount() > rowsBeforePreview);
        QCOMPARE(win.undoStack()->index(), undoBeforePreview + 1);

        // Undo restores exact pre-script row count
        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), rowsBeforePreview);

        // 10. Wave B Audio & Sync Workspace (Dialogue Sync, Word Sync, Syllable/Karaoke, Quick FX Lua Live Preview + Revert)
        win.setWorkspacePreset(WorkspacePreset::AudioSync, false);
        QCOMPARE(win.activeWorkspace(), WorkspacePreset::AudioSync);
        QCOMPARE(workspacePresetFromKey(QStringLiteral("karaoke")), WorkspacePreset::AudioSync);
        QVERIFY(win.audioSyncWorkbench() != nullptr);
        QVERIFY(win.audioSyncWorkbench()->zoomedAudio() != nullptr);

        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:01.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:03.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Hello Takari world"));

        // Consolidated Word / Syllable Timed Unit Sync (shared unit strip, no Quick FX Lua tab)
        win.audioSyncWorkbench()->setActiveMode(AudioSyncMode::WordSync);
        win.startWordSyncSplit(false);
        QCOMPARE(win.audioSyncWorkbench()->wordStrip(), win.audioSyncWorkbench()->syllableStrip());
        QCOMPARE(win.audioSyncWorkbench()->unitStrip()->chipCount(), size_t{3});
        win.applySmartOnsetPreSplit(false);
        QVERIFY(win.model()->eventAt(0)->text.find("\\kf") != std::string::npos);

        // Switching to Syllable mode shares the unified strip & controls
        win.audioSyncWorkbench()->setActiveMode(AudioSyncMode::SyllableKaraoke);
        QCOMPARE(win.audioSyncWorkbench()->activeMode(), AudioSyncMode::SyllableKaraoke);

        // 10b. Pro UX Overhaul regression: Timeline marker navigation + VideoExportDialog GPU NVENC & Range Render
        win.timeline()->clearMarkers();
        win.timeline()->canvas()->setPlayheadMs(0);
        win.timeline()->addMarkerAt(1500, QStringLiteral("Intro"));
        win.timeline()->addMarkerAt(4500, QStringLiteral("Chorus"));
        win.timeline()->jumpToNextMarker();
        QCOMPARE(win.timeline()->canvas()->playheadMs(), int64_t{1500});
        win.timeline()->jumpToNextMarker();
        QCOMPARE(win.timeline()->canvas()->playheadMs(), int64_t{4500});
        win.timeline()->jumpToPrevMarker();
        QCOMPARE(win.timeline()->canvas()->playheadMs(), int64_t{1500});

        VideoExportDialog exportDlg(win.model()->document(), QStringLiteral("/tmp/demo.mp4"), 60000, &win);
        const int nvencIdx = exportDlg.videoCodecCombo()->findData(QStringLiteral("h264_nvenc"));
        QVERIFY(nvencIdx >= 0);
        exportDlg.videoCodecCombo()->setCurrentIndex(nvencIdx);
        exportDlg.setRenderRange(true, QStringLiteral("0:00:05.00"), QStringLiteral("0:00:15.00"));
        const QStringList nvArgs = exportDlg.buildFfmpegArguments(QStringLiteral("/tmp/sub=1.ass"));
        QVERIFY(nvArgs.contains(QStringLiteral("h264_nvenc")));
        QVERIFY(nvArgs.contains(QStringLiteral("-cq")));
        QVERIFY(nvArgs.contains(QStringLiteral("-ss")));
        QVERIFY(nvArgs.contains(QStringLiteral("5.000")));
        QVERIFY(nvArgs.contains(QStringLiteral("-to")));
        QVERIFY(nvArgs.contains(QStringLiteral("15.000")));

        // 11. Regression guard: window minimumSizeHint height must stay compact across ALL 5 workspaces
        //     (prevents QMainWindow vertical overflow past screen bottom on 1080p@125% DPI / top-taskbar setups)
        win.luaStudioPanel()->visualBuilder()->liveLuaPreview()->setVisible(true);
        for (const WorkspacePreset ws : {
                 WorkspacePreset::Subtitling,
                 WorkspacePreset::AudioSync,
                 WorkspacePreset::Typesetting,
                 WorkspacePreset::Lua,
                 WorkspacePreset::Review}) {
            win.setWorkspacePreset(ws, false);
            QVERIFY2(
                win.minimumSizeHint().height() <= 680,
                qPrintable(QStringLiteral("Workspace %1 minimumSizeHint().height() too tall: %2")
                               .arg(workspacePresetName(ws))
                               .arg(win.minimumSizeHint().height()))
            );
        }
    }

    void testPhaseP0ShellPreviewCorrectness() {
        MainWindow win;
        win.show();

        // 1. Slow-mo playback speed preserved across Space (PlayPause) and K (ShuttleStop)
        win.setUserPlaybackSpeed(0.5);
        QCOMPARE(win.userPlaybackSpeed(), 0.5);
        QCOMPARE(win.programMonitor()->playbackSpeed(), 0.5);

        QKeyEvent spacePress(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &spacePress);
        QCOMPARE(win.programMonitor()->playbackSpeed(), 0.5);

        QKeyEvent kPress(QEvent::KeyPress, Qt::Key_K, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &kPress);
        QCOMPARE(win.programMonitor()->playbackSpeed(), 0.5);

        // 2. Fit vs 100% zoom math must be distinct when video (1920x1080) exceeds viewport size
        auto* pm = win.programMonitor();
        pm->setResolution(1920, 1080);
        pm->viewportFrame()->resize(640, 360);
        pm->setZoomFit();
        QVERIFY(pm->isFitToViewport());
        QCOMPARE(pm->currentZoomFactor(), 1.0);

        pm->setZoomPercent(100.0);
        QVERIFY(!pm->isFitToViewport());
        QVERIFY(pm->currentZoomFactor() > 1.2); // 1920 / (640 * dpr) > 1.0 at standard DPI

        // 3. Hand tool shortcut (H) activates preview hand pan and intercepts overlay mouse drag
        QKeyEvent hPress(QEvent::KeyPress, Qt::Key_H, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &hPress);
        QVERIFY(pm->isHandPanActive());

        pm->setVisualToolMode(VisualToolMode::PositionMove);
        QVERIFY(pm->visualOverlay()->isHandPanOverride());

        QKeyEvent vPress(QEvent::KeyPress, Qt::Key_V, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &vPress);
        QVERIFY(!pm->isHandPanActive());
        QVERIFY(!pm->visualOverlay()->isHandPanOverride());

        // 4. Floating dock must still route KeymapRegistry shortcuts through MainWindow::eventFilter
        auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
        QVERIFY(timelineDock != nullptr);
        timelineDock->setFloating(true);
        QKeyEvent razorPress(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &razorPress);
        QCOMPARE(win.timeline()->tool(), TimelineTool::Razor);
        timelineDock->setFloating(false);

        // 5. QC profile sync between QcAuditorPanel and ExportHubPanel
        win.qcPanel()->setQcProfile(QcProfile::Netflix);
        QCOMPARE(win.exportPanel()->qcProfile(), QcProfile::Netflix);

        // 6. VideoExportDialog P0: fast input-seeking (-ss before -i + -copyts) & valid QSV preset mapping
        QCOMPARE(
            VideoExportDialog::mapPresetForCodec(QStringLiteral("h264_qsv"), QStringLiteral("ultrafast")),
            QStringLiteral("veryfast")
        );
        VideoExportDialog rangeDlg(win.model()->document(), QStringLiteral("/tmp/demo.mp4"), 60000, &win);
        rangeDlg.setRenderRange(true, QStringLiteral("0:00:05.00"), QStringLiteral("0:00:15.00"));
        const QStringList rangeArgs = rangeDlg.buildFfmpegArguments(QStringLiteral("/tmp/sub.ass"));
        const qsizetype ssIdx = rangeArgs.indexOf(QStringLiteral("-ss"));
        const qsizetype iIdx = rangeArgs.indexOf(QStringLiteral("-i"));
        QVERIFY(ssIdx >= 0 && iIdx > ssIdx);
        QVERIFY(rangeArgs.contains(QStringLiteral("-copyts")));

        // 7. SubtitleGridPanel pinned source row stays visible under filter while editing
        win.gridPanel()->setPinnedSourceRow(0);
        QCOMPARE(win.gridPanel()->pinnedSourceRow(), 0);
        win.gridPanel()->setPinnedSourceRow(-1);
    }

    void testPhaseP1ToolsDockRegistryAndErgonomics() {
        MainWindow win;
        win.show();

        // 1. DockEntry registry covers all 12 docks including standalone ToolsDock & HistoryDock (hidden by default)
        QCOMPARE(win.allDocks().size(), size_t{12});
        QVERIFY(win.toolsPanel() != nullptr);
        auto* toolsDock = win.findChild<QDockWidget*>(QStringLiteral("ToolsDock"));
        QVERIFY(toolsDock != nullptr);
        for (const WorkspacePreset ws : {
                 WorkspacePreset::Subtitling,
                 WorkspacePreset::Typesetting,
                 WorkspacePreset::AudioSync,
                 WorkspacePreset::Lua,
                 WorkspacePreset::Review}) {
            win.setWorkspacePreset(ws, false);
            QVERIFY2(
                toolsDock->isHidden(),
                qPrintable(QStringLiteral("ToolsDock should be hidden by default in workspace %1")
                               .arg(workspacePresetName(ws)))
            );
            QVERIFY2(
                win.minimumSizeHint().height() <= 680,
                qPrintable(QStringLiteral("Workspace %1 minimumSizeHint().height() too tall: %2")
                               .arg(workspacePresetName(ws))
                               .arg(win.minimumSizeHint().height()))
            );
            if (ws == WorkspacePreset::Typesetting) {
                QVERIFY(win.programMonitor()->isVisualToolRailExpanded());
            } else {
                QVERIFY(!win.programMonitor()->isVisualToolRailExpanded());
            }
        }
        // Toggleable via dock registry / show()
        win.setWorkspacePreset(WorkspacePreset::Subtitling, false);
        toolsDock->toggleViewAction()->trigger();
        QVERIFY(!toolsDock->isHidden());
        toolsDock->toggleViewAction()->trigger();
        QVERIFY(toolsDock->isHidden());

        // 2. Surface-local Timeline NLE tool strip & Program Monitor visual tool rail exist and sync
        QVERIFY(win.timeline()->toolStripWidget() != nullptr);
        QVERIFY(win.programMonitor()->visualToolRail() != nullptr);
        QVERIFY(win.programMonitor()->visualToolsToggleButton() != nullptr);

        // Unified AppTool single-writer flow across ToolsPanel, TimelinePanel, and ProgramMonitorPanel
        win.setActiveTool(AppTool::Razor);
        QCOMPARE(win.activeTool(), AppTool::Razor);
        QCOMPARE(win.toolsPanel()->activeTool(), AppTool::Razor);
        QCOMPARE(win.timeline()->activeAppTool(), AppTool::Razor);
        QCOMPARE(win.timeline()->tool(), TimelineTool::Razor);
        QVERIFY(win.timeline()->toolButton(AppTool::Razor)->isChecked());
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::Off);
        QVERIFY(!win.programMonitor()->isHandPanActive());

        // Clicking Timeline strip button updates MainWindow::activeTool()
        win.timeline()->toolButton(AppTool::Slide)->click();
        QCOMPARE(win.activeTool(), AppTool::Slide);
        QCOMPARE(win.timeline()->tool(), TimelineTool::Slide);
        QCOMPARE(win.toolsPanel()->activeTool(), AppTool::Slide);

        // Activating a visual tool auto-expands the Monitor visual tool rail
        QVERIFY(!win.programMonitor()->isVisualToolRailExpanded());
        win.setActiveTool(AppTool::VisualPosition);
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::PositionMove);
        QCOMPARE(win.timeline()->tool(), TimelineTool::Select);
        QVERIFY(win.programMonitor()->isVisualToolRailExpanded());
        QVERIFY(win.programMonitor()->visualToolButton(AppTool::VisualPosition)->isChecked());

        // Clicking Monitor rail button updates MainWindow::activeTool()
        win.programMonitor()->visualToolButton(AppTool::VisualScale)->click();
        QCOMPARE(win.activeTool(), AppTool::VisualScale);
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::Scale);
        QCOMPARE(win.toolsPanel()->activeTool(), AppTool::VisualScale);

        win.setActiveTool(AppTool::Hand);
        QVERIFY(win.programMonitor()->isHandPanActive());
        QCOMPARE(win.timeline()->tool(), TimelineTool::Hand);
        QVERIFY(win.timeline()->toolButton(AppTool::Hand)->isChecked());
        QVERIFY(win.programMonitor()->visualToolButton(AppTool::Hand)->isChecked());

        // Monitor Tools toggle button collapses/expands the visual rail
        win.programMonitor()->visualToolsToggleButton()->click();
        QVERIFY(!win.programMonitor()->isVisualToolRailExpanded());
        win.programMonitor()->visualToolsToggleButton()->click();
        QVERIFY(win.programMonitor()->isVisualToolRailExpanded());

        // Timeline secondary trim tools auto-collapse below 920px
        {
            QResizeEvent narrowEv(QSize(860, 260), win.timeline()->size());
            QCoreApplication::sendEvent(win.timeline(), &narrowEv);
            QVERIFY(win.timeline()->areSecondaryTrimToolsCollapsed());
            QVERIFY(!win.timeline()->trimMenuButton()->isHidden());
            QVERIFY(win.timeline()->toolButton(AppTool::RippleEdit)->isHidden());

            QResizeEvent wideEv(QSize(1024, 260), QSize(860, 260));
            QCoreApplication::sendEvent(win.timeline(), &wideEv);
            QVERIFY(!win.timeline()->areSecondaryTrimToolsCollapsed());
            QVERIFY(win.timeline()->trimMenuButton()->isHidden());
            QVERIFY(!win.timeline()->toolButton(AppTool::RippleEdit)->isHidden());
        }

        // Visual tool shortcuts (P, Y, R, Shift+C, E)
        QKeyEvent keyP(QEvent::KeyPress, Qt::Key_P, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &keyP);
        QCOMPARE(win.activeTool(), AppTool::VisualPosition);

        QKeyEvent keyY(QEvent::KeyPress, Qt::Key_Y, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &keyY);
        QCOMPARE(win.activeTool(), AppTool::VisualScale);
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::Scale);

        QKeyEvent keyR(QEvent::KeyPress, Qt::Key_R, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &keyR);
        QCOMPARE(win.activeTool(), AppTool::VisualRotateOrigin);
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::RotateOrigin);

        QKeyEvent keyShiftC(QEvent::KeyPress, Qt::Key_C, Qt::ShiftModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &keyShiftC);
        QCOMPARE(win.activeTool(), AppTool::VisualRectClip);
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::RectClip);

        QKeyEvent keyE(QEvent::KeyPress, Qt::Key_E, Qt::NoModifier);
        QCoreApplication::sendEvent(win.timeline()->canvas(), &keyE);
        QCOMPARE(win.activeTool(), AppTool::VisualEyedropper);
        QCOMPARE(win.programMonitor()->visualOverlay()->toolMode(), VisualToolMode::Eyedropper);

        // 3. KeyframeStopwatchButton 3-state visual transitions
        win.selectRow(0);
        win.setPlayheadMs(0);
        auto* opKf = win.effectControls()->opacityKeyframeButton();
        QVERIFY(opKf != nullptr);
        QCOMPARE(opKf->stopwatchState(), KeyframeButtonState::Inactive);
        opKf->click();
        QCOMPARE(opKf->stopwatchState(), KeyframeButtonState::AtKeyframe);
        win.setPlayheadMs(500);
        QCOMPARE(opKf->stopwatchState(), KeyframeButtonState::Animated);

        // 4. LuaStudioPanel traceback line extraction
        QCOMPARE(
            LuaStudioPanel::extractTracebackLine(QStringLiteral("[12:34:56] [string \"demo.lua\"]:42: attempt to index nil")),
            42
        );

        // 5. VideoExportDialog softsub MKV extension & container/audio validation
        QCOMPARE(
            VideoExportDialog::ensureMkvExtension(QStringLiteral("/tmp/out.mp4")),
            QStringLiteral("/tmp/out.mkv")
        );
        QVERIFY(!VideoExportDialog::checkContainerAudioCompatibility(
                     VideoExportDialog::ExportMode::HardsubBurnIn,
                     QStringLiteral("/tmp/src.mkv"),
                     QStringLiteral("/tmp/out.mp4"),
                     QStringLiteral("copy"))
                     .isEmpty());
    }

    void testWo05CommandPaletteShortcutGuardTagChipsAndHistoryPanel() {
        MainWindow win;
        win.resize(1360, 820);
        win.show();
        QCoreApplication::processEvents();

        // 1. Command Palette fuzzy/initialism filtering & execution
        QVERIFY(CommandPaletteDialog::fuzzyScore(QStringLiteral("sm"), QStringLiteral("Style Manager...")) > 0);
        QVERIFY(CommandPaletteDialog::fuzzyScore(QStringLiteral("rzr"), QStringLiteral("Tool: Razor")) > 0);
        QCOMPARE(CommandPaletteDialog::fuzzyScore(QStringLiteral("zzzz"), QStringLiteral("Style Manager...")), -1);

        auto items = win.buildCommandPaletteItems();
        QVERIFY(!items.empty());
        CommandPaletteDialog palette(items, &win);
        QVERIFY(palette.matchCount() > 20);
        palette.setFilterText(QStringLiteral("Tool: Razor"));
        QVERIFY(palette.matchCount() >= 1);
        QVERIFY(palette.executeSelected());
        QCOMPARE(win.activeTool(), AppTool::Razor);
        win.setActiveTool(AppTool::Select);

        // 2. Text-focus shortcut guard: Ctrl+D/I/K/J overridden when RawAssEditorPanel has focus
        win.selectRow(0);
        win.rawAssEditor()->focusTextEditor(false);
        for (const int key : {Qt::Key_D, Qt::Key_I, Qt::Key_K, Qt::Key_J}) {
            QKeyEvent overrideEv(QEvent::ShortcutOverride, key, Qt::ControlModifier);
            QCoreApplication::sendEvent(win.rawAssEditor()->activeTextEdit(), &overrideEv);
            QVERIFY2(overrideEv.isAccepted(), "Conflicting menu shortcut was not guarded during text focus");
        }
        // Global safe shortcuts (Undo, Save, Command Palette) remain unblocked
        {
            QKeyEvent cmdPalEv(QEvent::ShortcutOverride, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
            QCoreApplication::sendEvent(win.rawAssEditor()->activeTextEdit(), &cmdPalEv);
            QVERIFY(!cmdPalEv.isAccepted());

            QKeyEvent f1Ev(QEvent::ShortcutOverride, Qt::Key_F1, Qt::NoModifier);
            QCoreApplication::sendEvent(win.rawAssEditor()->activeTextEdit(), &f1Ev);
            QVERIFY(!f1Ev.isAccepted());

            QKeyEvent saveEv(QEvent::ShortcutOverride, Qt::Key_S, Qt::ControlModifier);
            QCoreApplication::sendEvent(win.rawAssEditor()->activeTextEdit(), &saveEv);
            QVERIFY(!saveEv.isAccepted());
        }

        // 3. AegisubClassic ToggleSnap binding (Alt+S / Shift+N) + status bar Keymap Profile chip
        KeymapRegistry km;
        km.setProfile(KeymapProfile::AegisubClassic);
        QVERIFY(km.shortcutHint(ShortcutAction::ToggleSnap).contains(QStringLiteral("Alt+S")));
        QVERIFY(km.shortcutHint(ShortcutAction::ToggleSnap).contains(QStringLiteral("Shift+N")));
        QKeyEvent altS(QEvent::KeyPress, Qt::Key_S, Qt::AltModifier);
        QKeyEvent shiftN(QEvent::KeyPress, Qt::Key_N, Qt::ShiftModifier);
        QCOMPARE(km.resolve(&altS, false, false, false), std::optional<ShortcutAction>(ShortcutAction::ToggleSnap));
        QCOMPARE(km.resolve(&shiftN, false, false, false), std::optional<ShortcutAction>(ShortcutAction::ToggleSnap));

        QVERIFY(win.keymapProfileChip() != nullptr);
        const KeymapProfile beforeProfile = win.keymapProfile();
        win.keymapProfileChip()->click();
        QVERIFY(win.keymapProfile() != beforeProfile);
        win.keymapProfileChip()->click();
        QCOMPARE(win.keymapProfile(), beforeProfile);

        // 4. Interactive ASSA override tag chips rendering, removal (with Undo), and quick-insert
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("{\\an8\\pos(640,360)\\fad(200,200)}Hello Chips"));
        const QStringList chips = win.rawAssEditor()->tagChipLabels();
        QCOMPARE(chips.size(), 3);
        QVERIFY(chips.contains(QStringLiteral("\\an8 ×")));
        QVERIFY(chips.contains(QStringLiteral("\\pos(640,360) ×")));
        QVERIFY(chips.contains(QStringLiteral("\\fad(200,200) ×")));

        QVERIFY(win.rawAssEditor()->removeLeadingTag(QStringLiteral("an"), 0));
        QVERIFY(!QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\an8")));
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\pos(640,360)")));
        QCOMPARE(win.rawAssEditor()->tagChipLabels().size(), 2);

        win.undoStack()->undo();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\an8")));
        QCOMPARE(win.rawAssEditor()->tagChipLabels().size(), 3);

        win.rawAssEditor()->insertQuickTag(QStringLiteral("blur"), QStringLiteral("1"));
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\blur1")));
        QCOMPARE(win.rawAssEditor()->tagChipLabels().size(), 4);

        // 5. History dock (QUndoView) registered, hidden by default, toggleable, and height <= 680 across all 5 workspaces
        QVERIFY(win.historyDock() != nullptr);
        QVERIFY(win.historyView() != nullptr);
        for (const WorkspacePreset ws : {
                 WorkspacePreset::Subtitling,
                 WorkspacePreset::Typesetting,
                 WorkspacePreset::AudioSync,
                 WorkspacePreset::Lua,
                 WorkspacePreset::Review}) {
            win.setWorkspacePreset(ws, false);
            QVERIFY(win.historyDock()->isHidden());
            QVERIFY2(
                win.minimumSizeHint().height() <= 680,
                qPrintable(QStringLiteral("Workspace %1 minimumSizeHint().height() too tall: %2")
                               .arg(workspacePresetName(ws))
                               .arg(win.minimumSizeHint().height()))
            );
        }
        win.setWorkspacePreset(WorkspacePreset::Subtitling, false);
        win.historyDock()->toggleViewAction()->trigger();
        QVERIFY(!win.historyDock()->isHidden());
        win.historyDock()->toggleViewAction()->trigger();
        QVERIFY(win.historyDock()->isHidden());
    }

    void testWorkOrder08Features() {
        MainWindow win;
        win.resize(1366, 800);
        win.show();
        QCoreApplication::processEvents();

        // 1. VectorClip 8 sub-tools enum, \clip(m ...) / \iclip(m ...) serialization & undo, and Rotate3D mode
        auto* overlay = win.programMonitor()->visualOverlay();
        QVERIFY(overlay != nullptr);
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Vector test line"));

        overlay->setToolMode(VisualToolMode::VectorClip);
        QCOMPARE(overlay->toolMode(), VisualToolMode::VectorClip);

        const std::array<VectorClipSubTool, 8> allSubTools{{
            VectorClipSubTool::Drag,
            VectorClipSubTool::Line,
            VectorClipSubTool::Bicubic,
            VectorClipSubTool::Convert,
            VectorClipSubTool::Split,
            VectorClipSubTool::Remove,
            VectorClipSubTool::Freehand,
            VectorClipSubTool::Smooth,
        }};
        QSignalSpy subToolSpy(overlay, &VideoOverlayWidget::vectorClipSubToolChanged);
        for (const VectorClipSubTool st : allSubTools) {
            overlay->setVectorClipSubTool(st);
            QCOMPARE(overlay->vectorClipSubTool(), st);
        }
        QVERIFY(subToolSpy.count() >= 7);

        overlay->setVectorClipInverse(false);
        overlay->setVectorClipNodes({
            {'m', 10.0, 20.0},
            {'l', 110.0, 20.0},
            {'l', 110.0, 80.0},
        });
        QCOMPARE(overlay->serializeVectorClip(), QStringLiteral("\\clip(m 10 20 l 110 20 110 80)"));
        overlay->applyVectorClipToActiveLine(QStringLiteral("Apply Vector Clip"));
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\clip(m 10 20 l 110 20 110 80)")));

        overlay->setVectorClipInverse(true);
        overlay->applyVectorClipToActiveLine(QStringLiteral("Apply Inverse Vector Clip"));
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\iclip(m 10 20 l 110 20 110 80)")));

        win.undoStack()->undo();
        QVERIFY(QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("\\clip(m 10 20")));
        win.undoStack()->undo();
        QVERIFY(!QString::fromStdString(win.model()->eventAt(0)->text).contains(QStringLiteral("clip(")));

        overlay->setToolMode(VisualToolMode::Rotate3D);
        QCOMPARE(overlay->toolMode(), VisualToolMode::Rotate3D);
        overlay->setToolMode(VisualToolMode::Off);

        // 2. StyleManagerDialog dual-pane Global Style Storage <-> Script copy & .ass import
        {
            const QString catalogName = QStringLiteral("WO08TestCatalog");
            AssDocument doc = win.model()->document();
            StyleManagerDialog dlg(doc);
            QVERIFY(dlg.storageSelector() != nullptr);
            QVERIFY(dlg.storageStyleList() != nullptr);
            QVERIFY(dlg.scriptStyleList() != nullptr);
            QVERIFY(dlg.copyToScriptButton() != nullptr);
            QVERIFY(dlg.copyToStorageButton() != nullptr);
            QVERIFY(dlg.importAssButton() != nullptr);

            dlg.addStorageCatalog(catalogName);
            QCOMPARE(dlg.storageSelector()->currentText(), catalogName);
            QVERIFY(dlg.copyScriptStyleToStorage(0));
            QCOMPARE(dlg.storageStyleList()->count(), 1);

            const int scriptBefore = dlg.scriptStyleList()->count();
            QVERIFY(dlg.copyStorageStyleToScript(0));
            QVERIFY(dlg.scriptStyleList()->count() >= scriptBefore);

            QTemporaryDir tempDir;
            QVERIFY(tempDir.isValid());
            const QString assPath = tempDir.filePath(QStringLiteral("styles_import.ass"));
            QFile f(assPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
            f.write("[V4+ Styles]\n"
                    "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
                    "Style: ImportedWO08,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n");
            f.close();
            QVERIFY(dlg.importStylesFromAssFile(assPath));
            bool foundImported = false;
            for (const auto& s : dlg.resultDocument().styles()) {
                if (s.name == "ImportedWO08") {
                    foundImported = true;
                    break;
                }
            }
            QVERIFY(foundImported);

            // Clean up test catalog from QSettings
            dlg.deleteStorageCatalog(catalogName);
        }

        // 3. QcReviewPanel 1-click Fix using core::fixSingleIssue + WPM summary badge
        {
            AssDocument qcDoc = AssDocument::createDefault();
            if (!qcDoc.events().empty()) {
                qcDoc.removeEvent(0);
            }
            AssEvent e1;
            e1.start = AssTime(1000);
            e1.end = AssTime(4000);
            e1.layer = 0;
            e1.style = "Default";
            e1.text = "  Leading and trailing spaces  ";
            qcDoc.insertEvent(qcDoc.events().size(), e1);

            AssEvent e2;
            e2.start = AssTime(3500);
            e2.end = AssTime(6000);
            e2.layer = 0;
            e2.style = "Default";
            e2.text = "Overlapping dialogue line";
            qcDoc.insertEvent(qcDoc.events().size(), e2);

            win.model()->setDocument(std::move(qcDoc));
            auto* qcPanel = win.qcPanel();
            qcPanel->setUndoStack(win.undoStack());
            qcPanel->refreshAudit();

            QVERIFY(qcPanel->summaryLabel() != nullptr);
            QVERIFY(qcPanel->summaryLabel()->text().contains(QStringLiteral("WPM")));
            QVERIFY(qcPanel->fixSelectedButton() != nullptr);

            const auto& issues = qcPanel->lastReport().issues;
            int fixIdx = -1;
            for (size_t i = 0; i < issues.size(); ++i) {
                if (issues[i].category == QcCategory::OuterWhitespace) {
                    fixIdx = static_cast<int>(i);
                    break;
                }
            }
            QVERIFY(fixIdx >= 0);
            QVERIFY(QcAuditorPanel::isAutoFixableCategory(QcCategory::OuterWhitespace));
            QVERIFY(qcPanel->fixIssueAt(static_cast<size_t>(fixIdx)));
            QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("Leading and trailing spaces"));

            // Undo restores whitespace cleanly
            win.undoStack()->undo();
            QCOMPARE(QString::fromStdString(win.model()->eventAt(0)->text), QStringLiteral("  Leading and trailing spaces  "));
        }

        // 4. SubtitleTableModel & SubtitleGridPanel: Layer/Actor filters, overlap tinting, playhead tinting, WPM & Translator Mode
        {
            AssDocument d = AssDocument::createDefault();
            if (!d.events().empty()) {
                d.removeEvent(0);
            }
            AssEvent a;
            a.layer = 0;
            a.actor = "Alice";
            a.start = AssTime(0);
            a.end = AssTime(2000);
            a.style = "Default";
            a.text = "One two three four five six seven eight";
            d.insertEvent(d.events().size(), a);

            AssEvent b;
            b.layer = 1;
            b.actor = "Bob";
            b.start = AssTime(1000);
            b.end = AssTime(4000);
            b.style = "Default";
            b.text = "Second actor line";
            d.insertEvent(d.events().size(), b);

            AssEvent c;
            c.layer = 0;
            c.actor = "Alice";
            c.start = AssTime(1500);
            c.end = AssTime(3000);
            c.style = "Default";
            c.text = "Overlaps Alice line";
            d.insertEvent(d.events().size(), c);

            win.model()->setDocument(std::move(d));
            win.model()->setPlayheadMs(500);
            QVERIFY(win.model()->isRowOverlapping(0));
            QVERIFY(!win.model()->isRowOverlapping(1));
            QVERIFY(win.model()->isRowOverlapping(2));
            QVERIFY(win.model()->rowWpm(0) > 180.0);
            QVERIFY(win.model()->data(win.model()->index(0, SubtitleTableModel::ColCps), Qt::ToolTipRole).toString().contains(QStringLiteral("WPM")));

            auto refDoc = std::make_shared<AssDocument>(AssDocument::createDefault());
            if (!refDoc->events().empty()) {
                refDoc->removeEvent(0);
            }
            AssEvent r0;
            r0.start = AssTime(0);
            r0.end = AssTime(2000);
            r0.text = "Original EN 1";
            refDoc->insertEvent(refDoc->events().size(), r0);
            win.model()->setReferenceDocument(refDoc);

            QCOMPARE(win.model()->columnCount(), static_cast<int>(SubtitleTableModel::ColOriginal));
            win.gridPanel()->setTranslatorMode(true);
            QVERIFY(win.gridPanel()->isTranslatorMode());
            QCOMPARE(win.model()->columnCount(), static_cast<int>(SubtitleTableModel::ColCount));
            QCOMPARE(win.model()->data(win.model()->index(0, SubtitleTableModel::ColOriginal)).toString(), QStringLiteral("Original EN 1"));

            win.gridPanel()->refreshLayerAndActorOptions();
            QVERIFY(win.gridPanel()->layerFilterCombo() != nullptr);
            QVERIFY(win.gridPanel()->actorFilterCombo() != nullptr);
            win.gridPanel()->proxyModel()->setLayerFilter(1);
            QCOMPARE(win.gridPanel()->proxyModel()->rowCount(), 1);
            win.gridPanel()->proxyModel()->setLayerFilter(-1);
            win.gridPanel()->proxyModel()->setActorFilter(QStringLiteral("Alice"));
            QCOMPARE(win.gridPanel()->proxyModel()->rowCount(), 2);
            win.gridPanel()->clearFilters();
            QCOMPARE(win.gridPanel()->proxyModel()->rowCount(), 3);
        }

        // 5. TimelinePanel 3-state Quantization Mode toggle
        {
            auto* tl = win.timeline();
            QVERIFY(tl->quantizationModeButton() != nullptr);
            QCOMPARE(tl->quantizationMode(), QuantizationMode::Centisecond10ms);
            QSignalSpy qSpy(tl, &TimelinePanel::quantizationModeChanged);
            tl->quantizationModeButton()->click();
            QCOMPARE(tl->quantizationMode(), QuantizationMode::VideoFrame);
            QCOMPARE(tl->quantizationModeButton()->text(), QStringLiteral("Frame"));
            tl->quantizationModeButton()->click();
            QCOMPARE(tl->quantizationMode(), QuantizationMode::Keyframe);
            QCOMPARE(tl->quantizationModeButton()->text(), QStringLiteral("Keyframe"));
            tl->quantizationModeButton()->click();
            QCOMPARE(tl->quantizationMode(), QuantizationMode::Centisecond10ms);
            QCOMPARE(tl->quantizationModeButton()->text(), QStringLiteral("10ms CS"));
            QCOMPARE(qSpy.count(), 3);
        }

        // 6. Verify minimumSizeHint().height() <= 680 across all 5 workspaces
        for (const WorkspacePreset ws : {
                 WorkspacePreset::Subtitling,
                 WorkspacePreset::Typesetting,
                 WorkspacePreset::AudioSync,
                 WorkspacePreset::Lua,
                 WorkspacePreset::Review}) {
            win.setWorkspacePreset(ws, false);
            QVERIFY2(
                win.minimumSizeHint().height() <= 680,
                qPrintable(QStringLiteral("WO-08 Workspace %1 minimumSizeHint().height() too tall: %2")
                               .arg(workspacePresetName(ws))
                               .arg(win.minimumSizeHint().height()))
            );
        }
    }

    void testG1SelectionConsistency() {
        MainWindow win;
        win.show();

        // Build an unsorted 4-line script across two layers so Timeline/Grid selection & sort are non-trivial.
        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) {
            doc.removeEvent(0);
        }
        auto makeLine = [](int layer, int64_t startMs, int64_t endMs, const char* text) {
            AssEvent ev;
            ev.layer = layer;
            ev.start = AssTime(startMs);
            ev.end = AssTime(endMs);
            ev.style = "Default";
            ev.text = text;
            return ev;
        };
        doc.insertEvent(0, makeLine(0, 4000, 6000, "Line A (4s)"));
        doc.insertEvent(1, makeLine(1, 1000, 3000, "Line B (1s)"));
        doc.insertEvent(2, makeLine(0, 7000, 9000, "Line C (7s)"));
        doc.insertEvent(3, makeLine(1, 2500, 4500, "Line D (2.5s)"));
        win.model()->setDocument(std::move(doc));

        auto assertViewsAgree = [&win](const std::set<int>& expectedSet, int expectedActive, const char* step) {
            const std::vector<int> expectedVec(expectedSet.begin(), expectedSet.end());
            QVERIFY2(win.selectionModel() != nullptr, step);
            QVERIFY2(win.selectionModel()->selectedRows() == expectedSet, step);
            QVERIFY2(win.selectionModel()->activeRow() == expectedActive, step);
            QVERIFY2(win.gridPanel()->selectedSourceRows() == expectedVec, step);
            QVERIFY2(win.gridPanel()->currentSourceRow() == expectedActive, step);
            QVERIFY2(win.timeline()->canvas()->selectedRows() == expectedSet, step);
            QVERIFY2(win.timeline()->canvas()->primarySelectedRow() == expectedActive, step);
            QVERIFY2(win.programMonitor()->visualOverlay()->selectedRows() == expectedVec, step);
            QVERIFY2(win.programMonitor()->visualOverlay()->activeRow() == expectedActive, step);
            QVERIFY2(win.effectControls()->multiClipBanner()->isHidden() == (expectedSet.size() <= 1), step);
            if (expectedActive >= 0 && win.model()->eventAt(expectedActive)) {
                QCOMPARE(
                    win.rawAssEditor()->textEdit()->toPlainText(),
                    QString::fromStdString(win.model()->eventAt(expectedActive)->text)
                );
            }
        };

        // 1. Selecting in Timeline updates Grid, active row, Effect Controls, Video Overlay, and Editor
        win.timeline()->canvas()->selectAllClipsOnLayer(1); // rows {1, 3}, active 1
        assertViewsAgree({1, 3}, 1, "Timeline selectAllClipsOnLayer(1)");

        // 2. Selecting in Grid updates Timeline, Effect Controls, Video Overlay, and Editor
        {
            auto* tv = win.gridPanel()->tableView();
            auto* selModel = tv->selectionModel();
            auto* proxy = win.gridPanel()->proxyModel();
            const int lastCol = proxy->columnCount() - 1;
            QItemSelection sel;
            sel.select(proxy->index(0, 0), proxy->index(0, lastCol));
            sel.select(proxy->index(2, 0), proxy->index(2, lastCol));
            selModel->select(sel, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            selModel->setCurrentIndex(proxy->index(2, 0), QItemSelectionModel::NoUpdate);
        }
        assertViewsAgree({0, 2}, 2, "Grid multi-select {0, 2} active=2");

        // 3. Insert, Delete, Sort, Undo, Redo keep every view synchronized
        win.selectRow(0);
        assertViewsAgree({0}, 0, "Single select row 0");

        win.insertLineAfterSelected(); // inserts at row 1
        assertViewsAgree({1}, 1, "After insertLineAfterSelected");

        win.deleteSelectedLine(); // deletes row 1 -> selects row 1 (Line B)
        assertViewsAgree({1}, 1, "After deleteSelectedLine");

        win.sortScriptByStartTime(); // Line B (1s) moves to row 0
        assertViewsAgree({0}, 0, "After sortScriptByStartTime");

        // Undo sort -> back to unsorted, all views must agree with whatever active/selected rows exist
        win.undoStack()->undo();
        {
            const auto sel = win.selectedRows();
            const std::set<int> selSet(sel.begin(), sel.end());
            const int active = win.gridPanel()->currentSourceRow();
            assertViewsAgree(selSet, active, "After undo sort");
        }

        // Undo delete -> back to 5 rows
        win.undoStack()->undo();
        {
            const auto sel = win.selectedRows();
            const std::set<int> selSet(sel.begin(), sel.end());
            const int active = win.gridPanel()->currentSourceRow();
            assertViewsAgree(selSet, active, "After undo delete");
        }

        // Redo delete & redo sort -> all views must agree
        win.undoStack()->redo();
        {
            const auto sel = win.selectedRows();
            const std::set<int> selSet(sel.begin(), sel.end());
            const int active = win.gridPanel()->currentSourceRow();
            assertViewsAgree(selSet, active, "After redo delete");
        }
        win.undoStack()->redo();
        {
            const auto sel = win.selectedRows();
            const std::set<int> selSet(sel.begin(), sel.end());
            const int active = win.gridPanel()->currentSourceRow();
            assertViewsAgree(selSet, active, "After redo sort");
        }
    }

    void testG1SameResultGridVsTimeline() {
        auto makeFixture = []() {
            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) {
                doc.removeEvent(0);
            }
            auto add = [&](int64_t s, int64_t e, const char* txt) {
                AssEvent ev;
                ev.layer = 0;
                ev.start = AssTime(s);
                ev.end = AssTime(e);
                ev.style = "Default";
                ev.text = txt;
                doc.insertEvent(doc.eventCount(), ev);
            };
            add(1000, 4000, "First line");
            add(4000, 8000, "Second line");
            add(8000, 12000, "Third line");
            return doc;
        };

        auto runSequence = [&](bool focusGrid, std::string& outAss) {
            MainWindow win;
            win.show();
            win.model()->setDocument(makeFixture());
            win.selectRow(0);
            if (focusGrid) {
                win.subtitleGrid()->setFocus(Qt::OtherFocusReason);
            } else {
                win.timeline()->canvas()->setFocus(Qt::OtherFocusReason);
            }
            QCoreApplication::processEvents();

            QVERIFY(!win.dispatchCommand("nonexistent/command"));

            const std::vector<std::pair<std::string_view, int64_t>> script = {
                {"grid/line/next", -1},               // row 1
                {"edit/line/split/playhead", 6000},   // splits row 1 [4s..8s] into [4s..6s] & [6s..8s]
                {"time/trim/end", 7200},              // trims [6s..8s] to [6s..7.2s]
                {"time/nudge/right_1", -1},           // nudge +1 frame
                {"time/snap/start_video", 6100},      // snap start to 6.1s
                {"edit/line/comment/toggle", -1},     // comment
                {"edit/line/comment/toggle", -1},     // back to dialogue
                {"edit/line/insert/after", -1},       // insert new line after
                {"edit/line/duplicate", -1},          // duplicate it
                {"edit/line/delete", -1},             // delete duplicate
                {"edit/undo", -1},                    // restore duplicate
                {"edit/redo", -1},                    // delete again
                {"grid/sort/start", -1},              // deterministic order
            };
            for (const auto& [cmdId, playhead] : script) {
                if (playhead >= 0) {
                    win.setPlayheadMs(playhead);
                }
                QVERIFY2(win.dispatchCommand(cmdId), std::string(cmdId).c_str());
            }
            outAss = win.model()->document().serialize();
        };

        std::string gridAss;
        std::string timelineAss;
        runSequence(true, gridAss);
        runSequence(false, timelineAss);
        QVERIFY(!gridAss.empty());
        QCOMPARE(gridAss, timelineAss);
    }

    void testG1InputFocusGuard() {
        MainWindow win;
        win.show();
        win.selectRow(0);
        win.rawAssEditor()->startEdit()->setText(QStringLiteral("0:00:01.00"));
        win.rawAssEditor()->endEdit()->setText(QStringLiteral("0:00:05.00"));
        emit win.rawAssEditor()->endEdit()->editingFinished();
        win.rawAssEditor()->textEdit()->setPlainText(QString());
        win.setPlayheadMs(2500);

        const bool initialPaused = win.programMonitor()->isPaused();
        const bool initialSnap = win.timeline()->canvas()->isSnappingEnabled();
        const size_t initialMarkers = win.timeline()->markers().size();
        const int64_t initialStart = win.model()->eventAt(0)->start.milliseconds();
        const int64_t initialEnd = win.model()->eventAt(0)->end.milliseconds();

        // 1. Text editor focused: typing q w s g r m i o k j l inserts characters and triggers no shortcuts
        win.rawAssEditor()->focusTextEditor(false);
        QWidget* editor = win.rawAssEditor()->activeTextEdit();
        QVERIFY(editor != nullptr);
        const QString typed = QStringLiteral("q w s g r m i o k j l");
        QTest::keyClicks(editor, typed);

        QCOMPARE(win.rawAssEditor()->activeTextEdit()->toPlainText(), typed);
        QCOMPARE(win.programMonitor()->isPaused(), initialPaused);
        QCOMPARE(win.timeline()->canvas()->isSnappingEnabled(), initialSnap);
        QCOMPARE(win.timeline()->markers().size(), initialMarkers);
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), initialStart);
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), initialEnd);
        QCOMPARE(win.playheadMs(), int64_t{2500});

        // 2. Open QDialog must receive its own key events without MainWindow::eventFilter hijacking them
        {
            QDialog dlg(&win);
            auto* edit = new QLineEdit(&dlg);
            dlg.show();
            edit->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            const AppTool toolBefore = win.activeTool();
            const size_t markersBefore = win.timeline()->markers().size();
            QTest::keyClicks(edit, QStringLiteral("cmqw"));
            QCOMPARE(edit->text(), QStringLiteral("cmqw"));
            QCOMPARE(win.activeTool(), toolBefore);
            QCOMPARE(win.timeline()->markers().size(), markersBefore);
        }

        // 3. Option A: Text input inside a floating dock must not be hijacked by single-key shortcuts
        {
            auto* editorDock = win.findChild<QDockWidget*>(QStringLiteral("RawAssEditorDock"));
            QVERIFY(editorDock != nullptr);
            editorDock->setFloating(true);
            win.rawAssEditor()->focusTextEditor(false);
            win.rawAssEditor()->activeTextEdit()->clear();
            const AppTool toolBefore = win.activeTool();
            QTest::keyClicks(win.rawAssEditor()->activeTextEdit(), QStringLiteral("cqm"));
            QCOMPARE(win.rawAssEditor()->activeTextEdit()->toPlainText(), QStringLiteral("cqm"));
            QCOMPARE(win.activeTool(), toolBefore);
            editorDock->setFloating(false);
        }
    }

    void testG2GridLineNextCreateSemantics() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) {
            doc.removeEvent(0);
        }
        auto addLine = [&](int64_t s, int64_t e, const char* style, const char* txt) {
            AssEvent ev;
            ev.layer = 1;
            ev.start = AssTime(s);
            ev.end = AssTime(e);
            ev.style = style;
            ev.text = txt;
            doc.insertEvent(doc.eventCount(), ev);
        };
        addLine(1000, 3500, "Signs", "First");
        addLine(3500, 6200, "DialogueAlt", "Second");
        win.model()->setDocument(doc);
        win.undoStack()->clear();
        win.selectRow(0);
        QCOMPARE(win.defaultLineDurationMs(), int64_t{3000});

        // 1. On a middle line: advances without inserting
        QVERIFY(win.dispatchCommand("grid/line/next/create"));
        QCOMPARE(win.model()->rowCount(), 2);
        QCOMPARE(win.selectionModel()->activeRow(), 1);
        QCOMPARE(win.gridPanel()->currentSourceRow(), 1);
        QCOMPARE(win.timeline()->canvas()->primarySelectedRow(), 1);

        // 2. On the last line: inserts new line with Start=prev.End, End=prev.End+3000, same Style
        QVERIFY(win.dispatchCommand("grid/line/next/create"));
        QCOMPARE(win.model()->rowCount(), 3);
        QCOMPARE(win.selectionModel()->activeRow(), 2);
        QCOMPARE(win.gridPanel()->currentSourceRow(), 2);
        QCOMPARE(win.timeline()->canvas()->primarySelectedRow(), 2);
        QCOMPARE(win.model()->eventAt(2)->start.milliseconds(), int64_t{6200});
        QCOMPARE(win.model()->eventAt(2)->end.milliseconds(), int64_t{9200});
        QCOMPARE(win.model()->eventAt(2)->style, std::string("DialogueAlt"));
        QCOMPARE(win.model()->eventAt(2)->layer, 1);

        // 3. Custom default duration is respected
        win.setDefaultLineDurationMs(2500);
        QCOMPARE(win.defaultLineDurationMs(), int64_t{2500});
        QVERIFY(win.dispatchCommand("grid/line/next/create"));
        QCOMPARE(win.model()->rowCount(), 4);
        QCOMPARE(win.model()->eventAt(3)->start.milliseconds(), int64_t{9200});
        QCOMPARE(win.model()->eventAt(3)->end.milliseconds(), int64_t{11700});
        QCOMPARE(win.model()->eventAt(3)->style, std::string("DialogueAlt"));

        // 4. Undo granularity: typing text on line 3 then creating line 4 via Enter are separate undo steps
        win.rawAssEditor()->focusTextEditor(false);
        QTest::keyClicks(win.rawAssEditor()->activeTextEdit(), QStringLiteral("Typed line"));
        QCOMPARE(win.model()->eventAt(3)->text, std::string("Typed line"));

        QTest::keyClick(win.rawAssEditor()->activeTextEdit(), Qt::Key_Return);
        QCOMPARE(win.model()->rowCount(), 5);
        QCOMPARE(win.selectionModel()->activeRow(), 4);
        QWidget* focusedAfterEnter = QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget();
        QVERIFY(win.rawAssEditor()->isMainTextEditor(focusedAfterEnter));

        win.undoStack()->undo();
        QCOMPARE(win.model()->rowCount(), 4);
        QCOMPARE(win.model()->eventAt(3)->text, std::string("Typed line"));

        win.undoStack()->redo();
        QCOMPARE(win.model()->rowCount(), 5);

        // 5. Ctrl+Enter alias also creates on last line and keeps text focus
        win.selectRow(4);
        win.rawAssEditor()->focusTextEditor(false);
        QTest::keyClick(win.rawAssEditor()->activeTextEdit(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(win.model()->rowCount(), 6);
        QCOMPARE(win.selectionModel()->activeRow(), 5);
        QWidget* focusedAfterCtrlEnter = QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget();
        QVERIFY(win.rawAssEditor()->isMainTextEditor(focusedAfterCtrlEnter));
    }

    void testG2TranscribeLoopBudgetGridVsTimeline() {
        auto runTranscribe50 = [](bool gridOnly, std::string& outAss, int& overheadActions) {
            MainWindow win;
            win.show();

            // Start from a truly empty document (0 events)
            AssDocument emptyDoc = AssDocument::createDefault();
            while (emptyDoc.eventCount() > 0) {
                emptyDoc.removeEvent(0);
            }
            win.model()->setDocument(emptyDoc);
            win.undoStack()->clear();
            win.setPlayheadMs(1000);

            auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
            auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
            QVERIFY(gridDock != nullptr);
            QVERIFY(timelineDock != nullptr);

            if (gridOnly) {
                timelineDock->hide();
                gridDock->show();
                win.subtitleGrid()->setFocus(Qt::OtherFocusReason);
            } else {
                gridDock->hide();
                timelineDock->show();
                win.timeline()->canvas()->setFocus(Qt::OtherFocusReason);
            }
            QCoreApplication::processEvents();

            overheadActions = 0;

            // Create first line at playhead without touching the mouse (Ctrl+I -> edit/line/insert/playhead)
            QWidget* surface = gridOnly ? static_cast<QWidget*>(win.subtitleGrid())
                                        : static_cast<QWidget*>(win.timeline()->canvas());
            QTest::keyClick(surface, Qt::Key_I, Qt::ControlModifier);
            ++overheadActions;
            QCoreApplication::processEvents();

            QCOMPARE(win.model()->rowCount(), 1);
            QCOMPARE(win.selectionModel()->activeRow(), 0);
            QVERIFY(win.rawAssEditor()->isMainTextEditor(QApplication::focusWidget()));

            constexpr int kLineCount = 50;
            for (int i = 0; i < kLineCount; ++i) {
                QPlainTextEdit* editor = win.rawAssEditor()->activeTextEdit();
                QVERIFY(editor != nullptr);
                QVERIFY(win.rawAssEditor()->isMainTextEditor(QApplication::focusWidget()));
                QTest::keyClicks(editor, QStringLiteral("Line %1").arg(i + 1));
                if (i + 1 < kLineCount) {
                    QTest::keyClick(editor, Qt::Key_Return);
                    ++overheadActions;
                }
            }

            QCOMPARE(win.model()->rowCount(), kLineCount);
            QCOMPARE(win.selectionModel()->activeRow(), kLineCount - 1);
            QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1000});
            QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{4000});
            QCOMPARE(win.model()->eventAt(0)->text, std::string("Line 1"));
            QCOMPARE(win.model()->eventAt(kLineCount - 1)->start.milliseconds(), int64_t{1000 + (kLineCount - 1) * 3000});
            QCOMPARE(win.model()->eventAt(kLineCount - 1)->end.milliseconds(), int64_t{1000 + kLineCount * 3000});
            QCOMPARE(win.model()->eventAt(kLineCount - 1)->text, std::string("Line 50"));

            if (!gridOnly) {
                // Timeline must have scrolled right to keep line 50 (148s) visible
                QVERIFY(win.timeline()->canvas()->viewStartSeconds() > 0.0);
            }

            outAss = win.model()->document().serialize();
        };

        std::string gridAss;
        std::string timelineAss;
        int gridOverhead = 0;
        int timelineOverhead = 0;

        runTranscribe50(true, gridAss, gridOverhead);
        runTranscribe50(false, timelineAss, timelineOverhead);

        QVERIFY2(gridOverhead <= 50, qPrintable(QStringLiteral("Grid overhead %1 > 50").arg(gridOverhead)));
        QVERIFY2(timelineOverhead <= 50, qPrintable(QStringLiteral("Timeline overhead %1 > 50").arg(timelineOverhead)));
        QVERIFY(!gridAss.empty());
        QCOMPARE(gridAss, timelineAss);
    }

    void testG2ShiftEnterInsertsLineBreak() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();
        win.selectRow(0);
        const int initialRows = win.model()->rowCount();

        // 1. Clean Text mode: Shift+Enter inserts \N and does not advance
        win.rawAssEditor()->setEditorMode(SubtitleEditorMode::CleanText);
        win.rawAssEditor()->focusTextEditor(true);
        win.rawAssEditor()->cleanTextEdit()->clear();
        QTest::keyClicks(win.rawAssEditor()->cleanTextEdit(), QStringLiteral("First"));
        QTest::keyClick(win.rawAssEditor()->cleanTextEdit(), Qt::Key_Return, Qt::ShiftModifier);
        QTest::keyClicks(win.rawAssEditor()->cleanTextEdit(), QStringLiteral("Second"));

        QCOMPARE(win.model()->rowCount(), initialRows);
        QCOMPARE(win.selectionModel()->activeRow(), 0);
        QCOMPARE(win.model()->eventAt(0)->text, std::string("First\\NSecond"));
        QWidget* cleanFocus = QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget();
        QVERIFY(win.rawAssEditor()->isMainTextEditor(cleanFocus));

        // 2. Raw ASS mode: Shift+Enter inserts \N and does not advance
        win.rawAssEditor()->setEditorMode(SubtitleEditorMode::RawAss);
        win.rawAssEditor()->focusTextEditor(true);
        win.rawAssEditor()->textEdit()->clear();
        QTest::keyClicks(win.rawAssEditor()->textEdit(), QStringLiteral("{\\i1}Alpha"));
        QTest::keyClick(win.rawAssEditor()->textEdit(), Qt::Key_Return, Qt::ShiftModifier);
        QTest::keyClicks(win.rawAssEditor()->textEdit(), QStringLiteral("Beta"));

        QCOMPARE(win.model()->rowCount(), initialRows);
        QCOMPARE(win.selectionModel()->activeRow(), 0);
        QCOMPARE(win.model()->eventAt(0)->text, std::string("{\\i1}Alpha\\NBeta"));
        QWidget* rawFocus = QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget();
        QVERIFY(win.rawAssEditor()->isMainTextEditor(rawFocus));
    }

    void testG2SubtitlingSideBySideDefaultLayout() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        QCOMPARE(win.activeWorkspace(), WorkspacePreset::Subtitling);
        auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
        auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
        QVERIFY(gridDock != nullptr);
        QVERIFY(timelineDock != nullptr);

        QVERIFY(gridDock->isVisible());
        QVERIFY(timelineDock->isVisible());
        QVERIFY(!win.tabifiedDockWidgets(gridDock).contains(timelineDock));
        QVERIFY(!win.tabifiedDockWidgets(timelineDock).contains(gridDock));

        // Users can still manually tab them together if desired
        win.tabifyDockWidget(gridDock, timelineDock);
        QCoreApplication::processEvents();
        QVERIFY(win.tabifiedDockWidgets(gridDock).contains(timelineDock));
    }

    void testG3AudioCommitSemantics() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) {
            doc.removeEvent(0);
        }
        auto addLine = [&](int64_t s, int64_t e, const char* style, const char* txt) {
            AssEvent ev;
            ev.layer = 1;
            ev.start = AssTime(s);
            ev.end = AssTime(e);
            ev.style = style;
            ev.text = txt;
            doc.insertEvent(doc.eventCount(), ev);
        };
        addLine(1000, 3500, "Signs", "Timed first");
        addLine(4000, 6200, "Dialogue", "Already timed second");
        addLine(0, 0, "Dialogue", "Untimed third");
        win.model()->setDocument(doc);
        win.undoStack()->clear();
        win.selectRow(0);
        QCOMPARE(win.isAutoPlayNextOnCommit(), false);

        // 1. Next line already has timing (End > 0): advances and leaves its timing untouched
        const int slicesBefore = win.programMonitor()->audioSlicePlayCount();
        QVERIFY(win.dispatchCommand("audio/commit"));
        QCOMPARE(win.selectionModel()->activeRow(), 1);
        QCOMPARE(win.model()->rowCount(), 3);
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), int64_t{4000});
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{6200});
        QCOMPARE(win.programMonitor()->audioSlicePlayCount(), slicesBefore);

        // 2. Next line exists but is untimed (End == 0): sets start = prev.end, end = prev.end + defaultDurationMs
        QVERIFY(win.dispatchCommand("audio/commit"));
        QCOMPARE(win.selectionModel()->activeRow(), 2);
        QCOMPARE(win.model()->rowCount(), 3);
        QCOMPARE(win.model()->eventAt(2)->start.milliseconds(), int64_t{6200});
        QCOMPARE(win.model()->eventAt(2)->end.milliseconds(), int64_t{9200});
        QCOMPARE(win.model()->eventAt(2)->text, std::string("Untimed third"));

        // Undo reverts untimed initialization cleanly
        win.undoStack()->undo();
        QCOMPARE(win.model()->eventAt(2)->start.milliseconds(), int64_t{0});
        QCOMPARE(win.model()->eventAt(2)->end.milliseconds(), int64_t{0});
        win.undoStack()->redo();
        QCOMPARE(win.model()->eventAt(2)->start.milliseconds(), int64_t{6200});
        QCOMPARE(win.model()->eventAt(2)->end.milliseconds(), int64_t{9200});

        // 3. On the last line: creates a new line (G2 semantics)
        win.selectRow(2);
        QVERIFY(win.dispatchCommand("audio/commit"));
        QCOMPARE(win.model()->rowCount(), 4);
        QCOMPARE(win.selectionModel()->activeRow(), 3);
        QCOMPARE(win.model()->eventAt(3)->start.milliseconds(), int64_t{9200});
        QCOMPARE(win.model()->eventAt(3)->end.milliseconds(), int64_t{12200});
        QCOMPARE(win.model()->eventAt(3)->style, std::string("Dialogue"));
        QCOMPARE(win.model()->eventAt(3)->layer, 1);

        // 4. Optional auto-play next line on commit
        win.setAutoPlayNextOnCommit(true);
        QVERIFY(win.isAutoPlayNextOnCommit());
        win.selectRow(0);
        const int beforeAuto = win.programMonitor()->audioSlicePlayCount();
        QVERIFY(win.dispatchCommand("audio/commit"));
        QCOMPARE(win.selectionModel()->activeRow(), 1);
        QCOMPARE(win.programMonitor()->audioSlicePlayCount(), beforeAuto + 1);
        QCOMPARE(win.programMonitor()->lastAudioSliceStartMs(), int64_t{4000});
        QCOMPARE(win.programMonitor()->lastAudioSliceEndMs(), int64_t{6200});
    }

    void testG3SnapAndContinuousTimingCommands() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) {
            doc.removeEvent(0);
        }
        auto addLine = [&](int64_t s, int64_t e, const char* txt) {
            AssEvent ev;
            ev.layer = 0;
            ev.start = AssTime(s);
            ev.end = AssTime(e);
            ev.style = "Default";
            ev.text = txt;
            doc.insertEvent(doc.eventCount(), ev);
        };
        addLine(0, 0, "Untimed line");
        addLine(1000, 2800, "Line 2");
        addLine(3600, 5200, "Line 3");
        win.model()->setDocument(doc);
        win.undoStack()->clear();

        // 1. Snap start & end to video frame works on untimed (0..0) lines
        win.selectRow(0);
        win.setPlayheadMs(1250);
        QVERIFY(win.dispatchCommand("time/snap/start_video"));
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1250});
        QVERIFY(win.model()->eventAt(0)->end.milliseconds() >= 1250);

        win.setPlayheadMs(2400);
        QVERIFY(win.dispatchCommand("time/snap/end_video"));
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1250});
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{2400});

        // 2. Snap to scene using FrameTimeIndex keyframes
        std::vector<int64_t> frames;
        for (int64_t t = 0; t <= 10000; t += 40) {
            frames.push_back(t);
        }
        std::vector<int64_t> kfs{0, 2000, 5000, 8000};
        win.programMonitor()->setFrameTimeIndex(FrameTimeIndex(frames, kfs));

        win.selectRow(1);
        win.setPlayheadMs(3200); // between 2000 and 5000
        QVERIFY(win.dispatchCommand("time/snap/scene"));
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), int64_t{2000});
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{5000});

        win.setPlayheadMs(5000); // exact keyframe 5000 -> [5000, 8000]
        QVERIFY(win.dispatchCommand("time/snap/scene"));
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), int64_t{5000});
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{8000});

        // 3. Snap start/end to nearest keyframe
        win.selectRow(2);
        // Line 3 is [3600, 5200]; nearest kf to 5200 within +-450ms is 5000
        QVERIFY(win.dispatchCommand("time/snap/end_keyframe"));
        QCOMPARE(win.model()->eventAt(2)->end.milliseconds(), int64_t{5000});

        // 4. Continuous timing (adjoin start / end)
        win.selectRow(1);
        // Row 0 is [1250, 2400], Row 1 is [5000, 8000], Row 2 is [3600, 5000]
        QVERIFY(win.dispatchCommand("time/continuous/start"));
        QCOMPARE(win.model()->eventAt(1)->start.milliseconds(), int64_t{2400});

        win.selectRow(0);
        QVERIFY(win.dispatchCommand("time/continuous/end"));
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{2400});

        // 5. time/next & time/prev commands
        QVERIFY(win.dispatchCommand("time/next"));
        QCOMPARE(win.selectionModel()->activeRow(), 1);
        QVERIFY(win.dispatchCommand("time/prev"));
        QCOMPARE(win.selectionModel()->activeRow(), 0);

        // 6. PremiereDefault keymap collision check (including Alt+F4 safety)
        KeymapRegistry km;
        km.setProfile(KeymapProfile::PremiereDefault);
        QKeyEvent keyG(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier);
        QKeyEvent keyCtrlG(QEvent::KeyPress, Qt::Key_G, Qt::ControlModifier);
        QKeyEvent keyCtrl5(QEvent::KeyPress, Qt::Key_5, Qt::ControlModifier);
        QKeyEvent keyF3(QEvent::KeyPress, Qt::Key_F3, Qt::NoModifier);
        QKeyEvent keyF4(QEvent::KeyPress, Qt::Key_F4, Qt::NoModifier);
        QKeyEvent keyF5(QEvent::KeyPress, Qt::Key_F5, Qt::NoModifier);
        QKeyEvent keyF6(QEvent::KeyPress, Qt::Key_F6, Qt::NoModifier);
        QKeyEvent keyF7(QEvent::KeyPress, Qt::Key_F7, Qt::NoModifier);
        QKeyEvent keyF8(QEvent::KeyPress, Qt::Key_F8, Qt::NoModifier);
        QKeyEvent keyAltF4(QEvent::KeyPress, Qt::Key_F4, Qt::AltModifier);
        QKeyEvent keyQ(QEvent::KeyPress, Qt::Key_Q, Qt::NoModifier);
        QKeyEvent keyW(QEvent::KeyPress, Qt::Key_W, Qt::NoModifier);

        QCOMPARE(km.resolve(&keyG, false, false, false), std::optional<ShortcutAction>(ShortcutAction::AegisubCommitAndNext));
        QCOMPARE(km.resolve(&keyG, true, false, false), std::nullopt);
        QCOMPARE(km.resolve(&keyCtrlG, true, false, false), std::optional<ShortcutAction>(ShortcutAction::AegisubCommitAndNext));
        QCOMPARE(km.resolve(&keyCtrl5, true, false, false), std::optional<ShortcutAction>(ShortcutAction::SnapToScene));
        QCOMPARE(km.resolve(&keyF3, true, false, false), std::optional<ShortcutAction>(ShortcutAction::AegisubPlayBeforeStart));
        QCOMPARE(km.resolve(&keyF4, true, false, false), std::optional<ShortcutAction>(ShortcutAction::PlaySelectionBegin));
        QCOMPARE(km.resolve(&keyF5, true, false, false), std::optional<ShortcutAction>(ShortcutAction::PlayActiveLine));
        QCOMPARE(km.resolve(&keyF6, true, false, false), std::optional<ShortcutAction>(ShortcutAction::PlaySelectionEnd));
        QCOMPARE(km.resolve(&keyF7, true, false, false), std::optional<ShortcutAction>(ShortcutAction::AegisubPlayAfterEnd));
        QCOMPARE(km.resolve(&keyF8, true, false, false), std::optional<ShortcutAction>(ShortcutAction::AegisubPlaySelection));
        QCOMPARE(km.resolve(&keyAltF4, false, false, false), std::nullopt);
        QCOMPARE(km.resolve(&keyAltF4, true, false, false), std::nullopt);
        QCOMPARE(km.resolve(&keyQ, false, false, false), std::optional<ShortcutAction>(ShortcutAction::TrimStart));
        QCOMPARE(km.resolve(&keyW, false, false, false), std::optional<ShortcutAction>(ShortcutAction::TrimEnd));
    }

    void testG3TimingLoopBudgetGridAndTimeline() {
        constexpr int kLines = 30;

        // 1. Grid path — 30 non-continuous lines (budget <= 90 overhead actions)
        {
            MainWindow win;
            win.show();
            auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
            auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
            QVERIFY(gridDock != nullptr);
            QVERIFY(timelineDock != nullptr);
            timelineDock->hide();
            gridDock->show();

            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) doc.removeEvent(0);
            for (int i = 0; i < kLines; ++i) {
                AssEvent ev;
                ev.layer = 0;
                ev.start = AssTime(0);
                ev.end = AssTime(0);
                ev.style = "Default";
                ev.text = "Dialogue " + std::to_string(i + 1);
                doc.insertEvent(doc.eventCount(), ev);
            }
            win.model()->setDocument(doc);
            win.selectRow(0);
            win.subtitleGrid()->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int overhead = 0;
            for (int i = 0; i < kLines; ++i) {
                const int64_t startMs = static_cast<int64_t>(i) * 3000 + 500;
                const int64_t endMs = startMs + 2000;
                win.setPlayheadMs(startMs);
                QTest::keyClick(win.subtitleGrid(), Qt::Key_3, Qt::ControlModifier);
                ++overhead;
                win.setPlayheadMs(endMs);
                QTest::keyClick(win.subtitleGrid(), Qt::Key_4, Qt::ControlModifier);
                ++overhead;
                if (i + 1 < kLines) {
                    QTest::keyClick(win.subtitleGrid(), Qt::Key_G);
                    ++overhead;
                }
            }

            QVERIFY2(overhead <= 90, qPrintable(QStringLiteral("Grid non-continuous overhead %1 > 90").arg(overhead)));
            QCOMPARE(win.model()->rowCount(), kLines);
            for (int i = 0; i < kLines; ++i) {
                const int64_t expectedStart = static_cast<int64_t>(i) * 3000 + 500;
                const int64_t expectedEnd = expectedStart + 2000;
                QCOMPARE(win.model()->eventAt(i)->start.milliseconds(), expectedStart);
                QCOMPARE(win.model()->eventAt(i)->end.milliseconds(), expectedEnd);
            }
        }

        // 2. Grid path — 30 continuous lines (budget <= 60 overhead actions)
        {
            MainWindow win;
            win.show();
            auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
            auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
            timelineDock->hide();
            gridDock->show();

            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) doc.removeEvent(0);
            for (int i = 0; i < kLines; ++i) {
                AssEvent ev;
                ev.layer = 0;
                ev.start = AssTime(0);
                ev.end = AssTime(0);
                ev.style = "Default";
                ev.text = "Continuous " + std::to_string(i + 1);
                doc.insertEvent(doc.eventCount(), ev);
            }
            win.model()->setDocument(doc);
            win.selectRow(0);
            win.subtitleGrid()->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int overhead = 0;
            win.setPlayheadMs(1000);
            QTest::keyClick(win.subtitleGrid(), Qt::Key_3, Qt::ControlModifier);
            ++overhead;
            for (int i = 0; i < kLines; ++i) {
                const int64_t endMs = 1000 + static_cast<int64_t>(i + 1) * 1800;
                win.setPlayheadMs(endMs);
                QTest::keyClick(win.subtitleGrid(), Qt::Key_4, Qt::ControlModifier);
                ++overhead;
                if (i + 1 < kLines) {
                    QTest::keyClick(win.subtitleGrid(), Qt::Key_G);
                    ++overhead;
                }
            }

            QVERIFY2(overhead <= 60, qPrintable(QStringLiteral("Grid continuous overhead %1 > 60").arg(overhead)));
            QCOMPARE(win.model()->rowCount(), kLines);
            for (int i = 0; i < kLines; ++i) {
                const int64_t expectedStart = 1000 + static_cast<int64_t>(i) * 1800;
                const int64_t expectedEnd = expectedStart + 1800;
                QCOMPARE(win.model()->eventAt(i)->start.milliseconds(), expectedStart);
                QCOMPARE(win.model()->eventAt(i)->end.milliseconds(), expectedEnd);
            }
        }

        // 3. Timeline Live-Cut path — 30 continuous lines (stretch + Ctrl+K + W, budget <= 60)
        {
            MainWindow win;
            win.show();
            auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
            auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
            gridDock->hide();
            timelineDock->show();

            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) doc.removeEvent(0);
            AssEvent stretched;
            stretched.layer = 0;
            stretched.start = AssTime(1000);
            stretched.end = AssTime(90000);
            stretched.style = "Default";
            stretched.text = "LiveCut";
            doc.insertEvent(0, stretched);
            win.model()->setDocument(doc);
            win.selectRow(0);
            win.timeline()->canvas()->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int overhead = 0;
            for (int i = 0; i < kLines; ++i) {
                const int64_t boundaryMs = 1000 + static_cast<int64_t>(i + 1) * 1800;
                win.setPlayheadMs(boundaryMs);
                if (i + 1 < kLines) {
                    QTest::keyClick(win.timeline()->canvas(), Qt::Key_K, Qt::ControlModifier);
                } else {
                    QTest::keyClick(win.timeline()->canvas(), Qt::Key_W);
                }
                ++overhead;
            }

            QVERIFY2(overhead <= 60, qPrintable(QStringLiteral("Timeline continuous overhead %1 > 60").arg(overhead)));
            QCOMPARE(win.model()->rowCount(), kLines);
            for (int i = 0; i < kLines; ++i) {
                const int64_t expectedStart = 1000 + static_cast<int64_t>(i) * 1800;
                const int64_t expectedEnd = expectedStart + 1800;
                QCOMPARE(win.model()->eventAt(i)->start.milliseconds(), expectedStart);
                QCOMPARE(win.model()->eventAt(i)->end.milliseconds(), expectedEnd);
            }
        }

        // 4. Timeline Live-Cut path — 30 non-continuous lines with gaps (Q + Ctrl+K + W, budget <= 90)
        {
            MainWindow win;
            win.show();
            auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
            auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
            gridDock->hide();
            timelineDock->show();

            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) doc.removeEvent(0);
            AssEvent stretched;
            stretched.layer = 0;
            stretched.start = AssTime(0);
            stretched.end = AssTime(120000);
            stretched.style = "Default";
            stretched.text = "LiveCutGap";
            doc.insertEvent(0, stretched);
            win.model()->setDocument(doc);
            win.selectRow(0);
            win.timeline()->canvas()->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int overhead = 0;
            for (int i = 0; i < kLines; ++i) {
                const int64_t startMs = static_cast<int64_t>(i) * 3000 + 500;
                const int64_t endMs = startMs + 2000;
                win.setPlayheadMs(startMs);
                QTest::keyClick(win.timeline()->canvas(), Qt::Key_Q);
                ++overhead;
                win.setPlayheadMs(endMs);
                if (i + 1 < kLines) {
                    QTest::keyClick(win.timeline()->canvas(), Qt::Key_K, Qt::ControlModifier);
                } else {
                    QTest::keyClick(win.timeline()->canvas(), Qt::Key_W);
                }
                ++overhead;
            }

            QVERIFY2(overhead <= 90, qPrintable(QStringLiteral("Timeline gapped overhead %1 > 90").arg(overhead)));
            QCOMPARE(win.model()->rowCount(), kLines);
            for (int i = 0; i < kLines; ++i) {
                const int64_t expectedStart = static_cast<int64_t>(i) * 3000 + 500;
                const int64_t expectedEnd = expectedStart + 2000;
                QCOMPARE(win.model()->eventAt(i)->start.milliseconds(), expectedStart);
                QCOMPARE(win.model()->eventAt(i)->end.milliseconds(), expectedEnd);
            }
        }
    }

    void testG3RelistenPreservesTextEditorFocus() {
        MainWindow win;
        win.show();
        QCoreApplication::processEvents();

        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) doc.removeEvent(0);
        AssEvent ev;
        ev.layer = 0;
        ev.start = AssTime(2000);
        ev.end = AssTime(5000);
        ev.style = "Default";
        ev.text = "Hello world";
        doc.insertEvent(0, ev);
        win.model()->setDocument(doc);
        win.selectRow(0);

        win.rawAssEditor()->setEditorMode(SubtitleEditorMode::CleanText);
        win.rawAssEditor()->focusTextEditor(false);
        QPlainTextEdit* editor = win.rawAssEditor()->activeTextEdit();
        QVERIFY(editor != nullptr);

        QTextCursor cur = editor->textCursor();
        cur.setPosition(5);
        editor->setTextCursor(cur);
        QCOMPARE(editor->textCursor().position(), 5);

        struct SliceExpectation {
            Qt::Key key;
            int64_t startMs;
            int64_t endMs;
        };
        const SliceExpectation cases[] = {
            {Qt::Key_F3, 1500, 2000}, // before
            {Qt::Key_F4, 2000, 2500}, // begin
            {Qt::Key_F5, 2000, 5000}, // line
            {Qt::Key_F6, 4500, 5000}, // end
            {Qt::Key_F7, 5000, 5500}, // after
        };

        int expectedCount = win.programMonitor()->audioSlicePlayCount();
        for (const auto& c : cases) {
            QTest::keyClick(editor, c.key);
            ++expectedCount;
            QCOMPARE(win.programMonitor()->audioSlicePlayCount(), expectedCount);
            QCOMPARE(win.programMonitor()->lastAudioSliceStartMs(), c.startMs);
            QCOMPARE(win.programMonitor()->lastAudioSliceEndMs(), c.endMs);
            QCOMPARE(editor->toPlainText(), QStringLiteral("Hello world"));
            QCOMPARE(editor->textCursor().position(), 5);
            QWidget* fw = QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget();
            QVERIFY(win.rawAssEditor()->isMainTextEditor(fw));
        }

        // Ctrl+G while typing commits timing & creates next line while preserving text editor focus
        QTest::keyClick(editor, Qt::Key_G, Qt::ControlModifier);
        QCOMPARE(win.model()->rowCount(), 2);
        QCOMPARE(win.selectionModel()->activeRow(), 1);
        QWidget* fwAfterCommit = QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget();
        QVERIFY(win.rawAssEditor()->isMainTextEditor(fwAfterCommit));
    }

    void testG4AssToTakariToAssByteIdenticalFixtures() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        auto readBytes = [](const QString& path) -> QByteArray {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return {};
            return f.readAll();
        };
        auto writeBytes = [](const QString& path, const QByteArray& bytes) -> bool {
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
            return f.write(bytes) == bytes.size();
        };

        // Fixture 1: BOM + CRLF + Unicode + [Fonts] + [Graphics] + [Aegisub Extradata]
        const std::string bomCrlfFixture =
            "\xEF\xBB\xBF"
            "[Script Info]\r\n"
            "; Script generated by Aegisub 3.2.2\r\n"
            "!: Custom bang comment\r\n"
            "Title: Takari G4 Lossless\r\n"
            "ScriptType: v4.00+\r\n"
            "PlayResX: 1920\r\n"
            "PlayResY: 1080\r\n"
            "\r\n"
            "[Aegisub Project Garbage]\r\n"
            "Audio File: video.mkv\r\n"
            "\r\n"
            "[V4+ Styles]\r\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\r\n"
            "Style: Default,Arial,54,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,-1,0,0,0,100,100,0,0,1,2.5,1.5,2,40,40,30,1\r\n"
            "\r\n"
            "[Events]\r\n"
            "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\r\n"
            "Comment: 0,0:00:00.00,0:00:01.00,Default,QC,0,0,0,fx,Check timing, please\r\n"
            "Dialogue: 1,0:00:01.20,0:00:04.20,Default,Hero,0,0,0,,{\\an2\\pos(960,980)}こんにちは、世界！\\NSecond line, with comma.\r\n"
            "\r\n"
            "[Fonts]\r\n"
            "fontname: test_0.ttf\r\n"
            "!!\"#$%&'()*+,-./0123456789:;<=>?@\r\n"
            "\r\n"
            "[Graphics]\r\n"
            "filename: logo.png\r\n"
            "ABCDEFGH\r\n"
            "\r\n"
            "[Aegisub Extradata]\r\n"
            "Data: 1,a-mo,e{\\pos(1,2)}\r\n";

        // Fixture 2: Classic SSA v4 (LF, no BOM)
        const std::string ssaFixture =
            "[Script Info]\n"
            "Title: Classic SSA\n"
            "ScriptType: v4.00\n"
            "\n"
            "[V4 Styles]\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, TertiaryColour, BackColour, Bold, Italic, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, AlphaLevel, Encoding\n"
            "Style: Default,Arial,20,16777215,65535,0,0,0,0,1,2,2,2,10,10,10,0,1\n"
            "\n"
            "[Events]\n"
            "Format: Marked, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
            "Dialogue: Marked=0,0:00:01.00,0:00:03.50,Default,Speaker,0,0,0,,Hello SSA\n";

        // Fixture 3: 12,000-line stress test
        std::string stressFixture =
            "[Script Info]\n"
            "ScriptType: v4.00+\n"
            "\n"
            "[Events]\n"
            "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
        stressFixture.reserve(size_t{12000} * 64);
        for (int i = 0; i < 12000; ++i) {
            const auto s = AssTime(static_cast<int64_t>(i) * 1000).toString();
            const auto e = AssTime(static_cast<int64_t>(i + 1) * 1000).toString();
            stressFixture += "Dialogue: 0," + s + "," + e + ",Default,,0,0,0,,Line number " + std::to_string(i) + "\n";
        }

        struct FixtureCase {
            const char* name;
            const char* ext;
            const std::string* bytes;
        };
        const FixtureCase uiCases[] = {
            {"bom_crlf_unicode", "ass", &bomCrlfFixture},
            {"classic_ssa", "ssa", &ssaFixture},
        };

        for (const auto& c : uiCases) {
            const QString inAss = tempDir.filePath(QStringLiteral("%1_in.%2").arg(QString::fromLatin1(c.name), QString::fromLatin1(c.ext)));
            const QString projPath = tempDir.filePath(QStringLiteral("%1.takari").arg(QString::fromLatin1(c.name)));
            const QString outAss = tempDir.filePath(QStringLiteral("%1_out.%2").arg(QString::fromLatin1(c.name), QString::fromLatin1(c.ext)));

            const QByteArray expectedBytes(c.bytes->data(), static_cast<qsizetype>(c.bytes->size()));
            QVERIFY(writeBytes(inAss, expectedBytes));

            MainWindow win1;
            QVERIFY(win1.openFile(inAss));
            QCOMPARE(win1.documentMode(), DocumentMode::DirectAss);
            QCOMPARE(win1.documentModeBadge()->text(), QStringLiteral("DIRECT ASS"));

            // Upgrade to .takari project
            QVERIFY(win1.saveFile(projPath));
            QCOMPARE(win1.documentMode(), DocumentMode::Project);
            QCOMPARE(win1.documentModeBadge()->text(), QStringLiteral("PROJECT"));

            // Reopen .takari in a fresh MainWindow and export .ass unchanged
            MainWindow win2;
            QVERIFY(win2.openFile(projPath));
            QCOMPARE(win2.documentMode(), DocumentMode::Project);
            QVERIFY(win2.exportAssFile(outAss));
            QCOMPARE(win2.documentMode(), DocumentMode::Project);
            QCOMPARE(win2.currentFilePath(), projPath);

            const QByteArray exportedBytes = readBytes(outAss);
            QCOMPARE(exportedBytes, expectedBytes);
        }

        // 12,000-line stress fixture: full .ass -> .takari JSON (QSaveFile) -> .ass byte-identical round-trip
        {
            const QString stressIn = tempDir.filePath(QStringLiteral("stress_12k_in.ass"));
            const QString stressProj = tempDir.filePath(QStringLiteral("stress_12k.takari"));
            const QString stressOut = tempDir.filePath(QStringLiteral("stress_12k_out.ass"));
            const QByteArray expectedBytes(stressFixture.data(), static_cast<qsizetype>(stressFixture.size()));
            QVERIFY(writeBytes(stressIn, expectedBytes));

            std::string assErr;
            const auto loadedAss = AssDocument::loadFromFile(stressIn.toStdString(), &assErr);
            QVERIFY2(loadedAss.has_value(), assErr.c_str());

            TakariProjectDocument projDoc;
            projDoc.project.script = embedAssDocument(*loadedAss);
            QString ioErr;
            QVERIFY2(saveTakariProjectToFile(stressProj, projDoc, &ioErr), qPrintable(ioErr));

            const auto reloadedProj = loadTakariProjectFromFile(stressProj);
            QVERIFY2(reloadedProj.ok(), qPrintable(reloadedProj.errorMessage));
            const AssDocument extracted = extractAssDocument(reloadedProj.document->project.script);
            QVERIFY2(extracted.saveToFile(stressOut.toStdString(), &assErr), assErr.c_str());

            QCOMPARE(readBytes(stressOut), expectedBytes);
        }
    }

    void testG4UnknownKeysSurviveLoadEditSave() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString projPath = tempDir.filePath(QStringLiteral("unknown_keys.takari"));

        MainWindow win1;
        QVERIFY(win1.saveFile(projPath));

        // Inject unknown keys at root, script, media, viewState, and referenceTracks
        QFile f(projPath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        f.close();

        root.insert(QStringLiteral("futurePlugin"), QJsonObject{
            {QStringLiteral("enabled"), true},
            {QStringLiteral("threshold"), 42}
        });
        QJsonObject mediaObj = root.value(QStringLiteral("media")).toObject();
        mediaObj.insert(QStringLiteral("customColorSpace"), QStringLiteral("bt2020"));
        root.insert(QStringLiteral("media"), mediaObj);

        QJsonObject viewObj = root.value(QStringLiteral("viewState")).toObject();
        viewObj.insert(QStringLiteral("waveformGain"), 1.75);
        root.insert(QStringLiteral("viewState"), viewObj);

        QJsonArray refs;
        refs.append(QJsonObject{
            {QStringLiteral("id"), QStringLiteral("ref_jp")},
            {QStringLiteral("label"), QStringLiteral("JP Source")},
            {QStringLiteral("language"), QStringLiteral("ja")},
            {QStringLiteral("relativePath"), QString()},
            {QStringLiteral("absolutePath"), QString()},
            {QStringLiteral("customRefMeta"), QStringLiteral("keep-me")}
        });
        root.insert(QStringLiteral("referenceTracks"), refs);

        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(f.write(QJsonDocument(root).toJson(QJsonDocument::Indented)), QJsonDocument(root).toJson(QJsonDocument::Indented).size());
        f.close();

        // Open, edit a subtitle line, and save back
        MainWindow win2;
        QVERIFY(win2.openFile(projPath));
        win2.selectRow(0);
        win2.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Edited after unknown keys"));
        QVERIFY(win2.saveFile(projPath));

        // Verify all unknown keys survived and edited text persisted
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject reloaded = QJsonDocument::fromJson(f.readAll()).object();
        f.close();

        QVERIFY(reloaded.contains(QStringLiteral("futurePlugin")));
        QCOMPARE(reloaded.value(QStringLiteral("futurePlugin")).toObject().value(QStringLiteral("threshold")).toInt(), 42);
        QCOMPARE(reloaded.value(QStringLiteral("media")).toObject().value(QStringLiteral("customColorSpace")).toString(), QStringLiteral("bt2020"));
        QCOMPARE(reloaded.value(QStringLiteral("viewState")).toObject().value(QStringLiteral("waveformGain")).toDouble(), 1.75);
        const QJsonArray reloadedRefs = reloaded.value(QStringLiteral("referenceTracks")).toArray();
        QCOMPARE(reloadedRefs.size(), 1);
        QCOMPARE(reloadedRefs.at(0).toObject().value(QStringLiteral("customRefMeta")).toString(), QStringLiteral("keep-me"));

        MainWindow win3;
        QVERIFY(win3.openFile(projPath));
        QCOMPARE(win3.model()->eventAt(0)->text, std::string("Edited after unknown keys"));
    }

    void testG4FutureSchemaAndCorruptionRefusedGracefully() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 1. Newer schemaVersion refused gracefully
        const QString futurePath = tempDir.filePath(QStringLiteral("future_v99.takari"));
        {
            QFile f(futurePath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(R"({"format":"takari-project","schemaVersion":99,"script":{"bom":false,"eol":"\n","lines":[],"trailingNewline":false}})");
            f.close();
        }

        const auto futureRes = loadTakariProjectFromFile(futurePath);
        QVERIFY(!futureRes.ok());
        QVERIFY(futureRes.unsupportedFutureVersion);
        QVERIFY(futureRes.errorMessage.contains(QStringLiteral("99")));

        MainWindow win;
        win.selectRow(0);
        win.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Keep existing doc"));
        QVERIFY(!win.openFile(futurePath));
        QCOMPARE(win.model()->eventAt(0)->text, std::string("Keep existing doc"));

        // 2. Truncated / corrupt JSON refused gracefully without altering disk
        const QString corruptPath = tempDir.filePath(QStringLiteral("truncated.takari"));
        const QByteArray truncatedPayload("{\"format\":\"takari-project\",\"schemaVersion\":1,\"script\":{\"lines\":[\"unclosed");
        {
            QFile f(corruptPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(truncatedPayload);
            f.close();
        }

        const auto corruptRes = loadTakariProjectFromFile(corruptPath);
        QVERIFY(!corruptRes.ok());
        QVERIFY(!corruptRes.unsupportedFutureVersion);
        QVERIFY(!win.openFile(corruptPath));
        QCOMPARE(win.model()->eventAt(0)->text, std::string("Keep existing doc"));

        // Disk file untouched
        {
            QFile f(corruptPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), truncatedPayload);
        }

        // 3. Invalid project save must leave existing valid file on disk untouched
        const QString validPath = tempDir.filePath(QStringLiteral("valid.takari"));
        QVERIFY(win.saveFile(validPath));
        QByteArray originalValidBytes;
        {
            QFile f(validPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            originalValidBytes = f.readAll();
        }

        TakariProjectDocument invalidDoc;
        invalidDoc.project.schemaVersion = 0; // fails validation before atomic replace
        QString saveErr;
        QVERIFY(!saveTakariProjectToFile(validPath, invalidDoc, &saveErr));
        QVERIFY(!saveErr.isEmpty());
        {
            QFile f(validPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), originalValidBytes);
        }
    }

    void testG4MarkersMediaLinksAndViewStatePersist() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QVERIFY(QDir(tempDir.path()).mkpath(QStringLiteral("projects")));
        QVERIFY(QDir(tempDir.path()).mkpath(QStringLiteral("media")));

        const QString mediaPath = tempDir.filePath(QStringLiteral("media/sample_ep01.mkv"));
        {
            QFile mf(mediaPath);
            QVERIFY(mf.open(QIODevice::WriteOnly | QIODevice::Truncate));
            mf.write("dummy-media-placeholder");
            mf.close();
        }
        const QString projPath = tempDir.filePath(QStringLiteral("projects/ep01.takari"));

        {
            MainWindow win1;
            win1.show();
            AssDocument doc = AssDocument::createDefault();
            AssEvent ev2;
            ev2.start = AssTime(5000);
            ev2.end = AssTime(9000);
            ev2.style = "Default";
            ev2.text = "Second line";
            doc.insertEvent(1, ev2);
            win1.model()->setDocument(doc);

            QVERIFY(win1.openMediaFile(mediaPath));
            win1.timeline()->addMarkerAt(12500, QStringLiteral("OP Start"));
            win1.timeline()->setMarkerComment(0, QStringLiteral("Verify title card"));
            win1.timeline()->setMarkerColor(0, QColor(QStringLiteral("#ff5577")));
            win1.timeline()->addMarkerAt(45000, QStringLiteral("Scene 2"));
            win1.selectRow(1);
            win1.setPlayheadMs(6500);
            win1.timeline()->canvas()->setViewRange(3.5, 18.0);

            QVERIFY(win1.saveFile(projPath));
            QVERIFY(!win1.hasUnsavedChanges());
        }

        // Reopen in fresh window: markers, media link (relative + absolute), active row & timeline zoom/scroll restored
        {
            MainWindow win2;
            win2.show();
            QVERIFY(win2.openFile(projPath));
            QCOMPARE(win2.documentMode(), DocumentMode::Project);
            QCOMPARE(win2.selectionModel()->activeRow(), 1);
            QCOMPARE(win2.playheadMs(), int64_t{6500});
            QVERIFY(std::abs(win2.timeline()->canvas()->viewStartSeconds() - 3.5) < 0.05);
            QVERIFY(std::abs(win2.timeline()->canvas()->visibleTimelineSeconds() - 18.0) < 0.5);

            const auto& restoredMarkers = win2.timeline()->markers();
            QCOMPARE(restoredMarkers.size(), size_t{2});
            QCOMPARE(restoredMarkers[0].timeMs, int64_t{12500});
            QCOMPARE(restoredMarkers[0].label, QStringLiteral("OP Start"));
            QCOMPARE(restoredMarkers[0].comment, QStringLiteral("Verify title card"));
            QCOMPARE(restoredMarkers[0].color.name(QColor::HexRgb), QStringLiteral("#ff5577"));
            QCOMPARE(restoredMarkers[1].timeMs, int64_t{45000});
            QCOMPARE(restoredMarkers[1].label, QStringLiteral("Scene 2"));
            QCOMPARE(QFileInfo(win2.currentMediaPath()).absoluteFilePath(), QFileInfo(mediaPath).absoluteFilePath());
            QVERIFY(win2.missingMediaPath().isEmpty());
        }

        // Remove linked media on disk and reopen -> missing media detected cleanly without crash
        QVERIFY(QFile::remove(mediaPath));
        MainWindow win3;
        QVERIFY(win3.openFile(projPath));
        QVERIFY(!win3.missingMediaPath().isEmpty());
        QVERIFY(win3.currentMediaPath().isEmpty());
    }

    void testG4DualModeStatusBadgeAndRecoveryModes() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString projRecoveryDir = tempDir.filePath(QStringLiteral("rec_proj"));
        const QString assRecoveryDir = tempDir.filePath(QStringLiteral("rec_ass"));

        // 1. Fresh New session -> Project Mode + recovery.takari preserves markers & text
        MainWindow winProj;
        winProj.setRecoveryDirectoryOverride(projRecoveryDir);
        QCOMPARE(winProj.documentMode(), DocumentMode::Project);
        QCOMPARE(winProj.documentModeBadge()->text(), QStringLiteral("PROJECT"));

        winProj.selectRow(0);
        winProj.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Unsaved project text"));
        winProj.timeline()->addMarkerAt(8000, QStringLiteral("Recovery Marker"));
        QVERIFY(winProj.performAutosave());
        QVERIFY(QFile::exists(projRecoveryDir + QStringLiteral("/recovery.takari")));
        QVERIFY(!QFile::exists(projRecoveryDir + QStringLiteral("/recovery.ass")));

        MainWindow winProjRestored;
        winProjRestored.setRecoveryDirectoryOverride(projRecoveryDir);
        QVERIFY(winProjRestored.hasRecoveryFile());
        QVERIFY(winProjRestored.restoreRecoveryFile());
        QCOMPARE(winProjRestored.documentMode(), DocumentMode::Project);
        QCOMPARE(winProjRestored.documentModeBadge()->text(), QStringLiteral("PROJECT"));
        QVERIFY(winProjRestored.hasUnsavedChanges());
        QCOMPARE(winProjRestored.model()->eventAt(0)->text, std::string("Unsaved project text"));
        QCOMPARE(winProjRestored.timeline()->markers().size(), size_t{1});
        QCOMPARE(winProjRestored.timeline()->markers()[0].label, QStringLiteral("Recovery Marker"));

        // 2. Direct ASS Mode -> DIRECT ASS badge, recovery.ass written & restored, Ctrl+S writes .ass byte-identically
        const QString assPath = tempDir.filePath(QStringLiteral("direct.ass"));
        {
            const std::string initialAss =
                "[Script Info]\n"
                "ScriptType: v4.00+\n"
                "\n"
                "[Events]\n"
                "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
                "Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,Direct original\n";
            QFile f(assPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(initialAss.data(), static_cast<qsizetype>(initialAss.size()));
            f.close();
        }

        MainWindow winAss;
        winAss.setRecoveryDirectoryOverride(assRecoveryDir);
        QVERIFY(winAss.openFile(assPath));
        QCOMPARE(winAss.documentMode(), DocumentMode::DirectAss);
        QCOMPARE(winAss.documentModeBadge()->text(), QStringLiteral("DIRECT ASS"));

        winAss.selectRow(0);
        winAss.rawAssEditor()->textEdit()->setPlainText(QStringLiteral("Direct edited"));
        QVERIFY(winAss.performAutosave());
        QVERIFY(QFile::exists(assRecoveryDir + QStringLiteral("/recovery.ass")));
        QVERIFY(!QFile::exists(assRecoveryDir + QStringLiteral("/recovery.takari")));

        MainWindow winAssRestored;
        winAssRestored.setRecoveryDirectoryOverride(assRecoveryDir);
        QVERIFY(winAssRestored.hasRecoveryFile());
        QVERIFY(winAssRestored.restoreRecoveryFile());
        QCOMPARE(winAssRestored.documentMode(), DocumentMode::DirectAss);
        QCOMPARE(winAssRestored.documentModeBadge()->text(), QStringLiteral("DIRECT ASS"));
        QCOMPARE(winAssRestored.model()->eventAt(0)->text, std::string("Direct edited"));
        QCOMPARE(winAssRestored.currentFilePath(), assPath);
        QVERIFY(winAssRestored.saveFile(assPath));
        QVERIFY(!winAssRestored.hasRecoveryFile());
    }

    void testG5TranslateLoop50LinesBudgetAndImmutability() {
        auto makeFixtureDoc = []() {
            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) {
                doc.removeEvent(0);
            }
            for (int i = 0; i < 50; ++i) {
                AssEvent ev;
                ev.type = AssEventType::Dialogue;
                ev.layer = i % 3;
                ev.start = AssTime(static_cast<int64_t>(i) * 2000);
                ev.end = AssTime(static_cast<int64_t>(i) * 2000 + 1800);
                ev.style = (i % 5 == 0) ? "AltStyle" : "Default";
                ev.actor = (i % 2 == 0) ? "Alice" : "Bob";
                ev.marginL = (i % 4) * 5;
                ev.marginR = (i % 3) * 7;
                ev.marginV = 12;
                ev.effect = (i % 7 == 0) ? "Scroll" : "";
                ev.text = "Original line " + std::to_string(i + 1);
                doc.insertEvent(doc.eventCount(), ev);
            }
            return doc;
        };

        auto runTranslatePass = [&](bool gridOnly, std::string& assOut) {
            MainWindow win;
            win.show();
            QCoreApplication::processEvents();

            const AssDocument baseline = makeFixtureDoc();
            win.model()->setDocument(baseline);
            win.selectRow(0);

            if (gridOnly) {
                for (const auto& d : win.allDocks()) {
                    if (d.dock && QString::fromLatin1(d.objectName) == QLatin1String("TimelineDock")) {
                        d.dock->hide();
                    }
                }
            } else {
                for (const auto& d : win.allDocks()) {
                    if (d.dock && QString::fromLatin1(d.objectName) == QLatin1String("SubtitleGridDock")) {
                        d.dock->hide();
                    }
                }
            }
            QCoreApplication::processEvents();

            win.setTranslationMode(true);
            QCoreApplication::processEvents();
            QVERIFY(win.isTranslationMode());
            QVERIFY(win.rawAssEditor()->translationReferencePanel()->isVisible());

            QPlainTextEdit* editor = win.rawAssEditor()->activeTextEdit();
            QVERIFY(editor != nullptr);

            int overheadActions = 0;
            for (int i = 0; i < 50; ++i) {
                QCOMPARE(win.selectionModel()->activeRow(), i);
                QCOMPARE(
                    win.rawAssEditor()->originalReferenceEdit()->toPlainText(),
                    QStringLiteral("Original line %1").arg(i + 1)
                );
                // Active editor has text selected on advance -> typing replaces directly without extra clicks
                QTest::keyClicks(editor, QStringLiteral("Translated %1").arg(i + 1));
                QTest::keyClick(editor, Qt::Key_Return);
                ++overheadActions;
                QCoreApplication::processEvents();
            }

            QVERIFY(overheadActions <= 50);
            QCOMPARE(win.model()->rowCount(), 50);

            // Verify every field except Text is byte-identical to the baseline input
            const auto& outDoc = win.model()->document();
            for (size_t i = 0; i < 50; ++i) {
                const auto& inEv = baseline.eventAt(i);
                const auto& outEv = outDoc.eventAt(i);
                QCOMPARE(outEv.type, inEv.type);
                QCOMPARE(outEv.layer, inEv.layer);
                QCOMPARE(outEv.start.milliseconds(), inEv.start.milliseconds());
                QCOMPARE(outEv.end.milliseconds(), inEv.end.milliseconds());
                QCOMPARE(outEv.style, inEv.style);
                QCOMPARE(outEv.actor, inEv.actor);
                QCOMPARE(outEv.marginL, inEv.marginL);
                QCOMPARE(outEv.marginR, inEv.marginR);
                QCOMPARE(outEv.marginV, inEv.marginV);
                QCOMPARE(outEv.effect, inEv.effect);
                QCOMPARE(outEv.text, std::string("Translated ") + std::to_string(i + 1));
            }
            assOut = outDoc.serialize();
        };

        std::string gridOnlyAss;
        std::string timelineOnlyAss;
        runTranslatePass(true, gridOnlyAss);
        runTranslatePass(false, timelineOnlyAss);
        QVERIFY(!gridOnlyAss.empty());
        QCOMPARE(gridOnlyAss, timelineOnlyAss);
    }

    void testG5ProjectModeReferencePersistenceAndDirectAssCleanliness() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString projPath = tempDir.filePath(QStringLiteral("translate_g5.takari"));
        const QString assPath = tempDir.filePath(QStringLiteral("direct_g5.ass"));

        // 1. Project Mode: originals persist in .takari referenceTracks and survive save/reopen
        {
            MainWindow win1;
            win1.show();
            AssDocument doc = AssDocument::createDefault();
            while (doc.eventCount() > 0) doc.removeEvent(0);
            for (int i = 0; i < 4; ++i) {
                AssEvent ev;
                ev.start = AssTime(static_cast<int64_t>(i) * 3000);
                ev.end = AssTime(static_cast<int64_t>(i) * 3000 + 2500);
                ev.text = "JP Original " + std::to_string(i + 1);
                doc.insertEvent(doc.eventCount(), ev);
            }
            win1.model()->setDocument(doc);
            win1.selectRow(0);
            win1.setTranslationMode(true);

            QPlainTextEdit* editor = win1.rawAssEditor()->activeTextEdit();
            for (int i = 0; i < 4; ++i) {
                QTest::keyClicks(editor, QStringLiteral("ID Trans %1").arg(i + 1));
                QTest::keyClick(editor, Qt::Key_Return);
                QCoreApplication::processEvents();
            }
            QVERIFY(win1.saveFile(projPath));
        }

        // Reopen in fresh window: all 4 originals restored via stableId reconciliation
        {
            MainWindow win2;
            win2.show();
            QVERIFY(win2.openFile(projPath));
            QCOMPARE(win2.documentMode(), DocumentMode::Project);
            QVERIFY(!win2.model()->hasReferenceIdentityWarning());
            win2.setTranslationMode(true);
            for (int i = 0; i < 4; ++i) {
                win2.selectRow(i);
                QCoreApplication::processEvents();
                QCOMPARE(win2.model()->eventAt(i)->text, std::string("ID Trans ") + std::to_string(i + 1));
                QCOMPARE(
                    win2.rawAssEditor()->originalReferenceEdit()->toPlainText(),
                    QStringLiteral("JP Original %1").arg(i + 1)
                );
            }
        }

        // 2. Direct ASS Mode: originals stay in memory only; saved .ass has zero extra metadata
        const std::string initialAss =
            "[Script Info]\n"
            "ScriptType: v4.00+\n"
            "\n"
            "[Events]\n"
            "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
            "Dialogue: 0,0:00:00.00,0:00:02.00,Default,Hero,0,0,0,,Source Line A\n"
            "Dialogue: 0,0:00:02.00,0:00:04.00,Default,Hero,0,0,0,,Source Line B\n";
        {
            QFile f(assPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(initialAss.data(), static_cast<qsizetype>(initialAss.size()));
            f.close();
        }

        MainWindow winAss;
        winAss.show();
        QVERIFY(winAss.openFile(assPath));
        QCOMPARE(winAss.documentMode(), DocumentMode::DirectAss);
        winAss.setTranslationMode(true);
        QCOMPARE(winAss.rawAssEditor()->originalReferenceEdit()->toPlainText(), QStringLiteral("Source Line A"));
        QPlainTextEdit* assEditor = winAss.rawAssEditor()->activeTextEdit();
        QTest::keyClicks(assEditor, QStringLiteral("Target Line A"));
        QTest::keyClick(assEditor, Qt::Key_Return);
        QTest::keyClicks(assEditor, QStringLiteral("Target Line B"));
        QTest::keyClick(assEditor, Qt::Key_Return);
        QCoreApplication::processEvents();
        QVERIFY(winAss.saveFile(assPath));

        QFile verifyFile(assPath);
        QVERIFY(verifyFile.open(QIODevice::ReadOnly));
        const std::string savedAss = verifyFile.readAll().toStdString();
        verifyFile.close();
        const std::string expectedAss =
            "[Script Info]\n"
            "ScriptType: v4.00+\n"
            "\n"
            "[Events]\n"
            "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
            "Dialogue: 0,0:00:00.00,0:00:02.00,Default,Hero,0,0,0,,Target Line A\n"
            "Dialogue: 0,0:00:02.00,0:00:04.00,Default,Hero,0,0,0,,Target Line B\n";
        QCOMPARE(savedAss, expectedAss);
    }

    void testG5LineIdentitySurvivesSortUndoInsertDelete() {
        MainWindow win;
        win.show();
        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) doc.removeEvent(0);

        auto addLine = [&](int64_t startMs, int64_t endMs, const char* text) {
            AssEvent ev;
            ev.start = AssTime(startMs);
            ev.end = AssTime(endMs);
            ev.text = text;
            doc.insertEvent(doc.eventCount(), ev);
        };
        addLine(8000, 9500, "Orig 8s");
        addLine(2000, 3500, "Orig 2s");
        addLine(6000, 7500, "Orig 6s");
        addLine(4000, 5500, "Orig 4s");
        win.model()->setDocument(doc);
        win.selectRow(0);
        win.setTranslationMode(true);

        // Translate row 0 ("Orig 8s")
        QPlainTextEdit* editor = win.rawAssEditor()->activeTextEdit();
        QTest::keyClicks(editor, QStringLiteral("Trans 8s"));
        QCoreApplication::processEvents();

        // Sort chronologically: 2s, 4s, 6s, 8s
        win.sortScriptByStartTime();
        QCoreApplication::processEvents();
        const QStringList expectedSorted = {
            QStringLiteral("Orig 2s"),
            QStringLiteral("Orig 4s"),
            QStringLiteral("Orig 6s"),
            QStringLiteral("Orig 8s")
        };
        for (int r = 0; r < 4; ++r) {
            win.selectRow(r);
            QCoreApplication::processEvents();
            QCOMPARE(
                win.model()->data(win.model()->index(r, SubtitleTableModel::ColOriginal)).toString(),
                expectedSorted[r]
            );
            QCOMPARE(win.rawAssEditor()->originalReferenceEdit()->toPlainText(), expectedSorted[r]);
        }
        QCOMPARE(win.model()->eventAt(3)->text, std::string("Trans 8s"));

        // Undo sort -> back to 8s, 2s, 6s, 4s; originals still match each line
        win.undoStack()->undo();
        QCoreApplication::processEvents();
        const QStringList expectedUnsorted = {
            QStringLiteral("Orig 8s"),
            QStringLiteral("Orig 2s"),
            QStringLiteral("Orig 6s"),
            QStringLiteral("Orig 4s")
        };
        for (int r = 0; r < 4; ++r) {
            win.selectRow(r);
            QCoreApplication::processEvents();
            QCOMPARE(win.rawAssEditor()->originalReferenceEdit()->toPlainText(), expectedUnsorted[r]);
        }

        // Insert a brand-new line (outside TL Mode) & delete another, then verify identity behavior
        win.setTranslationMode(false);
        win.selectRow(0);
        win.insertLineAfterSelected(); // Inserts new line at row 1
        QCOMPARE(win.model()->rowCount(), 5);
        win.selectRow(4); // "Orig 4s"
        win.deleteSelectedLine();
        QCOMPARE(win.model()->rowCount(), 4);

        win.setTranslationMode(true);
        // Row 1 is newly inserted -> must NOT display wrong neighbor original; must warn
        win.selectRow(1);
        QCoreApplication::processEvents();
        QVERIFY(!win.model()->hasReferenceForRow(1));
        QVERIFY(win.rawAssEditor()->originalReferenceEdit()->toPlainText().isEmpty());
        QVERIFY(win.rawAssEditor()->translationReferenceHeader()->text().contains(QStringLiteral("unavailable")));
        // Row 2 ("Orig 2s") and Row 3 ("Orig 6s") still match their exact originals
        win.selectRow(2);
        QCOMPARE(win.rawAssEditor()->originalReferenceEdit()->toPlainText(), QStringLiteral("Orig 2s"));
        win.selectRow(3);
        QCOMPARE(win.rawAssEditor()->originalReferenceEdit()->toPlainText(), QStringLiteral("Orig 6s"));

        // Undo delete -> "Orig 4s" returns at row 4 with its exact original intact
        win.undoStack()->undo();
        QCoreApplication::processEvents();
        QCOMPARE(win.model()->rowCount(), 5);
        win.selectRow(4);
        QCOMPARE(win.rawAssEditor()->originalReferenceEdit()->toPlainText(), QStringLiteral("Orig 4s"));
    }

    void testG5TranslationGuardsSkipCommentsAndRelistenFocus() {
        MainWindow win;
        win.show();
        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) doc.removeEvent(0);

        AssEvent d0;
        d0.type = AssEventType::Dialogue;
        d0.start = AssTime(1000);
        d0.end = AssTime(3000);
        d0.style = "Default";
        d0.actor = "Lead";
        d0.text = "Line 1";
        doc.insertEvent(0, d0);

        AssEvent c1;
        c1.type = AssEventType::Comment;
        c1.start = AssTime(3000);
        c1.end = AssTime(4000);
        c1.text = "Translator note";
        doc.insertEvent(1, c1);

        AssEvent empty2;
        empty2.type = AssEventType::Dialogue;
        empty2.start = AssTime(4000);
        empty2.end = AssTime(5000);
        empty2.text = "   ";
        doc.insertEvent(2, empty2);

        AssEvent d3;
        d3.type = AssEventType::Dialogue;
        d3.start = AssTime(5000);
        d3.end = AssTime(7000);
        d3.text = "Line 4";
        doc.insertEvent(3, d3);

        win.model()->setDocument(doc);
        win.selectRow(0);
        win.setTranslationSkipCommentsAndEmpty(true);
        win.setTranslationMode(true);
        QCoreApplication::processEvents();

        // 1. Non-Text edits in Grid, Editor, and Commands are blocked
        QVERIFY(!win.model()->setData(win.model()->index(0, SubtitleTableModel::ColStart), QStringLiteral("0:00:02.00")));
        QVERIFY(!win.model()->setData(win.model()->index(0, SubtitleTableModel::ColEnd), QStringLiteral("0:00:04.00")));
        QVERIFY(!win.model()->setData(win.model()->index(0, SubtitleTableModel::ColStyle), QStringLiteral("Other")));
        QVERIFY(!win.model()->setData(win.model()->index(0, SubtitleTableModel::ColActor), QStringLiteral("OtherActor")));
        QVERIFY(!win.model()->setData(win.model()->index(0, SubtitleTableModel::ColLayer), QStringLiteral("5")));
        QVERIFY(!win.rawAssEditor()->startEdit()->isEnabled());
        QVERIFY(!win.rawAssEditor()->endEdit()->isEnabled());
        QVERIFY(!win.rawAssEditor()->styleCombo()->isEnabled());
        QVERIFY(!win.rawAssEditor()->actorEdit()->isEnabled());
        QVERIFY(!win.rawAssEditor()->layerSpin()->isEnabled());
        QVERIFY(!win.rawAssEditor()->commentCheck()->isEnabled());

        win.setPlayheadMs(2000);
        win.dispatchCommand("time/trim/start");
        win.dispatchCommand("time/trim/end");
        win.dispatchCommand("time/nudge/right_1");
        win.dispatchCommand("edit/line/split/playhead");
        win.dispatchCommand("edit/line/delete");
        win.dispatchCommand("edit/line/comment/toggle");
        win.dispatchCommand("audio/commit");
        QCOMPARE(win.model()->rowCount(), 4);
        QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{1000});
        QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{3000});
        QCOMPARE(win.model()->eventAt(0)->style, std::string("Default"));
        QCOMPARE(win.model()->eventAt(0)->actor, std::string("Lead"));
        QCOMPARE(win.model()->eventAt(0)->type, AssEventType::Dialogue);

        // 2. Re-listen command keeps editor focus and does not alter text/cursor
        QPlainTextEdit* editor = win.rawAssEditor()->activeTextEdit();
        editor->setFocus();
        QCoreApplication::processEvents();
        const QString textBeforeRelisten = editor->toPlainText();
        win.dispatchCommand("audio/play/line");
        QCoreApplication::processEvents();
        QCOMPARE(editor->toPlainText(), textBeforeRelisten);
        QVERIFY(win.rawAssEditor()->isMainTextEditor(QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget()));

        // 3. Skip comments & empty lines when advancing via Enter
        QTest::keyClick(editor, Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(win.selectionModel()->activeRow(), 3);

        // 4. Disabling skip visits comment & empty lines
        win.setTranslationSkipCommentsAndEmpty(false);
        win.selectRow(0);
        win.rawAssEditor()->focusTextEditor(true);
        QTest::keyClick(editor, Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(win.selectionModel()->activeRow(), 1);
        QTest::keyClick(editor, Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(win.selectionModel()->activeRow(), 2);
    }

    void testG6GoldenWorkflow300LinesGridAndTimeline() {
        constexpr int kLines = 300;

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QVERIFY(QDir(tempDir.path()).mkpath(QStringLiteral("media")));
        QVERIFY(QDir(tempDir.path()).mkpath(QStringLiteral("projects")));
        QVERIFY(QDir(tempDir.path()).mkpath(QStringLiteral("exports")));

        // Generate synthetic PCM WAV media at test time (no committed binaries)
        const QString synthWavPath = tempDir.filePath(QStringLiteral("media/synthetic_g6.wav"));
        {
            constexpr uint32_t kSampleRate = 8000U;
            constexpr uint16_t kChannels = 1U;
            constexpr uint16_t kBitsPerSample = 16U;
            constexpr uint32_t kDurationSec = 2U;
            const uint32_t numSamples = kSampleRate * kDurationSec;
            const uint32_t dataBytes = numSamples * static_cast<uint32_t>(kChannels) * (static_cast<uint32_t>(kBitsPerSample) / 8U);
            const uint32_t riffSize = 36U + dataBytes;
            const uint32_t byteRate = kSampleRate * static_cast<uint32_t>(kChannels) * (static_cast<uint32_t>(kBitsPerSample) / 8U);
            const uint16_t blockAlign = static_cast<uint16_t>(kChannels * (kBitsPerSample / 8U));

            QByteArray wav;
            wav.reserve(static_cast<qsizetype>(44U + dataBytes));
            auto appendU16 = [&wav](uint16_t v) {
                wav.append(static_cast<char>(v & 0xFFU));
                wav.append(static_cast<char>((v >> 8U) & 0xFFU));
            };
            auto appendU32 = [&wav](uint32_t v) {
                wav.append(static_cast<char>(v & 0xFFU));
                wav.append(static_cast<char>((v >> 8U) & 0xFFU));
                wav.append(static_cast<char>((v >> 16U) & 0xFFU));
                wav.append(static_cast<char>((v >> 24U) & 0xFFU));
            };

            wav.append("RIFF", 4);
            appendU32(riffSize);
            wav.append("WAVE", 4);
            wav.append("fmt ", 4);
            appendU32(16U);
            appendU16(1U); // PCM
            appendU16(kChannels);
            appendU32(kSampleRate);
            appendU32(byteRate);
            appendU16(blockAlign);
            appendU16(kBitsPerSample);
            wav.append("data", 4);
            appendU32(dataBytes);
            wav.append(QByteArray(static_cast<qsizetype>(dataBytes), '\0'));

            QFile f(synthWavPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(f.write(wav), wav.size());
            f.close();
        }

        auto runFullSurfacePass = [&](bool gridOnly, std::string& exportedAssOut) {
            const QString tag = gridOnly ? QStringLiteral("grid") : QStringLiteral("timeline");
            const QString projPath = tempDir.filePath(QStringLiteral("projects/golden_%1.takari").arg(tag));
            const QString assPath = tempDir.filePath(QStringLiteral("exports/golden_%1.ass").arg(tag));

            MainWindow win;
            win.show();

            // Start from a blank Project Mode session (0 events) linked to synthetic media
            QCOMPARE(win.documentMode(), DocumentMode::Project);
            AssDocument blankDoc = AssDocument::createDefault();
            while (blankDoc.eventCount() > 0) {
                blankDoc.removeEvent(0);
            }
            win.model()->setDocument(blankDoc);
            win.undoStack()->clear();
            QVERIFY(win.openMediaFile(synthWavPath));
            win.setPlayheadMs(1000);

            auto* gridDock = win.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"));
            auto* timelineDock = win.findChild<QDockWidget*>(QStringLiteral("TimelineDock"));
            QVERIFY(gridDock != nullptr);
            QVERIFY(timelineDock != nullptr);

            QWidget* surface = nullptr;
            if (gridOnly) {
                timelineDock->hide();
                gridDock->show();
                surface = win.subtitleGrid();
            } else {
                gridDock->hide();
                timelineDock->show();
                surface = win.timeline()->canvas();
            }
            surface->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            // 1. Transcribe 300 lines (G2, budget <= 1 overhead action per line)
            int transcribeOverhead = 0;
            QTest::keyClick(surface, Qt::Key_I, Qt::ControlModifier);
            ++transcribeOverhead;
            QCoreApplication::processEvents();
            QCOMPARE(win.model()->rowCount(), 1);
            QCOMPARE(win.selectionModel()->activeRow(), 0);

            QPlainTextEdit* editor = win.rawAssEditor()->activeTextEdit();
            QVERIFY(editor != nullptr);
            for (int i = 0; i < kLines; ++i) {
                QVERIFY(win.rawAssEditor()->isMainTextEditor(QApplication::focusWidget()));
                QTest::keyClicks(editor, QStringLiteral("Src %1").arg(i + 1));
                if (i + 1 < kLines) {
                    QTest::keyClick(editor, Qt::Key_Return);
                    ++transcribeOverhead;
                }
            }
            QCoreApplication::processEvents();

            QCOMPARE(win.model()->rowCount(), kLines);
            QVERIFY2(
                transcribeOverhead <= kLines,
                qPrintable(QStringLiteral("%1 transcribe overhead %2 > %3").arg(tag).arg(transcribeOverhead).arg(kLines))
            );

            // Re-listen check while editor still has text focus (1 action, preserves focus & text)
            const QString lastSrcText = editor->toPlainText();
            QTest::keyClick(editor, Qt::Key_F5);
            QCoreApplication::processEvents();
            QCOMPARE(editor->toPlainText(), lastSrcText);
            QVERIFY(win.rawAssEditor()->isMainTextEditor(QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget()));

            // 2. Time 300 lines (G3, budget <= 3 overhead actions per line)
            win.selectRow(0);
            surface->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int timingOverhead = 0;
            for (int i = 0; i < kLines; ++i) {
                const int64_t startMs = static_cast<int64_t>(i) * 2000 + 500;
                const int64_t endMs = startMs + 1600;
                win.setPlayheadMs(startMs);
                QTest::keyClick(surface, Qt::Key_3, Qt::ControlModifier);
                ++timingOverhead;
                win.setPlayheadMs(endMs);
                QTest::keyClick(surface, Qt::Key_4, Qt::ControlModifier);
                ++timingOverhead;
                if (i + 1 < kLines) {
                    QTest::keyClick(surface, Qt::Key_G);
                    ++timingOverhead;
                }
            }
            QCoreApplication::processEvents();

            QVERIFY2(
                timingOverhead <= kLines * 3,
                qPrintable(QStringLiteral("%1 timing overhead %2 > %3").arg(tag).arg(timingOverhead).arg(kLines * 3))
            );
            QCOMPARE(win.model()->eventAt(0)->start.milliseconds(), int64_t{500});
            QCOMPARE(win.model()->eventAt(0)->end.milliseconds(), int64_t{2100});
            QCOMPARE(win.model()->eventAt(kLines - 1)->start.milliseconds(), int64_t{static_cast<int64_t>(kLines - 1) * 2000 + 500});
            QCOMPARE(win.model()->eventAt(kLines - 1)->end.milliseconds(), int64_t{static_cast<int64_t>(kLines - 1) * 2000 + 2100});

            // Add markers so project persistence covers markers + media + references together
            win.timeline()->addMarkerAt(500, QStringLiteral("Intro"));
            win.timeline()->addMarkerAt(300500, QStringLiteral("Midpoint"));

            const AssDocument timedSnapshot = win.model()->document();

            // 3. Translate 300 lines (G5, budget <= 1 overhead action per line, non-Text immutable)
            win.selectRow(0);
            win.setTranslationMode(true);
            QCoreApplication::processEvents();
            QVERIFY(win.isTranslationMode());
            QVERIFY(win.rawAssEditor()->translationReferencePanel()->isVisible());

            editor = win.rawAssEditor()->activeTextEdit();
            QVERIFY(editor != nullptr);
            int translateOverhead = 0;
            for (int i = 0; i < kLines; ++i) {
                QCOMPARE(win.selectionModel()->activeRow(), i);
                if (i == 0 || i == kLines / 2 || i == kLines - 1) {
                    QCOMPARE(
                        win.rawAssEditor()->originalReferenceEdit()->toPlainText(),
                        QStringLiteral("Src %1").arg(i + 1)
                    );
                }
                QTest::keyClicks(editor, QStringLiteral("Tr %1").arg(i + 1));
                if (i == kLines / 2) {
                    // Focus-safe re-listen during translation (1 action)
                    const QString midText = editor->toPlainText();
                    QTest::keyClick(editor, Qt::Key_F5);
                    QCOMPARE(editor->toPlainText(), midText);
                    QVERIFY(win.rawAssEditor()->isMainTextEditor(QApplication::focusWidget() ? QApplication::focusWidget() : win.focusWidget()));
                }
                QTest::keyClick(editor, Qt::Key_Return);
                ++translateOverhead;
            }
            QCoreApplication::processEvents();

            QVERIFY2(
                translateOverhead <= kLines,
                qPrintable(QStringLiteral("%1 translate overhead %2 > %3").arg(tag).arg(translateOverhead).arg(kLines))
            );
            const auto& translatedDoc = win.model()->document();
            QCOMPARE(translatedDoc.eventCount(), static_cast<size_t>(kLines));
            for (size_t i = 0; i < static_cast<size_t>(kLines); ++i) {
                const auto& beforeEv = timedSnapshot.eventAt(i);
                const auto& afterEv = translatedDoc.eventAt(i);
                QCOMPARE(afterEv.type, beforeEv.type);
                QCOMPARE(afterEv.layer, beforeEv.layer);
                QCOMPARE(afterEv.start.milliseconds(), beforeEv.start.milliseconds());
                QCOMPARE(afterEv.end.milliseconds(), beforeEv.end.milliseconds());
                QCOMPARE(afterEv.style, beforeEv.style);
                QCOMPARE(afterEv.actor, beforeEv.actor);
                QCOMPARE(afterEv.marginL, beforeEv.marginL);
                QCOMPARE(afterEv.marginR, beforeEv.marginR);
                QCOMPARE(afterEv.marginV, beforeEv.marginV);
                QCOMPARE(afterEv.effect, beforeEv.effect);
                QCOMPARE(afterEv.text, std::string("Tr ") + std::to_string(i + 1));
            }

            // 4. Save .takari project (G4) & export .ass without leaving Project Mode
            QVERIFY(win.saveFile(projPath));
            QVERIFY(!win.hasUnsavedChanges());
            QVERIFY(win.exportAssFile(assPath));
            QCOMPARE(win.documentMode(), DocumentMode::Project);

            QFile assFile(assPath);
            QVERIFY(assFile.open(QIODevice::ReadOnly));
            exportedAssOut = assFile.readAll().toStdString();
            assFile.close();
            QCOMPARE(exportedAssOut, translatedDoc.serialize());

            // 5. Reopen .takari in a fresh MainWindow and verify full state & 300 reference entries
            MainWindow reopened;
            reopened.show();
            QVERIFY(reopened.openFile(projPath));
            QCOMPARE(reopened.documentMode(), DocumentMode::Project);
            QCOMPARE(reopened.model()->rowCount(), kLines);
            QVERIFY(!reopened.model()->hasReferenceIdentityWarning());
            QCOMPARE(reopened.timeline()->markers().size(), size_t{2});
            QCOMPARE(reopened.timeline()->markers()[0].label, QStringLiteral("Intro"));
            QCOMPARE(reopened.timeline()->markers()[1].label, QStringLiteral("Midpoint"));
            QCOMPARE(QFileInfo(reopened.currentMediaPath()).absoluteFilePath(), QFileInfo(synthWavPath).absoluteFilePath());
            QCOMPARE(reopened.model()->document().serialize(), exportedAssOut);

            reopened.setTranslationMode(true);
            for (const int idx : {0, kLines / 2, kLines - 1}) {
                reopened.selectRow(idx);
                QCoreApplication::processEvents();
                QCOMPARE(reopened.model()->eventAt(idx)->text, std::string("Tr ") + std::to_string(idx + 1));
                QCOMPARE(
                    reopened.rawAssEditor()->originalReferenceEdit()->toPlainText(),
                    QStringLiteral("Src %1").arg(idx + 1)
                );
            }
        };

        std::string gridAss;
        std::string timelineAss;
        runFullSurfacePass(true, gridAss);
        runFullSurfacePass(false, timelineAss);
        QVERIFY(!gridAss.empty());
        QCOMPARE(gridAss, timelineAss);

        // 6. Verify 300-line continuous timing budget (<= 2 overhead actions/line = <= 600) on both surfaces
        {
            // Grid-only continuous (Ctrl+3 once, then Ctrl+4 + G per line on untimed lines)
            MainWindow winGrid;
            winGrid.show();
            winGrid.findChild<QDockWidget*>(QStringLiteral("TimelineDock"))->hide();
            winGrid.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"))->show();
            AssDocument untimed = AssDocument::createDefault();
            while (untimed.eventCount() > 0) untimed.removeEvent(0);
            for (int i = 0; i < kLines; ++i) {
                AssEvent ev;
                ev.start = AssTime(0);
                ev.end = AssTime(0);
                ev.style = "Default";
                ev.text = "Cont " + std::to_string(i + 1);
                untimed.insertEvent(untimed.eventCount(), ev);
            }
            winGrid.model()->setDocument(untimed);
            winGrid.selectRow(0);
            winGrid.subtitleGrid()->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int gridContOverhead = 0;
            winGrid.setPlayheadMs(1000);
            QTest::keyClick(winGrid.subtitleGrid(), Qt::Key_3, Qt::ControlModifier);
            ++gridContOverhead;
            for (int i = 0; i < kLines; ++i) {
                winGrid.setPlayheadMs(1000 + static_cast<int64_t>(i + 1) * 1500);
                QTest::keyClick(winGrid.subtitleGrid(), Qt::Key_4, Qt::ControlModifier);
                ++gridContOverhead;
                if (i + 1 < kLines) {
                    QTest::keyClick(winGrid.subtitleGrid(), Qt::Key_G);
                    ++gridContOverhead;
                }
            }
            QVERIFY2(
                gridContOverhead <= kLines * 2,
                qPrintable(QStringLiteral("Grid continuous 300-line overhead %1 > %2").arg(gridContOverhead).arg(kLines * 2))
            );
            QCOMPARE(winGrid.model()->eventAt(kLines - 1)->end.milliseconds(), int64_t{1000 + static_cast<int64_t>(kLines) * 1500});

            // Timeline-only continuous Live-Cut (Ctrl+K per boundary + W at end)
            MainWindow winTl;
            winTl.show();
            winTl.findChild<QDockWidget*>(QStringLiteral("SubtitleGridDock"))->hide();
            winTl.findChild<QDockWidget*>(QStringLiteral("TimelineDock"))->show();
            AssDocument stretchedDoc = AssDocument::createDefault();
            while (stretchedDoc.eventCount() > 0) stretchedDoc.removeEvent(0);
            AssEvent stretched;
            stretched.start = AssTime(1000);
            stretched.end = AssTime(500000);
            stretched.style = "Default";
            stretched.text = "LiveCut";
            stretchedDoc.insertEvent(0, stretched);
            winTl.model()->setDocument(stretchedDoc);
            winTl.selectRow(0);
            winTl.timeline()->canvas()->setFocus(Qt::OtherFocusReason);
            QCoreApplication::processEvents();

            int tlContOverhead = 0;
            for (int i = 0; i < kLines; ++i) {
                winTl.setPlayheadMs(1000 + static_cast<int64_t>(i + 1) * 1500);
                if (i + 1 < kLines) {
                    QTest::keyClick(winTl.timeline()->canvas(), Qt::Key_K, Qt::ControlModifier);
                } else {
                    QTest::keyClick(winTl.timeline()->canvas(), Qt::Key_W);
                }
                ++tlContOverhead;
            }
            QVERIFY2(
                tlContOverhead <= kLines * 2,
                qPrintable(QStringLiteral("Timeline Live-Cut 300-line overhead %1 > %2").arg(tlContOverhead).arg(kLines * 2))
            );
            QCOMPARE(winTl.model()->rowCount(), kLines);
            QCOMPARE(winTl.model()->eventAt(kLines - 1)->end.milliseconds(), int64_t{1000 + static_cast<int64_t>(kLines) * 1500});
        }
    }

    void testG6SoftsubMkvMuxIfFfmpegAvailable() {
        const QString ffmpegExe = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (ffmpegExe.isEmpty()) {
            QSKIP("FFmpeg CLI not found on PATH; marking G6 softsub MKV mux step skipped.");
        }

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString srcMkv = tempDir.filePath(QStringLiteral("synthetic_source.mkv"));
        const QString exportedAss = tempDir.filePath(QStringLiteral("golden_300.ass"));
        const QString muxedMkv = tempDir.filePath(QStringLiteral("golden_softsub.mkv"));

        // 1. Generate tiny synthetic video+audio MKV at test time
        {
            QProcess gen;
            gen.start(
                ffmpegExe,
                {
                    QStringLiteral("-y"),
                    QStringLiteral("-hide_banner"),
                    QStringLiteral("-loglevel"), QStringLiteral("error"),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("color=c=black:s=64x64:r=24:d=2"),
                    QStringLiteral("-f"), QStringLiteral("lavfi"),
                    QStringLiteral("-i"), QStringLiteral("anullsrc=r=16000:cl=mono:d=2"),
                    QStringLiteral("-c:v"), QStringLiteral("mpeg4"),
                    QStringLiteral("-q:v"), QStringLiteral("10"),
                    QStringLiteral("-c:a"), QStringLiteral("pcm_s16le"),
                    srcMkv
                }
            );
            QVERIFY2(gen.waitForFinished(20000), "Timed out generating synthetic MKV with ffmpeg");
            QVERIFY2(
                gen.exitStatus() == QProcess::NormalExit && gen.exitCode() == 0,
                qPrintable(QStringLiteral("Synthetic MKV generation failed: %1").arg(QString::fromUtf8(gen.readAllStandardError())))
            );
            QVERIFY(QFileInfo(srcMkv).size() > 0);
        }

        // 2. Export a 300-line ASS document via MainWindow::exportAssFile
        constexpr int kLines = 300;
        MainWindow win;
        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) doc.removeEvent(0);
        for (int i = 0; i < kLines; ++i) {
            AssEvent ev;
            ev.start = AssTime(static_cast<int64_t>(i) * 2000 + 500);
            ev.end = AssTime(static_cast<int64_t>(i) * 2000 + 2100);
            ev.style = "Default";
            ev.text = "Muxed line " + std::to_string(i + 1);
            doc.insertEvent(doc.eventCount(), ev);
        }
        win.model()->setDocument(doc);
        QVERIFY(win.exportAssFile(exportedAss));

        // 3. Build exact Softsub MKV arguments through VideoExportDialog and execute FFmpeg
        VideoExportDialog dlg(win.model()->document(), srcMkv, 2000);
        dlg.setExportMode(VideoExportDialog::ExportMode::SoftsubMkvMux);
        dlg.setOutputFilePath(muxedMkv);
        const QStringList muxArgs = dlg.buildFfmpegArguments(exportedAss);
        QVERIFY(muxArgs.contains(QStringLiteral("-c")));
        QVERIFY(muxArgs.contains(QStringLiteral("copy")));
        QVERIFY(muxArgs.contains(QStringLiteral("1:0")));

        {
            QProcess mux;
            mux.start(ffmpegExe, muxArgs);
            QVERIFY2(mux.waitForFinished(20000), "Timed out softsub-muxing MKV with ffmpeg");
            QVERIFY2(
                mux.exitStatus() == QProcess::NormalExit && mux.exitCode() == 0,
                qPrintable(QStringLiteral("Softsub MKV mux failed: %1").arg(QString::fromUtf8(mux.readAllStandardError())))
            );
            QVERIFY(QFileInfo(muxedMkv).size() > 0);
        }

        // 4. Probe & extract embedded ASS track back from the muxed MKV via libavformat
        QString probeErr;
        const auto tracks = aegicut::media::probeEmbeddedSubtitles(muxedMkv, &probeErr);
        QVERIFY2(!tracks.isEmpty(), qPrintable(QStringLiteral("No embedded subtitle tracks probed: %1").arg(probeErr)));
        QVERIFY(tracks[0].isTextBased);
        QCOMPARE(tracks[0].codecName.toLower(), QStringLiteral("ass"));

        QString extractErr;
        const auto extracted = aegicut::media::extractSubtitleTrackToAss(muxedMkv, tracks[0].ffStreamIndex, &extractErr);
        QVERIFY2(extracted.has_value(), qPrintable(QStringLiteral("Failed to extract muxed ASS track: %1").arg(extractErr)));
        QCOMPARE(extracted->eventCount(), static_cast<size_t>(kLines));
        QCOMPARE(extracted->eventAt(0).text, std::string("Muxed line 1"));
        QCOMPARE(extracted->eventAt(static_cast<size_t>(kLines - 1)).text, std::string("Muxed line 300"));
    }

    void testG6ManualFrictionFixes() {
        MainWindow win;
        win.resize(1440, 900);
        win.show();
        QCoreApplication::processEvents();

        // #2: Zoom combo syncs currentIndex when switching between presets and custom percentages
        auto* zoomCombo = win.programMonitor()->zoomCombo();
        QVERIFY(zoomCombo != nullptr);
        win.programMonitor()->setZoomPercent(150.0);
        QCOMPARE(zoomCombo->currentText(), QStringLiteral("150%"));
        QCOMPARE(zoomCombo->itemData(zoomCombo->currentIndex()).toDouble(), 150.0);

        win.programMonitor()->setZoomPercent(50.0);
        QCOMPARE(zoomCombo->currentText(), QStringLiteral("50%"));
        QCOMPARE(zoomCombo->itemData(zoomCombo->currentIndex()).toDouble(), 50.0);

        win.programMonitor()->setZoomPercent(133.0);
        QCOMPARE(zoomCombo->currentText(), QStringLiteral("133%"));
        QCOMPARE(zoomCombo->currentIndex(), -1);

        // #5: Boundary preview sync (32450ms seam with frames at 32448ms / 32500ms) + centisecond cut floor
        AssDocument doc = AssDocument::createDefault();
        while (doc.eventCount() > 0) doc.removeEvent(0);
        AssEvent ev10;
        ev10.layer = 0;
        ev10.start = AssTime(29690);
        ev10.end = AssTime(32450);
        ev10.style = "Default";
        ev10.text = "Hanya dengan simpati";
        doc.insertEvent(0, ev10);

        AssEvent ev11;
        ev11.layer = 0;
        ev11.start = AssTime(32450);
        ev11.end = AssTime(40000);
        ev11.style = "Default";
        ev11.text = "Setajam jarum suntik, aku berharap.";
        doc.insertEvent(1, ev11);

        win.model()->setDocument(doc);
        win.programMonitor()->setFrameTimeIndex(FrameTimeIndex({32396, 32448, 32500, 32552}));

        // At exact seam 32450ms, preview seek advances to 32500ms (first frame where incoming line is visible)
        QCOMPARE(win.resolvePreviewSeekMs(32450), int64_t{32500});
        // Inside outgoing line (32449ms), preview stays on 32449ms (frame 32448ms)
        QCOMPARE(win.resolvePreviewSeekMs(32449), int64_t{32449});

        win.selectRow(1);
        win.jumpVideoToLineBoundary(false); // Jump to Start -> first frame >= 32450
        QCOMPARE(win.playheadMs(), int64_t{32500});
        win.selectRow(0);
        win.jumpVideoToLineBoundary(true); // Jump to End -> last frame < 32450
        QCOMPARE(win.playheadMs(), int64_t{32448});

        // #8: Ctrl+K strictly respects pinned track (Follow L1) without falling back to L0
        win.timeline()->canvas()->addNewSubtitleTrack(); // Creates empty S2 L1
        win.timeline()->setFollowTargetLayer(1);
        win.setPlayheadMs(35000);
        QCOMPARE(win.model()->rowCount(), 2);
        win.liveSplitAtPlayhead();
        // L1 has no clip at 35000ms -> MUST NOT cut L0!
        QCOMPARE(win.model()->rowCount(), 2);

        // Clearing pin allows Ctrl+K to split targeted L0, and floors non-centisecond playhead (35148 -> 35140)
        win.timeline()->setFollowTargetLayer(-1);
        win.setPlayheadMs(35148);
        win.liveSplitAtPlayhead();
        QCOMPARE(win.model()->rowCount(), 3);
        QCOMPARE(win.model()->eventAt(1)->end.milliseconds(), int64_t{35140});
        QCOMPARE(win.model()->eventAt(2)->start.milliseconds(), int64_t{35140});

        // #6 & #7: Playhead mouse scrub is free by default; holding Shift snaps playhead to clip edges
        auto* canvas = win.timeline()->canvas();
        QVERIFY(canvas != nullptr);
        win.timeline()->setSnappingEnabled(true);
        canvas->setViewRange(29.0, 10.0); // 10s visible
        QCoreApplication::processEvents();

        // Find pixel near 32450ms boundary (offset by +4px so snap threshold would catch it if enabled)
        const double pxPerSec = canvas->pixelsPerSecond();
        const int edgeX = TimelineCanvasWidget::headerWidth() +
                          static_cast<int>(std::lround((32.45 - canvas->viewStartSeconds()) * pxPerSec));
        const QPoint rulerNearEdge(edgeX + 4, TimelineCanvasWidget::rulerHeight() / 2);

        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, rulerNearEdge);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, rulerNearEdge);
        QCoreApplication::processEvents();
        QVERIFY2(
            win.playheadMs() != 32450,
            qPrintable(QStringLiteral("Unmodified playhead mouse scrub unexpectedly snapped to %1").arg(win.playheadMs()))
        );

        QTest::mousePress(canvas, Qt::LeftButton, Qt::ShiftModifier, rulerNearEdge);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::ShiftModifier, rulerNearEdge);
        QCoreApplication::processEvents();
        QCOMPARE(win.playheadMs(), int64_t{32450});

        // #9: Informative tooltips on S, M, L, T, V track header toggles and track label
        const int headerW = TimelineCanvasWidget::headerWidth();
        const int laneMidY = TimelineCanvasWidget::rulerHeight() + canvas->laneHeight() / 2;
        QVERIFY(canvas->trackHeaderTooltipAt(QPoint(headerW - 94 + 4, laneMidY)).contains(QStringLiteral("Solo")));
        QVERIFY(canvas->trackHeaderTooltipAt(QPoint(headerW - 76 + 4, laneMidY)).contains(QStringLiteral("Mute")));
        QVERIFY(canvas->trackHeaderTooltipAt(QPoint(headerW - 58 + 4, laneMidY)).contains(QStringLiteral("Lock")));
        QVERIFY(canvas->trackHeaderTooltipAt(QPoint(headerW - 40 + 4, laneMidY)).contains(QStringLiteral("Target")));
        QVERIFY(canvas->trackHeaderTooltipAt(QPoint(headerW - 22 + 4, laneMidY)).contains(QStringLiteral("Visibility")));
        QVERIFY(canvas->trackHeaderTooltipAt(QPoint(16, laneMidY)).contains(QStringLiteral("Track S1")));

        // #10a: High-zoom & ultra-zoom procedural PCM waveform rendering executes cleanly
        auto audioData = std::make_shared<aegicut::media::AudioAnalysisData>();
        audioData->durationMs = 2000;
        audioData->sampleRate = 16000;
        audioData->peaksPerSecond = 200;
        audioData->peakMin.assign(400, -0.3f);
        audioData->peakMax.assign(400, 0.3f);
        auto pcm = std::make_shared<std::vector<int16_t>>(32000, 0);
        for (size_t s = 0; s < pcm->size(); ++s) {
            (*pcm)[s] = static_cast<int16_t>(std::lround(std::sin(static_cast<double>(s) * 0.1) * 16000.0));
        }
        audioData->scrubPcm16 = pcm;
        canvas->setAudioAnalysis(audioData);
        canvas->setViewStartSeconds(0.0);
        canvas->setPixelsPerSecond(600.0);
        QVERIFY(!canvas->grab().isNull());
        canvas->setPixelsPerSecond(24000.0);
        QVERIFY(!canvas->grab().isNull());
    }
};

QTEST_MAIN(TestUiShell)
#include "test_ui_shell.moc"

#include "core/AssDocument.hpp"
#include "ui/MainWindow.hpp"

#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace aegicut::ui;
using namespace aegicut::core;

class TestUiShell : public QObject {
    Q_OBJECT

private slots:
    void testMainWindowBootAndQssResource() {
        const QString qss = loadPremiereDarkStyleSheet();
        QVERIFY(qss.size() > 500);
        QVERIFY(qss.contains(QStringLiteral("#2D8CEB")));

        MainWindow win;
        win.show();
        QVERIFY(win.isVisible());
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
        script.reserve(10500 * 64);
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

        // Karaoke Tap Mode on clip 0 ("Fukeba ao arashi" -> 8 syllables)
        win.selectRow(0);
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
};

QTEST_MAIN(TestUiShell)
#include "test_ui_shell.moc"

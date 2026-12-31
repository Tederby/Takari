#include "core/AssDocument.hpp"
#include "core/FrameTimeIndex.hpp"
#include "core/KaraokeFxEngine.hpp"
#include "core/KeyframeEngine.hpp"
#include "core/QcAnalyzer.hpp"
#include "core/ResampleEngine.hpp"
#include "core/SelectAndSort.hpp"
#include "core/SubtitleFormats.hpp"
#include "core/SyncEngine.hpp"
#include "core/TimingProcessor.hpp"

#include <gtest/gtest.h>

#include <chrono>

using namespace aegicut::core;

TEST(AssDocumentStylesTest, CrudRenameDuplicateRemove) {
    auto doc = AssDocument::createDefault();
    ASSERT_EQ(doc.styles().size(), 1u);

    const auto dupIdx = doc.duplicateStyle(0, "Signs");
    ASSERT_TRUE(dupIdx.has_value());
    EXPECT_EQ(doc.styles().size(), 2u);
    EXPECT_EQ(doc.styles()[*dupIdx].name, "Signs");

    AssStyle edited = doc.styles()[*dupIdx];
    edited.fontName = "Montserrat";
    edited.fontSize = 62.0;
    EXPECT_TRUE(doc.setStyle(*dupIdx, edited));
    ASSERT_NE(doc.findStyle("Signs"), nullptr);
    EXPECT_EQ(doc.findStyle("Signs")->fontName, "Montserrat");

    AssEvent ev = doc.eventAt(0);
    ev.style = "Signs";
    doc.setEvent(0, ev);

    EXPECT_TRUE(doc.renameStyle(*dupIdx, "OP_Signs", true));
    EXPECT_EQ(doc.eventAt(0).style, "OP_Signs");
    EXPECT_NE(doc.findStyle("OP_Signs"), nullptr);
    EXPECT_EQ(doc.findStyle("Signs"), nullptr);

    const auto reparsed = AssDocument::parse(doc.serialize());
    ASSERT_EQ(reparsed.styles().size(), 2u);
    EXPECT_EQ(reparsed.styles()[1].name, "OP_Signs");
    EXPECT_EQ(reparsed.styles()[1].fontName, "Montserrat");

    EXPECT_TRUE(doc.removeStyle(*dupIdx));
    EXPECT_EQ(doc.styles().size(), 1u);
}

TEST(TimingProcessorTest, ShiftTimesAndThreeStagePostProcessor) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.start = AssTime(1000);
    ev0.end = AssTime(3000);
    ev0.text = "Line A";
    doc.setEvent(0, ev0);

    AssEvent ev1 = ev0;
    ev1.start = AssTime(3200); // 200ms gap
    ev1.end = AssTime(5100);
    ev1.text = "Line B";
    doc.insertEvent(1, ev1);

    // Shift +500ms on all rows
    ShiftTimesOptions shiftOpt;
    shiftOpt.deltaMs = 500;
    const auto shiftRes = applyShiftTimes(doc, shiftOpt);
    EXPECT_EQ(shiftRes.modifiedLines, 2u);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1500));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(3500));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(3700));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(5600));

    // 3-Stage Post-Processor: lead-in/out + close gap + keyframe snap
    TimingPostProcessOptions pp;
    pp.enableLeadIn = true;
    pp.leadInMs = 80;
    pp.enableLeadOut = true;
    pp.leadOutMs = 100;
    pp.enableAdjacentBias = true;
    pp.adjacentThresholdMs = 300;
    pp.adjacentBias = 0.8;
    pp.enableKeyframeSnap = true;
    pp.kfStartsBeforeMs = 150;
    pp.kfStartsAfterMs = 150;
    pp.kfEndsBeforeMs = 200;
    pp.kfEndsAfterMs = 200;

    // Keyframe at 5700ms should snap Line B end (5700ms after lead-out -> exact match, or kf at 5650ms snaps!)
    const auto ppRes = applyTimingPostProcess(doc, pp, {1400, 5650});
    EXPECT_GT(ppRes.modifiedLines, 0u);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1400)); // 1500-80=1420 -> snapped to KF 1400
    EXPECT_EQ(doc.eventAt(0).end, doc.eventAt(1).start); // gap closed continuously without overlap
    EXPECT_EQ(doc.eventAt(1).end, AssTime(5650)); // snapped to KF 5650
}

TEST(ResampleEngineTest, RescalesPlayResStylesAndEventCoords) {
    auto doc = AssDocument::createDefault();
    doc.setScriptInfo("PlayResX", "1280");
    doc.setScriptInfo("PlayResY", "720");
    auto ev0 = doc.eventAt(0);
    ev0.text = "{\\pos(640,360)\\fs40\\bord2}Sign";
    doc.setEvent(0, ev0);

    ResampleOptions opt;
    opt.targetWidth = 1920;
    opt.targetHeight = 1080;
    const auto res = resampleDocumentResolution(doc, opt);
    ASSERT_TRUE(res.changed);
    EXPECT_EQ(doc.scriptInfo("PlayResX").value_or(""), "1920");
    EXPECT_EQ(doc.scriptInfo("PlayResY").value_or(""), "1080");
    EXPECT_NEAR(doc.styles()[0].fontSize, 72.0, 0.2); // 48 * 1.5
    EXPECT_NE(doc.eventAt(0).text.find("\\pos(960,540)"), std::string::npos);
    EXPECT_NE(doc.eventAt(0).text.find("\\fs60"), std::string::npos);
}

TEST(QcAnalyzerTest, DetectsIssuesAndAppliesSafeCleanups) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.start = AssTime(1000);
    ev0.end = AssTime(1400); // 400ms too short + high CPS + outer space + undefined style
    ev0.style = "MissingStyle";
    ev0.text = " Very fast subtitle line with extra spaces ";
    doc.setEvent(0, ev0);

    AssEvent ev1;
    ev1.start = AssTime(1200); // overlaps ev0
    ev1.end = AssTime(3000);
    ev1.style = "Default";
    ev1.text = "{\\an8Unclosed brace";
    doc.insertEvent(1, ev1);

    const auto report = analyzeDocumentQc(doc);
    EXPECT_GE(report.errorCount, 2u); // UndefinedStyle + UnclosedBrace
    EXPECT_GE(report.warningCount, 3u); // HighCps + TooShort + SameLayerOverlap

    const auto cleaned = applySafeQcCleanups(doc, false);
    EXPECT_TRUE(cleaned.anyChanged());
    EXPECT_EQ(doc.eventAt(0).text.front(), 'V');
    EXPECT_EQ(doc.eventAt(0).text.back(), 's');
}

TEST(SubtitleFormatsTest, SrtVttYttAndPlainText) {
    const std::string srt =
        "1\n00:00:01,500 --> 00:00:04,250\n<i>Hello</i> World\nSecond Line\n\n"
        "2\n00:00:05,000 --> 00:00:07,000\nNext line\n";
    const auto doc = importFromSrt(srt);
    ASSERT_EQ(doc.eventCount(), 2u);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1500));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(4250));
    EXPECT_EQ(doc.eventAt(0).text, "{\\i1}Hello{\\i0} World\\NSecond Line");

    const std::string outSrt = exportToSrt(doc);
    EXPECT_NE(outSrt.find("00:00:01,500 --> 00:00:04,250"), std::string::npos);
    EXPECT_NE(outSrt.find("Hello World\nSecond Line"), std::string::npos);

    const std::string outVtt = exportToVtt(doc);
    EXPECT_NE(outVtt.find("WEBVTT"), std::string::npos);
    EXPECT_NE(outVtt.find("00:00:01.500 --> 00:00:04.250"), std::string::npos);

    const std::string outYtt = exportToYouTubeYtt(doc);
    EXPECT_NE(outYtt.find("<timedtext format=\"3\">"), std::string::npos);
    EXPECT_NE(outYtt.find("t=\"1500\" d=\"2750\""), std::string::npos);

    const auto txtDoc = importFromPlainText("Line One\n\nLine Two\n", 2500, 100);
    ASSERT_EQ(txtDoc.eventCount(), 2u);
    EXPECT_EQ(txtDoc.eventAt(0).start, AssTime(0));
    EXPECT_EQ(txtDoc.eventAt(0).end, AssTime(2500));
    EXPECT_EQ(txtDoc.eventAt(1).start, AssTime(2600));
}

TEST(KaraokeFxEngineTest, NonDestructiveGenerationRevertAndSignAnimations) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.start = AssTime(1000);
    ev0.end = AssTime(4000);
    ev0.text = "{\\kf40}Fu{\\kf30}ke{\\kf35}ba";
    doc.setEvent(0, ev0);

    KaraokeFxConfig cfg;
    cfg.preset = KaraokeFxPreset::FansubPopBounce;
    const auto fxRes = generateKaraokeFx(doc, {}, cfg);
    ASSERT_TRUE(fxRes.changed);
    EXPECT_EQ(fxRes.sourceLinesProcessed, 1u);
    EXPECT_EQ(fxRes.fxLinesGenerated, 3u);
    EXPECT_EQ(doc.eventAt(0).type, AssEventType::Comment);
    EXPECT_EQ(doc.eventAt(0).effect, "karaoke");
    EXPECT_EQ(doc.eventAt(1).effect, "takari-fx");
    EXPECT_NE(doc.eventAt(1).text.find("\\t("), std::string::npos);

    // Reverting removes all takari-fx lines and restores original karaoke line to Dialogue verbatim
    const size_t reverted = revertKaraokeFx(doc);
    EXPECT_GT(reverted, 0u);
    ASSERT_EQ(doc.eventCount(), 1u);
    EXPECT_EQ(doc.eventAt(0).type, AssEventType::Dialogue);
    EXPECT_EQ(doc.eventAt(0).text, "{\\kf40}Fu{\\kf30}ke{\\kf35}ba");

    // Sign animation preset
    AssEvent signEv;
    signEv.start = AssTime(0);
    signEv.end = AssTime(3000);
    signEv.text = "Episode 1";
    EXPECT_TRUE(applySignAnimationPreset(signEv, SignAnimationPreset::PopIn, 1920, 1080));
    EXPECT_NE(signEv.text.find("\\fscx108"), std::string::npos);
    EXPECT_NE(signEv.text.find("\\fad("), std::string::npos);
}

TEST(OverrideTagVisualTest, MoveOriginRectClipAndDefaultAnchor) {
    auto rt = AssRichText::parse("{\\pos(100,200)}Visual Sign");
    rt.setMove(AssMove{100.0, 200.0, 300.0, 400.0, 50, 500});
    EXPECT_FALSE(rt.pos().has_value());
    const auto m = rt.move();
    ASSERT_TRUE(m.has_value());
    EXPECT_DOUBLE_EQ(m->x1, 100.0);
    EXPECT_DOUBLE_EQ(m->y2, 400.0);
    ASSERT_TRUE(m->t1.has_value());
    EXPECT_EQ(*m->t1, 50);
    EXPECT_EQ(*m->t2, 500);

    rt.setOrigin(640.0, 360.0);
    const auto org = rt.origin();
    ASSERT_TRUE(org.has_value());
    EXPECT_DOUBLE_EQ(org->first, 640.0);
    EXPECT_DOUBLE_EQ(org->second, 360.0);

    rt.setRectClip(500.0, 400.0, 100.0, 50.0, true);
    const auto clip = rt.rectClip();
    ASSERT_TRUE(clip.has_value());
    EXPECT_TRUE(clip->inverse);
    EXPECT_DOUBLE_EQ(clip->x1, 100.0);
    EXPECT_DOUBLE_EQ(clip->y1, 50.0);
    EXPECT_DOUBLE_EQ(clip->x2, 500.0);
    EXPECT_DOUBLE_EQ(clip->y2, 400.0);
    EXPECT_NE(rt.serialize().find("\\iclip(100,50,500,400)"), std::string::npos);

    rt.clearRectClip();
    EXPECT_FALSE(rt.rectClip().has_value());

    const auto anchorTopCenter = defaultAnchorPosition(8, 1920, 1080, 20, 20, 30);
    EXPECT_DOUBLE_EQ(anchorTopCenter.first, 960.0);
    EXPECT_DOUBLE_EQ(anchorTopCenter.second, 30.0);
}

TEST(OverrideTagDedupeTest, DuplicateTagsAliasPrecedenceAndUnknownPrefixGuard) {
    // Unknown alphabetic tag \unknown42 must NOT be clobbered by setUnderline (\u)
    auto rtUnknown = AssRichText::parse("{\\unknown42\\bord2\\bord5}Hello");
    EXPECT_DOUBLE_EQ(rtUnknown.border().value_or(0.0), 5.0);
    rtUnknown.setBorder(3.0);
    EXPECT_DOUBLE_EQ(rtUnknown.border().value_or(0.0), 3.0);
    rtUnknown.setUnderline(true);
    const std::string ser = rtUnknown.serialize();
    EXPECT_NE(ser.find("\\unknown42"), std::string::npos);
    EXPECT_NE(ser.find("\\bord3"), std::string::npos);
    EXPECT_EQ(ser.find("\\bord2"), std::string::npos);
    EXPECT_EQ(ser.find("\\bord5"), std::string::npos);

    // Alias precedence: last tag wins (\1c followed by \c), and setPrimaryColor removes stale \c
    auto rtColor = AssRichText::parse("{\\1c&H0000FF&\\c&H00FF00&}Alias");
    const auto col = rtColor.primaryColor();
    ASSERT_TRUE(col.has_value());
    EXPECT_EQ(col->g, 255);
    EXPECT_EQ(col->r, 0);
    rtColor.setPrimaryColor(AssColor{0, 0, 255, 0});
    EXPECT_EQ(rtColor.serialize().find("\\c&"), std::string::npos);
    EXPECT_NE(rtColor.serialize().find("\\1c&HFF0000&"), std::string::npos);
}

TEST(KeyframeEngineTest, EasingCompilationRoundTripAndRawTransformImport) {
    AssEvent ev;
    ev.start = AssTime(1000);
    ev.end = AssTime(3000);
    ev.text = "{\\an5\\pos(960,540)}Animated Sign";

    KeyframeTrack scaleTrack;
    scaleTrack.property = KeyframeProperty::ScaleUniform;
    scaleTrack.points = {
        KeyframePoint{0, 80.0, KeyframeEasing::EaseInOut, 1.0},
        KeyframePoint{1000, 120.0, KeyframeEasing::Overshoot, 1.0},
        KeyframePoint{2000, 100.0, KeyframeEasing::Linear, 1.0}
    };

    ASSERT_TRUE(applyKeyframeTracksToEvent(ev, {scaleTrack}, 1920, 1080));
    EXPECT_NE(ev.text.find("\\fscx80"), std::string::npos);
    EXPECT_NE(ev.text.find("\\t(0,500,2,\\fscx100\\fscy100)"), std::string::npos);
    EXPECT_NE(ev.text.find("\\t(500,1000,0.5,\\fscx120\\fscy120)"), std::string::npos);
    EXPECT_NE(ev.text.find("takari:kf:"), std::string::npos);

    // Round-trip extraction preserves exact easing modes & keyframe values
    const auto extracted = extractKeyframeTracksFromEvent(ev);
    ASSERT_EQ(extracted.size(), 1u);
    EXPECT_EQ(extracted[0].property, KeyframeProperty::ScaleUniform);
    ASSERT_EQ(extracted[0].points.size(), 3u);
    EXPECT_EQ(extracted[0].points[0].easing, KeyframeEasing::EaseInOut);
    EXPECT_EQ(extracted[0].points[1].easing, KeyframeEasing::Overshoot);
    EXPECT_NEAR(evaluateKeyframeTrack(extracted[0], 500), 100.0, 0.5);

    // Raw \t(...) import without metadata
    AssEvent handEv;
    handEv.start = AssTime(0);
    handEv.end = AssTime(2000);
    handEv.text = "{\\blur8\\t(0,600,0.5,\\blur0.5)}Hand Written";
    const auto imported = extractKeyframeTracksFromEvent(handEv);
    ASSERT_EQ(imported.size(), 1u);
    EXPECT_EQ(imported[0].property, KeyframeProperty::Blur);
    ASSERT_EQ(imported[0].points.size(), 2u);
    EXPECT_DOUBLE_EQ(imported[0].points[0].value, 8.0);
    EXPECT_DOUBLE_EQ(imported[0].points[1].value, 0.5);
    EXPECT_NEAR(imported[0].points[0].accel, 0.5, 0.01);

    EXPECT_TRUE(clearKeyframesFromEvent(ev));
    EXPECT_EQ(ev.text.find("\\t("), std::string::npos);
    EXPECT_EQ(ev.text.find("takari:kf:"), std::string::npos);
}

TEST(SubtitleFormatsTest, BroadFormatImportExportVttSbvSubLrcTtml) {
    // 1. WebVTT import with short MM:SS.mmm & NOTE skip & cue settings
    const std::string vtt =
        "WEBVTT\n\n"
        "NOTE comment block\n\n"
        "00:01.250 --> 00:03.500 align:middle\n"
        "<i>Hello</i> VTT\n\n";
    const auto vttDoc = importFromVtt(vtt);
    ASSERT_EQ(vttDoc.eventCount(), 1u);
    EXPECT_EQ(vttDoc.eventAt(0).start.milliseconds(), 1250);
    EXPECT_EQ(vttDoc.eventAt(0).end.milliseconds(), 3500);
    EXPECT_EQ(vttDoc.eventAt(0).text, "{\\i1}Hello{\\i0} VTT");

    // 2. YouTube SBV round-trip
    const std::string sbvOut = exportToSbv(vttDoc);
    EXPECT_NE(sbvOut.find("00:00:01.250,00:00:03.500"), std::string::npos);
    const auto sbvDoc = importFromSbv(sbvOut);
    ASSERT_EQ(sbvDoc.eventCount(), 1u);
    EXPECT_EQ(sbvDoc.eventAt(0).start.milliseconds(), 1250);

    // 3. MicroDVD .sub import with embedded FPS header
    const std::string microSub = "{1}{1}25.000\n{25}{75}Line 1|Line 2\n";
    const auto subDoc = importFromMicroDvdSub(microSub);
    ASSERT_EQ(subDoc.eventCount(), 1u);
    EXPECT_EQ(subDoc.eventAt(0).start.milliseconds(), 1000);
    EXPECT_EQ(subDoc.eventAt(0).end.milliseconds(), 3000);
    EXPECT_EQ(subDoc.eventAt(0).text, "Line 1\\NLine 2");

    // 4. Enhanced LRC karaoke import -> ASS \kf & export back to LRC
    const std::string lrc =
        "[ti:Demo Song]\n"
        "[00:01.00]<00:01.00>Fu<00:01.30>ke<00:01.60>ba\n"
        "[00:02.00]Next Line\n";
    const auto lrcDoc = importFromLrc(lrc);
    ASSERT_EQ(lrcDoc.eventCount(), 2u);
    EXPECT_NE(lrcDoc.eventAt(0).text.find("\\kf30}Fu"), std::string::npos);
    const std::string lrcOut = exportToLrc(lrcDoc, true);
    EXPECT_NE(lrcOut.find("[00:01.00]<00:01.00>Fu"), std::string::npos);

    // 5. TTML / DFXP round-trip
    const std::string ttmlOut = exportToTtml(vttDoc);
    EXPECT_NE(ttmlOut.find("<p begin=\"00:00:01.250\" end=\"00:00:03.500\">"), std::string::npos);
    const auto ttmlDoc = importFromTtml(ttmlOut);
    ASSERT_EQ(ttmlDoc.eventCount(), 1u);
    EXPECT_EQ(ttmlDoc.eventAt(0).start.milliseconds(), 1250);
    EXPECT_EQ(ttmlDoc.eventAt(0).text, "Hello VTT");

    // 6. Unified extension dispatcher
    const auto autoDoc = importSubtitleByExtension(vtt, "vtt");
    ASSERT_EQ(autoDoc.eventCount(), 1u);
    EXPECT_EQ(autoDoc.eventAt(0).start.milliseconds(), 1250);
}

TEST(QcAndFormatOverhaulRegression, SubMillisecondParsingAndQcProfilesAndVectorExemption) {
    // 1. Sub-100ms leading-zero fractional parsing (e.g. .005 must be 5ms, not 500ms)
    const std::string vtt =
        "WEBVTT\n\n"
        "00:01.005 --> 00:02.050\n"
        "Tiny ms\n\n";
    const auto vttDoc = importFromVtt(vtt);
    ASSERT_EQ(vttDoc.eventCount(), 1u);
    EXPECT_EQ(vttDoc.eventAt(0).start.milliseconds(), 1005);
    EXPECT_EQ(vttDoc.eventAt(0).end.milliseconds(), 2050);

    // 2. QcAnalyzer: \p1 vector drawing exempt from CPS/CPL, nested overlap caught, Netflix HighCpl & ShortGap
    AssDocument doc = AssDocument::createDefault();
    // Row 0: Vector drawing (should NOT trigger HighCps or HighCpl)
    AssEvent vec;
    vec.start = AssTime(0);
    vec.end = AssTime(1000);
    vec.text = "{\\p1}m 0 0 l 100 0 100 100 0 100 m 10 10 l 90 10 90 90 10 90{\\p0}";
    doc.setEvent(0, vec);

    // Row 1: Wide line (50 chars > Netflix 42 CPL) spanning 1000..6000
    AssEvent longSpan;
    longSpan.start = AssTime(1000);
    longSpan.end = AssTime(6000);
    longSpan.text = "This subtitle line intentionally exceeds forty two characters.";
    doc.insertEvent(doc.eventCount(), longSpan);

    // Row 2: Short line inside Row 1 (1500..2500) -> overlaps Row 1
    AssEvent nestedA;
    nestedA.start = AssTime(1500);
    nestedA.end = AssTime(2500);
    nestedA.text = "Nested A";
    doc.insertEvent(doc.eventCount(), nestedA);

    // Row 3: Starts at 3000..3500 -> does not overlap Row 2, MUST still catch nested overlap with Row 1
    AssEvent nestedB;
    nestedB.start = AssTime(3000);
    nestedB.end = AssTime(3500);
    nestedB.text = "Nested B";
    doc.insertEvent(doc.eventCount(), nestedB);

    // Row 4: Starts 40ms after Row 1 ends (6040..8000) -> Netflix ShortGap (< 83ms)
    AssEvent tightGap;
    tightGap.start = AssTime(6040);
    tightGap.end = AssTime(8000);
    tightGap.text = "Tight gap line";
    doc.insertEvent(doc.eventCount(), tightGap);

    const auto report = analyzeDocumentQc(doc, qcThresholdsForProfile(QcProfile::Netflix));
    bool sawVectorIssue = false;
    bool sawHighCpl = false;
    bool sawNestedBOverlap = false;
    bool sawShortGap = false;
    for (const auto& issue : report.issues) {
        if (issue.row == 0 && (issue.category == QcCategory::HighCps || issue.category == QcCategory::HighCpl)) {
            sawVectorIssue = true;
        }
        if (issue.row == 1 && issue.category == QcCategory::HighCpl) {
            sawHighCpl = true;
        }
        if (issue.row == 3 && issue.category == QcCategory::SameLayerOverlap) {
            sawNestedBOverlap = true;
        }
        if (issue.row == 4 && issue.category == QcCategory::ShortGap) {
            sawShortGap = true;
        }
    }
    EXPECT_FALSE(sawVectorIssue);
    EXPECT_TRUE(sawHighCpl);
    EXPECT_TRUE(sawNestedBOverlap);
    EXPECT_TRUE(sawShortGap);
}

TEST(QcAnalyzerTest, ApplySafeQcCleanupsFiveThousandLinesFastAndCorrect) {
    AssDocument doc = AssDocument::createDefault();
    doc.removeEvent(0);

    constexpr size_t kTotalLines = 5000;
    size_t expectedFixed = 0;
    size_t expectedRemoved = 0;
    for (size_t i = 0; i < kTotalLines; ++i) {
        AssEvent ev;
        ev.layer = static_cast<int>(i % 3);
        const int64_t startMs = static_cast<int64_t>(i) * 500;
        ev.start = AssTime(startMs);
        if (i % 10 == 0) {
            // Zero duration -> should be clamped/repaired using next same-layer start (startMs + 1500 -> +1000)
            ev.end = AssTime(startMs);
            ++expectedFixed;
        } else {
            ev.end = AssTime(startMs + 400);
        }
        if (i % 25 == 0) {
            ev.text = "   ";
            ++expectedRemoved;
        } else if (i % 7 == 0) {
            ev.text = "{\\an2}  Trim me  ";
        } else {
            ev.text = "Line content";
        }
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto fix = applySafeQcCleanups(doc, true);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    EXPECT_EQ(fix.fixedDurations, expectedFixed);
    EXPECT_EQ(fix.removedEmpty, expectedRemoved);
    EXPECT_EQ(doc.eventCount(), kTotalLines - expectedRemoved);
    EXPECT_GT(fix.trimmedSpaces, 0u);
    EXPECT_LT(elapsedMs, 2000) << "applySafeQcCleanups took too long: " << elapsedMs << " ms";

    // Remaining events must all have strictly positive duration
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        EXPECT_GT(doc.eventAt(i).end.milliseconds(), doc.eventAt(i).start.milliseconds());
    }
}

// ============================================================================
// WO-07 Tests: SyncEngine, Expanded QcAnalyzer, Full ResampleEngine, SelectAndSort
// ============================================================================

TEST(SyncEngineTest, TwoPointAndMultiPointSync) {
    auto doc = AssDocument::createDefault();
    AssEvent ev0 = doc.eventAt(0);
    ev0.start = AssTime(1000);
    ev0.end = AssTime(2000);
    doc.setEvent(0, ev0);

    AssEvent ev1 = ev0;
    ev1.start = AssTime(3000);
    ev1.end = AssTime(5000);
    doc.insertEvent(1, ev1);

    // 2-point: (1000 -> 2000), (5000 -> 10000) => slope = 2.0, t' = 2*t
    const auto res2 = applyTwoPointSync(doc, SyncAnchor{1000, 2000}, SyncAnchor{5000, 10000});
    ASSERT_TRUE(res2.changed);
    EXPECT_EQ(res2.modifiedLines, 2u);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(2000));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(4000));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(6000));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(10000));

    // Multi-point piecewise with extrapolation
    auto doc2 = AssDocument::createDefault();
    doc2.removeEvent(0);
    auto addEv = [&](int64_t s, int64_t e) {
        AssEvent ev;
        ev.start = AssTime(s);
        ev.end = AssTime(e);
        ev.text = "Line";
        doc2.insertEvent(doc2.eventCount(), ev);
    };
    addEv(500, 1000);   // before first anchor (1000->1000, 2000->3000 => slope 2 => 500->0)
    addEv(1500, 2500);  // 1500 in [1000,2000] -> 2000; 2500 in [2000,4000] (slope 1) -> 3500
    addEv(5000, 6000);  // after last anchor (2000->3000, 4000->5000 => slope 1 => 5000->6000, 6000->7000)

    const auto resM = applyMultiPointSync(doc2, {
        SyncAnchor{4000, 5000},
        SyncAnchor{1000, 1000},
        SyncAnchor{2000, 3000}
    });
    ASSERT_TRUE(resM.changed);
    EXPECT_EQ(doc2.eventAt(0).start, AssTime(0));
    EXPECT_EQ(doc2.eventAt(0).end, AssTime(1000));
    EXPECT_EQ(doc2.eventAt(1).start, AssTime(2000));
    EXPECT_EQ(doc2.eventAt(1).end, AssTime(3500));
    EXPECT_EQ(doc2.eventAt(2).start, AssTime(6000));
    EXPECT_EQ(doc2.eventAt(2).end, AssTime(7000));
}

TEST(SyncEngineTest, BridgeGapsAndDurationMinGapEnforcer) {
    auto doc = AssDocument::createDefault();
    doc.removeEvent(0);
    auto addEv = [&](int64_t s, int64_t e, int layer = 0) {
        AssEvent ev;
        ev.layer = layer;
        ev.start = AssTime(s);
        ev.end = AssTime(e);
        ev.text = "Line";
        doc.insertEvent(doc.eventCount(), ev);
    };
    addEv(1000, 2000);
    addEv(2400, 2600); // 400ms gap, 200ms short duration
    addEv(2650, 12000); // 50ms gap, 9350ms too long

    BridgeGapsOptions bg;
    bg.maxGapMs = 500;
    bg.minGapMs = 100;
    bg.percentSplit = 50.0;
    const auto bgRes = bridgeGaps(doc, bg);
    ASSERT_TRUE(bgRes.changed);
    // fillable = 400 - 100 = 300 -> +150 on ev0.end (2150), -150 on ev1.start (2250)
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2150));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(2250));
    EXPECT_EQ(doc.eventAt(1).start.milliseconds() - doc.eventAt(0).end.milliseconds(), 100);

    // Enforce duration & min gap
    DurationEnforceOptions de;
    de.minDurationMs = 700;
    de.maxDurationMs = 7000;
    de.minGapMs = 100;
    const auto deRes = enforceDurationAndMinGap(doc, de);
    ASSERT_TRUE(deRes.changed);
    EXPECT_LE(doc.eventAt(1).end.milliseconds(), doc.eventAt(2).start.milliseconds() - 100);
    EXPECT_EQ(doc.eventAt(2).end.milliseconds() - doc.eventAt(2).start.milliseconds(), 7000);
}

TEST(SyncEngineTest, FrameSnapAndFpsSpeedScaling) {
    auto doc = AssDocument::createDefault();
    AssEvent ev0 = doc.eventAt(0);
    ev0.start = AssTime(1010);
    ev0.end = AssTime(2030);
    doc.setEvent(0, ev0);

    FrameTimeIndex idx({1000, 1042, 1083, 2000, 2042, 2083});
    const auto snapRes = snapEventsToFrames(doc, idx);
    ASSERT_TRUE(snapRes.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1000));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2042));

    // FPS conversion with anchor at 1000ms: 25 -> 24 (ratio 25/24)
    auto doc2 = AssDocument::createDefault();
    AssEvent e2 = doc2.eventAt(0);
    e2.start = AssTime(1000);
    e2.end = AssTime(3400);
    doc2.setEvent(0, e2);

    const auto fpsRes = changeDocumentFps(doc2, 25.0, 24.0, 1000);
    ASSERT_TRUE(fpsRes.changed);
    EXPECT_EQ(doc2.eventAt(0).start, AssTime(1000));
    EXPECT_EQ(doc2.eventAt(0).end, AssTime(3500));

    // Speed 200% around anchor 1000ms
    const auto spdRes = scaleDocumentSpeed(doc2, 200.0, 1000);
    ASSERT_TRUE(spdRes.changed);
    EXPECT_EQ(doc2.eventAt(0).start, AssTime(1000));
    EXPECT_EQ(doc2.eventAt(0).end, AssTime(6000));
}

TEST(QcAnalyzerTest, WpmPixelWidthHelpersAndFixSingleIssue) {
    auto doc = AssDocument::createDefault();
    doc.removeEvent(0);

    AssEvent fast;
    fast.start = AssTime(0);
    fast.end = AssTime(1000); // 6 words in 1s = 360 WPM
    fast.text = "One two three four five six";
    doc.insertEvent(0, fast);

    AssEvent longLine;
    longLine.start = AssTime(2000);
    longLine.end = AssTime(5000);
    longLine.text = "{\\an2}This is a very long subtitle line that should wrap cleanly";
    doc.insertEvent(1, longLine);

    QcOptions opts;
    opts.thresholds.maxWpm = 180.0;
    opts.thresholds.maxCpl = 35;
    opts.thresholds.maxLineWidthPx = 400;
    opts.measureLineWidthPx = [](std::string_view line, const AssStyle&) {
        return static_cast<double>(line.size()) * 12.0;
    };

    const auto report = analyzeDocumentQc(doc, opts);
    EXPECT_GT(report.peakWpm, 300.0);
    bool sawWpm = false;
    bool sawPxWidth = false;
    bool sawCpl = false;
    for (const auto& iss : report.issues) {
        if (iss.row == 0 && iss.category == QcCategory::HighWpm) sawWpm = true;
        if (iss.row == 1 && iss.category == QcCategory::LineWidthPxExceeded) sawPxWidth = true;
        if (iss.row == 1 && iss.category == QcCategory::HighCpl) sawCpl = true;
    }
    EXPECT_TRUE(sawWpm);
    EXPECT_TRUE(sawPxWidth);
    EXPECT_TRUE(sawCpl);

    // Null pixel-width callback must be safely skipped
    QcOptions nullCbOpts = opts;
    nullCbOpts.measureLineWidthPx = nullptr;
    const auto reportNoCb = analyzeDocumentQc(doc, nullCbOpts);
    for (const auto& iss : reportNoCb.issues) {
        EXPECT_NE(iss.category, QcCategory::LineWidthPxExceeded);
    }

    // Text helpers
    EXPECT_EQ(unbreakLine("{\\an8}Hello\\Nworld"), "{\\an8}Hello world");
    const std::string balanced = autoBalanceLineBreaks("{\\an2}One two three four five six seven eight", 20);
    EXPECT_TRUE(balanced.starts_with("{\\an2}"));
    EXPECT_NE(balanced.find("\\N"), std::string::npos);

    EXPECT_EQ(stripHearingImpairedTags("{\\i1}[music] JOHN: Hello there (laughs)"), "{\\i1}Hello there");
    EXPECT_EQ(fixDialogueDashes("{\\an2}-Hello\\N--  World"), "{\\an2}- Hello\\N- World");

    // 1-click fixSingleIssue: UndefinedStyle, TooShort, TooLong, SameLayerOverlap, EmptyDialogue, HighCpl
    auto fixDoc = AssDocument::createDefault();
    fixDoc.removeEvent(0);
    AssEvent eOverlap1;
    eOverlap1.start = AssTime(1000);
    eOverlap1.end = AssTime(2500);
    eOverlap1.text = "First";
    fixDoc.insertEvent(0, eOverlap1);

    AssEvent eOverlap2;
    eOverlap2.start = AssTime(2000);
    eOverlap2.end = AssTime(2200);
    eOverlap2.style = "NoSuchStyle";
    eOverlap2.text = "This is a deliberately long line that needs to be wrapped into two lines";
    fixDoc.insertEvent(1, eOverlap2);

    AssEvent eEmpty;
    eEmpty.start = AssTime(4000);
    eEmpty.end = AssTime(5000);
    eEmpty.text = "   ";
    fixDoc.insertEvent(2, eEmpty);

    QcOptions fixOpts;
    fixOpts.thresholds.minDurationMs = 700;
    fixOpts.thresholds.maxDurationMs = 1500;
    fixOpts.thresholds.minGapMs = 100;
    fixOpts.thresholds.maxCpl = 40;

    EXPECT_TRUE(fixSingleIssue(fixDoc, QcIssue{1, 2000, QcSeverity::Warning, QcCategory::SameLayerOverlap, "", ""}, fixOpts));
    EXPECT_EQ(fixDoc.eventAt(0).end, AssTime(1900));

    EXPECT_TRUE(fixSingleIssue(fixDoc, QcIssue{1, 2000, QcSeverity::Error, QcCategory::UndefinedStyle, "", ""}, fixOpts));
    EXPECT_EQ(fixDoc.eventAt(1).style, "Default");

    EXPECT_TRUE(fixSingleIssue(fixDoc, QcIssue{1, 2000, QcSeverity::Warning, QcCategory::TooShort, "", ""}, fixOpts));
    EXPECT_EQ(fixDoc.eventAt(1).end, AssTime(2700));

    EXPECT_TRUE(fixSingleIssue(fixDoc, QcIssue{1, 2000, QcSeverity::Warning, QcCategory::HighCpl, "", ""}, fixOpts));
    EXPECT_NE(fixDoc.eventAt(1).text.find("\\N"), std::string::npos);

    EXPECT_TRUE(fixSingleIssue(fixDoc, QcIssue{2, 4000, QcSeverity::Warning, QcCategory::EmptyDialogue, "", ""}, fixOpts));
    EXPECT_EQ(fixDoc.eventCount(), 2u);
}

TEST(ResampleEngineTest, BordersYCbCrTransformAndVectorDrawing) {
    // 1. AddBorders: 1280x720 (16:9) -> 1280x960 (4:3) => s = 1.0, offsetX = 0, offsetY = 120
    auto doc = AssDocument::createDefault();
    doc.setScriptInfo("PlayResX", "1280");
    doc.setScriptInfo("PlayResY", "720");
    AssEvent ev0 = doc.eventAt(0);
    ev0.text = "{\\pos(640,360)\\t(0,500,\\fs40\\bord2\\clip(100,100,200,200))\\c&H0000FF&}Sign";
    doc.setEvent(0, ev0);

    AssEvent vecEv;
    vecEv.text = "{\\p1}m 10 20 l 30 40 b 50 60 70 80 90 100 c";
    doc.insertEvent(1, vecEv);

    ResampleOptions addOpt;
    addOpt.targetWidth = 1280;
    addOpt.targetHeight = 960;
    addOpt.borderMode = BorderHandlingMode::AddBorders;
    addOpt.sourceMatrix = YCbCrMatrix::Tv601;
    addOpt.targetMatrix = YCbCrMatrix::Tv709;
    const auto resAdd = resampleDocumentResolution(doc, addOpt);
    ASSERT_TRUE(resAdd.changed);
    EXPECT_EQ(doc.scriptInfo("PlayResY").value_or(""), "960");
    EXPECT_EQ(doc.scriptInfo("YCbCr Matrix").value_or(""), "TV.709");
    EXPECT_NE(doc.eventAt(0).text.find("\\pos(640,480)"), std::string::npos); // 360 + 120
    EXPECT_NE(doc.eventAt(0).text.find("\\clip(100,220,200,320)"), std::string::npos); // inside \t(...)
    // Pure red (255,0,0) shifts noticeably from TV.601 -> TV.709
    EXPECT_EQ(doc.eventAt(0).text.find("\\c&H0000FF&"), std::string::npos);

    // 2. RemoveBorders + \p1 vector scaling: 1000x1000 -> 2000x1000 => s = 2.0, offsetX = 0, offsetY = -500
    auto doc2 = AssDocument::createDefault();
    doc2.setScriptInfo("PlayResX", "1000");
    doc2.setScriptInfo("PlayResY", "1000");
    AssEvent e2 = doc2.eventAt(0);
    e2.text = "{\\pos(500,500)\\t(0,200,\\fs20\\bord3)}{\\p1}m 10 20 l 30 40 c";
    doc2.setEvent(0, e2);

    ResampleOptions remOpt;
    remOpt.targetWidth = 2000;
    remOpt.targetHeight = 1000;
    remOpt.borderMode = BorderHandlingMode::RemoveBorders;
    const auto resRem = resampleDocumentResolution(doc2, remOpt);
    ASSERT_TRUE(resRem.changed);
    EXPECT_NE(doc2.eventAt(0).text.find("\\pos(1000,500)"), std::string::npos); // y: 500*2 - 500 = 500
    EXPECT_NE(doc2.eventAt(0).text.find("\\fs40"), std::string::npos);
    EXPECT_NE(doc2.eventAt(0).text.find("\\bord6"), std::string::npos);
    EXPECT_NE(doc2.eventAt(0).text.find("m 20 40 l 60 80 c"), std::string::npos);

    // 3. YCbCr conversion helper sanity
    const AssColor srcRed{255, 0, 0, 0};
    const AssColor dstRed = convertColorMatrix(srcRed, YCbCrMatrix::Tv601, YCbCrMatrix::Tv709);
    EXPECT_NE(dstRed, srcRed);
    const AssColor same = convertColorMatrix(srcRed, YCbCrMatrix::Tv709, YCbCrMatrix::Tv709);
    EXPECT_EQ(same, srcRed);
}

TEST(SelectAndSortTest, MultiKeyStableSortAndSelectionQueries) {
    auto doc = AssDocument::createDefault();
    doc.removeEvent(0);
    auto addEv = [&](int layer, int64_t s, int64_t e, std::string style, std::string actor, std::string text, AssEventType type = AssEventType::Dialogue) {
        AssEvent ev;
        ev.type = type;
        ev.layer = layer;
        ev.start = AssTime(s);
        ev.end = AssTime(e);
        ev.style = std::move(style);
        ev.actor = std::move(actor);
        ev.text = std::move(text);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    };
    addEv(1, 2000, 3000, "Signs", "Alice", "Opening title");
    addEv(0, 3000, 4000, "Default", "Bob", "Hello world");
    addEv(0, 1000, 2500, "Default", "Alice", "First line", AssEventType::Comment);
    addEv(0, 1000, 2000, "Default", "Charlie", "Second tied line");

    sortEvents(doc, {
        SortCriterion{SortKey::Layer, true},
        SortCriterion{SortKey::Start, true},
        SortCriterion{SortKey::Duration, false}
    });
    EXPECT_EQ(doc.eventAt(0).text, "First line");       // Layer 0, start 1000, dur 1500
    EXPECT_EQ(doc.eventAt(1).text, "Second tied line"); // Layer 0, start 1000, dur 1000
    EXPECT_EQ(doc.eventAt(2).text, "Hello world");      // Layer 0, start 3000
    EXPECT_EQ(doc.eventAt(3).text, "Opening title");    // Layer 1

    // Selection queries: Set, Add, Subtract, Intersect, Regex, DialogueOnly
    SelectionQuery q1;
    q1.field = SelectionMatchField::Actor;
    q1.mode = SelectionMatchMode::Exact;
    q1.pattern = "alice";
    q1.caseSensitive = false;
    q1.setOp = SelectionSetOp::Set;
    auto sel = applySelectionQuery(doc, {}, q1);
    ASSERT_EQ(sel.size(), 2u);
    EXPECT_EQ(sel[0], 0u);
    EXPECT_EQ(sel[1], 3u);

    SelectionQuery q2;
    q2.field = SelectionMatchField::Text;
    q2.mode = SelectionMatchMode::Regex;
    q2.pattern = "world|tied";
    q2.setOp = SelectionSetOp::Add;
    sel = applySelectionQuery(doc, sel, q2);
    EXPECT_EQ(sel, (std::vector<size_t>{0u, 1u, 2u, 3u}));

    SelectionQuery q3;
    q3.field = SelectionMatchField::Style;
    q3.mode = SelectionMatchMode::Exact;
    q3.pattern = "Default";
    q3.lineType = SelectionLineTypeFilter::DialogueOnly;
    q3.setOp = SelectionSetOp::Intersect;
    sel = applySelectionQuery(doc, sel, q3);
    EXPECT_EQ(sel, (std::vector<size_t>{1u, 2u}));

    SelectionQuery q4;
    q4.field = SelectionMatchField::Actor;
    q4.mode = SelectionMatchMode::Substring;
    q4.pattern = "Bob";
    q4.setOp = SelectionSetOp::Subtract;
    sel = applySelectionQuery(doc, sel, q4);
    EXPECT_EQ(sel, (std::vector<size_t>{1u}));
}

TEST(FrameTimeIndexTest, FirstAtOrAfterAndLastBeforeBoundarySemantics) {
    // Simulated ~19.2 fps frames around 32.45s boundary (frame 623 at 32448ms, frame 624 at 32500ms)
    FrameTimeIndex idx({32396, 32448, 32500, 32552});
    EXPECT_EQ(idx.frameIndexForTimeMs(32450), 1u); // active frame at 32450 is 32448
    EXPECT_EQ(idx.firstFrameTimeAtOrAfterMs(32450), 32500);
    EXPECT_EQ(idx.lastFrameTimeBeforeMs(32450), 32448);
    // Exact hit on frame timestamp
    EXPECT_EQ(idx.firstFrameTimeAtOrAfterMs(32448), 32448);
    EXPECT_EQ(idx.lastFrameTimeBeforeMs(32448), 32396);
    // Edge clamping
    EXPECT_EQ(idx.firstFrameTimeAtOrAfterMs(40000), 32552);
    EXPECT_EQ(idx.lastFrameTimeBeforeMs(10000), 32396);
}



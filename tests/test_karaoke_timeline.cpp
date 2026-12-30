#include "core/AssDocument.hpp"
#include "core/AudioSyncAnalyzer.hpp"
#include "core/FrameTimeIndex.hpp"
#include "core/KaraokeEngine.hpp"
#include "core/KaraokeFxEngine.hpp"
#include "core/TimelineOps.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace aegicut::core;

namespace {

std::string joinStrings(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& p : parts) {
        out += p;
    }
    return out;
}

} // namespace

TEST(KaraokeEngineTest, AutoSyllabifyYorushikaMatasaburoAndIndonesian) {
    const std::string lyric1 = "Fukeba ao arashi";
    const auto syl1 = autoSyllabify(lyric1);
    const std::vector<std::string> expected1 = {"Fu", "ke", "ba ", "a", "o ", "a", "ra", "shi"};
    EXPECT_EQ(syl1, expected1);
    EXPECT_EQ(joinStrings(syl1), lyric1);

    const std::string lyric2 = "Kotoba mo tobashiteshimae";
    const auto syl2 = autoSyllabify(lyric2);
    const std::vector<std::string> expected2 = {
        "Ko", "to", "ba ", "mo ", "to", "ba", "shi", "te", "shi", "ma", "e"
    };
    EXPECT_EQ(syl2, expected2);
    EXPECT_EQ(joinStrings(syl2), lyric2);

    // Indonesian & nasal coda / digraph check
    const std::string indo = "Bunga bangkit akan pulang";
    const auto sylIndo = autoSyllabify(indo);
    const std::vector<std::string> expectedIndo = {
        "Bu", "nga ", "bang", "kit ", "a", "kan ", "pu", "lang"
    };
    EXPECT_EQ(sylIndo, expectedIndo);
    EXPECT_EQ(joinStrings(sylIndo), indo);

    // Japanese Hiragana with small yoon & sokuon
    const std::string jp = "ちょっとしゃべる";
    const auto sylJp = autoSyllabify(jp);
    const std::vector<std::string> expectedJp = {"ちょっ", "と", "しゃ", "べ", "る"};
    EXPECT_EQ(sylJp, expectedJp);
    EXPECT_EQ(joinStrings(sylJp), jp);
}

TEST(KaraokeEngineTest, LiveTapSessionGeneratesExactCentisecondTagsPreservingLeadingOverrides) {
    const std::string raw = "{\\an2\\pos(960,980)}Fukeba ao";
    const auto syllables = autoSyllabify(AssRichText::parse(raw).plainText());
    ASSERT_EQ(syllables.size(), 5u); // Fu, ke, ba , a, o

    KaraokeTapSession session;
    session.start(raw, syllables, AssTime(1000), AssTime(5000), KaraokeTagType::Kf);
    EXPECT_TRUE(session.isActive());
    EXPECT_FALSE(session.isComplete());

    // Tap each syllable beat while listening
    EXPECT_TRUE(session.tap(AssTime(1200))); // Fu starts at 1.20s
    EXPECT_TRUE(session.tap(AssTime(1400))); // ke starts at 1.40s (Fu = 20cs)
    EXPECT_TRUE(session.tap(AssTime(1650))); // ba starts at 1.65s (ke = 25cs)
    EXPECT_TRUE(session.tap(AssTime(1950))); // a  starts at 1.95s (ba = 30cs)
    EXPECT_TRUE(session.tap(AssTime(2150))); // o  starts at 2.15s (a  = 20cs)

    // Test undo last tap & re-tap
    EXPECT_TRUE(session.undoTap());
    EXPECT_EQ(session.tapCount(), 4u);
    EXPECT_TRUE(session.tap(AssTime(2100))); // a = 15cs

    // Finalize end of final syllable "o" at 2.50s (o = 40cs)
    EXPECT_TRUE(session.finalize(AssTime(2500)));
    EXPECT_TRUE(session.isComplete());
    EXPECT_EQ(session.effectiveStart(), AssTime(1200));
    EXPECT_EQ(session.effectiveEnd(), AssTime(2500));

    const std::string assText = session.buildAssText();
    EXPECT_EQ(assText, "{\\an2\\pos(960,980)\\kf20}Fu{\\kf25}ke{\\kf30}ba {\\kf15}a{\\kf40}o");

    // Round-trip parse back into structured syllables
    const auto parsed = parseKaraokeSyllables(assText);
    ASSERT_EQ(parsed.size(), 5u);
    EXPECT_EQ(parsed[0].text, "Fu");
    EXPECT_EQ(parsed[0].durationCs, 20);
    EXPECT_EQ(parsed[4].text, "o");
    EXPECT_EQ(parsed[4].durationCs, 40);
}

TEST(TimelineOpsTest, LiveCutBracketLeftBracketRightAndCtrlK) {
    auto doc = AssDocument::createDefault();

    // Long stretched clip [0.00s .. 10.00s]
    auto ev0 = doc.eventAt(0);
    ev0.start = AssTime(0);
    ev0.end = AssTime(10000);
    ev0.text = "Long scene subtitle";
    doc.setEvent(0, ev0);

    // 1. Ctrl+K (Add Edit) at 4.00s -> splits into [0..4s] and [4..10s]
    const auto splitRes = splitEventAtTime(doc, 0, AssTime(4000));
    ASSERT_TRUE(splitRes.changed);
    EXPECT_EQ(splitRes.activeRow, 1u);
    ASSERT_EQ(doc.eventCount(), 2u);
    EXPECT_EQ(doc.eventAt(0).end, AssTime(4000));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(4000));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(10000));

    // 2. Make clip 0 overlap into clip 1 ([0..5s] and [4..10s]), then press `[` at 4.50s on clip 1
    // Expect clip 1 start -> 4.50s AND overlapping previous clip 0 end -> 4.50s!
    auto overlap0 = doc.eventAt(0);
    overlap0.end = AssTime(5000);
    doc.setEvent(0, overlap0);

    const auto trimLeftRes = trimStartToTime(doc, 1, AssTime(4500), true);
    ASSERT_TRUE(trimLeftRes.changed);
    EXPECT_EQ(doc.eventAt(0).end, AssTime(4500));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(4500));

    // 3. Press `]` at 7.20s on clip 1 -> cuts right tail cleanly, discarding 7.20s..10.00s
    const auto trimRightRes = trimEndToTime(doc, 1, AssTime(7200));
    ASSERT_TRUE(trimRightRes.changed);
    EXPECT_EQ(doc.eventCount(), 2u);
    EXPECT_EQ(doc.eventAt(1).start, AssTime(4500));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(7200));
}

TEST(TimelineOpsTest, SplitLongClipAtMultipleMarkers) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.start = AssTime(0);
    ev0.end = AssTime(8000);
    ev0.text = "Dialogue";
    doc.setEvent(0, ev0);

    // Unsorted + out-of-range + duplicate markers should be sanitized automatically
    const std::vector<AssTime> markers = {
        AssTime(5000), AssTime(2000), AssTime(2000), AssTime(9500), AssTime(6500)
    };
    const auto res = splitEventAtMarkers(doc, 0, markers);
    ASSERT_TRUE(res.changed);
    ASSERT_EQ(doc.eventCount(), 4u);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(0));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2000));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(2000));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(5000));
    EXPECT_EQ(doc.eventAt(2).start, AssTime(5000));
    EXPECT_EQ(doc.eventAt(2).end, AssTime(6500));
    EXPECT_EQ(doc.eventAt(3).start, AssTime(6500));
    EXPECT_EQ(doc.eventAt(3).end, AssTime(8000));
}

TEST(FrameTimeIndexTest, CfrAndVfrAnimeFrameSteppingAndKeyframes) {
    // 23.976fps CFR (41/42ms MKV rounded intervals)
    std::vector<int64_t> cfrFrames = {0, 42, 83, 125, 167, 209, 250, 292};
    FrameTimeIndex cfr(cfrFrames, {0, 167, 292});
    EXPECT_FALSE(cfr.empty());
    EXPECT_EQ(cfr.frameCount(), 8u);
    EXPECT_FALSE(cfr.isVfr());
    EXPECT_NEAR(cfr.averageFps(), 23.97, 0.2);

    EXPECT_EQ(cfr.frameIndexForTimeMs(0), 0u);
    EXPECT_EQ(cfr.frameIndexForTimeMs(41), 0u);
    EXPECT_EQ(cfr.frameIndexForTimeMs(42), 1u);
    EXPECT_EQ(cfr.frameIndexForTimeMs(150), 3u);
    EXPECT_EQ(cfr.stepFrameTimeMs(42, 1), 83);
    EXPECT_EQ(cfr.stepFrameTimeMs(42, 5), 250);
    EXPECT_EQ(cfr.stepFrameTimeMs(42, -5), 0);
    EXPECT_EQ(cfr.stepFrameTimeMs(250, 10), 292);

    ASSERT_TRUE(cfr.nearestKeyframeMs(100, 1).has_value());
    EXPECT_EQ(*cfr.nearestKeyframeMs(100, 1), 167);
    ASSERT_TRUE(cfr.nearestKeyframeMs(167, -1).has_value());
    EXPECT_EQ(*cfr.nearestKeyframeMs(167, -1), 0);
    ASSERT_TRUE(cfr.nearestKeyframeMs(140, 0).has_value());
    EXPECT_EQ(*cfr.nearestKeyframeMs(140, 0), 167);

    // VFR anime: B-frame unsorted decode order input mixing 23.976p (42ms) & 29.97p (33ms)
    std::vector<int64_t> vfrUnsorted = {
        -10, 83, 0, 42, 125, 167, // 23.976p section
        200, 234, 267, 300, 334,  // 29.97p OP/CG section
        125                       // duplicate
    };
    FrameTimeIndex vfr(vfrUnsorted);
    EXPECT_TRUE(vfr.isVfr());
    EXPECT_EQ(vfr.frameCount(), 10u);
    EXPECT_EQ(vfr.timeMsForFrame(0), 0);
    EXPECT_EQ(vfr.timeMsForFrame(5), 200);
    EXPECT_EQ(vfr.stepFrameTimeMs(167, 1), 200);
    EXPECT_EQ(vfr.stepFrameTimeMs(200, 3), 300);
    EXPECT_EQ(vfr.stepFrameTimeMs(200, -2), 125);
}

TEST(TimelineOpsTest, SplitAllTracksAndNudgeClip) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.layer = 0;
    ev0.start = AssTime(1000);
    ev0.end = AssTime(5000);
    ev0.text = "Layer 0";
    doc.setEvent(0, ev0);

    AssEvent ev1 = ev0;
    ev1.layer = 1;
    ev1.start = AssTime(2000);
    ev1.end = AssTime(6000);
    ev1.text = "Layer 1";
    doc.insertEvent(1, ev1);

    // Ctrl+Shift+K at 3.00s splits both layers
    const auto splitAll = splitAllEventsAtTime(doc, AssTime(3000), true);
    ASSERT_TRUE(splitAll.changed);
    ASSERT_EQ(doc.eventCount(), 4u);
    EXPECT_EQ(doc.eventAt(0).end, AssTime(3000));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(3000));
    EXPECT_EQ(doc.eventAt(2).end, AssTime(3000));
    EXPECT_EQ(doc.eventAt(3).start, AssTime(3000));

    // Nudge forward +500ms and backward past 0ms (clamped cleanly preserving duration)
    const auto nudgeFwd = nudgeEventByMs(doc, 0, 500);
    ASSERT_TRUE(nudgeFwd.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1500));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(3500));

    const auto nudgeClamp = nudgeEventByMs(doc, 0, -5000);
    ASSERT_TRUE(nudgeClamp.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(0));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2000));
}

TEST(KaraokeEngineTest, AnchorStartPipeSplitBoundaryShiftAndDividerDrag) {
    // 1. Custom '|' split round-trip
    const auto custom = parsePipeSyllables("Fu|ke|ba |a|o");
    const std::vector<std::string> expected = {"Fu", "ke", "ba ", "a", "o"};
    EXPECT_EQ(custom, expected);
    EXPECT_EQ(formatPipeSyllables(custom), "Fu|ke|ba |a|o");

    // 2. Anchor-Start mode: syllable 0 ("Fu") is pre-anchored at lineStart (1000ms),
    //    so tap 1 immediately marks transition Fu -> ke
    KaraokeTapSession session;
    session.start("{\\an2}Fukeba ao", custom, AssTime(1000), AssTime(3000), KaraokeTagType::Kf, true);
    EXPECT_TRUE(session.isActive());
    EXPECT_TRUE(session.isStartAnchored());
    EXPECT_EQ(session.tapCount(), 1u);
    EXPECT_EQ(session.nextSyllableIndex(), 1u);
    EXPECT_EQ(session.currentSingingSyllableIndex(), 0u);
    // Cannot undo past the anchored start
    EXPECT_FALSE(session.undoTap());

    // First tap marks "ke" at 1300ms -> Fu = 30cs
    EXPECT_TRUE(session.tap(AssTime(1300)));
    EXPECT_EQ(session.nextSyllableIndex(), 2u);
    EXPECT_EQ(session.currentSingingSyllableIndex(), 1u);

    // Undo tap -> returns to anchored start
    EXPECT_TRUE(session.undoTap());
    EXPECT_EQ(session.tapCount(), 1u);
    EXPECT_TRUE(session.tap(AssTime(1250))); // Fu = 25cs
    EXPECT_TRUE(session.tap(AssTime(1500))); // ke = 25cs
    EXPECT_TRUE(session.tap(AssTime(1800))); // ba  = 30cs
    EXPECT_TRUE(session.tap(AssTime(2000))); // a = 20cs
    EXPECT_TRUE(session.finalize(AssTime(2400))); // o = 40cs

    EXPECT_EQ(session.buildAssText(), "{\\an2\\kf25}Fu{\\kf25}ke{\\kf30}ba {\\kf20}a{\\kf40}o");

    // 3. Shift interior boundaries by -20ms -> Fu shrinks by 2cs, last syllable grows by 2cs
    EXPECT_TRUE(session.shiftBoundariesMs(-20));
    EXPECT_EQ(session.buildAssText(), "{\\an2\\kf23}Fu{\\kf25}ke{\\kf30}ba {\\kf20}a{\\kf42}o");

    // 4. Draggable syllable divider moves boundary 1 (between Fu and ke) to 1350ms
    EXPECT_TRUE(session.setBoundaryTime(1, AssTime(1350)));
    const auto syls = session.buildSyllables();
    ASSERT_EQ(syls.size(), 5u);
    EXPECT_EQ(syls[0].durationCs, 35);
    EXPECT_EQ(syls[1].durationCs, 13);

    // 5. Load already-timed syllables back into session
    KaraokeTapSession loaded;
    loaded.loadTimedSyllables(session.buildAssText(), parseKaraokeSyllables(session.buildAssText()), AssTime(1000), AssTime(2400));
    EXPECT_TRUE(loaded.isActive());
    EXPECT_EQ(loaded.syllableCount(), 5u);
    EXPECT_EQ(loaded.tapTimes().size(), 6u);

    // 6. Backward tap into already-timed line cleanly rewinds taps >= playhead (zero \kf1 garbage!)
    EXPECT_TRUE(loaded.tap(AssTime(1320)));
    EXPECT_EQ(loaded.tapTimes().size(), 2u);
    EXPECT_EQ(loaded.tapTimes()[0], AssTime(1000));
    EXPECT_EQ(loaded.tapTimes()[1], AssTime(1320));

    // 7. Live tag type switch (\kf -> \ko) rewrites all syllables
    loaded.setTagType(KaraokeTagType::Ko);
    EXPECT_NE(loaded.buildAssText().find("\\ko32}Fu"), std::string::npos);

    // 8. Clear taps resets back to anchor start; stripKaraokeTags preserves non-karaoke leading tags
    loaded.clearTaps();
    EXPECT_EQ(loaded.tapCount(), 1u);
    EXPECT_EQ(stripKaraokeTags("{\\an2\\pos(960,980)\\kf25}Fu{\\kf25}ke{\\kf30}ba "), "{\\an2\\pos(960,980)}Fukeba ");
    EXPECT_EQ(stripKaraokeTags("{\\kf20}A{\\ko30}B"), "AB");
}

TEST(TimelineOpsTest, OverlapSubLanesLayerChangeAndRollingEdit) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.layer = 0;
    ev0.start = AssTime(1000);
    ev0.end = AssTime(4000);
    ev0.text = "Main Vocal";
    doc.setEvent(0, ev0);

    // Overlapping clip on the SAME layer (0)
    AssEvent ev1 = ev0;
    ev1.layer = 0;
    ev1.start = AssTime(2000);
    ev1.end = AssTime(5000);
    ev1.text = "Backing Vocal";
    doc.insertEvent(1, ev1);

    // Contiguous non-overlapping clip on layer 0 starting at 4000ms (fits back in sub-lane 0!)
    AssEvent ev2 = ev0;
    ev2.layer = 0;
    ev2.start = AssTime(4000);
    ev2.end = AssTime(6000);
    ev2.text = "Next Line";
    doc.insertEvent(2, ev2);

    const auto layout = computeOverlapSubLanes(doc);
    ASSERT_EQ(layout.rowVisualLane.size(), 3u);
    EXPECT_EQ(layout.rowVisualLane[0], 0); // Layer 0 sub-lane 0
    EXPECT_EQ(layout.rowVisualLane[1], 1); // Layer 0 sub-lane 1 (overlap)
    EXPECT_EQ(layout.rowVisualLane[2], 0); // Layer 0 sub-lane 0 (reuses lane after ev0 ends)
    EXPECT_TRUE(layout.rowHasOverlap[0]);
    EXPECT_TRUE(layout.rowHasOverlap[1]);
    EXPECT_TRUE(layout.rowHasOverlap[2]); // overlaps ev1 [2000..5000]

    // Layer change (Alt+Up / Alt+Down)
    EXPECT_TRUE(changeEventLayer(doc, 1, 1).changed);
    EXPECT_EQ(doc.eventAt(1).layer, 1);
    EXPECT_FALSE(changeEventLayer(doc, 0, -1).changed); // clamped >= 0
    EXPECT_EQ(doc.eventAt(0).layer, 0);

    // Rolling Edit (N) between ev0 [1000..4000] and ev2 [4000..6000] -> move boundary to 3500ms
    const auto roll = rollingEditBoundary(doc, 0, 2, AssTime(3500));
    ASSERT_TRUE(roll.changed);
    EXPECT_EQ(doc.eventAt(0).end, AssTime(3500));
    EXPECT_EQ(doc.eventAt(2).start, AssTime(3500));

    // Ripple Delete (Shift+Delete) on ev0 [1000..3500] (dur=2500ms) shifts downstream Layer 0 clip (ev2) earlier by 2500ms,
    // while leaving Layer 1 clip (ev1) untouched
    const auto rip = rippleDeleteEvents(doc, {0});
    ASSERT_TRUE(rip.changed);
    ASSERT_EQ(doc.eventCount(), 2u);
    EXPECT_EQ(doc.eventAt(0).layer, 1);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(2000)); // Layer 1 unchanged
    EXPECT_EQ(doc.eventAt(1).layer, 0);
    EXPECT_EQ(doc.eventAt(1).start, AssTime(1000)); // 3500 - 2500 = 1000ms
    EXPECT_EQ(doc.eventAt(1).end, AssTime(3500));   // preserves 2500ms duration
}

TEST(TimelineOpsTest, JoinEventsAndSortEventsByStart) {
    auto doc = AssDocument::createDefault();
    auto ev0 = doc.eventAt(0);
    ev0.start = AssTime(5000);
    ev0.end = AssTime(7000);
    ev0.text = "Third line";
    doc.setEvent(0, ev0);

    AssEvent ev1 = ev0;
    ev1.start = AssTime(1000);
    ev1.end = AssTime(2500);
    ev1.text = "First line";
    doc.insertEvent(1, ev1);

    AssEvent ev2 = ev0;
    ev2.start = AssTime(2500);
    ev2.end = AssTime(4000);
    ev2.text = "Second line";
    doc.insertEvent(2, ev2);

    // Sort chronologically
    const auto sorted = sortEventsByStart(doc);
    ASSERT_TRUE(sorted.changed);
    EXPECT_EQ(doc.eventAt(0).text, "First line");
    EXPECT_EQ(doc.eventAt(1).text, "Second line");
    EXPECT_EQ(doc.eventAt(2).text, "Third line");
    EXPECT_FALSE(sortEventsByStart(doc).changed); // idempotent

    // Join rows 0 and 1 with \N
    const auto joined = joinEvents(doc, {0, 1}, "\\N");
    ASSERT_TRUE(joined.changed);
    ASSERT_EQ(doc.eventCount(), 2u);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1000));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(4000));
    EXPECT_EQ(doc.eventAt(0).text, "First line\\NSecond line");
    EXPECT_EQ(doc.eventAt(1).text, "Third line");
}

TEST(TimelineOpsTest, RippleEditEdgeSlideEventAndNonContiguousRippleDelete) {
    auto doc = AssDocument::createDefault();
    auto e0 = doc.eventAt(0);
    e0.layer = 0;
    e0.start = AssTime(0);
    e0.end = AssTime(2000);
    e0.text = "A";
    doc.setEvent(0, e0);

    AssEvent e1 = e0;
    e1.start = AssTime(2000);
    e1.end = AssTime(4000);
    e1.text = "B";
    doc.insertEvent(1, e1);

    AssEvent e2 = e0;
    e2.start = AssTime(4000);
    e2.end = AssTime(6000);
    e2.text = "C";
    doc.insertEvent(2, e2);

    // Ripple Edit (B): extend A end from 2000 -> 2500 shifts B and C by +500ms
    const auto ripEdge = rippleEditEdge(doc, 0, false, AssTime(2500));
    ASSERT_TRUE(ripEdge.changed);
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2500));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(2500));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(4500));
    EXPECT_EQ(doc.eventAt(2).start, AssTime(4500));
    EXPECT_EQ(doc.eventAt(2).end, AssTime(6500));

    // Slide Tool (U): slide B by +300ms -> A extends end to 2800, C shrinks start to 4800
    const auto slid = slideEvent(doc, 1, 300);
    ASSERT_TRUE(slid.changed);
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2800));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(2800));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(4800));
    EXPECT_EQ(doc.eventAt(2).start, AssTime(4800));
    EXPECT_EQ(doc.eventAt(2).end, AssTime(6500));

    // Non-contiguous Ripple Delete: delete A [0..2800] and C [4800..6500] -> B [2800..4800] shifts ONLY by 2800ms!
    const auto ripDel = rippleDeleteEvents(doc, {0, 2});
    ASSERT_TRUE(ripDel.changed);
    ASSERT_EQ(doc.eventCount(), 1u);
    EXPECT_EQ(doc.eventAt(0).text, "B");
    EXPECT_EQ(doc.eventAt(0).start, AssTime(0));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2000));
}

TEST(TimelineOpsTest, RippleEditLeftAdjustsStartAndRipplesUpstreamClips) {
    auto doc = AssDocument::createDefault();
    auto a = doc.eventAt(0);
    a.layer = 0;
    a.start = AssTime(1000);
    a.end = AssTime(2000);
    a.text = "A";
    doc.setEvent(0, a);

    AssEvent b = a;
    b.layer = 0;
    b.start = AssTime(2000);
    b.end = AssTime(4000);
    b.text = "B";
    doc.insertEvent(1, b);

    AssEvent c = a;
    c.layer = 0;
    c.start = AssTime(4000);
    c.end = AssTime(6000);
    c.text = "C";
    doc.insertEvent(2, c);

    AssEvent otherLayer = a;
    otherLayer.layer = 1;
    otherLayer.start = AssTime(1000);
    otherLayer.end = AssTime(1800);
    otherLayer.text = "Other";
    doc.insertEvent(3, otherLayer);

    // 1. Shorten B's left edge from 2000 -> 2500 (+500ms):
    //    B becomes [2500..4000] (end anchored!), upstream A shifts +500ms -> [1500..2500],
    //    downstream C stays [4000..6000], layer 1 stays untouched.
    const auto shorten = rippleEditEdge(doc, 1, true, AssTime(2500));
    ASSERT_TRUE(shorten.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(1500));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(2500));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(2500));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(4000));
    EXPECT_EQ(doc.eventAt(2).start, AssTime(4000));
    EXPECT_EQ(doc.eventAt(2).end, AssTime(6000));
    EXPECT_EQ(doc.eventAt(3).start, AssTime(1000));
    EXPECT_EQ(doc.eventAt(3).end, AssTime(1800));

    // 2. Extend B's left edge earlier from 2500 -> 1800 (-700ms):
    //    B becomes [1800..4000], upstream A shifts -700ms -> [800..1800], C untouched.
    const auto extend = rippleEditEdge(doc, 1, true, AssTime(1800));
    ASSERT_TRUE(extend.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(800));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(1800));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(1800));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(4000));
    EXPECT_EQ(doc.eventAt(2).start, AssTime(4000));
    EXPECT_EQ(doc.eventAt(2).end, AssTime(6000));

    // 3. Extend B's left edge earlier past upstream 0ms floor (1800 -> 500, delta=-1300ms):
    //    Upstream A starts at 800ms, so delta clamps to -800ms -> A=[0..1000], B=[1000..4000] (no overlap!).
    const auto clamped = rippleEditEdge(doc, 1, true, AssTime(500));
    ASSERT_TRUE(clamped.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(0));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(1000));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(1000));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(4000));

    // 4. Attempting to extend further when upstream A is already at 0ms is a clean no-op
    const auto blocked = rippleEditEdge(doc, 1, true, AssTime(500));
    EXPECT_FALSE(blocked.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(0));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(1000));

    // 5. rippleAllUnlockedLayers = true shifts unlocked layer 1 upstream clip too, while respecting lockedLayers
    const auto allUnlocked = rippleEditEdge(doc, 1, true, AssTime(1200), {}, true);
    ASSERT_TRUE(allUnlocked.changed);
    EXPECT_EQ(doc.eventAt(0).start, AssTime(200));
    EXPECT_EQ(doc.eventAt(0).end, AssTime(1200));
    EXPECT_EQ(doc.eventAt(1).start, AssTime(1200));
    EXPECT_EQ(doc.eventAt(1).end, AssTime(4000));
    // Layer 1 clip ended at 1800 > origStart (1000), so it was NOT strictly upstream; verify untouched
    EXPECT_EQ(doc.eventAt(3).start, AssTime(1000));
    // Move layer 1 clip strictly upstream [100..900] and verify rippleAllUnlockedLayers shifts it
    auto upOther = doc.eventAt(3);
    upOther.start = AssTime(100);
    upOther.end = AssTime(900);
    doc.setEvent(3, upOther);
    const auto allUnlocked2 = rippleEditEdge(doc, 1, true, AssTime(1400), {}, true);
    ASSERT_TRUE(allUnlocked2.changed);
    EXPECT_EQ(doc.eventAt(3).start, AssTime(300));
    EXPECT_EQ(doc.eventAt(3).end, AssTime(1100));
}

TEST(TimelineOpsTest, ClipCollisionModesMoveToTrackAndOverwriteTrim) {
    // 1. MoveToOtherTrack: colliding clip shifts to lowest free unlocked layer
    {
        auto doc = AssDocument::createDefault();
        auto e0 = doc.eventAt(0);
        e0.layer = 0;
        e0.start = AssTime(1000);
        e0.end = AssTime(4000);
        e0.text = "Static";
        doc.setEvent(0, e0);

        AssEvent moved = e0;
        moved.layer = 0;
        moved.start = AssTime(2000);
        moved.end = AssTime(3000);
        moved.text = "Moved";
        doc.insertEvent(1, moved);

        const auto res = resolveClipCollisions(doc, {1}, ClipCollisionMode::MoveToOtherTrack);
        ASSERT_TRUE(res.changed);
        EXPECT_EQ(doc.eventAt(0).layer, 0);
        EXPECT_EQ(doc.eventAt(1).layer, 1);
    }

    // 2. OverwriteTrim: moved clip splits a spanning clip, trims neighbors, and eats swallowed clips
    {
        auto doc = AssDocument::createDefault();
        auto e0 = doc.eventAt(0);
        e0.layer = 0;
        e0.start = AssTime(0);
        e0.end = AssTime(2000);
        e0.text = "Left";
        doc.setEvent(0, e0);

        AssEvent e1 = e0;
        e1.start = AssTime(2200);
        e1.end = AssTime(2800);
        e1.text = "Swallowed";
        doc.insertEvent(1, e1);

        AssEvent e2 = e0;
        e2.start = AssTime(3000);
        e2.end = AssTime(5000);
        e2.text = "Right";
        doc.insertEvent(2, e2);

        AssEvent moved = e0;
        moved.start = AssTime(1500);
        moved.end = AssTime(3500);
        moved.text = "Overwrite";
        doc.insertEvent(3, moved);

        const auto res = resolveClipCollisions(doc, {3}, ClipCollisionMode::OverwriteTrim);
        ASSERT_TRUE(res.changed);
        ASSERT_EQ(doc.eventCount(), 3u); // Swallowed removed
        EXPECT_EQ(doc.eventAt(0).text, "Left");
        EXPECT_EQ(doc.eventAt(0).end, AssTime(1500));
        EXPECT_EQ(doc.eventAt(1).text, "Right");
        EXPECT_EQ(doc.eventAt(1).start, AssTime(3500));
        EXPECT_EQ(doc.eventAt(2).text, "Overwrite");
    }
}

TEST(KaraokeEngineTest, BuildKaraokeAssTextPreservesMidLineOverrideTags) {
    const std::string raw = "{\\an2}Fu{\\c&H0000FF&}ke{\\b1}ba";
    const std::vector<KaraokeSyllable> syls = {
        {"Fu", 20, KaraokeTagType::Kf},
        {"ke", 25, KaraokeTagType::Kf},
        {"ba", 30, KaraokeTagType::Kf},
    };
    const std::string rebuilt = buildKaraokeAssText(raw, syls);
    EXPECT_EQ(rebuilt, "{\\an2\\kf20}Fu{\\c&H0000FF&\\kf25}ke{\\b1\\kf30}ba");

    // Override inside a single syllable is also preserved
    const std::string rawInner = "He{\\i1}llo";
    const std::vector<KaraokeSyllable> single = {{"Hello", 50, KaraokeTagType::K}};
    EXPECT_EQ(buildKaraokeAssText(rawInner, single), "{\\k50}He{\\i1}llo");
}

TEST(KaraokeEngineTest, AutoWordSplitFuriganaAndKanjiTimer) {
    // 1. autoWordSplit preserves spaces, punctuation, and \N verbatim
    const std::string caption = "Hello, world!\\NThis is Takari.";
    const auto words = autoWordSplit(caption);
    const std::vector<std::string> expectedWords = {"Hello, ", "world!\\N", "This ", "is ", "Takari."};
    EXPECT_EQ(words, expectedWords);
    EXPECT_EQ(joinStrings(words), caption);

    // 2. Furigana parse / format / strip round-trip
    const auto seg = parseFuriganaToken("漢字|かんじ");
    EXPECT_EQ(seg.base, "漢字");
    EXPECT_EQ(seg.ruby, "かんじ");
    EXPECT_EQ(formatFuriganaToken(seg.base, seg.ruby), "漢字|かんじ");
    EXPECT_EQ(stripFuriganaMarkup("{\\kf40}漢字|かんじ {\\kf20}の{\\kf30}風|かぜ"), "{\\kf40}漢字 {\\kf20}の{\\kf30}風");

    // 3. Kanji Timer maps timed Kana durations onto Kanji groups conserving exact centisecond total
    const std::vector<KaraokeSyllable> timedKana = {
        {"か", 20, KaraokeTagType::Kf},
        {"ん", 15, KaraokeTagType::Kf},
        {"じ", 25, KaraokeTagType::Kf},
        {"の", 20, KaraokeTagType::Kf},
    };
    const auto mapped = mapKanjiSyllables(timedKana, {"漢字", "の"}, {3, 1}, true);
    ASSERT_EQ(mapped.size(), 2u);
    EXPECT_EQ(mapped[0].text, "漢字|かんじ");
    EXPECT_EQ(mapped[0].durationCs, 60);
    EXPECT_EQ(mapped[1].text, "の");
    EXPECT_EQ(mapped[1].durationCs, 20);
}

TEST(KaraokeEngineTest, HoldToSingPunchInSplitMergeAndRippleShift) {
    KaraokeTapSession session;
    session.start("Yume wo mita", {"Yu", "me ", "wo ", "mi", "ta"}, AssTime(1000), AssTime(4000), KaraokeTagType::Kf, false);

    // Tap Yu [1000..1200], me [1200..1500], release hold at 1500ms, then musical rest until 2100ms -> auto-blank!
    EXPECT_TRUE(session.tap(AssTime(1000)));
    EXPECT_TRUE(session.tap(AssTime(1200)));
    EXPECT_TRUE(session.holdReleaseTap(AssTime(1500), 120));
    EXPECT_TRUE(session.tap(AssTime(2100))); // Inserts silent blank [1500..2100], stamps "wo " at 2100
    EXPECT_TRUE(session.tap(AssTime(2400))); // mi
    EXPECT_TRUE(session.tap(AssTime(2700))); // ta
    EXPECT_TRUE(session.finalize(AssTime(3100)));

    ASSERT_EQ(session.syllableCount(), 6u);
    EXPECT_EQ(session.syllables()[2], ""); // Silent blank syllable inserted cleanly
    EXPECT_EQ(session.tapTimes()[2], AssTime(1500));
    EXPECT_EQ(session.tapTimes()[3], AssTime(2100));

    // Punch-In Re-Tap updates boundary 4 ("mi") locally WITHOUT deleting boundary 5 ("ta") or end!
    EXPECT_TRUE(session.punchInTap(4, AssTime(2450)));
    EXPECT_EQ(session.tapTimes()[4], AssTime(2450));
    EXPECT_EQ(session.tapTimes()[5], AssTime(2700));
    EXPECT_EQ(session.tapTimes()[6], AssTime(3100));

    // Ripple-shift boundary 4 by +100ms -> boundaries 4, 5, 6 all shift by +100ms
    EXPECT_TRUE(session.rippleShiftBoundary(4, AssTime(2550)));
    EXPECT_EQ(session.tapTimes()[4], AssTime(2550));
    EXPECT_EQ(session.tapTimes()[5], AssTime(2800));
    EXPECT_EQ(session.tapTimes()[6], AssTime(3200));

    // Split "Yu" (index 0) at byte 1 -> "Y" + "u", preserving all later boundaries
    EXPECT_TRUE(session.splitSyllableAt(0, 1));
    ASSERT_EQ(session.syllableCount(), 7u);
    EXPECT_EQ(session.syllables()[0], "Y");
    EXPECT_EQ(session.syllables()[1], "u");
    EXPECT_EQ(session.tapTimes()[2], AssTime(1200));

    // Merge back -> restores "Yu" with exact combined duration
    EXPECT_TRUE(session.mergeSyllableWithNext(0));
    ASSERT_EQ(session.syllableCount(), 6u);
    EXPECT_EQ(session.syllables()[0], "Yu");
    EXPECT_EQ(session.tapTimes()[1], AssTime(1200));
}

TEST(AudioSyncAnalyzerTest, OnsetsVadChorusCloneAndLinearDrift) {
    // Synthetic 64-bin spectrogram (50 cols/s = 20ms/col) for 6 seconds (300 cols)
    constexpr int kBins = 64;
    constexpr int kColsPerSec = 50;
    constexpr size_t kCols = 300;
    std::vector<uint8_t> spec(kCols * kBins, 8);
    std::vector<float> peaks(6 * 200, 0.05f);

    // Inject two speech bursts: [1000..2200ms] with vocal onset peaks at 1000, 1400, 1800ms,
    // and matching chorus burst at [4000..5200ms] shifted +60ms -> [4060..5260ms]
    auto paintVocalPulse = [&](int64_t startMs, int64_t durMs, uint8_t val) {
        const size_t c0 = static_cast<size_t>((startMs * kColsPerSec) / 1000);
        const size_t c1 = std::min(kCols, static_cast<size_t>(((startMs + durMs) * kColsPerSec) / 1000));
        for (size_t c = c0; c < c1; ++c) {
            for (int b = 4; b < 24; ++b) {
                spec[c * kBins + static_cast<size_t>(b)] = val;
            }
        }
    };
    paintVocalPulse(1000, 300, 220);
    paintVocalPulse(1400, 300, 230);
    paintVocalPulse(1800, 350, 210);
    paintVocalPulse(4060, 300, 220);
    paintVocalPulse(4460, 300, 230);
    paintVocalPulse(4860, 350, 210);

    AudioFeatureView view;
    view.durationMs = 6000;
    view.peaksPerSecond = 200;
    view.peakMax = peaks;
    view.spectrogramBins = kBins;
    view.spectrogramColsPerSecond = kColsPerSec;
    view.spectrogramData = spec;

    // 1. Vocal onset detection & smart syllable boundaries
    const auto onsets = detectVocalOnsets(view, 800, 2400, 0.6, 150);
    EXPECT_GE(onsets.size(), 2u);
    const auto bounds = suggestSyllableBoundaries(view, 1000, 2200, 3);
    ASSERT_EQ(bounds.size(), 4u);
    EXPECT_EQ(bounds.front(), 1000);
    EXPECT_EQ(bounds.back(), 2200);
    EXPECT_GT(bounds[1], bounds[0]);
    EXPECT_GT(bounds[2], bounds[1]);

    // 2. VAD detects 2 speech regions and snaps rough line cleanly
    const auto regions = detectSpeechRegions(view, 0.5, 120, 250);
    ASSERT_EQ(regions.size(), 2u);
    const auto snapped = snapLineToSpeech(regions, 850, 2350, 80, 100);
    EXPECT_TRUE(snapped.changed);
    EXPECT_LE(std::abs(snapped.startMs - 920), 60);

    // 3. Chorus match & rhythm clone
    AssDocument doc = AssDocument::createDefault();
    AssEvent chorus1 = doc.eventAt(0);
    chorus1.start = AssTime(1000);
    chorus1.end = AssTime(2200);
    chorus1.text = "{\\kf40}Fu{\\kf40}ke{\\kf40}ba";
    doc.setEvent(0, chorus1);

    AssEvent chorus2 = chorus1;
    chorus2.start = AssTime(4000);
    chorus2.end = AssTime(5200);
    chorus2.text = "Fukeba"; // untimed second chorus
    doc.insertEvent(1, chorus2);

    const auto matches = findMatchingChorusLines(doc, 0, &view, 0.72);
    ASSERT_EQ(matches.size(), 1u);
    EXPECT_EQ(matches[0].targetRow, 1u);
    EXPECT_DOUBLE_EQ(matches[0].textSimilarity, 1.0);
    EXPECT_FALSE(matches[0].alreadyTimed);
    EXPECT_LE(std::abs(matches[0].suggestedShiftMs - 60), 40);

    const auto pat = extractKaraokeRhythm(chorus1);
    const auto cloned = applyKaraokeRhythm(chorus2, pat, false);
    EXPECT_EQ(cloned.text, "{\\kf40}Fu{\\kf40}ke{\\kf40}ba");

    // 4. 2-Point Linear Drift Sync (10% faster + 500ms offset)
    const auto drift = computeLinearDriftSync(1000, 1500, 5000, 5900);
    ASSERT_TRUE(drift.valid);
    EXPECT_NEAR(drift.scale, 1.1, 1e-6);
    EXPECT_NEAR(drift.offsetMs, 400.0, 1e-6);
    const size_t drifted = applyLinearDriftSync(doc, drift);
    EXPECT_EQ(drifted, 2u);
    EXPECT_EQ(doc.eventAt(0).start.milliseconds(), 1500);
    EXPECT_EQ(doc.eventAt(1).start.milliseconds(), 4800);
}

TEST(AudioSyncAnalyzerTest, VocalBandEnergyDecoupling) {
    // 100 cols/s (10 ms hop) for 4 seconds = 400 cols.
    // Deliberately leave spectrogramData completely EMPTY to prove zero reliance on bin indices.
    constexpr int kColsPerSec = 100;
    constexpr size_t kCols = 400;
    std::vector<float> vocalEnergy(kCols, 0.03f);

    auto paintVocal = [&](int64_t startMs, int64_t durMs, float val) {
        const size_t c0 = static_cast<size_t>((startMs * kColsPerSec) / 1000);
        const size_t c1 = std::min(kCols, static_cast<size_t>(((startMs + durMs) * kColsPerSec) / 1000));
        for (size_t c = c0; c < c1; ++c) {
            vocalEnergy[c] = val;
        }
    };

    paintVocal(500, 250, 0.85f);
    paintVocal(850, 250, 0.90f);
    paintVocal(1200, 300, 0.80f);
    paintVocal(2500, 600, 0.88f);

    AudioFeatureView view;
    view.durationMs = 4000;
    view.spectrogramBins = 128;
    view.spectrogramColsPerSecond = kColsPerSec;
    view.vocalBandEnergy = vocalEnergy;

    EXPECT_TRUE(view.hasVocalBandEnergy());
    EXPECT_FALSE(view.hasSpectrogram());

    // Direct band energy sampling
    EXPECT_NEAR(sampleAudioBandEnergy(view, 600, "vocal"), 0.85, 1e-5);
    EXPECT_NEAR(sampleAudioBandEnergy(view, 2000, "vocal"), 0.03, 1e-5);

    // Onset detection operates directly on vocalBandEnergy
    const auto onsets = detectVocalOnsets(view, 400, 1600, 0.6, 150);
    ASSERT_GE(onsets.size(), 2u);
    EXPECT_LE(std::abs(onsets.front() - 500), 20);

    // VAD detects 2 speech regions purely from vocalBandEnergy
    const auto regions = detectSpeechRegions(view, 0.5, 120, 200);
    ASSERT_EQ(regions.size(), 2u);
    EXPECT_LE(std::abs(regions[0].startMs - 500), 20);
    EXPECT_LE(std::abs(regions[1].startMs - 2500), 20);
}

TEST(AudioSyncAnalyzerTest, MelBinFrequencyMappingMonotonicAndBounded) {
    constexpr int kNumBins = 128;
    constexpr double kMinHz = 80.0;
    constexpr double kMaxHz = 8000.0;

    double prevHz = -1.0;
    double prevNormY = -1.0;
    for (int b = 0; b < kNumBins; ++b) {
        const double hz = spectrogramBinCenterHz(b, kNumBins, kMinHz, kMaxHz);
        EXPECT_GE(hz, kMinHz);
        EXPECT_LE(hz, kMaxHz);
        EXPECT_GT(hz, prevHz);

        const double normY = hzToSpectrogramNormY(hz, kMinHz, kMaxHz);
        EXPECT_GE(normY, 0.0);
        EXPECT_LE(normY, 1.0);
        EXPECT_GT(normY, prevNormY);

        // Round-trip inverse check
        EXPECT_NEAR(melToHz(hzToMel(hz)), hz, 1e-6);

        prevHz = hz;
        prevNormY = normY;
    }

    EXPECT_NEAR(spectrogramBinCenterHz(0, kNumBins, kMinHz, kMaxHz), kMinHz, 1e-6);
    EXPECT_NEAR(spectrogramBinCenterHz(kNumBins - 1, kNumBins, kMinHz, kMaxHz), kMaxHz, 1e-6);
    EXPECT_NEAR(hzToSpectrogramNormY(kMinHz, kMinHz, kMaxHz), 0.0, 1e-6);
    EXPECT_NEAR(hzToSpectrogramNormY(kMaxHz, kMinHz, kMaxHz), 1.0, 1e-6);
    // Reference ticks must be strictly ordered on the Mel axis
    EXPECT_LT(hzToSpectrogramNormY(200.0, kMinHz, kMaxHz), hzToSpectrogramNormY(500.0, kMinHz, kMaxHz));
    EXPECT_LT(hzToSpectrogramNormY(500.0, kMinHz, kMaxHz), hzToSpectrogramNormY(1000.0, kMinHz, kMaxHz));
    EXPECT_LT(hzToSpectrogramNormY(1000.0, kMinHz, kMaxHz), hzToSpectrogramNormY(2000.0, kMinHz, kMaxHz));
    EXPECT_LT(hzToSpectrogramNormY(2000.0, kMinHz, kMaxHz), hzToSpectrogramNormY(4000.0, kMinHz, kMaxHz));
    EXPECT_LT(hzToSpectrogramNormY(4000.0, kMinHz, kMaxHz), hzToSpectrogramNormY(8000.0, kMinHz, kMaxHz));
}

TEST(KaraokeEngineTest, MixedTagTypesRoundTripAndKtAbsoluteOffset) {
    // 1. Mixed \k / \kf / \K / \ko round-trip through parse -> loadTimedSyllables -> buildAssText
    const std::string mixed = "{\\an2\\k15}Fu{\\kf25}ke{\\K30}ba {\\ko20}a{\\kf10}o";
    const auto parsed = parseKaraokeSyllables(mixed);
    ASSERT_EQ(parsed.size(), 5u);
    EXPECT_EQ(parsed[0].tagType, KaraokeTagType::K);
    EXPECT_EQ(parsed[1].tagType, KaraokeTagType::Kf);
    EXPECT_EQ(parsed[2].tagType, KaraokeTagType::KCap);
    EXPECT_EQ(parsed[3].tagType, KaraokeTagType::Ko);
    EXPECT_EQ(parsed[4].tagType, KaraokeTagType::Kf);

    KaraokeTapSession session;
    session.loadTimedSyllables(mixed, parsed, AssTime(1000), AssTime(2000));
    ASSERT_TRUE(session.isActive());
    EXPECT_EQ(session.buildAssText(), mixed);

    // 2. \kt<cs> sets an absolute start offset from line start rather than additive duration
    const std::string ktLine = "{\\kt50\\kf20}Fu{\\kf30}ke";
    const auto ktParsed = parseKaraokeSyllables(ktLine);
    ASSERT_EQ(ktParsed.size(), 2u);
    EXPECT_EQ(ktParsed[0].tagType, KaraokeTagType::Kf);
    EXPECT_EQ(ktParsed[0].startOffsetCs, 50);
    EXPECT_EQ(ktParsed[0].durationCs, 20);
    EXPECT_EQ(ktParsed[1].startOffsetCs, -1);
    EXPECT_EQ(ktParsed[1].durationCs, 30);

    KaraokeTapSession ktSession;
    ktSession.loadTimedSyllables(ktLine, ktParsed, AssTime(1000), AssTime(2500));
    ASSERT_EQ(ktSession.tapTimes().size(), 3u);
    EXPECT_EQ(ktSession.tapTimes()[0], AssTime(1500)); // 1000ms + 50cs (absolute offset)
    EXPECT_EQ(ktSession.tapTimes()[1], AssTime(1700)); // 1500ms + 20cs
    EXPECT_EQ(ktSession.tapTimes()[2], AssTime(2000)); // 1700ms + 30cs
    EXPECT_EQ(ktSession.buildAssText(), ktLine);
}

TEST(KaraokeEngineTest, FuriganaSafeInlineSplit) {
    // Pure furigana pair is unsplittable (returns 0 and rejects splitSyllableAt inside pipe pair)
    EXPECT_EQ(furiganaSafeSplitOffset("漢字|かんじ"), 0u);
    EXPECT_EQ(furiganaSafeSplitOffset("風|かぜ"), 0u);

    // Mixed token with whitespace boundary splits cleanly outside the furigana pair
    const std::string mixedTok = "の 漢字|かんじ";
    const size_t safeOff = furiganaSafeSplitOffset(mixedTok);
    EXPECT_GT(safeOff, 0u);
    EXPECT_LT(safeOff, mixedTok.size());
    EXPECT_EQ(mixedTok.substr(safeOff).find('|') != std::string::npos, true);

    KaraokeTapSession session;
    session.loadTimedSyllables(
        "{\\kf40}漢字|かんじ{\\kf30}の",
        parseKaraokeSyllables("{\\kf40}漢字|かんじ{\\kf30}の"),
        AssTime(1000),
        AssTime(1700)
    );
    // Attempting to split inside "漢字|かんじ" must fail without mutating the token
    EXPECT_FALSE(session.splitSyllableAt(0, 3));
    EXPECT_FALSE(session.splitSyllableAt(0, 7));
    EXPECT_EQ(session.syllableCount(), 2u);
    EXPECT_EQ(session.syllables()[0], "漢字|かんじ");
}

TEST(KaraokeEngineTest, ScaleKaraokeSyllablesConservesCentisecondsAndRateStretch) {
    const std::vector<KaraokeSyllable> syls = {
        {"Fu", 13, KaraokeTagType::K},
        {"ke", 27, KaraokeTagType::Kf},
        {"ba", 40, KaraokeTagType::Ko},
        {"!", 10, KaraokeTagType::KCap},
    };

    // Scale up to 1730ms -> exact target 173cs
    const auto up = scaleKaraokeSyllablesToDuration(syls, 1730);
    ASSERT_EQ(up.size(), syls.size());
    int upSum = 0;
    for (size_t i = 0; i < up.size(); ++i) {
        EXPECT_GE(up[i].durationCs, 1);
        EXPECT_EQ(up[i].tagType, syls[i].tagType);
        upSum += up[i].durationCs;
    }
    EXPECT_EQ(upSum, 173);

    // Extreme compression to 20ms -> clamped to min 1cs per syllable (4cs total)
    const auto clamped = scaleKaraokeSyllablesToDuration(syls, 20);
    ASSERT_EQ(clamped.size(), 4u);
    int clampedSum = 0;
    for (const auto& s : clamped) {
        EXPECT_EQ(s.durationCs, 1);
        clampedSum += s.durationCs;
    }
    EXPECT_EQ(clampedSum, 4);

    // rateStretchEvent updates clip bounds AND scales embedded karaoke tags proportionally
    auto doc = AssDocument::createDefault();
    AssEvent ev = doc.eventAt(0);
    ev.start = AssTime(1000);
    ev.end = AssTime(2000);
    ev.text = "{\\k25}Fu{\\kf50}ke{\\ko25}ba";
    doc.setEvent(0, ev);

    const auto stretchRes = rateStretchEvent(doc, 0, AssTime(1000), AssTime(3000));
    ASSERT_TRUE(stretchRes.changed);
    const auto stretchedSyls = parseKaraokeSyllables(doc.eventAt(0).text);
    ASSERT_EQ(stretchedSyls.size(), 3u);
    EXPECT_EQ(stretchedSyls[0].durationCs, 50);
    EXPECT_EQ(stretchedSyls[0].tagType, KaraokeTagType::K);
    EXPECT_EQ(stretchedSyls[1].durationCs, 100);
    EXPECT_EQ(stretchedSyls[1].tagType, KaraokeTagType::Kf);
    EXPECT_EQ(stretchedSyls[2].durationCs, 50);
    EXPECT_EQ(stretchedSyls[2].tagType, KaraokeTagType::Ko);
}

TEST(KaraokeFxEngineTest, CustomTextMetricsCallbackOverridesSyllablePositions) {
    auto doc = AssDocument::createDefault();
    AssEvent ev = doc.eventAt(0);
    ev.start = AssTime(1000);
    ev.end = AssTime(2200);
    ev.text = "{\\kf40}A{\\kf40}B";
    doc.setEvent(0, ev);

    KaraokeFxConfig cfg;
    cfg.preset = KaraokeFxPreset::FansubPopBounce;
    cfg.positionSlot = KaraokePositionSlot::BottomDefault;

    int callCount = 0;
    TextMetricsCallback cb = [&](std::string_view text, const AssStyle&) -> double {
        ++callCount;
        return (text == "A") ? 100.0 : 300.0; // Total = 400px -> centerX=960 => left=760; A@810, B@1010
    };

    const auto res = generateKaraokeFx(doc, {0}, cfg, cb);
    ASSERT_TRUE(res.changed);
    EXPECT_EQ(callCount, 2);
    ASSERT_EQ(doc.eventCount(), 3u); // 1 archived Comment + 2 FX lines
    EXPECT_NE(doc.eventAt(1).text.find("\\pos(810,"), std::string::npos);
    EXPECT_NE(doc.eventAt(2).text.find("\\pos(1010,"), std::string::npos);
}

TEST(TimelineOpsTest, SceneSnapAllThreeModes) {
    const std::vector<int64_t> cuts = {1000, 2500, 5000};
    int64_t snappedCut = -1;

    // 1. DragMagnet: nearest cut within thresholdMs
    EXPECT_EQ(
        snapTimestampToSceneCut(2440, cuts, SceneSnapMode::DragMagnet, 120, 40, false, &snappedCut),
        2500
    );
    EXPECT_EQ(snappedCut, 2500);
    // Outside threshold -> unchanged
    EXPECT_EQ(
        snapTimestampToSceneCut(1800, cuts, SceneSnapMode::DragMagnet, 120, 40, false, &snappedCut),
        1800
    );
    EXPECT_EQ(snappedCut, -1);

    // 2. DirectionalPrevNext: strictly <= rawMs when preferNext=false, >= rawMs when preferNext=true
    EXPECT_EQ(
        snapTimestampToSceneCut(2440, cuts, SceneSnapMode::DirectionalPrevNext, 200, 40, true, &snappedCut),
        2500
    );
    EXPECT_EQ(snappedCut, 2500);
    EXPECT_EQ(
        snapTimestampToSceneCut(2440, cuts, SceneSnapMode::DirectionalPrevNext, 200, 40, false, &snappedCut),
        2440
    );
    EXPECT_EQ(snappedCut, -1);
    EXPECT_EQ(
        snapTimestampToSceneCut(1080, cuts, SceneSnapMode::DirectionalPrevNext, 200, 40, false, &snappedCut),
        1000
    );
    EXPECT_EQ(snappedCut, 1000);

    // 3. NearestCutWithMinGap: offsets by minGapMs away from cut
    EXPECT_EQ(
        snapTimestampToSceneCut(1030, cuts, SceneSnapMode::NearestCutWithMinGap, 120, 40, true, &snappedCut),
        1040
    );
    EXPECT_EQ(snappedCut, 1000);
    EXPECT_EQ(
        snapTimestampToSceneCut(2470, cuts, SceneSnapMode::NearestCutWithMinGap, 120, 40, false, &snappedCut),
        2460
    );
    EXPECT_EQ(snappedCut, 2500);
}

TEST(TimelineOpsTest, SnapEventEdgesToSceneCutsWithMinGap) {
    auto doc = AssDocument::createDefault();
    AssEvent ev = doc.eventAt(0);
    ev.start = AssTime(1030);
    ev.end = AssTime(2470);
    doc.setEvent(0, ev);

    const std::vector<int64_t> cuts = {1000, 2500};
    const auto res = snapEventEdgesToSceneCuts(
        doc, 0, cuts, SceneSnapMode::NearestCutWithMinGap, 120, 40
    );
    ASSERT_TRUE(res.changed);
    EXPECT_EQ(doc.eventAt(0).start.milliseconds(), 1040);
    EXPECT_EQ(doc.eventAt(0).end.milliseconds(), 2460);
}

TEST(TimelineOpsTest, LiftVsExtractEvents) {
    auto makeDoc = []() {
        auto doc = AssDocument::createDefault();
        AssEvent e0 = doc.eventAt(0);
        e0.layer = 0;
        e0.start = AssTime(0);
        e0.end = AssTime(1000);
        e0.text = "A";
        doc.setEvent(0, e0);

        AssEvent e1 = e0;
        e1.start = AssTime(1000);
        e1.end = AssTime(2500);
        e1.text = "B";
        doc.insertEvent(1, e1);

        AssEvent e2 = e0;
        e2.start = AssTime(2500);
        e2.end = AssTime(4000);
        e2.text = "C";
        doc.insertEvent(2, e2);
        return doc;
    };

    // Lift removes B leaving a gap (C stays at 2500..4000)
    auto liftDoc = makeDoc();
    const auto liftRes = liftEvents(liftDoc, {1});
    ASSERT_TRUE(liftRes.changed);
    ASSERT_EQ(liftDoc.eventCount(), 2u);
    EXPECT_EQ(liftDoc.eventAt(0).start.milliseconds(), 0);
    EXPECT_EQ(liftDoc.eventAt(0).end.milliseconds(), 1000);
    EXPECT_EQ(liftDoc.eventAt(1).start.milliseconds(), 2500);
    EXPECT_EQ(liftDoc.eventAt(1).end.milliseconds(), 4000);

    // Extract removes B and ripples C left to close the 1500ms gap (C moves to 1000..2500)
    auto extractDoc = makeDoc();
    const auto extractRes = extractEvents(extractDoc, {1});
    ASSERT_TRUE(extractRes.changed);
    ASSERT_EQ(extractDoc.eventCount(), 2u);
    EXPECT_EQ(extractDoc.eventAt(0).start.milliseconds(), 0);
    EXPECT_EQ(extractDoc.eventAt(0).end.milliseconds(), 1000);
    EXPECT_EQ(extractDoc.eventAt(1).start.milliseconds(), 1000);
    EXPECT_EQ(extractDoc.eventAt(1).end.milliseconds(), 2500);
}

TEST(TimelineOpsTest, SlipEventKaraokeOrContent) {
    // 1. Karaoke \kt line: keeps [start..end] anchored and shifts \kt offset
    auto doc = AssDocument::createDefault();
    AssEvent ktEv = doc.eventAt(0);
    ktEv.start = AssTime(1000);
    ktEv.end = AssTime(3000);
    ktEv.text = "{\\kt20\\kf50}Hel{\\kf50}lo";
    doc.setEvent(0, ktEv);

    const auto resKt = slipEventKaraokeOrContent(doc, 0, 150);
    ASSERT_TRUE(resKt.changed);
    EXPECT_EQ(doc.eventAt(0).start.milliseconds(), 1000);
    EXPECT_EQ(doc.eventAt(0).end.milliseconds(), 3000);
    const auto syls = parseKaraokeSyllables(doc.eventAt(0).text);
    ASSERT_EQ(syls.size(), 2u);
    EXPECT_EQ(syls[0].startOffsetCs, 35);

    // 2. Non-karaoke line: slipEventTiming shifts clip window cleanly
    AssEvent plainEv = doc.eventAt(0);
    plainEv.start = AssTime(1000);
    plainEv.end = AssTime(2000);
    plainEv.text = "Plain subtitle";
    doc.setEvent(0, plainEv);

    const auto resPlain = slipEventTiming(doc, 0, 250);
    ASSERT_TRUE(resPlain.changed);
    EXPECT_EQ(doc.eventAt(0).start.milliseconds(), 1250);
    EXPECT_EQ(doc.eventAt(0).end.milliseconds(), 2250);
}

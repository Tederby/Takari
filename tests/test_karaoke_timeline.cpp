#include "core/AssDocument.hpp"
#include "core/FrameTimeIndex.hpp"
#include "core/KaraokeEngine.hpp"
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

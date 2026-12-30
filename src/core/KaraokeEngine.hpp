#pragma once

#include "core/AssTime.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

enum class KaraokeTagType {
    K,    // \k  (instant highlight)
    Kf,   // \kf (smooth fill/sweep, standard anime karaoke)
    KCap, // \K  (uppercase smooth fill/sweep, ASS alias of \kf)
    Ko,   // \ko (outline highlight)
    Kt    // \kt (absolute start offset from line start)
};

struct KaraokeSyllable {
    std::string text;
    int durationCs{0};     // Centiseconds (10ms units)
    KaraokeTagType tagType{KaraokeTagType::Kf};
    int startOffsetCs{-1}; // Optional absolute start offset via \kt<cs> (-1 = sequential/unset)
};

struct FuriganaSegment {
    std::string base;
    std::string ruby;
};

[[nodiscard]] std::string_view karaokeTagName(KaraokeTagType type) noexcept;

// Automatic syllable splitter supporting Japanese Romaji, Indonesian/Latin, and Kana/Kanji.
// Concatenating all returned syllables reproduces `plainText` verbatim (preserving spaces & punctuation).
[[nodiscard]] std::vector<std::string> autoSyllabify(std::string_view plainText);

// Automatic word-level splitter for YouTube/Reels/Podcast word-by-word captions.
// Concatenating all returned tokens reproduces `plainText` verbatim (preserving spaces, punctuation, and \N).
[[nodiscard]] std::vector<std::string> autoWordSplit(std::string_view plainText);

// Furigana / Ruby helpers compatible with Aegisub karaskel.lua `kanji|furi` syntax.
[[nodiscard]] FuriganaSegment parseFuriganaToken(std::string_view token);
[[nodiscard]] std::string formatFuriganaToken(std::string_view base, std::string_view ruby);
[[nodiscard]] std::string stripFuriganaMarkup(std::string_view text);

// Kanji Timer: maps timed Kana/Romaji syllables onto Kanji groups preserving exact total duration.
// When `kanaCountsPerGroup` is empty, distributes syllables proportionally across groups.
[[nodiscard]] std::vector<KaraokeSyllable> mapKanjiSyllables(
    const std::vector<KaraokeSyllable>& timedKana,
    const std::vector<std::string>& kanjiGroups,
    const std::vector<size_t>& kanaCountsPerGroup = {},
    bool attachRubyMarkup = true
);

// Custom '|' delimited syllable split parser & formatter (e.g. "Fu|ke|ba |a|o").
[[nodiscard]] std::vector<std::string> parsePipeSyllables(std::string_view delimitedText);
[[nodiscard]] std::string formatPipeSyllables(const std::vector<std::string>& syllables);

// Parses existing \k/\kf/\K/\ko/\kt syllables from a raw ASS dialogue text string.
[[nodiscard]] std::vector<KaraokeSyllable> parseKaraokeSyllables(std::string_view rawAssText);

// Strips all \k/\kf/\K/\ko/\kt karaoke tags from raw ASS text while preserving
// non-karaoke override tags (e.g. \pos, \an, \c, \fs) and original text verbatim.
[[nodiscard]] std::string stripKaraokeTags(std::string_view rawAssText);

// Computes a safe UTF-8 midpoint byte offset for inline splitting a syllable token.
// Never splits inside a `kanji|reading` furigana pipe pair (returns 0 if unsplittable).
[[nodiscard]] size_t furiganaSafeSplitOffset(std::string_view token) noexcept;

// Proportionally scales all syllable durations to `newDurationMs` while strictly conserving
// sum(durationCs) == max(syllables.size(), round(newDurationMs / 10.0)) with minimum 1cs per
// syllable using largest-remainder rounding. Preserves per-syllable tag types and scales \kt offsets.
[[nodiscard]] std::vector<KaraokeSyllable> scaleKaraokeSyllablesToDuration(
    const std::vector<KaraokeSyllable>& syllables,
    int64_t newDurationMs
);

// Builds an ASS karaoke text line, preserving non-karaoke leading override tags (e.g. \pos, \an, \c).
[[nodiscard]] std::string buildKaraokeAssText(
    std::string_view originalRawAssText,
    const std::vector<KaraokeSyllable>& syllables
);

// Live 1-button "Tap-to-Syllable" session for rhythmic MV/OP/ED timing while playing audio.
// Usage:
//   - Standard mode (anchorStartToLine = false): Tap 0 stamps start of syllable 0; Tap i stamps syllable i.
//   - Anchor-Start mode (anchorStartToLine = true): Syllable 0 is pre-anchored at `lineStart`, so
//     the first tap immediately stamps the transition from syllable 0 -> syllable 1.
//   - Tap syllableCount (or calling finalize(endTime)) stamps the end time of the final syllable.
class KaraokeTapSession {
public:
    void start(
        std::string originalRawAssText,
        std::vector<std::string> syllables,
        AssTime lineStart,
        AssTime lineEnd,
        KaraokeTagType tagType = KaraokeTagType::Kf,
        bool anchorStartToLine = false
    );

    // Loads already-timed \k syllables into the session so boundaries can be shifted or dragged visually.
    void loadTimedSyllables(
        std::string originalRawAssText,
        const std::vector<KaraokeSyllable>& timedSyllables,
        AssTime lineStart,
        AssTime lineEnd
    );

    void reset();

    [[nodiscard]] bool isActive() const noexcept { return m_active; }
    [[nodiscard]] bool isComplete() const noexcept;
    [[nodiscard]] bool isStartAnchored() const noexcept { return m_anchoredStart; }
    [[nodiscard]] bool hasSingingSyllable() const noexcept;
    [[nodiscard]] size_t currentSingingSyllableIndex() const noexcept;
    [[nodiscard]] size_t syllableCount() const noexcept { return m_syllables.size(); }
    [[nodiscard]] size_t tapCount() const noexcept { return m_tapTimes.size(); }
    [[nodiscard]] std::optional<AssTime> lastTapTime() const noexcept;

    // Index of the syllable waiting to be tapped next (or syllableCount() when awaiting final end tap)
    [[nodiscard]] size_t nextSyllableIndex() const noexcept { return m_tapTimes.size(); }
    [[nodiscard]] const std::vector<std::string>& syllables() const noexcept { return m_syllables; }
    [[nodiscard]] const std::vector<AssTime>& tapTimes() const noexcept { return m_tapTimes; }
    [[nodiscard]] KaraokeTagType tagType() const noexcept { return m_tagType; }
    void setTagType(KaraokeTagType tagType) noexcept;

    // Stamps next syllable beat at `playhead`.
    // If playhead is earlier than previous taps, cleanly rewinds taps >= playhead instead of clamping to +10ms.
    bool tap(AssTime playhead);

    // Hold-to-Sing release: records when the held vocal ended so the next tap inserts a silent `{\k}` blank
    // syllable if the silence gap exceeds `minGapMs`.
    bool holdReleaseTap(AssTime releaseTime, int64_t minGapMs = 120);

    // Non-destructive Punch-In Re-Tap: updates `syllableIndex`'s start boundary without deleting later taps.
    bool punchInTap(size_t syllableIndex, AssTime playhead);

    // Granular inline split/merge on the active session without losing surrounding syllable timings.
    bool splitSyllableAt(size_t syllableIndex, size_t byteOffset);
    bool mergeSyllableWithNext(size_t syllableIndex);

    // Undoes the most recent beat tap (never removes the pre-anchored start in Anchor-Start mode).
    bool undoTap();

    // Clears all tapped timestamps while keeping the active syllables (re-anchors syllable 0 if Anchor-Start is ON).
    void clearTaps();

    // Rewinds tap cursor to `syllableIndex` so the user can re-tap from that syllable onward.
    bool rewindToSyllable(size_t syllableIndex);

    // Finalizes the remaining/last syllable at `endTime`.
    bool finalize(AssTime endTime);

    // Shifts all interior syllable boundaries by `deltaMs` (clamped so every syllable stays >= 10ms).
    bool shiftBoundariesMs(int64_t deltaMs);

    // Moves a specific tap/divider boundary while preserving monotonic >= 10ms spacing.
    bool setBoundaryTime(size_t tapIndex, AssTime newTime);

    // Ripple-shifts `tapIndex` AND all subsequent boundaries by the same delta (Shift+Drag divider).
    bool rippleShiftBoundary(size_t tapIndex, AssTime newTime);

    [[nodiscard]] AssTime effectiveStart() const noexcept;
    [[nodiscard]] AssTime effectiveEnd() const noexcept;
    [[nodiscard]] std::vector<KaraokeSyllable> buildSyllables() const;
    [[nodiscard]] std::string buildAssText() const;

private:
    bool m_active{false};
    bool m_anchoredStart{false};
    std::string m_originalRawAssText;
    std::vector<std::string> m_syllables;
    std::vector<KaraokeTagType> m_syllableTagTypes;
    std::vector<int> m_syllableStartOffsetsCs;
    std::vector<AssTime> m_tapTimes;
    AssTime m_lineStart{0};
    AssTime m_lineEnd{0};
    KaraokeTagType m_tagType{KaraokeTagType::Kf};
    std::optional<AssTime> m_pendingHoldRelease;
    int64_t m_pendingHoldMinGapMs{120};
};

} // namespace aegicut::core

#pragma once

#include "core/AssTime.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

enum class KaraokeTagType {
    K,   // \k  (instant highlight)
    Kf,  // \kf (smooth fill/sweep, standard anime karaoke)
    Ko,  // \ko (outline highlight)
    Kt   // \kt (absolute start offset)
};

struct KaraokeSyllable {
    std::string text;
    int durationCs{0}; // Centiseconds (10ms units)
    KaraokeTagType tagType{KaraokeTagType::Kf};
};

[[nodiscard]] std::string_view karaokeTagName(KaraokeTagType type) noexcept;

// Automatic syllable splitter supporting Japanese Romaji, Indonesian/Latin, and Kana/Kanji.
// Concatenating all returned syllables reproduces `plainText` verbatim (preserving spaces & punctuation).
[[nodiscard]] std::vector<std::string> autoSyllabify(std::string_view plainText);

// Parses existing \k/\kf/\K/\ko/\kt syllables from a raw ASS dialogue text string.
[[nodiscard]] std::vector<KaraokeSyllable> parseKaraokeSyllables(std::string_view rawAssText);

// Builds an ASS karaoke text line, preserving non-karaoke leading override tags (e.g. \pos, \an, \c).
[[nodiscard]] std::string buildKaraokeAssText(
    std::string_view originalRawAssText,
    const std::vector<KaraokeSyllable>& syllables
);

// Live 1-button "Tap-to-Syllable" session for rhythmic MV/OP/ED timing while playing audio.
// Usage:
//   Tap i (0 <= i < syllableCount) stamps the start time of syllable i.
//   Tap syllableCount (or calling finalize(endTime)) stamps the end time of the final syllable.
class KaraokeTapSession {
public:
    void start(
        std::string originalRawAssText,
        std::vector<std::string> syllables,
        AssTime lineStart,
        AssTime lineEnd,
        KaraokeTagType tagType = KaraokeTagType::Kf
    );

    void reset();

    [[nodiscard]] bool isActive() const noexcept { return m_active; }
    [[nodiscard]] bool isComplete() const noexcept;
    [[nodiscard]] size_t syllableCount() const noexcept { return m_syllables.size(); }
    [[nodiscard]] size_t tapCount() const noexcept { return m_tapTimes.size(); }

    // Index of the syllable waiting to be tapped next (or syllableCount() when awaiting final end tap)
    [[nodiscard]] size_t nextSyllableIndex() const noexcept { return m_tapTimes.size(); }
    [[nodiscard]] const std::vector<std::string>& syllables() const noexcept { return m_syllables; }
    [[nodiscard]] const std::vector<AssTime>& tapTimes() const noexcept { return m_tapTimes; }
    [[nodiscard]] KaraokeTagType tagType() const noexcept { return m_tagType; }
    void setTagType(KaraokeTagType tagType) noexcept { m_tagType = tagType; }

    // Stamps next syllable beat at `playhead`. Returns false if session inactive, complete, or non-monotonic.
    bool tap(AssTime playhead);

    // Undoes the most recent beat tap.
    bool undoTap();

    // Finalizes the remaining/last syllable at `endTime`.
    bool finalize(AssTime endTime);

    [[nodiscard]] AssTime effectiveStart() const noexcept;
    [[nodiscard]] AssTime effectiveEnd() const noexcept;
    [[nodiscard]] std::vector<KaraokeSyllable> buildSyllables() const;
    [[nodiscard]] std::string buildAssText() const;

private:
    bool m_active{false};
    std::string m_originalRawAssText;
    std::vector<std::string> m_syllables;
    std::vector<AssTime> m_tapTimes;
    AssTime m_lineStart{0};
    AssTime m_lineEnd{0};
    KaraokeTagType m_tagType{KaraokeTagType::Kf};
};

} // namespace aegicut::core

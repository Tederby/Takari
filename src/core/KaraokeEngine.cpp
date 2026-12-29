#include "core/KaraokeEngine.hpp"

#include "core/OverrideTag.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace aegicut::core {

namespace {

bool isAsciiAlpha(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool isAsciiVowel(unsigned char c) noexcept {
    const unsigned char lc = static_cast<unsigned char>(std::tolower(c));
    return lc == 'a' || lc == 'e' || lc == 'i' || lc == 'o' || lc == 'u';
}

char toLowerAscii(unsigned char c) noexcept {
    return static_cast<char>(std::tolower(c));
}

bool isWhitespaceOrPunct(unsigned char c) noexcept {
    return !isAsciiAlpha(c) && (c < 0x80u);
}

// Decode a single UTF-8 codepoint starting at `pos` and advance `pos`.
uint32_t nextUtf8Codepoint(std::string_view sv, size_t& pos) noexcept {
    const unsigned char c0 = static_cast<unsigned char>(sv[pos]);
    if ((c0 & 0x80u) == 0) {
        ++pos;
        return c0;
    }
    if ((c0 & 0xE0u) == 0xC0u && pos + 1 < sv.size()) {
        const uint32_t cp = ((static_cast<uint32_t>(c0) & 0x1Fu) << 6u) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(sv[pos + 1])) & 0x3Fu);
        pos += 2;
        return cp;
    }
    if ((c0 & 0xF0u) == 0xE0u && pos + 2 < sv.size()) {
        const uint32_t cp = ((static_cast<uint32_t>(c0) & 0x0Fu) << 12u) |
                            ((static_cast<uint32_t>(static_cast<unsigned char>(sv[pos + 1])) & 0x3Fu) << 6u) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(sv[pos + 2])) & 0x3Fu);
        pos += 3;
        return cp;
    }
    if ((c0 & 0xF8u) == 0xF0u && pos + 3 < sv.size()) {
        const uint32_t cp = ((static_cast<uint32_t>(c0) & 0x07u) << 18u) |
                            ((static_cast<uint32_t>(static_cast<unsigned char>(sv[pos + 1])) & 0x3Fu) << 12u) |
                            ((static_cast<uint32_t>(static_cast<unsigned char>(sv[pos + 2])) & 0x3Fu) << 6u) |
                            (static_cast<uint32_t>(static_cast<unsigned char>(sv[pos + 3])) & 0x3Fu);
        pos += 4;
        return cp;
    }
    ++pos;
    return c0;
}

// Small Hiragana/Katakana yoon/sokuon or prolonged sound mark that attaches to preceding kana
bool isAttachingKana(uint32_t cp) noexcept {
    switch (cp) {
        case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: // ぁぃぅぇぉ
        case 0x3063: // っ
        case 0x3083: case 0x3085: case 0x3087: // ゃゅょ
        case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: // ァィゥェォ
        case 0x30C3: // ッ
        case 0x30E3: case 0x30E5: case 0x30E7: // ャュョ
        case 0x30FC: // ー
            return true;
        default:
            return false;
    }
}

bool isCjkPunctuation(uint32_t cp) noexcept {
    return (cp >= 0x3000 && cp <= 0x303F) || (cp >= 0xFF01 && cp <= 0xFF0F);
}

bool isKaraokeTag(std::string_view name) noexcept {
    return name == "k" || name == "kf" || name == "K" || name == "ko" || name == "kt";
}

KaraokeTagType parseTagType(std::string_view name) noexcept {
    if (name == "kf" || name == "K") return KaraokeTagType::Kf;
    if (name == "ko") return KaraokeTagType::Ko;
    if (name == "kt") return KaraokeTagType::Kt;
    return KaraokeTagType::K;
}

// Split a single contiguous ASCII Latin/Romaji word into syllables
std::vector<std::string> splitLatinWord(std::string_view word) {
    std::vector<std::string> out;
    size_t i = 0;

    while (i < word.size()) {
        const size_t start = i;

        // Consume onset consonants until first vowel
        while (i < word.size() && !isAsciiVowel(static_cast<unsigned char>(word[i]))) {
            ++i;
        }

        if (i >= word.size()) {
            // Trailing consonants with no vowel: attach to previous syllable if one exists
            if (!out.empty()) {
                out.back().append(word.substr(start));
            } else {
                out.emplace_back(word.substr(start));
            }
            break;
        }

        // Consume the single vowel nucleus
        ++i;

        // Decide coda consonants after this vowel:
        // 1. Look ahead at consonant cluster before next vowel (or end of word)
        size_t nextVowel = i;
        while (nextVowel < word.size() && !isAsciiVowel(static_cast<unsigned char>(word[nextVowel]))) {
            ++nextVowel;
        }
        const size_t consCount = nextVowel - i;

        if (nextVowel == word.size()) {
            // Word-ending consonants (e.g. "san", "dan", "pulang", "akan"): absorb into current syllable
            i = word.size();
        } else if (consCount >= 2) {
            const char c0 = toLowerAscii(static_cast<unsigned char>(word[i]));
            const char c1 = toLowerAscii(static_cast<unsigned char>(word[i + 1]));

            // Digraph onset that belongs together with next syllable: sh, ch, ts, ng, kh, sy, ny, ky, gy, hy, by, py, my, ry, dy, ty
            const bool isOnsetDigraph =
                (consCount == 2) && (
                    (c0 == 's' && (c1 == 'h' || c1 == 'y')) ||
                    (c0 == 'c' && c1 == 'h') ||
                    (c0 == 't' && (c1 == 's' || c1 == 'y')) ||
                    (c0 == 'n' && (c1 == 'g' || c1 == 'y')) ||
                    (c0 == 'k' && (c1 == 'h' || c1 == 'y')) ||
                    (c1 == 'y' && (c0 == 'g' || c0 == 'h' || c0 == 'b' || c0 == 'p' || c0 == 'm' || c0 == 'r' || c0 == 'd'))
                );

            if (!isOnsetDigraph) {
                // Attach coda consonant(s) to current syllable:
                // - "ng" followed by another consonant (e.g. "bang-kit") -> absorb 2 ("ng")
                // - Otherwise absorb 1 coda consonant (e.g. "kan-ji", "zut-to", "to-bash" -> handled above since sh is digraph)
                if (consCount >= 3 && c0 == 'n' && c1 == 'g') {
                    i += 2;
                } else {
                    i += 1;
                }
            }
        }

        out.emplace_back(word.substr(start, i - start));
    }

    return out;
}

} // namespace

std::string_view karaokeTagName(KaraokeTagType type) noexcept {
    switch (type) {
        case KaraokeTagType::K: return "k";
        case KaraokeTagType::Kf: return "kf";
        case KaraokeTagType::Ko: return "ko";
        case KaraokeTagType::Kt: return "kt";
    }
    return "kf";
}

std::vector<std::string> autoSyllabify(std::string_view plainText) {
    std::vector<std::string> result;
    size_t i = 0;

    while (i < plainText.size()) {
        // Keep ASS line breaks (\N, \n, \h) attached to previous syllable (or standalone if first)
        if (plainText[i] == '\\' && i + 1 < plainText.size() &&
            (plainText[i + 1] == 'N' || plainText[i + 1] == 'n' || plainText[i + 1] == 'h')) {
            const std::string_view esc = plainText.substr(i, 2);
            if (!result.empty()) {
                result.back().append(esc);
            } else {
                result.emplace_back(esc);
            }
            i += 2;
            continue;
        }

        const unsigned char ch = static_cast<unsigned char>(plainText[i]);

        // ASCII whitespace or punctuation -> attach to previous syllable
        if (isWhitespaceOrPunct(ch)) {
            const size_t start = i;
            while (i < plainText.size()) {
                if (plainText[i] == '\\' && i + 1 < plainText.size() &&
                    (plainText[i + 1] == 'N' || plainText[i + 1] == 'n' || plainText[i + 1] == 'h')) {
                    break;
                }
                if (!isWhitespaceOrPunct(static_cast<unsigned char>(plainText[i]))) {
                    break;
                }
                ++i;
            }
            const std::string_view sep = plainText.substr(start, i - start);
            if (!result.empty()) {
                result.back().append(sep);
            } else {
                result.emplace_back(sep);
            }
            continue;
        }

        // Contiguous ASCII Latin / Romaji word
        if (isAsciiAlpha(ch)) {
            const size_t start = i;
            while (i < plainText.size() && isAsciiAlpha(static_cast<unsigned char>(plainText[i]))) {
                ++i;
            }
            auto wordSyllables = splitLatinWord(plainText.substr(start, i - start));
            for (auto& syl : wordSyllables) {
                result.push_back(std::move(syl));
            }
            continue;
        }

        // UTF-8 non-ASCII (Hiragana, Katakana, Kanji, accented Latin, etc.)
        const size_t cpStart = i;
        const uint32_t cp = nextUtf8Codepoint(plainText, i);
        const std::string_view token = plainText.substr(cpStart, i - cpStart);
        if ((isAttachingKana(cp) || isCjkPunctuation(cp)) && !result.empty()) {
            result.back().append(token);
        } else {
            result.emplace_back(token);
        }
    }

    return result;
}

std::vector<std::string> parsePipeSyllables(std::string_view delimitedText) {
    std::vector<std::string> result;
    if (delimitedText.empty()) {
        return result;
    }
    size_t start = 0;
    while (start <= delimitedText.size()) {
        const size_t sep = delimitedText.find('|', start);
        const size_t end = (sep == std::string_view::npos) ? delimitedText.size() : sep;
        const std::string_view part = delimitedText.substr(start, end - start);
        if (!part.empty()) {
            result.emplace_back(part);
        }
        if (sep == std::string_view::npos) {
            break;
        }
        start = sep + 1;
    }
    return result;
}

std::string formatPipeSyllables(const std::vector<std::string>& syllables) {
    std::string out;
    for (size_t i = 0; i < syllables.size(); ++i) {
        if (i > 0) {
            out.push_back('|');
        }
        out += syllables[i];
    }
    return out;
}

std::vector<KaraokeSyllable> parseKaraokeSyllables(std::string_view rawAssText) {
    const auto rt = AssRichText::parse(rawAssText);
    std::vector<KaraokeSyllable> syllables;

    bool hasPendingTag = false;
    int pendingDur = 0;
    KaraokeTagType pendingType = KaraokeTagType::Kf;

    for (const auto& seg : rt.segments()) {
        if (seg.isOverrideBlock) {
            for (const auto& tag : seg.tags) {
                if (!tag.isComment && isKaraokeTag(tag.name)) {
                    if (hasPendingTag) {
                        // Empty syllable before consecutive \k tag
                        syllables.push_back(KaraokeSyllable{"", pendingDur, pendingType});
                    }
                    pendingDur = std::atoi(tag.value.c_str());
                    pendingType = parseTagType(tag.name);
                    hasPendingTag = true;
                }
            }
        } else {
            if (hasPendingTag) {
                syllables.push_back(KaraokeSyllable{seg.text, pendingDur, pendingType});
                hasPendingTag = false;
            } else if (!syllables.empty()) {
                syllables.back().text += seg.text;
            } else if (!seg.text.empty()) {
                syllables.push_back(KaraokeSyllable{seg.text, 0, KaraokeTagType::Kf});
            }
        }
    }

    if (hasPendingTag) {
        syllables.push_back(KaraokeSyllable{"", pendingDur, pendingType});
    }

    return syllables;
}

std::string stripKaraokeTags(std::string_view rawAssText) {
    const auto rt = AssRichText::parse(rawAssText);
    std::string out;
    for (const auto& seg : rt.segments()) {
        if (!seg.isOverrideBlock) {
            out += seg.text;
            continue;
        }
        std::string kept;
        for (const auto& tag : seg.tags) {
            if (tag.isComment || !isKaraokeTag(tag.name)) {
                kept += tag.serialize();
            }
        }
        if (!kept.empty()) {
            out.push_back('{');
            out += kept;
            out.push_back('}');
        }
    }
    return out;
}

std::string buildKaraokeAssText(
    std::string_view originalRawAssText,
    const std::vector<KaraokeSyllable>& syllables
) {
    // Collect all non-karaoke override blocks anchored to their plain-text byte offsets
    std::string leadingPrefix;
    std::vector<std::pair<size_t, std::string>> midOverrides;
    std::string originalPlain;
    const auto rt = AssRichText::parse(originalRawAssText);
    for (const auto& seg : rt.segments()) {
        if (!seg.isOverrideBlock) {
            originalPlain += seg.text;
            continue;
        }
        std::string kept;
        for (const auto& tag : seg.tags) {
            if (tag.isComment || !isKaraokeTag(tag.name)) {
                kept += tag.serialize();
            }
        }
        if (kept.empty()) {
            continue;
        }
        if (originalPlain.empty()) {
            leadingPrefix += kept;
        } else {
            midOverrides.emplace_back(originalPlain.size(), std::move(kept));
        }
    }

    std::string out;
    if (syllables.empty()) {
        if (!leadingPrefix.empty()) {
            out = "{" + leadingPrefix + "}";
        }
        return out;
    }

    // Verify whether syllable texts still reproduce the original plain text before reinserting mid-line overrides
    std::string joinedSylText;
    for (const auto& s : syllables) {
        joinedSylText += s.text;
    }
    const bool preserveMid = !midOverrides.empty() && (joinedSylText == originalPlain);

    size_t plainCursor = 0;
    size_t midIdx = 0;

    for (size_t i = 0; i < syllables.size(); ++i) {
        const auto& syl = syllables[i];
        out.push_back('{');
        if (i == 0 && !leadingPrefix.empty()) {
            out += leadingPrefix;
        }
        // Attach any mid-line override anchored right at the start of this syllable
        if (preserveMid) {
            while (midIdx < midOverrides.size() && midOverrides[midIdx].first == plainCursor) {
                out += midOverrides[midIdx].second;
                ++midIdx;
            }
        }
        out.push_back('\\');
        out += karaokeTagName(syl.tagType);
        out += std::to_string(std::max(0, syl.durationCs));
        out.push_back('}');

        if (!preserveMid) {
            out += syl.text;
        } else {
            const size_t sylEnd = plainCursor + syl.text.size();
            size_t localPos = 0;
            while (midIdx < midOverrides.size() && midOverrides[midIdx].first < sylEnd) {
                const size_t relPos = midOverrides[midIdx].first - plainCursor;
                if (relPos > localPos) {
                    out.append(syl.text, localPos, relPos - localPos);
                    localPos = relPos;
                }
                out.push_back('{');
                out += midOverrides[midIdx].second;
                out.push_back('}');
                ++midIdx;
            }
            if (localPos < syl.text.size()) {
                out.append(syl.text, localPos, syl.text.size() - localPos);
            }
            plainCursor = sylEnd;
        }
    }

    // Re-attach any trailing non-karaoke override block at end of line
    if (preserveMid) {
        while (midIdx < midOverrides.size()) {
            out.push_back('{');
            out += midOverrides[midIdx].second;
            out.push_back('}');
            ++midIdx;
        }
    }

    return out;
}

void KaraokeTapSession::start(
    std::string originalRawAssText,
    std::vector<std::string> syllables,
    AssTime lineStart,
    AssTime lineEnd,
    KaraokeTagType tagType,
    bool anchorStartToLine
) {
    m_originalRawAssText = std::move(originalRawAssText);
    m_syllables = std::move(syllables);
    m_tapTimes.clear();
    m_lineStart = lineStart;
    m_lineEnd = lineEnd;
    m_tagType = tagType;
    m_active = !m_syllables.empty();
    m_anchoredStart = m_active && anchorStartToLine;
    if (m_anchoredStart) {
        m_tapTimes.push_back(m_lineStart);
    }
}

void KaraokeTapSession::loadTimedSyllables(
    std::string originalRawAssText,
    const std::vector<KaraokeSyllable>& timedSyllables,
    AssTime lineStart,
    AssTime lineEnd
) {
    m_originalRawAssText = std::move(originalRawAssText);
    m_syllables.clear();
    m_tapTimes.clear();
    m_lineStart = lineStart;
    m_lineEnd = lineEnd;
    m_anchoredStart = true;

    if (timedSyllables.empty()) {
        m_active = false;
        return;
    }
    m_tagType = timedSyllables.front().tagType;
    m_syllables.reserve(timedSyllables.size());
    m_tapTimes.reserve(timedSyllables.size() + 1);

    int64_t cursorMs = lineStart.milliseconds();
    m_tapTimes.push_back(AssTime(cursorMs));
    for (const auto& s : timedSyllables) {
        m_syllables.push_back(s.text);
        cursorMs += static_cast<int64_t>(std::max(1, s.durationCs)) * 10;
        m_tapTimes.push_back(AssTime(cursorMs));
    }
    m_active = true;
}

void KaraokeTapSession::reset() {
    m_active = false;
    m_anchoredStart = false;
    m_originalRawAssText.clear();
    m_syllables.clear();
    m_tapTimes.clear();
    m_lineStart = AssTime(0);
    m_lineEnd = AssTime(0);
}

bool KaraokeTapSession::isComplete() const noexcept {
    return m_active && !m_syllables.empty() && m_tapTimes.size() > m_syllables.size();
}

bool KaraokeTapSession::hasSingingSyllable() const noexcept {
    return m_active && !m_syllables.empty() && !m_tapTimes.empty() && !isComplete();
}

size_t KaraokeTapSession::currentSingingSyllableIndex() const noexcept {
    if (m_syllables.empty() || m_tapTimes.empty()) {
        return 0;
    }
    return std::min(m_tapTimes.size() - 1, m_syllables.size() - 1);
}

std::optional<AssTime> KaraokeTapSession::lastTapTime() const noexcept {
    if (m_tapTimes.empty()) {
        return std::nullopt;
    }
    return m_tapTimes.back();
}

bool KaraokeTapSession::tap(AssTime playhead) {
    if (!m_active || m_syllables.empty()) {
        return false;
    }

    // If user scrubbed backward earlier than previously recorded taps (or into an already-completed line),
    // cleanly rewind all taps at or after `playhead` so re-tapping an earlier section works smoothly
    // instead of jamming broken +10ms (\kf1) tags.
    if (!m_tapTimes.empty() && playhead.milliseconds() < m_tapTimes.back().milliseconds()) {
        while (!m_tapTimes.empty() && m_tapTimes.back().milliseconds() >= playhead.milliseconds()) {
            m_tapTimes.pop_back();
        }
        if (m_tapTimes.empty()) {
            m_lineStart = playhead;
            m_tapTimes.push_back(playhead);
            return true;
        }
    }

    if (isComplete()) {
        return false;
    }

    if (!m_tapTimes.empty() && playhead.milliseconds() <= m_tapTimes.back().milliseconds()) {
        // Guard only against identical-frame double tap
        playhead = AssTime(m_tapTimes.back().milliseconds() + 10);
    }
    m_tapTimes.push_back(playhead);
    return true;
}

bool KaraokeTapSession::undoTap() {
    const size_t minTaps = m_anchoredStart ? 1u : 0u;
    if (!m_active || m_tapTimes.size() <= minTaps) {
        return false;
    }
    m_tapTimes.pop_back();
    return true;
}

void KaraokeTapSession::clearTaps() {
    if (!m_active) {
        return;
    }
    m_tapTimes.clear();
    if (m_anchoredStart) {
        m_tapTimes.push_back(m_lineStart);
    }
}

bool KaraokeTapSession::rewindToSyllable(size_t syllableIndex) {
    if (!m_active || m_syllables.empty()) {
        return false;
    }
    const size_t minTaps = m_anchoredStart ? 1u : 0u;
    const size_t targetTaps = std::max(minTaps, std::min(syllableIndex, m_syllables.size()));
    if (m_tapTimes.size() <= targetTaps) {
        return false;
    }
    m_tapTimes.resize(targetTaps);
    return true;
}

bool KaraokeTapSession::shiftBoundariesMs(int64_t deltaMs) {
    if (!m_active || deltaMs == 0 || m_tapTimes.size() < 2) {
        return false;
    }

    const int64_t startMs = m_tapTimes.front().milliseconds();
    const int64_t endLimitMs = effectiveEnd().milliseconds();
    const size_t lastInterior = std::min(m_tapTimes.size() - 1, m_syllables.size() - 1);
    if (lastInterior < 1) {
        return false;
    }

    bool changed = false;
    if (deltaMs < 0) {
        for (size_t i = 1; i <= lastInterior; ++i) {
            const int64_t minAllowed = m_tapTimes[i - 1].milliseconds() + 10;
            const int64_t candidate = std::max(minAllowed, m_tapTimes[i].milliseconds() + deltaMs);
            if (candidate != m_tapTimes[i].milliseconds()) {
                m_tapTimes[i] = AssTime(candidate);
                changed = true;
            }
        }
    } else {
        for (size_t i = lastInterior; i >= 1; --i) {
            const int64_t nextBound = (i + 1 < m_tapTimes.size())
                                          ? m_tapTimes[i + 1].milliseconds()
                                          : std::max(endLimitMs, m_tapTimes[i].milliseconds() + deltaMs + 10);
            const int64_t maxAllowed = std::max(startMs + static_cast<int64_t>(i) * 10, nextBound - 10);
            const int64_t candidate = std::min(maxAllowed, m_tapTimes[i].milliseconds() + deltaMs);
            if (candidate != m_tapTimes[i].milliseconds()) {
                m_tapTimes[i] = AssTime(candidate);
                changed = true;
            }
        }
    }
    return changed;
}

bool KaraokeTapSession::setBoundaryTime(size_t tapIndex, AssTime newTime) {
    if (!m_active || tapIndex >= m_tapTimes.size()) {
        return false;
    }
    int64_t minMs = 0;
    if (tapIndex > 0) {
        minMs = m_tapTimes[tapIndex - 1].milliseconds() + 10;
    }
    int64_t maxMs = std::max(minMs, newTime.milliseconds());
    if (tapIndex + 1 < m_tapTimes.size()) {
        maxMs = std::max(minMs, m_tapTimes[tapIndex + 1].milliseconds() - 10);
    }
    const int64_t clamped = std::clamp(newTime.milliseconds(), minMs, maxMs);
    if (clamped == m_tapTimes[tapIndex].milliseconds()) {
        return false;
    }
    m_tapTimes[tapIndex] = AssTime(clamped);
    return true;
}

bool KaraokeTapSession::finalize(AssTime endTime) {
    if (!m_active || m_syllables.empty()) {
        return false;
    }
    if (m_tapTimes.empty()) {
        m_tapTimes.push_back(m_lineStart);
    }
    if (endTime.milliseconds() <= m_tapTimes.back().milliseconds()) {
        endTime = AssTime(m_tapTimes.back().milliseconds() + 100);
    }
    // If user finalized early before tapping all syllables, distribute remaining time evenly
    const size_t remaining = (m_syllables.size() >= m_tapTimes.size())
                                 ? (m_syllables.size() - m_tapTimes.size() + 1)
                                 : 0;
    if (remaining > 1) {
        const int64_t startMs = m_tapTimes.back().milliseconds();
        const int64_t spanMs = endTime.milliseconds() - startMs;
        for (size_t k = 1; k < remaining; ++k) {
            const int64_t t = startMs + (spanMs * static_cast<int64_t>(k)) / static_cast<int64_t>(remaining);
            m_tapTimes.push_back(AssTime(t));
        }
    }
    if (m_tapTimes.size() == m_syllables.size()) {
        m_tapTimes.push_back(endTime);
    } else if (m_tapTimes.size() > m_syllables.size()) {
        m_tapTimes.back() = endTime;
    }
    return true;
}

AssTime KaraokeTapSession::effectiveStart() const noexcept {
    if (!m_tapTimes.empty()) {
        return m_tapTimes.front();
    }
    return m_lineStart;
}

AssTime KaraokeTapSession::effectiveEnd() const noexcept {
    if (m_tapTimes.size() > m_syllables.size()) {
        return m_tapTimes.back();
    }
    if (!m_tapTimes.empty() && m_tapTimes.back() >= m_lineEnd) {
        return m_tapTimes.back() + 500;
    }
    return m_lineEnd;
}

std::vector<KaraokeSyllable> KaraokeTapSession::buildSyllables() const {
    std::vector<KaraokeSyllable> out;
    out.reserve(m_syllables.size());
    if (m_syllables.empty()) {
        return out;
    }

    const int64_t fallbackEndMs = effectiveEnd().milliseconds();
    const int64_t fallbackStartMs = effectiveStart().milliseconds();
    const int64_t totalDurMs = std::max<int64_t>(10, fallbackEndMs - fallbackStartMs);

    for (size_t i = 0; i < m_syllables.size(); ++i) {
        int durCs = 0;
        if (i + 1 < m_tapTimes.size()) {
            const int64_t deltaMs = m_tapTimes[i + 1].milliseconds() - m_tapTimes[i].milliseconds();
            durCs = static_cast<int>(std::max<int64_t>(1, (deltaMs + 5) / 10));
        } else if (i < m_tapTimes.size()) {
            // Last tapped syllable waiting for next tap / finalize
            const int64_t remCount = static_cast<int64_t>(m_syllables.size() - i);
            const int64_t remMs = std::max<int64_t>(10 * remCount, fallbackEndMs - m_tapTimes[i].milliseconds());
            durCs = static_cast<int>(std::max<int64_t>(1, (remMs / remCount + 5) / 10));
        } else {
            // Untapped future syllable: provisional equal share
            const int64_t shareMs = totalDurMs / static_cast<int64_t>(m_syllables.size());
            durCs = static_cast<int>(std::max<int64_t>(1, (shareMs + 5) / 10));
        }

        out.push_back(KaraokeSyllable{m_syllables[i], durCs, m_tagType});
    }

    // Enforce Aegisub centisecond rounding invariant when finalized:
    // sum(durationCs) == round((effectiveEnd - effectiveStart) / 10.0) so syllable sweep never drifts.
    if (isComplete() && !out.empty()) {
        const int targetTotalCs = static_cast<int>(std::max<int64_t>(
            static_cast<int64_t>(out.size()),
            (totalDurMs + 5) / 10
        ));
        int currentSumCs = 0;
        size_t longestIdx = out.size() - 1;
        for (size_t i = 0; i < out.size(); ++i) {
            currentSumCs += out[i].durationCs;
            if (out[i].durationCs >= out[longestIdx].durationCs) {
                longestIdx = i;
            }
        }
        const int diffCs = targetTotalCs - currentSumCs;
        if (diffCs != 0) {
            if (out.back().durationCs + diffCs >= 1) {
                out.back().durationCs += diffCs;
            } else if (out[longestIdx].durationCs + diffCs >= 1) {
                out[longestIdx].durationCs += diffCs;
            }
        }
    }

    return out;
}

std::string KaraokeTapSession::buildAssText() const {
    return buildKaraokeAssText(m_originalRawAssText, buildSyllables());
}

} // namespace aegicut::core

#include "core/KaraokeEngine.hpp"

#include "core/LocaleSafeText.hpp"
#include "core/OverrideTag.hpp"

#include <algorithm>
#include <cmath>

namespace aegicut::core {

namespace {

bool isAsciiAlpha(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool isAsciiVowel(unsigned char c) noexcept {
    const char lc = toLowerAsciiChar(c);
    return lc == 'a' || lc == 'e' || lc == 'i' || lc == 'o' || lc == 'u';
}

char toLowerAscii(unsigned char c) noexcept {
    return toLowerAsciiChar(c);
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
    if (name == "kf") return KaraokeTagType::Kf;
    if (name == "K") return KaraokeTagType::KCap;
    if (name == "ko") return KaraokeTagType::Ko;
    if (name == "kt") return KaraokeTagType::Kt;
    return KaraokeTagType::K;
}

bool isByteInsideFuriganaToken(std::string_view token, size_t byteOffset) noexcept {
    size_t pos = 0;
    while (pos < token.size()) {
        const size_t pipe = token.find('|', pos);
        if (pipe == std::string_view::npos) {
            return false;
        }
        size_t runStart = pipe;
        while (runStart > 0) {
            const unsigned char c = static_cast<unsigned char>(token[runStart - 1]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                break;
            }
            --runStart;
        }
        size_t runEnd = pipe + 1;
        while (runEnd < token.size()) {
            const unsigned char c = static_cast<unsigned char>(token[runEnd]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                break;
            }
            ++runEnd;
        }
        if (byteOffset > runStart && byteOffset < runEnd) {
            return true;
        }
        pos = runEnd;
    }
    return false;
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
        case KaraokeTagType::KCap: return "K";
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

std::vector<std::string> autoWordSplit(std::string_view plainText) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < plainText.size()) {
        // Keep ASS line breaks attached to previous word (or start new token if leading)
        if (plainText[i] == '\\' && i + 1 < plainText.size() &&
            (plainText[i + 1] == 'N' || plainText[i + 1] == 'n' || plainText[i + 1] == 'h')) {
            const std::string_view esc = plainText.substr(i, 2);
            if (!out.empty()) {
                out.back().append(esc);
            } else {
                out.emplace_back(esc);
            }
            i += 2;
            continue;
        }

        // Consume non-whitespace word body (stops before whitespace or \N/\n/\h)
        const size_t start = i;
        while (i < plainText.size()) {
            if (plainText[i] == '\\' && i + 1 < plainText.size() &&
                (plainText[i + 1] == 'N' || plainText[i + 1] == 'n' || plainText[i + 1] == 'h')) {
                break;
            }
            const unsigned char c = static_cast<unsigned char>(plainText[i]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                break;
            }
            ++i;
        }
        // Attach trailing spaces directly after this word so concat(out) == plainText
        while (i < plainText.size()) {
            const unsigned char c = static_cast<unsigned char>(plainText[i]);
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                break;
            }
            ++i;
        }
        if (i > start) {
            out.emplace_back(plainText.substr(start, i - start));
        }
    }
    return out;
}

FuriganaSegment parseFuriganaToken(std::string_view token) {
    FuriganaSegment seg;
    const size_t pipe = token.find('|');
    if (pipe == std::string_view::npos) {
        seg.base = std::string(token);
        return seg;
    }
    seg.base = std::string(token.substr(0, pipe));
    seg.ruby = std::string(token.substr(pipe + 1));
    return seg;
}

std::string formatFuriganaToken(std::string_view base, std::string_view ruby) {
    if (ruby.empty()) {
        return std::string(base);
    }
    std::string out;
    out.reserve(base.size() + 1 + ruby.size());
    out.append(base);
    out.push_back('|');
    out.append(ruby);
    return out;
}

std::string stripFuriganaMarkup(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '|') {
            // Skip ruby text up to next whitespace, ASS override brace, or ASS line break
            ++i;
            while (i < text.size()) {
                const char c = text[i];
                if (c == ' ' || c == '\t' || c == '{' || c == '}' ||
                    (c == '\\' && i + 1 < text.size() && (text[i + 1] == 'N' || text[i + 1] == 'n' || text[i + 1] == 'h'))) {
                    break;
                }
                ++i;
            }
            continue;
        }
        out.push_back(text[i]);
        ++i;
    }
    return out;
}

std::vector<KaraokeSyllable> mapKanjiSyllables(
    const std::vector<KaraokeSyllable>& timedKana,
    const std::vector<std::string>& kanjiGroups,
    const std::vector<size_t>& kanaCountsPerGroup,
    bool attachRubyMarkup
) {
    std::vector<KaraokeSyllable> out;
    if (kanjiGroups.empty()) {
        return out;
    }
    if (timedKana.empty()) {
        for (const auto& g : kanjiGroups) {
            out.push_back(KaraokeSyllable{g, 0, KaraokeTagType::Kf});
        }
        return out;
    }

    const KaraokeTagType tagType = timedKana.front().tagType;
    std::vector<size_t> counts(kanjiGroups.size(), 0);

    if (kanaCountsPerGroup.size() == kanjiGroups.size()) {
        counts = kanaCountsPerGroup;
    } else {
        // Proportional auto-distribution across kanjiGroups preserving every timedKana syllable
        const size_t totalKana = timedKana.size();
        const size_t nGroups = kanjiGroups.size();
        size_t assigned = 0;
        for (size_t g = 0; g < nGroups; ++g) {
            const size_t targetCum = ((g + 1) * totalKana) / nGroups;
            counts[g] = (targetCum > assigned) ? (targetCum - assigned) : 0u;
            assigned += counts[g];
        }
        if (assigned < totalKana) {
            counts.back() += (totalKana - assigned);
        }
    }

    out.reserve(kanjiGroups.size());
    size_t kIdx = 0;
    for (size_t g = 0; g < kanjiGroups.size(); ++g) {
        int sumCs = 0;
        std::string combinedRuby;
        const size_t take = std::min(counts[g], timedKana.size() - kIdx);
        for (size_t t = 0; t < take; ++t) {
            sumCs += std::max(0, timedKana[kIdx].durationCs);
            combinedRuby += timedKana[kIdx].text;
            ++kIdx;
        }
        // Attach any trailing leftover kana on the final group so total duration is conserved 100%
        if (g + 1 == kanjiGroups.size()) {
            while (kIdx < timedKana.size()) {
                sumCs += std::max(0, timedKana[kIdx].durationCs);
                combinedRuby += timedKana[kIdx].text;
                ++kIdx;
            }
        }

        // Only attach `|ruby` when base differs from ruby and ruby has visible content
        std::string token = kanjiGroups[g];
        if (attachRubyMarkup && !combinedRuby.empty() && combinedRuby != kanjiGroups[g]) {
            // Trim trailing spaces from ruby so spaces stay on base cleanly
            std::string trimmedRuby = combinedRuby;
            while (!trimmedRuby.empty() && (trimmedRuby.back() == ' ' || trimmedRuby.back() == '\t')) {
                trimmedRuby.pop_back();
            }
            if (!trimmedRuby.empty() && trimmedRuby != kanjiGroups[g]) {
                token = formatFuriganaToken(kanjiGroups[g], trimmedRuby);
            }
        }
        out.push_back(KaraokeSyllable{std::move(token), sumCs, tagType});
    }
    return out;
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
    int pendingStartOffsetCs = -1;

    for (const auto& seg : rt.segments()) {
        if (seg.isOverrideBlock) {
            for (const auto& tag : seg.tags) {
                if (!tag.isComment && isKaraokeTag(tag.name)) {
                    const int val = parseIntInvariant(tag.value).value_or(0);
                    const KaraokeTagType kind = parseTagType(tag.name);
                    if (kind == KaraokeTagType::Kt) {
                        if (hasPendingTag) {
                            syllables.push_back(KaraokeSyllable{"", pendingDur, pendingType, pendingStartOffsetCs});
                            hasPendingTag = false;
                        }
                        pendingStartOffsetCs = std::max(0, val);
                        continue;
                    }
                    if (hasPendingTag) {
                        // Empty syllable before consecutive \k tag
                        syllables.push_back(KaraokeSyllable{"", pendingDur, pendingType, pendingStartOffsetCs});
                        pendingStartOffsetCs = -1;
                    }
                    pendingDur = val;
                    pendingType = kind;
                    hasPendingTag = true;
                }
            }
        } else {
            if (hasPendingTag) {
                syllables.push_back(KaraokeSyllable{seg.text, pendingDur, pendingType, pendingStartOffsetCs});
                hasPendingTag = false;
                pendingStartOffsetCs = -1;
            } else if (pendingStartOffsetCs >= 0) {
                syllables.push_back(KaraokeSyllable{seg.text, 0, KaraokeTagType::Kt, pendingStartOffsetCs});
                pendingStartOffsetCs = -1;
            } else if (!syllables.empty()) {
                syllables.back().text += seg.text;
            } else if (!seg.text.empty()) {
                syllables.push_back(KaraokeSyllable{seg.text, 0, KaraokeTagType::Kf, -1});
            }
        }
    }

    if (hasPendingTag) {
        syllables.push_back(KaraokeSyllable{"", pendingDur, pendingType, pendingStartOffsetCs});
    } else if (pendingStartOffsetCs >= 0) {
        syllables.push_back(KaraokeSyllable{"", 0, KaraokeTagType::Kt, pendingStartOffsetCs});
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

size_t furiganaSafeSplitOffset(std::string_view token) noexcept {
    if (token.empty()) {
        return 0;
    }
    std::vector<size_t> offsets;
    offsets.reserve(token.size());
    size_t i = 0;
    while (i < token.size()) {
        offsets.push_back(i);
        const unsigned char lead = static_cast<unsigned char>(token[i]);
        size_t len = 1;
        if ((lead & 0x80u) == 0x00u) len = 1;
        else if ((lead & 0xE0u) == 0xC0u) len = 2;
        else if ((lead & 0xF0u) == 0xE0u) len = 3;
        else if ((lead & 0xF8u) == 0xF0u) len = 4;
        size_t adv = 1;
        while (adv < len && (i + adv) < token.size() &&
               (static_cast<unsigned char>(token[i + adv]) & 0xC0u) == 0x80u) {
            ++adv;
        }
        i += adv;
    }
    if (offsets.size() < 2) {
        return 0;
    }

    const size_t midIdx = offsets.size() / 2;
    const size_t midByte = offsets[midIdx];
    if (!isByteInsideFuriganaToken(token, midByte)) {
        return midByte;
    }

    // Midpoint lands inside a `kanji|reading` pair; look outward for the nearest safe boundary
    for (size_t delta = 1; delta < offsets.size(); ++delta) {
        if (midIdx >= delta && (midIdx - delta) > 0) {
            const size_t leftByte = offsets[midIdx - delta];
            if (!isByteInsideFuriganaToken(token, leftByte)) {
                return leftByte;
            }
        }
        if (midIdx + delta < offsets.size()) {
            const size_t rightByte = offsets[midIdx + delta];
            if (!isByteInsideFuriganaToken(token, rightByte)) {
                return rightByte;
            }
        }
    }
    return 0;
}

std::vector<KaraokeSyllable> scaleKaraokeSyllablesToDuration(
    const std::vector<KaraokeSyllable>& syllables,
    int64_t newDurationMs
) {
    if (syllables.empty()) {
        return {};
    }

    const size_t n = syllables.size();
    const int64_t safeNewMs = std::max<int64_t>(10, newDurationMs);
    const int64_t targetTotalCs = std::max<int64_t>(
        static_cast<int64_t>(n),
        (safeNewMs + 5) / 10
    );

    std::vector<double> weights(n, 1.0);
    double oldTotalCs = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double w = static_cast<double>(std::max(1, syllables[i].durationCs));
        weights[i] = w;
        oldTotalCs += w;
    }
    if (oldTotalCs <= 0.0) {
        oldTotalCs = static_cast<double>(n);
        std::fill(weights.begin(), weights.end(), 1.0);
    }

    struct RemainderEntry {
        size_t index{0};
        double remainder{0.0};
    };

    std::vector<int64_t> scaled(n, 1);
    std::vector<RemainderEntry> remainders;
    remainders.reserve(n);

    int64_t sumScaled = 0;
    const double scaleRatio = static_cast<double>(targetTotalCs) / oldTotalCs;
    for (size_t i = 0; i < n; ++i) {
        const double exact = weights[i] * scaleRatio;
        const int64_t floored = std::max<int64_t>(1, static_cast<int64_t>(std::floor(exact)));
        scaled[i] = floored;
        sumScaled += floored;
        remainders.push_back(RemainderEntry{i, exact - static_cast<double>(floored)});
    }

    if (sumScaled < targetTotalCs) {
        int64_t remaining = targetTotalCs - sumScaled;
        std::stable_sort(remainders.begin(), remainders.end(), [](const RemainderEntry& a, const RemainderEntry& b) {
            return a.remainder > b.remainder;
        });
        size_t cursor = 0;
        while (remaining > 0) {
            scaled[remainders[cursor % n].index] += 1;
            ++cursor;
            --remaining;
        }
    } else if (sumScaled > targetTotalCs) {
        int64_t excess = sumScaled - targetTotalCs;
        std::stable_sort(remainders.begin(), remainders.end(), [](const RemainderEntry& a, const RemainderEntry& b) {
            return a.remainder < b.remainder;
        });
        while (excess > 0) {
            bool trimmedAny = false;
            for (const auto& entry : remainders) {
                if (excess == 0) {
                    break;
                }
                if (scaled[entry.index] > 1) {
                    scaled[entry.index] -= 1;
                    --excess;
                    trimmedAny = true;
                }
            }
            if (!trimmedAny) {
                break;
            }
        }
    }

    std::vector<KaraokeSyllable> out = syllables;
    for (size_t i = 0; i < n; ++i) {
        out[i].durationCs = static_cast<int>(scaled[i]);
        if (out[i].startOffsetCs >= 0) {
            out[i].startOffsetCs = static_cast<int>(std::max<int64_t>(
                0,
                std::llround(static_cast<double>(out[i].startOffsetCs) * scaleRatio)
            ));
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
        if (syl.tagType == KaraokeTagType::Kt) {
            out.push_back('\\');
            out += karaokeTagName(KaraokeTagType::Kt);
            out += std::to_string(std::max(0, syl.startOffsetCs >= 0 ? syl.startOffsetCs : syl.durationCs));
        } else {
            if (syl.startOffsetCs >= 0) {
                out += "\\kt";
                out += std::to_string(syl.startOffsetCs);
            }
            out.push_back('\\');
            out += karaokeTagName(syl.tagType);
            out += std::to_string(std::max(0, syl.durationCs));
        }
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
    m_syllableTagTypes.assign(m_syllables.size(), tagType);
    m_syllableStartOffsetsCs.assign(m_syllables.size(), -1);
    m_tapTimes.clear();
    m_lineStart = lineStart;
    m_lineEnd = lineEnd;
    m_tagType = tagType;
    m_active = !m_syllables.empty();
    m_anchoredStart = m_active && anchorStartToLine;
    m_pendingHoldRelease.reset();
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
    m_syllableTagTypes.clear();
    m_syllableStartOffsetsCs.clear();
    m_tapTimes.clear();
    m_lineStart = lineStart;
    m_lineEnd = lineEnd;
    m_anchoredStart = true;
    m_pendingHoldRelease.reset();

    if (timedSyllables.empty()) {
        m_active = false;
        return;
    }
    m_tagType = timedSyllables.front().tagType;
    m_syllables.reserve(timedSyllables.size());
    m_syllableTagTypes.reserve(timedSyllables.size());
    m_syllableStartOffsetsCs.reserve(timedSyllables.size());
    m_tapTimes.reserve(timedSyllables.size() + 1);

    const int64_t lineStartMs = lineStart.milliseconds();
    int64_t cursorMs = lineStartMs;
    m_tapTimes.push_back(AssTime(cursorMs));
    for (const auto& s : timedSyllables) {
        m_syllables.push_back(s.text);
        m_syllableTagTypes.push_back(s.tagType);
        m_syllableStartOffsetsCs.push_back(s.startOffsetCs);

        const int64_t absOffsetCs = (s.startOffsetCs >= 0)
                                        ? s.startOffsetCs
                                        : ((s.tagType == KaraokeTagType::Kt) ? s.durationCs : -1);
        if (absOffsetCs >= 0) {
            const int64_t absStartMs = std::max<int64_t>(0, lineStartMs + absOffsetCs * 10);
            m_tapTimes.back() = AssTime(absStartMs);
            cursorMs = absStartMs;
            if (s.tagType != KaraokeTagType::Kt && s.durationCs > 0) {
                cursorMs += static_cast<int64_t>(s.durationCs) * 10;
            }
        } else {
            cursorMs += static_cast<int64_t>(std::max(1, s.durationCs)) * 10;
        }
        m_tapTimes.push_back(AssTime(cursorMs));
    }
    m_active = true;
}

void KaraokeTapSession::reset() {
    m_active = false;
    m_anchoredStart = false;
    m_originalRawAssText.clear();
    m_syllables.clear();
    m_syllableTagTypes.clear();
    m_syllableStartOffsetsCs.clear();
    m_tapTimes.clear();
    m_lineStart = AssTime(0);
    m_lineEnd = AssTime(0);
    m_pendingHoldRelease.reset();
}

void KaraokeTapSession::setTagType(KaraokeTagType tagType) noexcept {
    m_tagType = tagType;
    std::fill(m_syllableTagTypes.begin(), m_syllableTagTypes.end(), tagType);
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
        m_pendingHoldRelease.reset();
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

    // Hold-to-Sing auto-blank: if the previous vocal syllable was released earlier and a musical rest
    // >= m_pendingHoldMinGapMs elapsed before this tap, insert an empty silent syllable `{\k..}`!
    if (m_pendingHoldRelease.has_value() && !m_tapTimes.empty() && m_tapTimes.size() < m_syllables.size()) {
        const int64_t relMs = m_pendingHoldRelease->milliseconds();
        m_pendingHoldRelease.reset();
        if (relMs > m_tapTimes.back().milliseconds() + 10 &&
            playhead.milliseconds() - relMs >= m_pendingHoldMinGapMs) {
            const size_t insertSylIdx = m_tapTimes.size();
            m_syllables.insert(m_syllables.begin() + static_cast<std::ptrdiff_t>(insertSylIdx), std::string{});
            if (insertSylIdx <= m_syllableTagTypes.size()) {
                m_syllableTagTypes.insert(m_syllableTagTypes.begin() + static_cast<std::ptrdiff_t>(insertSylIdx), m_tagType);
            }
            if (insertSylIdx <= m_syllableStartOffsetsCs.size()) {
                m_syllableStartOffsetsCs.insert(m_syllableStartOffsetsCs.begin() + static_cast<std::ptrdiff_t>(insertSylIdx), -1);
            }
            m_tapTimes.push_back(AssTime(relMs));
        }
    } else {
        m_pendingHoldRelease.reset();
    }

    if (!m_tapTimes.empty() && playhead.milliseconds() <= m_tapTimes.back().milliseconds()) {
        // Guard only against identical-frame double tap
        playhead = AssTime(m_tapTimes.back().milliseconds() + 10);
    }
    m_tapTimes.push_back(playhead);
    return true;
}

bool KaraokeTapSession::holdReleaseTap(AssTime releaseTime, int64_t minGapMs) {
    if (!m_active || m_tapTimes.empty() || isComplete()) {
        return false;
    }
    if (releaseTime.milliseconds() <= m_tapTimes.back().milliseconds() + 10) {
        return false;
    }
    m_pendingHoldRelease = releaseTime;
    m_pendingHoldMinGapMs = std::max<int64_t>(40, minGapMs);
    return true;
}

bool KaraokeTapSession::punchInTap(size_t syllableIndex, AssTime playhead) {
    if (!m_active || m_syllables.empty() || syllableIndex > m_syllables.size()) {
        return false;
    }
    m_pendingHoldRelease.reset();
    if (syllableIndex < m_tapTimes.size()) {
        // Non-destructively adjust this boundary in-place without deleting subsequent taps
        return setBoundaryTime(syllableIndex, playhead);
    }
    if (syllableIndex == m_tapTimes.size()) {
        return tap(playhead);
    }
    return false;
}

bool KaraokeTapSession::splitSyllableAt(size_t syllableIndex, size_t byteOffset) {
    if (!m_active || syllableIndex >= m_syllables.size()) {
        return false;
    }
    const std::string& orig = m_syllables[syllableIndex];
    if (byteOffset == 0 || byteOffset >= orig.size()) {
        return false;
    }
    if (isByteInsideFuriganaToken(orig, byteOffset)) {
        return false;
    }
    m_pendingHoldRelease.reset();
    std::string left = orig.substr(0, byteOffset);
    std::string right = orig.substr(byteOffset);

    m_syllables[syllableIndex] = left;
    m_syllables.insert(m_syllables.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1), right);
    if (syllableIndex < m_syllableTagTypes.size()) {
        const KaraokeTagType kind = m_syllableTagTypes[syllableIndex];
        m_syllableTagTypes.insert(m_syllableTagTypes.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1), kind);
    }
    if (syllableIndex < m_syllableStartOffsetsCs.size()) {
        m_syllableStartOffsetsCs.insert(m_syllableStartOffsetsCs.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1), -1);
    }

    // If this syllable already has both start and end boundaries, insert a proportional interior boundary
    if (syllableIndex + 1 < m_tapTimes.size()) {
        const int64_t t0 = m_tapTimes[syllableIndex].milliseconds();
        const int64_t t1 = m_tapTimes[syllableIndex + 1].milliseconds();
        const int64_t span = t1 - t0;
        if (span >= 20) {
            const double ratio = static_cast<double>(left.size()) / static_cast<double>(orig.size());
            const int64_t mid = std::clamp(
                t0 + static_cast<int64_t>(std::llround(static_cast<double>(span) * ratio)),
                t0 + 10,
                t1 - 10
            );
            m_tapTimes.insert(m_tapTimes.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1), AssTime(mid));
        } else {
            // Ensure >= 10ms per half by expanding right boundary slightly if needed
            m_tapTimes.insert(m_tapTimes.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1), AssTime(t0 + 10));
            for (size_t k = syllableIndex + 2; k < m_tapTimes.size(); ++k) {
                if (m_tapTimes[k].milliseconds() < m_tapTimes[k - 1].milliseconds() + 10) {
                    m_tapTimes[k] = AssTime(m_tapTimes[k - 1].milliseconds() + 10);
                }
            }
        }
    }
    return true;
}

bool KaraokeTapSession::mergeSyllableWithNext(size_t syllableIndex) {
    if (!m_active || syllableIndex + 1 >= m_syllables.size()) {
        return false;
    }
    m_pendingHoldRelease.reset();
    m_syllables[syllableIndex] += m_syllables[syllableIndex + 1];
    m_syllables.erase(m_syllables.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1));
    if (syllableIndex + 1 < m_syllableTagTypes.size()) {
        m_syllableTagTypes.erase(m_syllableTagTypes.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1));
    }
    if (syllableIndex + 1 < m_syllableStartOffsetsCs.size()) {
        m_syllableStartOffsetsCs.erase(m_syllableStartOffsetsCs.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1));
    }

    if (syllableIndex + 1 < m_tapTimes.size()) {
        m_tapTimes.erase(m_tapTimes.begin() + static_cast<std::ptrdiff_t>(syllableIndex + 1));
    }
    return true;
}

bool KaraokeTapSession::undoTap() {
    m_pendingHoldRelease.reset();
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
    m_pendingHoldRelease.reset();
    m_tapTimes.clear();
    if (m_anchoredStart) {
        m_tapTimes.push_back(m_lineStart);
    }
}

bool KaraokeTapSession::rewindToSyllable(size_t syllableIndex) {
    if (!m_active || m_syllables.empty()) {
        return false;
    }
    m_pendingHoldRelease.reset();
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

bool KaraokeTapSession::rippleShiftBoundary(size_t tapIndex, AssTime newTime) {
    if (!m_active || tapIndex >= m_tapTimes.size()) {
        return false;
    }
    const int64_t minMs = (tapIndex > 0) ? (m_tapTimes[tapIndex - 1].milliseconds() + 10) : 0;
    const int64_t targetMs = std::max(minMs, newTime.milliseconds());
    const int64_t deltaMs = targetMs - m_tapTimes[tapIndex].milliseconds();
    if (deltaMs == 0) {
        return false;
    }
    for (size_t k = tapIndex; k < m_tapTimes.size(); ++k) {
        const int64_t floorMs = (k > 0) ? (m_tapTimes[k - 1].milliseconds() + 10) : 0;
        m_tapTimes[k] = AssTime(std::max(floorMs, m_tapTimes[k].milliseconds() + deltaMs));
    }
    return true;
}

bool KaraokeTapSession::finalize(AssTime endTime) {
    if (!m_active || m_syllables.empty()) {
        return false;
    }
    m_pendingHoldRelease.reset();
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

        const KaraokeTagType sylTagType =
            (i < m_syllableTagTypes.size()) ? m_syllableTagTypes[i] : m_tagType;
        const int sylStartOffsetCs =
            (i < m_syllableStartOffsetsCs.size()) ? m_syllableStartOffsetsCs[i] : -1;
        out.push_back(KaraokeSyllable{m_syllables[i], durCs, sylTagType, sylStartOffsetCs});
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

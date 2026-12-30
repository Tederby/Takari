#include "core/OverrideTag.hpp"

#include "core/LocaleSafeText.hpp"

#include <array>
#include <cmath>
#include <cstdio>

namespace aegicut::core {

namespace {

// Longest-first list of known ASS override tag names (without leading '\')
constexpr std::array<std::string_view, 57> kKnownTags = {
    "alpha", "fscx", "fscy", "xbord", "ybord", "xshad", "yshad",
    "iclip", "clip", "bord", "shad", "blur", "move", "fade",
    "fsp", "frx", "fry", "frz", "fax", "fay", "fad", "pos", "org", "pbo",
    "1c", "2c", "3c", "4c", "1a", "2a", "3a", "4a",
    "fn", "fs", "fe", "fr", "an", "be", "kf", "ko", "kt",
    "a", "b", "c", "i", "k", "K", "p", "q", "r", "s", "t", "u",
    "1vc", "2vc", "3vc", "4vc"
};

std::string formatNumber(double value) {
    return formatDoubleInvariant(value, 2);
}

std::optional<double> parseDouble(std::string_view sv) {
    return parseDoubleInvariant(sv);
}

bool parseParenDoubles(std::string_view val, std::vector<double>& out) {
    out.clear();
    if (val.size() < 2 || val.front() != '(' || val.back() != ')') {
        return false;
    }
    std::string_view inner = val.substr(1, val.size() - 2);
    size_t pos = 0;
    while (pos <= inner.size()) {
        const size_t comma = inner.find(',', pos);
        const std::string_view tok = (comma == std::string_view::npos) ? inner.substr(pos) : inner.substr(pos, comma - pos);
        const auto parsed = parseDouble(tok);
        if (!parsed) {
            return false;
        }
        out.push_back(*parsed);
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return !out.empty();
}

std::vector<OverrideTag> parseOverrideBlockContents(std::string_view content) {
    std::vector<OverrideTag> tags;
    size_t i = 0;

    while (i < content.size()) {
        if (content[i] != '\\') {
            const size_t nextSlash = content.find('\\', i);
            const size_t endPos = (nextSlash == std::string_view::npos) ? content.size() : nextSlash;
            OverrideTag comment;
            comment.isComment = true;
            comment.raw = std::string(content.substr(i, endPos - i));
            comment.value = comment.raw;
            tags.push_back(std::move(comment));
            i = endPos;
            continue;
        }

        // Parse a tag starting at content[i] == '\\'
        const size_t start = i;
        ++i; // skip '\'

        // Scan until next top-level '\' (respecting nested parentheses, e.g. \t(0,500,\fscx120))
        int parenDepth = 0;
        size_t tagEnd = i;
        while (tagEnd < content.size()) {
            const char ch = content[tagEnd];
            if (ch == '(') {
                ++parenDepth;
            } else if (ch == ')' && parenDepth > 0) {
                --parenDepth;
            } else if (ch == '\\' && parenDepth == 0) {
                break;
            }
            ++tagEnd;
        }

        const std::string_view token = content.substr(start, tagEnd - start);
        const std::string_view body = content.substr(i, tagEnd - i);

        OverrideTag tag;
        tag.raw = std::string(token);

        bool matched = false;
        for (const auto known : kKnownTags) {
            if (body.size() >= known.size() && body.substr(0, known.size()) == known) {
                // Guard against partial prefix collision (e.g. "\fscx" vs "\fs", "\frz" vs "\fr")
                // kKnownTags is ordered longest-first, so longest match wins!
                // Extra check for single-letter/short tags followed by letters that aren't part of hex/params
                if (known == "fn" || known == "r") {
                    tag.name = std::string(known);
                    tag.value = std::string(body.substr(known.size()));
                    matched = true;
                    break;
                }
                if (known == "c") {
                    if (body.size() > 1 && body[1] != '&' && body[1] != 'H' && body[1] != 'h') {
                        continue;
                    }
                } else if (known.size() == 1) {
                    // Single-letter tags (a, b, i, k, K, p, q, s, t, u) must not consume
                    // unknown alphabetic tags like \unknown42 or \custom.
                    if (body.size() > 1) {
                        const char nextCh = body[1];
                        const bool isAlpha = (nextCh >= 'a' && nextCh <= 'z') || (nextCh >= 'A' && nextCh <= 'Z');
                        if (isAlpha) {
                            continue;
                        }
                    }
                }
                tag.name = std::string(known);
                tag.value = std::string(body.substr(known.size()));
                matched = true;
                break;
            }
        }

        if (!matched) {
            // Unknown custom tag: split at first '(' or digit or keep entire body as name
            size_t split = 0;
            while (split < body.size() && ((body[split] >= 'a' && body[split] <= 'z') || (body[split] >= 'A' && body[split] <= 'Z'))) {
                ++split;
            }
            tag.name = std::string(body.substr(0, split));
            tag.value = std::string(body.substr(split));
        }

        tags.push_back(std::move(tag));
        i = tagEnd;
    }

    return tags;
}

} // namespace

std::string OverrideTag::serialize() const {
    if (!raw.empty()) {
        return raw;
    }
    if (isComment) {
        return value;
    }
    return "\\" + name + value;
}

std::string TextSegment::serialize() const {
    if (!isOverrideBlock) {
        return text;
    }
    if (!dirty && !rawBlock.empty()) {
        return rawBlock;
    }
    if (tags.empty()) {
        return {};
    }
    std::string out;
    out.push_back('{');
    for (const auto& tag : tags) {
        out += tag.serialize();
    }
    out.push_back('}');
    return out;
}

AssRichText AssRichText::parse(std::string_view rawText) {
    AssRichText result;
    size_t i = 0;

    while (i < rawText.size()) {
        const size_t open = rawText.find('{', i);
        if (open == std::string_view::npos) {
            TextSegment seg;
            seg.isOverrideBlock = false;
            seg.text = std::string(rawText.substr(i));
            result.m_segments.push_back(std::move(seg));
            break;
        }

        if (open > i) {
            TextSegment seg;
            seg.isOverrideBlock = false;
            seg.text = std::string(rawText.substr(i, open - i));
            result.m_segments.push_back(std::move(seg));
        }

        const size_t close = rawText.find('}', open + 1);
        if (close == std::string_view::npos) {
            result.m_hasUnclosedBraces = true;
            TextSegment seg;
            seg.isOverrideBlock = false;
            seg.text = std::string(rawText.substr(open));
            result.m_segments.push_back(std::move(seg));
            break;
        }

        TextSegment block;
        block.isOverrideBlock = true;
        block.rawBlock = std::string(rawText.substr(open, close - open + 1));
        block.tags = parseOverrideBlockContents(rawText.substr(open + 1, close - open - 1));
        block.dirty = false;
        result.m_segments.push_back(std::move(block));
        i = close + 1;
    }

    return result;
}

std::string AssRichText::serialize() const {
    std::string out;
    for (const auto& seg : m_segments) {
        out += seg.serialize();
    }
    return out;
}

std::string AssRichText::plainText() const {
    std::string out;
    int drawingScale = 0;
    for (const auto& seg : m_segments) {
        if (seg.isOverrideBlock) {
            for (const auto& tag : seg.tags) {
                if (!tag.isComment && tag.name == "p") {
                    if (const auto parsed = parseDouble(tag.value)) {
                        drawingScale = static_cast<int>(std::lround(*parsed));
                    } else {
                        drawingScale = 0;
                    }
                }
            }
            continue;
        }
        if (drawingScale <= 0) {
            out += seg.text;
        }
    }
    return out;
}

size_t AssRichText::leadingOverrideBlockCount() const noexcept {
    size_t count = 0;
    while (count < m_segments.size() && m_segments[count].isOverrideBlock) {
        ++count;
    }
    return count;
}

std::optional<std::string> AssRichText::findTagValue(std::string_view tagName) const {
    const size_t leadCount = leadingOverrideBlockCount();
    std::optional<std::string> found;
    for (size_t s = 0; s < leadCount; ++s) {
        for (const auto& tag : m_segments[s].tags) {
            if (!tag.isComment && tag.name == tagName) {
                found = tag.value;
            }
        }
    }
    return found;
}

std::vector<std::string> AssRichText::findAllTagValues(std::string_view tagName) const {
    std::vector<std::string> out;
    const size_t leadCount = leadingOverrideBlockCount();
    for (size_t s = 0; s < leadCount; ++s) {
        for (const auto& tag : m_segments[s].tags) {
            if (!tag.isComment && tag.name == tagName) {
                out.push_back(tag.value);
            }
        }
    }
    return out;
}

TextSegment& AssRichText::ensureLeadingOverrideBlock() {
    if (!m_segments.empty() && m_segments.front().isOverrideBlock) {
        return m_segments.front();
    }
    TextSegment block;
    block.isOverrideBlock = true;
    block.dirty = true;
    m_segments.insert(m_segments.begin(), std::move(block));
    return m_segments.front();
}

TextSegment& AssRichText::ensureLastLeadingOverrideBlock() {
    const size_t leadCount = leadingOverrideBlockCount();
    if (leadCount > 0) {
        return m_segments[leadCount - 1];
    }
    return ensureLeadingOverrideBlock();
}

void AssRichText::eraseEmptyLeadingBlocks(size_t maxCheckCount) {
    const size_t limit = std::min(maxCheckCount, m_segments.size());
    for (size_t i = limit; i-- > 0;) {
        if (m_segments[i].isOverrideBlock && m_segments[i].dirty && m_segments[i].tags.empty()) {
            m_segments.erase(m_segments.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

void AssRichText::setTag(std::string_view tagName, std::string_view value) {
    const size_t leadCount = leadingOverrideBlockCount();
    // Update the LAST matching tag across all contiguous leading override blocks and erase any
    // earlier duplicates so libass, findTagValue(), and setTag() always agree 100% while
    // preserving untouched leading blocks losslessly.
    size_t lastSegIdx = std::string::npos;
    size_t lastTagIdx = std::string::npos;
    for (size_t s = 0; s < leadCount; ++s) {
        const auto& tags = m_segments[s].tags;
        for (size_t i = 0; i < tags.size(); ++i) {
            if (!tags[i].isComment && tags[i].name == tagName) {
                lastSegIdx = s;
                lastTagIdx = i;
            }
        }
    }

    if (lastSegIdx != std::string::npos) {
        auto& targetBlock = m_segments[lastSegIdx];
        targetBlock.tags[lastTagIdx].value = std::string(value);
        targetBlock.tags[lastTagIdx].raw.clear();
        // Erase earlier duplicates in the target block
        for (size_t i = lastTagIdx; i-- > 0;) {
            if (!targetBlock.tags[i].isComment && targetBlock.tags[i].name == tagName) {
                targetBlock.tags.erase(targetBlock.tags.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
        targetBlock.dirty = true;

        // Erase any earlier duplicates in preceding leading blocks
        for (size_t s = 0; s < lastSegIdx; ++s) {
            auto& blk = m_segments[s];
            const size_t before = blk.tags.size();
            std::erase_if(blk.tags, [tagName](const OverrideTag& t) {
                return !t.isComment && t.name == tagName;
            });
            if (blk.tags.size() != before) {
                blk.dirty = true;
            }
        }
        eraseEmptyLeadingBlocks(lastSegIdx);
        return;
    }

    auto& block = ensureLastLeadingOverrideBlock();
    OverrideTag newTag;
    newTag.isComment = false;
    newTag.name = std::string(tagName);
    newTag.value = std::string(value);
    block.tags.push_back(std::move(newTag));
    block.dirty = true;
}

void AssRichText::appendTag(std::string_view tagName, std::string_view value) {
    auto& block = ensureLastLeadingOverrideBlock();
    OverrideTag newTag;
    newTag.isComment = false;
    newTag.name = std::string(tagName);
    newTag.value = std::string(value);
    block.tags.push_back(std::move(newTag));
    block.dirty = true;
}

std::optional<std::string> AssRichText::findCommentMetadata(std::string_view prefix) const {
    const size_t leadCount = leadingOverrideBlockCount();
    for (size_t s = 0; s < leadCount; ++s) {
        for (const auto& tag : m_segments[s].tags) {
            if (tag.isComment && tag.value.size() >= prefix.size() &&
                std::string_view(tag.value).substr(0, prefix.size()) == prefix) {
                return tag.value.substr(prefix.size());
            }
        }
    }
    return std::nullopt;
}

void AssRichText::setCommentMetadata(std::string_view prefix, std::string_view payload) {
    const size_t leadCount = leadingOverrideBlockCount();
    const std::string full = std::string(prefix) + std::string(payload);
    for (size_t s = 0; s < leadCount; ++s) {
        auto& block = m_segments[s];
        for (auto& tag : block.tags) {
            if (tag.isComment && tag.value.size() >= prefix.size() &&
                std::string_view(tag.value).substr(0, prefix.size()) == prefix) {
                tag.value = full;
                tag.raw = full;
                block.dirty = true;
                return;
            }
        }
    }
    auto& block = ensureLeadingOverrideBlock();
    OverrideTag comment;
    comment.isComment = true;
    comment.value = full;
    comment.raw = full;
    // Place comment metadata at the front of the leading block so no backslash precedes it
    block.tags.insert(block.tags.begin(), std::move(comment));
    block.dirty = true;
}

bool AssRichText::removeCommentMetadata(std::string_view prefix) {
    const size_t leadCount = leadingOverrideBlockCount();
    bool removed = false;
    for (size_t s = 0; s < leadCount; ++s) {
        auto& block = m_segments[s];
        const size_t before = block.tags.size();
        std::erase_if(block.tags, [prefix](const OverrideTag& t) {
            return t.isComment && t.value.size() >= prefix.size() &&
                   std::string_view(t.value).substr(0, prefix.size()) == prefix;
        });
        if (block.tags.size() != before) {
            block.dirty = true;
            removed = true;
        }
    }
    if (removed) {
        eraseEmptyLeadingBlocks(leadCount);
    }
    return removed;
}

bool AssRichText::removeTag(std::string_view tagName) {
    const size_t leadCount = leadingOverrideBlockCount();
    bool removed = false;
    for (size_t s = 0; s < leadCount; ++s) {
        auto& block = m_segments[s];
        const size_t before = block.tags.size();
        std::erase_if(block.tags, [tagName](const OverrideTag& t) {
            return !t.isComment && t.name == tagName;
        });
        if (block.tags.size() != before) {
            block.dirty = true;
            removed = true;
        }
    }
    if (removed) {
        eraseEmptyLeadingBlocks(leadCount);
    }
    return removed;
}

std::optional<std::pair<double, double>> AssRichText::pos() const {
    const auto val = findTagValue("pos");
    if (!val || val->size() < 5 || val->front() != '(' || val->back() != ')') {
        return std::nullopt;
    }
    const std::string_view inner(val->data() + 1, val->size() - 2);
    const size_t comma = inner.find(',');
    if (comma == std::string_view::npos) {
        return std::nullopt;
    }
    const auto x = parseDouble(inner.substr(0, comma));
    const auto y = parseDouble(inner.substr(comma + 1));
    if (!x || !y) {
        return std::nullopt;
    }
    return std::make_pair(*x, *y);
}

void AssRichText::setPos(double x, double y) {
    removeTag("move");
    setTag("pos", "(" + formatNumber(x) + "," + formatNumber(y) + ")");
}

void AssRichText::clearPos() {
    removeTag("pos");
}

std::optional<double> AssRichText::scaleX() const {
    const auto val = findTagValue("fscx");
    return val ? parseDouble(*val) : std::nullopt;
}

std::optional<double> AssRichText::scaleY() const {
    const auto val = findTagValue("fscy");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setScaleX(double sx) {
    setTag("fscx", formatNumber(sx));
}

void AssRichText::setScaleY(double sy) {
    setTag("fscy", formatNumber(sy));
}

std::optional<double> AssRichText::rotationZ() const {
    const size_t leadCount = leadingOverrideBlockCount();
    std::optional<std::string> found;
    for (size_t s = 0; s < leadCount; ++s) {
        for (const auto& tag : m_segments[s].tags) {
            if (!tag.isComment && (tag.name == "frz" || tag.name == "fr")) {
                found = tag.value;
            }
        }
    }
    return found ? parseDouble(*found) : std::nullopt;
}

void AssRichText::setRotationZ(double degrees) {
    removeTag("fr");
    setTag("frz", formatNumber(degrees));
}

std::optional<double> AssRichText::rotationX() const {
    const auto val = findTagValue("frx");
    return val ? parseDouble(*val) : std::nullopt;
}

std::optional<double> AssRichText::rotationY() const {
    const auto val = findTagValue("fry");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setRotationX(double degrees) {
    setTag("frx", formatNumber(degrees));
}

void AssRichText::setRotationY(double degrees) {
    setTag("fry", formatNumber(degrees));
}

std::optional<int> AssRichText::alignment() const {
    const auto val = findTagValue("an");
    if (!val) {
        return std::nullopt;
    }
    const auto parsed = parseDouble(*val);
    if (!parsed) {
        return std::nullopt;
    }
    const int an = static_cast<int>(std::lround(*parsed));
    if (an < 1 || an > 9) {
        return std::nullopt;
    }
    return an;
}

void AssRichText::setAlignment(int an) {
    if (an < 1 || an > 9) {
        return;
    }
    setTag("an", std::to_string(an));
}

std::optional<std::string> AssRichText::fontName() const {
    const auto val = findTagValue("fn");
    if (!val || val->empty()) {
        return std::nullopt;
    }
    return val;
}

void AssRichText::setFontName(std::string_view name) {
    if (name.empty()) {
        removeTag("fn");
        return;
    }
    setTag("fn", name);
}

void AssRichText::clearFontName() {
    removeTag("fn");
}

std::optional<double> AssRichText::fontSize() const {
    const auto val = findTagValue("fs");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setFontSize(double fs) {
    setTag("fs", formatNumber(fs));
}

std::optional<bool> AssRichText::bold() const {
    const auto val = findTagValue("b");
    if (!val) return std::nullopt;
    const auto parsed = parseDouble(*val);
    if (!parsed) return std::nullopt;
    return (*parsed != 0.0 && *parsed != 400.0);
}

void AssRichText::setBold(bool enabled) {
    setTag("b", enabled ? "1" : "0");
}

std::optional<bool> AssRichText::italic() const {
    const auto val = findTagValue("i");
    if (!val) return std::nullopt;
    const auto parsed = parseDouble(*val);
    return parsed ? std::optional<bool>(*parsed != 0.0) : std::nullopt;
}

void AssRichText::setItalic(bool enabled) {
    setTag("i", enabled ? "1" : "0");
}

std::optional<bool> AssRichText::underline() const {
    const auto val = findTagValue("u");
    if (!val) return std::nullopt;
    const auto parsed = parseDouble(*val);
    return parsed ? std::optional<bool>(*parsed != 0.0) : std::nullopt;
}

void AssRichText::setUnderline(bool enabled) {
    setTag("u", enabled ? "1" : "0");
}

std::optional<bool> AssRichText::strikeout() const {
    const auto val = findTagValue("s");
    if (!val) return std::nullopt;
    const auto parsed = parseDouble(*val);
    return parsed ? std::optional<bool>(*parsed != 0.0) : std::nullopt;
}

void AssRichText::setStrikeout(bool enabled) {
    setTag("s", enabled ? "1" : "0");
}

std::optional<double> AssRichText::spacing() const {
    const auto val = findTagValue("fsp");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setSpacing(double px) {
    setTag("fsp", formatNumber(px));
}

std::optional<double> AssRichText::border() const {
    const auto val = findTagValue("bord");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setBorder(double bord) {
    setTag("bord", formatNumber(bord));
}

std::optional<double> AssRichText::shadow() const {
    const auto val = findTagValue("shad");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setShadow(double shad) {
    setTag("shad", formatNumber(shad));
}

std::optional<double> AssRichText::blur() const {
    const auto val = findTagValue("blur");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setBlur(double amount) {
    setTag("blur", formatNumber(amount < 0.0 ? 0.0 : amount));
}

std::optional<std::pair<int, int>> AssRichText::fade() const {
    const auto val = findTagValue("fad");
    if (!val || val->size() < 5 || val->front() != '(' || val->back() != ')') {
        return std::nullopt;
    }
    const std::string_view inner(val->data() + 1, val->size() - 2);
    const size_t comma = inner.find(',');
    if (comma == std::string_view::npos) {
        return std::nullopt;
    }
    const auto inMs = parseDouble(inner.substr(0, comma));
    const auto outMs = parseDouble(inner.substr(comma + 1));
    if (!inMs || !outMs) {
        return std::nullopt;
    }
    return std::make_pair(
        static_cast<int>(std::lround(std::max(0.0, *inMs))),
        static_cast<int>(std::lround(std::max(0.0, *outMs)))
    );
}

void AssRichText::setFade(int fadeInMs, int fadeOutMs) {
    removeTag("fade");
    const int inClamped = fadeInMs < 0 ? 0 : fadeInMs;
    const int outClamped = fadeOutMs < 0 ? 0 : fadeOutMs;
    if (inClamped == 0 && outClamped == 0) {
        removeTag("fad");
        return;
    }
    setTag("fad", "(" + std::to_string(inClamped) + "," + std::to_string(outClamped) + ")");
}

void AssRichText::clearFade() {
    removeTag("fad");
    removeTag("fade");
}

std::optional<AssColor> AssRichText::primaryColor() const {
    const size_t leadCount = leadingOverrideBlockCount();
    std::optional<std::string> found;
    for (size_t s = 0; s < leadCount; ++s) {
        for (const auto& tag : m_segments[s].tags) {
            if (!tag.isComment && (tag.name == "1c" || tag.name == "c")) {
                found = tag.value;
            }
        }
    }
    return found ? AssColor::parse(*found) : std::nullopt;
}

void AssRichText::setPrimaryColor(const AssColor& color) {
    removeTag("c");
    setTag("1c", color.toAssOverrideColor());
}

std::optional<AssColor> AssRichText::secondaryColor() const {
    const auto val = findTagValue("2c");
    return val ? AssColor::parse(*val) : std::nullopt;
}

void AssRichText::setSecondaryColor(const AssColor& color) {
    setTag("2c", color.toAssOverrideColor());
}

std::optional<AssColor> AssRichText::outlineColor() const {
    const auto val = findTagValue("3c");
    return val ? AssColor::parse(*val) : std::nullopt;
}

void AssRichText::setOutlineColor(const AssColor& color) {
    setTag("3c", color.toAssOverrideColor());
}

std::optional<AssColor> AssRichText::shadowColor() const {
    const auto val = findTagValue("4c");
    return val ? AssColor::parse(*val) : std::nullopt;
}

void AssRichText::setShadowColor(const AssColor& color) {
    setTag("4c", color.toAssOverrideColor());
}

std::optional<uint8_t> AssRichText::overallAlpha() const {
    const auto val = findTagValue("alpha");
    if (!val || val->empty()) {
        return std::nullopt;
    }
    std::string_view sv = trimAsciiWs(*val);
    if (sv.size() >= 2 && sv[0] == '&' && (sv[1] == 'H' || sv[1] == 'h')) {
        sv.remove_prefix(2);
    }
    if (!sv.empty() && sv.back() == '&') {
        sv.remove_suffix(1);
    }
    const auto parsed = parseUInt64Invariant(sv, 16);
    if (!parsed) {
        return std::nullopt;
    }
    return static_cast<uint8_t>(*parsed > 255u ? 255u : *parsed);
}

void AssRichText::setOverallAlpha(uint8_t alpha) {
    char buf[16];
    const int len = std::snprintf(buf, sizeof(buf), "&H%02X&", static_cast<unsigned int>(alpha));
    setTag("alpha", std::string_view(buf, static_cast<size_t>(len > 0 ? len : 0)));
}

std::pair<double, double> defaultAnchorPosition(
    int alignment,
    int playResX,
    int playResY,
    int marginL,
    int marginR,
    int marginV
) noexcept {
    const int an = (alignment >= 1 && alignment <= 9) ? alignment : 2;
    const double w = static_cast<double>(playResX > 0 ? playResX : 1920);
    const double h = static_cast<double>(playResY > 0 ? playResY : 1080);
    const double ml = static_cast<double>(marginL >= 0 ? marginL : 10);
    const double mr = static_cast<double>(marginR >= 0 ? marginR : 10);
    const double mv = static_cast<double>(marginV >= 0 ? marginV : 10);

    double x = w * 0.5;
    if (an == 1 || an == 4 || an == 7) x = ml;
    else if (an == 3 || an == 6 || an == 9) x = w - mr;

    double y = h - mv;
    if (an >= 7) y = mv;
    else if (an >= 4) y = h * 0.5;

    return {x, y};
}

std::optional<AssMove> AssRichText::move() const {
    const auto val = findTagValue("move");
    if (!val) {
        return std::nullopt;
    }
    std::vector<double> nums;
    if (!parseParenDoubles(*val, nums) || (nums.size() != 4 && nums.size() != 6)) {
        return std::nullopt;
    }
    AssMove m;
    m.x1 = nums[0];
    m.y1 = nums[1];
    m.x2 = nums[2];
    m.y2 = nums[3];
    if (nums.size() == 6) {
        m.t1 = static_cast<int>(std::lround(std::max(0.0, nums[4])));
        m.t2 = static_cast<int>(std::lround(std::max(0.0, nums[5])));
    }
    return m;
}

void AssRichText::setMove(const AssMove& m) {
    removeTag("pos");
    std::string val = "(" + formatNumber(m.x1) + "," + formatNumber(m.y1) + "," +
                      formatNumber(m.x2) + "," + formatNumber(m.y2);
    if (m.t1.has_value() && m.t2.has_value()) {
        val += "," + std::to_string(std::max(0, *m.t1)) + "," + std::to_string(std::max(0, *m.t2));
    }
    val += ")";
    setTag("move", val);
}

void AssRichText::clearMove() {
    removeTag("move");
}

std::optional<std::pair<double, double>> AssRichText::origin() const {
    const auto val = findTagValue("org");
    if (!val) {
        return std::nullopt;
    }
    std::vector<double> nums;
    if (!parseParenDoubles(*val, nums) || nums.size() != 2) {
        return std::nullopt;
    }
    return std::make_pair(nums[0], nums[1]);
}

void AssRichText::setOrigin(double x, double y) {
    setTag("org", "(" + formatNumber(x) + "," + formatNumber(y) + ")");
}

void AssRichText::clearOrigin() {
    removeTag("org");
}

std::optional<AssRectClip> AssRichText::rectClip() const {
    const size_t leadCount = leadingOverrideBlockCount();
    bool inv = false;
    std::optional<std::string> val;
    for (size_t s = 0; s < leadCount; ++s) {
        for (const auto& tag : m_segments[s].tags) {
            if (!tag.isComment && (tag.name == "clip" || tag.name == "iclip")) {
                val = tag.value;
                inv = (tag.name == "iclip");
            }
        }
    }
    if (!val) {
        return std::nullopt;
    }
    std::vector<double> nums;
    if (!parseParenDoubles(*val, nums) || nums.size() != 4) {
        return std::nullopt;
    }
    AssRectClip c;
    c.x1 = std::min(nums[0], nums[2]);
    c.y1 = std::min(nums[1], nums[3]);
    c.x2 = std::max(nums[0], nums[2]);
    c.y2 = std::max(nums[1], nums[3]);
    c.inverse = inv;
    return c;
}

void AssRichText::setRectClip(double x1, double y1, double x2, double y2, bool inverse) {
    removeTag(inverse ? "clip" : "iclip");
    const double minX = std::min(x1, x2);
    const double minY = std::min(y1, y2);
    const double maxX = std::max(x1, x2);
    const double maxY = std::max(y1, y2);
    const std::string val = "(" + formatNumber(minX) + "," + formatNumber(minY) + "," +
                            formatNumber(maxX) + "," + formatNumber(maxY) + ")";
    setTag(inverse ? "iclip" : "clip", val);
}

void AssRichText::clearRectClip() {
    removeTag("clip");
    removeTag("iclip");
}

bool AssRichText::clearLeadingStyleOverrides() {
    const size_t leadCount = leadingOverrideBlockCount();
    bool removed = false;
    for (size_t s = 0; s < leadCount; ++s) {
        auto& block = m_segments[s];
        const size_t before = block.tags.size();
        std::erase_if(block.tags, [](const OverrideTag& t) {
            if (t.isComment) return false;
            const bool isKara = (t.name == "k" || t.name == "kf" || t.name == "K" || t.name == "ko" || t.name == "kt");
            return !isKara;
        });
        if (block.tags.size() != before) {
            block.dirty = true;
            removed = true;
        }
    }
    if (removed) {
        eraseEmptyLeadingBlocks(leadCount);
    }
    return removed;
}

} // namespace aegicut::core

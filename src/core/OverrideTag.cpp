#include "core/OverrideTag.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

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
    if (std::abs(value - std::round(value)) < 1e-4) {
        char buf[32];
        const int len = std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::llround(value)));
        return std::string(buf, static_cast<size_t>(len > 0 ? len : 0));
    }
    char buf[48];
    const int len = std::snprintf(buf, sizeof(buf), "%.2f", value);
    std::string out(buf, static_cast<size_t>(len > 0 ? len : 0));
    while (!out.empty() && out.back() == '0') {
        out.pop_back();
    }
    if (!out.empty() && out.back() == '.') {
        out.pop_back();
    }
    return out;
}

std::optional<double> parseDouble(std::string_view sv) {
    if (sv.empty()) {
        return std::nullopt;
    }
    std::string tmp(sv);
    char* endPtr = nullptr;
    const double val = std::strtod(tmp.c_str(), &endPtr);
    if (endPtr == tmp.c_str()) {
        return std::nullopt;
    }
    return val;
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
                if (known == "c" && body.size() > 1 && body[1] != '&' && body[1] != 'H' && body[1] != 'h') {
                    continue;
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

std::optional<std::string> AssRichText::findTagValue(std::string_view tagName) const {
    if (m_segments.empty() || !m_segments.front().isOverrideBlock) {
        return std::nullopt;
    }
    std::optional<std::string> found;
    for (const auto& tag : m_segments.front().tags) {
        if (!tag.isComment && tag.name == tagName) {
            found = tag.value;
        }
    }
    return found;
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

void AssRichText::setTag(std::string_view tagName, std::string_view value) {
    auto& block = ensureLeadingOverrideBlock();
    for (auto& tag : block.tags) {
        if (!tag.isComment && tag.name == tagName) {
            tag.value = std::string(value);
            tag.raw.clear();
            block.dirty = true;
            return;
        }
    }

    OverrideTag newTag;
    newTag.isComment = false;
    newTag.name = std::string(tagName);
    newTag.value = std::string(value);
    block.tags.push_back(std::move(newTag));
    block.dirty = true;
}

bool AssRichText::removeTag(std::string_view tagName) {
    if (m_segments.empty() || !m_segments.front().isOverrideBlock) {
        return false;
    }
    auto& block = m_segments.front();
    const size_t before = block.tags.size();
    std::erase_if(block.tags, [tagName](const OverrideTag& t) {
        return !t.isComment && t.name == tagName;
    });
    if (block.tags.size() == before) {
        return false;
    }
    block.dirty = true;
    if (block.tags.empty()) {
        m_segments.erase(m_segments.begin());
    }
    return true;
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
    if (const auto val = findTagValue("frz")) {
        return parseDouble(*val);
    }
    if (const auto val = findTagValue("fr")) {
        return parseDouble(*val);
    }
    return std::nullopt;
}

void AssRichText::setRotationZ(double degrees) {
    removeTag("fr");
    setTag("frz", formatNumber(degrees));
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

std::optional<double> AssRichText::fontSize() const {
    const auto val = findTagValue("fs");
    return val ? parseDouble(*val) : std::nullopt;
}

void AssRichText::setFontSize(double fs) {
    setTag("fs", formatNumber(fs));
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

std::optional<AssColor> AssRichText::primaryColor() const {
    if (const auto val = findTagValue("1c")) {
        return AssColor::parse(*val);
    }
    if (const auto val = findTagValue("c")) {
        return AssColor::parse(*val);
    }
    return std::nullopt;
}

void AssRichText::setPrimaryColor(const AssColor& color) {
    if (findTagValue("1c").has_value()) {
        setTag("1c", color.toAssOverrideColor());
    } else {
        setTag("c", color.toAssOverrideColor());
    }
}

} // namespace aegicut::core

#include "core/AssStyle.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cmath>

namespace aegicut::core {

namespace {

std::vector<std::string> splitCsv(std::string_view sv, size_t maxParts) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= sv.size()) {
        if (maxParts > 0 && parts.size() + 1 >= maxParts) {
            parts.emplace_back(sv.substr(start));
            break;
        }
        const size_t comma = sv.find(',', start);
        if (comma == std::string_view::npos) {
            parts.emplace_back(sv.substr(start));
            break;
        }
        parts.emplace_back(sv.substr(start, comma - start));
        start = comma + 1;
    }
    return parts;
}

std::string sanitizeStyleCsvField(std::string_view sv) {
    std::string out(sv);
    std::replace(out.begin(), out.end(), ',', ';');
    std::replace(out.begin(), out.end(), '\r', ' ');
    std::replace(out.begin(), out.end(), '\n', ' ');
    return out;
}

std::string formatStyleNumber(double v) {
    return formatDoubleInvariant(v, 2);
}

} // namespace

std::vector<std::string> AssStyle::defaultV4PlusFormat() {
    return {
        "Name", "Fontname", "Fontsize", "PrimaryColour", "SecondaryColour",
        "OutlineColour", "BackColour", "Bold", "Italic", "Underline", "StrikeOut",
        "ScaleX", "ScaleY", "Spacing", "Angle", "BorderStyle", "Outline", "Shadow",
        "Alignment", "MarginL", "MarginR", "MarginV", "Encoding"
    };
}

AssStyle AssStyle::parseLine(
    std::string_view fullLine,
    const std::vector<std::string>& formatFields,
    bool /*isV4Plus*/
) {
    AssStyle st;
    st.rawLine = std::string(fullLine);
    st.dirty = false;

    const size_t colon = fullLine.find(':');
    if (colon == std::string_view::npos) {
        return st;
    }
    std::string_view payload = fullLine.substr(colon + 1);
    if (!payload.empty() && payload.front() == ' ') {
        payload.remove_prefix(1);
    }

    const auto& fields = formatFields.empty() ? defaultV4PlusFormat() : formatFields;
    const auto values = splitCsv(payload, fields.size());

    for (size_t i = 0; i < std::min(fields.size(), values.size()); ++i) {
        const std::string key = toLowerAscii(trimAsciiWs(fields[i]));
        const std::string_view val = trimAsciiWs(values[i]);

        if (key == "name") st.name = std::string(val);
        else if (key == "fontname") st.fontName = std::string(val);
        else if (key == "fontsize") st.fontSize = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "primarycolour") {
            if (auto c = AssColor::parse(val)) st.primaryColor = *c;
        } else if (key == "secondarycolour") {
            if (auto c = AssColor::parse(val)) st.secondaryColor = *c;
        } else if (key == "outlinecolour" || key == "tertiarycolour") {
            if (auto c = AssColor::parse(val)) st.outlineColor = *c;
        } else if (key == "backcolour") {
            if (auto c = AssColor::parse(val)) st.backColor = *c;
        } else if (key == "bold") st.bold = (parseIntInvariant(val).value_or(0) != 0);
        else if (key == "italic") st.italic = (parseIntInvariant(val).value_or(0) != 0);
        else if (key == "underline") st.underline = (parseIntInvariant(val).value_or(0) != 0);
        else if (key == "strikeout") st.strikeOut = (parseIntInvariant(val).value_or(0) != 0);
        else if (key == "scalex") st.scaleX = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "scaley") st.scaleY = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "spacing") st.spacing = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "angle") st.angle = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "borderstyle") st.borderStyle = parseIntInvariant(val).value_or(0);
        else if (key == "outline") st.outline = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "shadow") st.shadow = parseDoubleInvariant(val).value_or(0.0);
        else if (key == "alignment") st.alignment = parseIntInvariant(val).value_or(0);
        else if (key == "marginl") st.marginL = parseIntInvariant(val).value_or(0);
        else if (key == "marginr") st.marginR = parseIntInvariant(val).value_or(0);
        else if (key == "marginv") st.marginV = parseIntInvariant(val).value_or(0);
        else if (key == "alphalevel") st.alphaLevel = parseIntInvariant(val).value_or(0);
        else if (key == "encoding") st.encoding = parseIntInvariant(val).value_or(0);
    }

    return st;
}

std::string AssStyle::serialize(
    const std::vector<std::string>& formatFields,
    bool /*isV4Plus*/
) const {
    if (!dirty && !rawLine.empty()) {
        return rawLine;
    }

    const auto& fields = formatFields.empty() ? defaultV4PlusFormat() : formatFields;
    std::string out = "Style: ";
    out.reserve(160);

    for (size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const std::string key = toLowerAscii(trimAsciiWs(fields[i]));
        if (key == "name") out += sanitizeStyleCsvField(name);
        else if (key == "fontname") out += sanitizeStyleCsvField(fontName);
        else if (key == "fontsize") out += formatStyleNumber(fontSize);
        else if (key == "primarycolour") out += primaryColor.toAssStyleString();
        else if (key == "secondarycolour") out += secondaryColor.toAssStyleString();
        else if (key == "outlinecolour" || key == "tertiarycolour") out += outlineColor.toAssStyleString();
        else if (key == "backcolour") out += backColor.toAssStyleString();
        else if (key == "bold") out += (bold ? "-1" : "0");
        else if (key == "italic") out += (italic ? "-1" : "0");
        else if (key == "underline") out += (underline ? "-1" : "0");
        else if (key == "strikeout") out += (strikeOut ? "-1" : "0");
        else if (key == "scalex") out += formatStyleNumber(scaleX);
        else if (key == "scaley") out += formatStyleNumber(scaleY);
        else if (key == "spacing") out += formatStyleNumber(spacing);
        else if (key == "angle") out += formatStyleNumber(angle);
        else if (key == "borderstyle") out += formatInt64Invariant(borderStyle);
        else if (key == "outline") out += formatStyleNumber(outline);
        else if (key == "shadow") out += formatStyleNumber(shadow);
        else if (key == "alignment") out += formatInt64Invariant(alignment);
        else if (key == "marginl") out += formatInt64Invariant(marginL);
        else if (key == "marginr") out += formatInt64Invariant(marginR);
        else if (key == "marginv") out += formatInt64Invariant(marginV);
        else if (key == "alphalevel") out += formatInt64Invariant(alphaLevel);
        else if (key == "encoding") out += formatInt64Invariant(encoding);
    }

    return out;
}

} // namespace aegicut::core

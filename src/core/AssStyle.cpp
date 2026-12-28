#include "core/AssStyle.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace aegicut::core {

namespace {

std::string trimCopy(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

std::string toLowerCopy(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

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
    if (std::abs(v - std::round(v)) < 1e-4) {
        return std::to_string(static_cast<long long>(std::llround(v)));
    }
    char buf[48];
    const int len = std::snprintf(buf, sizeof(buf), "%.2f", v);
    std::string s(buf, static_cast<size_t>(len > 0 ? len : 0));
    while (!s.empty() && s.back() == '0') {
        s.pop_back();
    }
    if (!s.empty() && s.back() == '.') {
        s.pop_back();
    }
    return s;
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
        const std::string key = toLowerCopy(trimCopy(fields[i]));
        const std::string val = trimCopy(values[i]);

        if (key == "name") st.name = val;
        else if (key == "fontname") st.fontName = val;
        else if (key == "fontsize") st.fontSize = std::strtod(val.c_str(), nullptr);
        else if (key == "primarycolour") {
            if (auto c = AssColor::parse(val)) st.primaryColor = *c;
        } else if (key == "secondarycolour") {
            if (auto c = AssColor::parse(val)) st.secondaryColor = *c;
        } else if (key == "outlinecolour" || key == "tertiarycolour") {
            if (auto c = AssColor::parse(val)) st.outlineColor = *c;
        } else if (key == "backcolour") {
            if (auto c = AssColor::parse(val)) st.backColor = *c;
        } else if (key == "bold") st.bold = (std::atoi(val.c_str()) != 0);
        else if (key == "italic") st.italic = (std::atoi(val.c_str()) != 0);
        else if (key == "underline") st.underline = (std::atoi(val.c_str()) != 0);
        else if (key == "strikeout") st.strikeOut = (std::atoi(val.c_str()) != 0);
        else if (key == "scalex") st.scaleX = std::strtod(val.c_str(), nullptr);
        else if (key == "scaley") st.scaleY = std::strtod(val.c_str(), nullptr);
        else if (key == "spacing") st.spacing = std::strtod(val.c_str(), nullptr);
        else if (key == "angle") st.angle = std::strtod(val.c_str(), nullptr);
        else if (key == "borderstyle") st.borderStyle = std::atoi(val.c_str());
        else if (key == "outline") st.outline = std::strtod(val.c_str(), nullptr);
        else if (key == "shadow") st.shadow = std::strtod(val.c_str(), nullptr);
        else if (key == "alignment") st.alignment = std::atoi(val.c_str());
        else if (key == "marginl") st.marginL = std::atoi(val.c_str());
        else if (key == "marginr") st.marginR = std::atoi(val.c_str());
        else if (key == "marginv") st.marginV = std::atoi(val.c_str());
        else if (key == "alphalevel") st.alphaLevel = std::atoi(val.c_str());
        else if (key == "encoding") st.encoding = std::atoi(val.c_str());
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
    std::ostringstream oss;
    oss << "Style: ";

    for (size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) {
            oss << ',';
        }
        const std::string key = toLowerCopy(trimCopy(fields[i]));
        if (key == "name") oss << sanitizeStyleCsvField(name);
        else if (key == "fontname") oss << sanitizeStyleCsvField(fontName);
        else if (key == "fontsize") oss << formatStyleNumber(fontSize);
        else if (key == "primarycolour") oss << primaryColor.toAssStyleString();
        else if (key == "secondarycolour") oss << secondaryColor.toAssStyleString();
        else if (key == "outlinecolour" || key == "tertiarycolour") oss << outlineColor.toAssStyleString();
        else if (key == "backcolour") oss << backColor.toAssStyleString();
        else if (key == "bold") oss << (bold ? "-1" : "0");
        else if (key == "italic") oss << (italic ? "-1" : "0");
        else if (key == "underline") oss << (underline ? "-1" : "0");
        else if (key == "strikeout") oss << (strikeOut ? "-1" : "0");
        else if (key == "scalex") oss << formatStyleNumber(scaleX);
        else if (key == "scaley") oss << formatStyleNumber(scaleY);
        else if (key == "spacing") oss << formatStyleNumber(spacing);
        else if (key == "angle") oss << formatStyleNumber(angle);
        else if (key == "borderstyle") oss << borderStyle;
        else if (key == "outline") oss << formatStyleNumber(outline);
        else if (key == "shadow") oss << formatStyleNumber(shadow);
        else if (key == "alignment") oss << alignment;
        else if (key == "marginl") oss << marginL;
        else if (key == "marginr") oss << marginR;
        else if (key == "marginv") oss << marginV;
        else if (key == "alphalevel") oss << alphaLevel;
        else if (key == "encoding") oss << encoding;
    }

    return oss.str();
}

} // namespace aegicut::core

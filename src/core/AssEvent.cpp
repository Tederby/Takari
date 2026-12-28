#include "core/AssEvent.hpp"

#include <algorithm>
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

std::vector<std::string> splitEventFields(std::string_view sv, size_t fieldCount) {
    std::vector<std::string> parts;
    parts.reserve(fieldCount);
    size_t start = 0;
    while (start <= sv.size()) {
        if (fieldCount > 0 && parts.size() + 1 >= fieldCount) {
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

std::string sanitizeCsvField(std::string_view sv) {
    std::string out(sv);
    std::replace(out.begin(), out.end(), ',', ';');
    std::replace(out.begin(), out.end(), '\r', ' ');
    std::replace(out.begin(), out.end(), '\n', ' ');
    return out;
}

std::string_view eventTypeToString(AssEventType t) noexcept {
    switch (t) {
        case AssEventType::Dialogue: return "Dialogue";
        case AssEventType::Comment: return "Comment";
        case AssEventType::Picture: return "Picture";
        case AssEventType::Sound: return "Sound";
        case AssEventType::Movie: return "Movie";
        case AssEventType::Command: return "Command";
    }
    return "Dialogue";
}

AssEventType parseEventType(std::string_view prefix) noexcept {
    const std::string lower = toLowerCopy(trimCopy(prefix));
    if (lower == "comment") return AssEventType::Comment;
    if (lower == "picture") return AssEventType::Picture;
    if (lower == "sound") return AssEventType::Sound;
    if (lower == "movie") return AssEventType::Movie;
    if (lower == "command") return AssEventType::Command;
    return AssEventType::Dialogue;
}

// Count UTF-8 codepoints excluding whitespace
size_t countVisibleCodepoints(std::string_view utf8) noexcept {
    size_t count = 0;
    for (size_t i = 0; i < utf8.size();) {
        const auto ch = static_cast<unsigned char>(utf8[i]);
        if (ch == '\\' && i + 1 < utf8.size() &&
            (utf8[i + 1] == 'N' || utf8[i + 1] == 'n' || utf8[i + 1] == 'h')) {
            i += 2;
            continue;
        }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            ++i;
            continue;
        }
        // Advance one UTF-8 codepoint
        if ((ch & 0x80u) == 0) {
            i += 1;
        } else if ((ch & 0xE0u) == 0xC0u) {
            i += 2;
        } else if ((ch & 0xF0u) == 0xE0u) {
            i += 3;
        } else {
            i += 4;
        }
        ++count;
    }
    return count;
}

} // namespace

std::vector<std::string> AssEvent::defaultV4PlusFormat() {
    return {"Layer", "Start", "End", "Style", "Name", "MarginL", "MarginR", "MarginV", "Effect", "Text"};
}

AssEvent AssEvent::parseLine(
    std::string_view fullLine,
    const std::vector<std::string>& formatFields
) {
    AssEvent ev;
    ev.rawLine = std::string(fullLine);
    ev.dirty = false;

    const size_t colon = fullLine.find(':');
    if (colon == std::string_view::npos) {
        return ev;
    }

    ev.type = parseEventType(fullLine.substr(0, colon));
    std::string_view payload = fullLine.substr(colon + 1);
    if (!payload.empty() && payload.front() == ' ') {
        payload.remove_prefix(1);
    }

    const auto& fields = formatFields.empty() ? defaultV4PlusFormat() : formatFields;
    const auto values = splitEventFields(payload, fields.size());

    for (size_t i = 0; i < std::min(fields.size(), values.size()); ++i) {
        const std::string key = toLowerCopy(trimCopy(fields[i]));
        if (key == "text") {
            // Preserve exact whitespace and commas in Text
            ev.text = values[i];
            continue;
        }
        const std::string val = trimCopy(values[i]);
        if (key == "layer") ev.layer = std::atoi(val.c_str());
        else if (key == "marked") ev.marked = val;
        else if (key == "start") {
            if (auto t = AssTime::parse(val)) ev.start = *t;
        } else if (key == "end") {
            if (auto t = AssTime::parse(val)) ev.end = *t;
        } else if (key == "style") ev.style = val;
        else if (key == "name" || key == "actor") ev.actor = val;
        else if (key == "marginl") ev.marginL = std::atoi(val.c_str());
        else if (key == "marginr") ev.marginR = std::atoi(val.c_str());
        else if (key == "marginv") ev.marginV = std::atoi(val.c_str());
        else if (key == "effect") ev.effect = val;
    }

    return ev;
}

std::string AssEvent::serialize(const std::vector<std::string>& formatFields) const {
    if (!dirty && !rawLine.empty()) {
        return rawLine;
    }

    const auto& fields = formatFields.empty() ? defaultV4PlusFormat() : formatFields;
    std::ostringstream oss;
    oss << eventTypeToString(type) << ": ";

    for (size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) {
            oss << ',';
        }
        const std::string key = toLowerCopy(trimCopy(fields[i]));
        if (key == "layer") oss << layer;
        else if (key == "marked") oss << sanitizeCsvField(marked);
        else if (key == "start") oss << start.toString();
        else if (key == "end") oss << end.toString();
        else if (key == "style") oss << sanitizeCsvField(style);
        else if (key == "name" || key == "actor") oss << sanitizeCsvField(actor);
        else if (key == "marginl") oss << marginL;
        else if (key == "marginr") oss << marginR;
        else if (key == "marginv") oss << marginV;
        else if (key == "effect") oss << sanitizeCsvField(effect);
        else if (key == "text") oss << text;
    }

    return oss.str();
}

std::string AssEvent::visibleText() const {
    return AssRichText::parse(text).plainText();
}

double AssEvent::charactersPerSecond() const {
    const int64_t durMs = durationMs();
    if (durMs <= 0) {
        return 0.0;
    }
    const size_t chars = countVisibleCodepoints(visibleText());
    return static_cast<double>(chars) / (static_cast<double>(durMs) / 1000.0);
}

} // namespace aegicut::core

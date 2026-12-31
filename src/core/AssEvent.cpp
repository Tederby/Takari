#include "core/AssEvent.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <atomic>

namespace aegicut::core {

uint64_t allocateAssEventStableId() noexcept {
    static std::atomic<uint64_t> s_nextId{1};
    return s_nextId.fetch_add(1, std::memory_order_relaxed);
}

namespace {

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
    const std::string lower = toLowerAscii(trimAsciiWs(prefix));
    if (lower == "comment") return AssEventType::Comment;
    if (lower == "picture") return AssEventType::Picture;
    if (lower == "sound") return AssEventType::Sound;
    if (lower == "movie") return AssEventType::Movie;
    if (lower == "command") return AssEventType::Command;
    return AssEventType::Dialogue;
}

bool isUtf8Continuation(unsigned char b) noexcept {
    return (b & 0xC0u) == 0x80u;
}

// Returns validated UTF-8 codepoint byte length at `i`, or 1 on any malformed/truncated byte.
size_t validatedUtf8SequenceLength(std::string_view utf8, size_t i) noexcept {
    const unsigned char c0 = static_cast<unsigned char>(utf8[i]);
    if (c0 < 0x80u) {
        return 1;
    }
    if (c0 >= 0xC2u && c0 <= 0xDFu) {
        if (i + 1 < utf8.size() && isUtf8Continuation(static_cast<unsigned char>(utf8[i + 1]))) {
            return 2;
        }
        return 1;
    }
    if (c0 >= 0xE0u && c0 <= 0xEFu) {
        if (i + 2 < utf8.size()) {
            const unsigned char c1 = static_cast<unsigned char>(utf8[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(utf8[i + 2]);
            if (isUtf8Continuation(c1) && isUtf8Continuation(c2) &&
                !(c0 == 0xE0u && c1 < 0xA0u) &&
                !(c0 == 0xEDu && c1 >= 0xA0u)) {
                return 3;
            }
        }
        return 1;
    }
    if (c0 >= 0xF0u && c0 <= 0xF4u) {
        if (i + 3 < utf8.size()) {
            const unsigned char c1 = static_cast<unsigned char>(utf8[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(utf8[i + 2]);
            const unsigned char c3 = static_cast<unsigned char>(utf8[i + 3]);
            if (isUtf8Continuation(c1) && isUtf8Continuation(c2) && isUtf8Continuation(c3) &&
                !(c0 == 0xF0u && c1 < 0x90u) &&
                !(c0 == 0xF4u && c1 >= 0x90u)) {
                return 4;
            }
        }
        return 1;
    }
    return 1;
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
        i += validatedUtf8SequenceLength(utf8, i);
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
    ev.stableId = allocateAssEventStableId();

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
        const std::string key = toLowerAscii(trimAsciiWs(fields[i]));
        if (key == "text") {
            // Preserve exact whitespace and commas in Text
            ev.text = values[i];
            continue;
        }
        const std::string_view val = trimAsciiWs(values[i]);
        if (key == "layer") ev.layer = parseIntInvariant(val).value_or(0);
        else if (key == "marked") ev.marked = std::string(val);
        else if (key == "start") {
            if (auto t = AssTime::parse(val)) ev.start = *t;
        } else if (key == "end") {
            if (auto t = AssTime::parse(val)) ev.end = *t;
        } else if (key == "style") ev.style = std::string(val);
        else if (key == "name" || key == "actor") ev.actor = std::string(val);
        else if (key == "marginl") ev.marginL = parseIntInvariant(val).value_or(0);
        else if (key == "marginr") ev.marginR = parseIntInvariant(val).value_or(0);
        else if (key == "marginv") ev.marginV = parseIntInvariant(val).value_or(0);
        else if (key == "effect") ev.effect = std::string(val);
    }

    return ev;
}

std::string AssEvent::serialize(const std::vector<std::string>& formatFields) const {
    if (!dirty && !rawLine.empty()) {
        return rawLine;
    }

    const auto& fields = formatFields.empty() ? defaultV4PlusFormat() : formatFields;
    std::string out;
    out.reserve(64 + text.size());
    out += eventTypeToString(type);
    out += ": ";

    for (size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const std::string key = toLowerAscii(trimAsciiWs(fields[i]));
        if (key == "layer") out += formatInt64Invariant(layer);
        else if (key == "marked") out += sanitizeCsvField(marked);
        else if (key == "start") out += start.toString();
        else if (key == "end") out += end.toString();
        else if (key == "style") out += sanitizeCsvField(style);
        else if (key == "name" || key == "actor") out += sanitizeCsvField(actor);
        else if (key == "marginl") out += formatInt64Invariant(marginL);
        else if (key == "marginr") out += formatInt64Invariant(marginR);
        else if (key == "marginv") out += formatInt64Invariant(marginV);
        else if (key == "effect") out += sanitizeCsvField(effect);
        else if (key == "text") out += text;
    }

    return out;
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

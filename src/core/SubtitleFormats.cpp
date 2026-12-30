#include "core/SubtitleFormats.hpp"

#include "core/KaraokeEngine.hpp"
#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <locale>
#include <map>
#include <sstream>
#include <vector>

namespace aegicut::core {

namespace {

std::optional<int64_t> parseNonNegativeInt(std::string_view sv) noexcept {
    const auto v = parseInt64Invariant(sv);
    if (!v || *v < 0) {
        return std::nullopt;
    }
    return v;
}

std::optional<int64_t> parseFractionMsDigits(std::string_view frac) noexcept {
    if (frac.empty()) {
        return std::nullopt;
    }
    int64_t val = 0;
    int digits = 0;
    for (const char ch : frac) {
        if (ch < '0' || ch > '9') {
            break;
        }
        if (digits < 3) {
            val = val * 10 + static_cast<int64_t>(ch - '0');
            ++digits;
        }
    }
    if (digits == 0) {
        return std::nullopt;
    }
    if (digits == 1) val *= 100;
    else if (digits == 2) val *= 10;
    return val;
}

std::string formatSrtTime(int64_t ms, char decimalSep) {
    ms = std::max<int64_t>(0, ms);
    const int64_t hours = ms / 3600000;
    const int64_t mins = (ms / 60000) % 60;
    const int64_t secs = (ms / 1000) % 60;
    const int64_t millis = ms % 1000;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld%c%03lld",
                  static_cast<long long>(hours),
                  static_cast<long long>(mins),
                  static_cast<long long>(secs),
                  decimalSep,
                  static_cast<long long>(millis));
    return std::string(buf);
}

std::optional<int64_t> parseSrtTimestamp(std::string_view sv) {
    sv = trimAsciiWs(sv);
    // Strip optional trailing VTT cue settings after whitespace
    if (const size_t sp = sv.find_first_of(" \t"); sp != std::string_view::npos) {
        sv = sv.substr(0, sp);
    }
    if (sv.empty()) {
        return std::nullopt;
    }

    // Handle TTML seconds suffix (e.g. "1.5s" or "12s") locale-independently
    if (sv.back() == 's' && sv.find(':') == std::string_view::npos) {
        if (const auto secs = parseDoubleInvariant(sv.substr(0, sv.size() - 1)); secs && *secs >= 0.0) {
            return static_cast<int64_t>(std::llround(*secs * 1000.0));
        }
        return std::nullopt;
    }

    // Split optional fractional part ('.' or ',')
    size_t fracSep = sv.find('.');
    if (fracSep == std::string_view::npos) {
        fracSep = sv.find(',');
    }
    const std::string_view mainPart = (fracSep == std::string_view::npos) ? sv : sv.substr(0, fracSep);
    int64_t ms = 0;
    if (fracSep != std::string_view::npos) {
        const auto frac = parseFractionMsDigits(sv.substr(fracSep + 1));
        if (!frac) {
            return std::nullopt;
        }
        ms = *frac;
    }

    const size_t c1 = mainPart.find(':');
    if (c1 == std::string_view::npos) {
        return std::nullopt;
    }
    const size_t c2 = mainPart.find(':', c1 + 1);
    if (c2 != std::string_view::npos) {
        // HH:MM:SS[.mmm]
        const auto h = parseNonNegativeInt(mainPart.substr(0, c1));
        const auto m = parseNonNegativeInt(mainPart.substr(c1 + 1, c2 - c1 - 1));
        const auto s = parseNonNegativeInt(mainPart.substr(c2 + 1));
        if (!h || !m || !s) {
            return std::nullopt;
        }
        return (*h) * 3600000 + (*m) * 60000 + (*s) * 1000 + ms;
    }

    // MM:SS.mmm (WebVTT short form requires fractional part)
    if (fracSep != std::string_view::npos) {
        const auto m = parseNonNegativeInt(mainPart.substr(0, c1));
        const auto s = parseNonNegativeInt(mainPart.substr(c1 + 1));
        if (!m || !s) {
            return std::nullopt;
        }
        return (*m) * 60000 + (*s) * 1000 + ms;
    }
    return std::nullopt;
}

std::string stripBom(std::string_view content) {
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        content.remove_prefix(3);
    }
    return std::string(content);
}

std::vector<std::string> splitLinesCrLf(std::string_view content) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= content.size()) {
        const size_t eol = content.find('\n', pos);
        std::string_view ln = (eol == std::string_view::npos) ? content.substr(pos) : content.substr(pos, eol - pos);
        if (!ln.empty() && ln.back() == '\r') ln.remove_suffix(1);
        lines.emplace_back(ln);
        if (eol == std::string_view::npos) break;
        pos = eol + 1;
    }
    return lines;
}

std::string xmlUnescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (s.substr(i, 5) == "&amp;") { out.push_back('&'); i += 4; continue; }
            if (s.substr(i, 4) == "&lt;") { out.push_back('<'); i += 3; continue; }
            if (s.substr(i, 4) == "&gt;") { out.push_back('>'); i += 3; continue; }
            if (s.substr(i, 6) == "&quot;") { out.push_back('"'); i += 5; continue; }
            if (s.substr(i, 6) == "&apos;") { out.push_back('\''); i += 5; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string formatLrcTime(int64_t ms) {
    ms = std::max<int64_t>(0, ms);
    const int64_t mins = ms / 60000;
    const int64_t secs = (ms / 1000) % 60;
    const int64_t cs = (ms % 1000) / 10;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld.%02lld",
                  static_cast<long long>(mins),
                  static_cast<long long>(secs),
                  static_cast<long long>(cs));
    return std::string(buf);
}

std::optional<int64_t> parseLrcBracketTime(std::string_view token) {
    token = trimAsciiWs(token);
    const size_t colon = token.find(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    const auto m = parseNonNegativeInt(token.substr(0, colon));
    if (!m) {
        return std::nullopt;
    }
    const std::string_view rest = token.substr(colon + 1);
    const size_t dot = rest.find('.');
    if (dot != std::string_view::npos) {
        const auto s = parseNonNegativeInt(rest.substr(0, dot));
        const auto ms = parseFractionMsDigits(rest.substr(dot + 1));
        if (!s || !ms) {
            return std::nullopt;
        }
        return (*m) * 60000 + (*s) * 1000 + (*ms);
    }
    const auto s = parseNonNegativeInt(rest);
    if (!s) {
        return std::nullopt;
    }
    return (*m) * 60000 + (*s) * 1000;
}

std::string replaceAssLineBreaks(std::string text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            if (text[i + 1] == 'N' || text[i + 1] == 'n') {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (text[i + 1] == 'h') {
                out.push_back(' ');
                ++i;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

std::string xmlEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (const char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string hexRgb(const AssColor& c) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X",
                  static_cast<unsigned>(c.r),
                  static_cast<unsigned>(c.g),
                  static_cast<unsigned>(c.b));
    return std::string(buf);
}

int assAlphaToYttOpacity(uint8_t assAlpha) noexcept {
    // ASS alpha: 0=opaque, 255=transparent -> YTT fo/bo: 254=opaque, 0=transparent
    return std::clamp(254 - static_cast<int>(assAlpha), 0, 254);
}

// Map ASS \an1..9 to YouTube YTT wp (ap, ah, av)
struct YttWindowPos {
    int ap{7};  // anchor point (0..8)
    int ah{50}; // horizontal % (0..100)
    int av{95}; // vertical % (0..100)
    int ju{2};  // justification (0=left, 1=right, 2=center)
};

YttWindowPos mapAssAlignmentToYtt(int an) noexcept {
    switch (an) {
        case 1: return {6, 5, 95, 0};
        case 2: return {7, 50, 95, 2};
        case 3: return {8, 95, 95, 1};
        case 4: return {3, 5, 50, 0};
        case 5: return {4, 50, 50, 2};
        case 6: return {5, 95, 50, 1};
        case 7: return {0, 5, 5, 0};
        case 8: return {1, 50, 5, 2};
        case 9: return {2, 95, 5, 1};
        default: return {7, 50, 95, 2};
    }
}

std::string stripHtmlTagsForSrtImport(std::string_view text) {
    // Convert basic <i>/<b>/<u> to ASS override tags; strip unknown HTML
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '<') {
            const size_t close = text.find('>', i + 1);
            if (close != std::string_view::npos) {
                const std::string tag = toLowerAscii(text.substr(i + 1, close - i - 1));
                if (tag == "i") out += "{\\i1}";
                else if (tag == "/i") out += "{\\i0}";
                else if (tag == "b") out += "{\\b1}";
                else if (tag == "/b") out += "{\\b0}";
                else if (tag == "u") out += "{\\u1}";
                else if (tag == "/u") out += "{\\u0}";
                i = close;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

} // namespace

AssDocument importFromSrt(std::string_view srtContent) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) {
        doc.removeEvent(0);
    }

    // Strip UTF-8 BOM if present
    if (srtContent.size() >= 3 &&
        static_cast<unsigned char>(srtContent[0]) == 0xEF &&
        static_cast<unsigned char>(srtContent[1]) == 0xBB &&
        static_cast<unsigned char>(srtContent[2]) == 0xBF) {
        srtContent.remove_prefix(3);
    }

    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= srtContent.size()) {
        size_t eol = srtContent.find('\n', pos);
        std::string_view ln = (eol == std::string_view::npos) ? srtContent.substr(pos) : srtContent.substr(pos, eol - pos);
        if (!ln.empty() && ln.back() == '\r') ln.remove_suffix(1);
        lines.emplace_back(ln);
        if (eol == std::string_view::npos) break;
        pos = eol + 1;
    }

    size_t idx = 0;
    while (idx < lines.size()) {
        const size_t arrow = lines[idx].find("-->");
        if (arrow == std::string::npos) {
            ++idx;
            continue;
        }
        const auto startOpt = parseSrtTimestamp(std::string_view(lines[idx]).substr(0, arrow));
        const auto endOpt = parseSrtTimestamp(std::string_view(lines[idx]).substr(arrow + 3));
        ++idx;
        if (!startOpt || !endOpt) {
            continue;
        }

        std::string text;
        while (idx < lines.size() && !lines[idx].empty()) {
            if (!text.empty()) {
                text += "\\N";
            }
            text += stripHtmlTagsForSrtImport(lines[idx]);
            ++idx;
        }

        AssEvent ev;
        ev.type = AssEventType::Dialogue;
        ev.start = AssTime(*startOpt);
        ev.end = AssTime(std::max(*startOpt, *endOpt));
        ev.style = "Default";
        ev.text = std::move(text);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    if (doc.eventCount() == 0) {
        AssEvent blank;
        doc.insertEvent(0, std::move(blank));
    }
    return doc;
}

std::string exportToSrt(const AssDocument& doc) {
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    size_t seq = 1;
    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        const std::string visible = replaceAssLineBreaks(ev.visibleText());
        if (visible.find_first_not_of(" \t\r\n") == std::string::npos) {
            continue;
        }
        oss << seq++ << "\n"
            << formatSrtTime(ev.start.milliseconds(), ',') << " --> "
            << formatSrtTime(ev.end.milliseconds(), ',') << "\n"
            << visible << "\n\n";
    }
    return oss.str();
}

std::string exportToVtt(const AssDocument& doc) {
    std::ostringstream oss;
    oss << "WEBVTT\n\n";
    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        const std::string visible = replaceAssLineBreaks(ev.visibleText());
        if (visible.find_first_not_of(" \t\r\n") == std::string::npos) {
            continue;
        }
        oss << formatSrtTime(ev.start.milliseconds(), '.') << " --> "
            << formatSrtTime(ev.end.milliseconds(), '.') << "\n"
            << visible << "\n\n";
    }
    return oss.str();
}

std::string exportToYouTubeYtt(const AssDocument& doc) {
    std::ostringstream head;
    std::ostringstream body;
    head.imbue(std::locale::classic());
    body.imbue(std::locale::classic());

    head << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
         << "<timedtext format=\"3\">\n"
         << "  <head>\n";

    // Build reusable pens per ASS style
    std::map<std::string, int> stylePenId;
    int nextPenId = 1;
    for (const auto& st : doc.styles()) {
        const int penId = nextPenId++;
        stylePenId[st.name] = penId;
        const int fo = assAlphaToYttOpacity(st.primaryColor.a);
        const int bo = (st.borderStyle == 3) ? assAlphaToYttOpacity(st.backColor.a) : 0;
        const int et = (st.outline > 0.1) ? 3 : ((st.shadow > 0.1) ? 4 : 0); // 3=uniform outline, 4=drop shadow
        head << "    <pen id=\"" << penId << "\""
             << " fc=\"" << hexRgb(st.primaryColor) << "\""
             << " fo=\"" << fo << "\""
             << " bc=\"" << hexRgb(st.backColor) << "\""
             << " bo=\"" << bo << "\""
             << " ec=\"" << hexRgb(st.outlineColor) << "\""
             << " et=\"" << et << "\"";
        if (st.bold) head << " b=\"1\"";
        if (st.italic) head << " i=\"1\"";
        if (st.underline) head << " u=\"1\"";
        head << " />\n";
    }
    if (stylePenId.empty()) {
        stylePenId["Default"] = 1;
        head << "    <pen id=\"1\" fc=\"#FFFFFF\" fo=\"254\" bo=\"0\" ec=\"#000000\" et=\"3\" />\n";
    }

    // Window styles (ws) & Window positions (wp) for \an1..9
    head << "    <ws id=\"0\" ju=\"0\" />\n"
         << "    <ws id=\"1\" ju=\"1\" />\n"
         << "    <ws id=\"2\" ju=\"2\" />\n";
    for (int an = 1; an <= 9; ++an) {
        const auto wp = mapAssAlignmentToYtt(an);
        head << "    <wp id=\"" << an << "\" ap=\"" << wp.ap
             << "\" ah=\"" << wp.ah << "\" av=\"" << wp.av << "\" />\n";
    }

    head << "  </head>\n  <body>\n";

    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        const int64_t tStart = std::max<int64_t>(0, ev.start.milliseconds());
        const int64_t dur = std::max<int64_t>(10, ev.durationMs());
        const auto* st = doc.findStyle(ev.style);
        const auto rt = ev.richText();
        const int an = std::clamp(rt.alignment().value_or(st ? st->alignment : 2), 1, 9);
        const auto wp = mapAssAlignmentToYtt(an);
        const auto penIt = stylePenId.find(ev.style);
        const int penId = (penIt != stylePenId.end()) ? penIt->second : 1;

        const auto syls = parseKaraokeSyllables(ev.text);
        if (syls.size() >= 2) {
            body << "    <p t=\"" << tStart << "\" d=\"" << dur
                 << "\" wp=\"" << an << "\" ws=\"" << wp.ju << "\">";
            int64_t offsetMs = 0;
            for (const auto& syl : syls) {
                const std::string cleanSyl = replaceAssLineBreaks(syl.text);
                if (offsetMs == 0) {
                    body << "<s p=\"" << penId << "\">" << xmlEscape(cleanSyl) << "</s>";
                } else {
                    body << "<s p=\"" << penId << "\" t=\"" << offsetMs << "\">" << xmlEscape(cleanSyl) << "</s>";
                }
                offsetMs += static_cast<int64_t>(std::max(0, syl.durationCs)) * 10;
            }
            body << "</p>\n";
        } else {
            const std::string visible = replaceAssLineBreaks(ev.visibleText());
            if (visible.find_first_not_of(" \t\r\n") == std::string::npos) {
                continue;
            }
            body << "    <p t=\"" << tStart << "\" d=\"" << dur
                 << "\" wp=\"" << an << "\" ws=\"" << wp.ju << "\">"
                 << "<s p=\"" << penId << "\">" << xmlEscape(visible) << "</s></p>\n";
        }
    }

    body << "  </body>\n</timedtext>\n";
    return head.str() + body.str();
}

AssDocument importFromPlainText(std::string_view txtContent, int64_t clipDurationMs, int64_t gapMs) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) {
        doc.removeEvent(0);
    }

    if (txtContent.size() >= 3 &&
        static_cast<unsigned char>(txtContent[0]) == 0xEF &&
        static_cast<unsigned char>(txtContent[1]) == 0xBB &&
        static_cast<unsigned char>(txtContent[2]) == 0xBF) {
        txtContent.remove_prefix(3);
    }

    const int64_t dur = std::max<int64_t>(500, clipDurationMs);
    const int64_t gap = std::max<int64_t>(0, gapMs);
    int64_t cursorMs = 0;

    size_t pos = 0;
    while (pos <= txtContent.size()) {
        size_t eol = txtContent.find('\n', pos);
        std::string_view ln = (eol == std::string_view::npos) ? txtContent.substr(pos) : txtContent.substr(pos, eol - pos);
        if (!ln.empty() && ln.back() == '\r') ln.remove_suffix(1);
        while (!ln.empty() && (ln.front() == ' ' || ln.front() == '\t')) ln.remove_prefix(1);
        while (!ln.empty() && (ln.back() == ' ' || ln.back() == '\t')) ln.remove_suffix(1);

        if (!ln.empty()) {
            AssEvent ev;
            ev.type = AssEventType::Dialogue;
            ev.start = AssTime(cursorMs);
            ev.end = AssTime(cursorMs + dur);
            ev.style = "Default";
            ev.text = std::string(ln);
            doc.insertEvent(doc.eventCount(), std::move(ev));
            cursorMs += dur + gap;
        }
        if (eol == std::string_view::npos) break;
        pos = eol + 1;
    }

    if (doc.eventCount() == 0) {
        AssEvent blank;
        doc.insertEvent(0, std::move(blank));
    }
    return doc;
}

std::string exportToPlainText(const AssDocument& doc, bool includeTimestamps) {
    std::ostringstream oss;
    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        const std::string visible = replaceAssLineBreaks(ev.visibleText());
        if (visible.find_first_not_of(" \t\r\n") == std::string::npos) {
            continue;
        }
        if (includeTimestamps) {
            oss << "[" << ev.start.toString() << " - " << ev.end.toString() << "] ";
        }
        oss << visible << "\n";
    }
    return oss.str();
}

AssDocument importFromVtt(std::string_view vttContent) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) doc.removeEvent(0);

    const std::string clean = stripBom(vttContent);
    const auto lines = splitLinesCrLf(clean);
    size_t idx = 0;
    while (idx < lines.size()) {
        const std::string& ln = lines[idx];
        if (ln.rfind("NOTE", 0) == 0 || ln.rfind("STYLE", 0) == 0 || ln.rfind("REGION", 0) == 0) {
            ++idx;
            while (idx < lines.size() && !lines[idx].empty()) ++idx;
            continue;
        }
        const size_t arrow = ln.find("-->");
        if (arrow == std::string::npos) {
            ++idx;
            continue;
        }
        const auto startOpt = parseSrtTimestamp(std::string_view(ln).substr(0, arrow));
        const auto endOpt = parseSrtTimestamp(std::string_view(ln).substr(arrow + 3));
        ++idx;
        if (!startOpt || !endOpt) {
            continue;
        }
        std::string text;
        while (idx < lines.size() && !lines[idx].empty()) {
            if (!text.empty()) text += "\\N";
            text += stripHtmlTagsForSrtImport(lines[idx]);
            ++idx;
        }
        AssEvent ev;
        ev.type = AssEventType::Dialogue;
        ev.start = AssTime(*startOpt);
        ev.end = AssTime(std::max(*startOpt, *endOpt));
        ev.style = "Default";
        ev.text = std::move(text);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    if (doc.eventCount() == 0) {
        doc.insertEvent(0, AssEvent{});
    }
    return doc;
}

AssDocument importFromSbv(std::string_view sbvContent) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) doc.removeEvent(0);

    const std::string clean = stripBom(sbvContent);
    const auto lines = splitLinesCrLf(clean);
    size_t idx = 0;
    while (idx < lines.size()) {
        const size_t comma = lines[idx].find(',');
        if (comma == std::string::npos) {
            ++idx;
            continue;
        }
        const auto startOpt = parseSrtTimestamp(std::string_view(lines[idx]).substr(0, comma));
        const auto endOpt = parseSrtTimestamp(std::string_view(lines[idx]).substr(comma + 1));
        if (!startOpt || !endOpt) {
            ++idx;
            continue;
        }
        ++idx;
        std::string text;
        while (idx < lines.size() && !lines[idx].empty()) {
            if (!text.empty()) text += "\\N";
            text += stripHtmlTagsForSrtImport(lines[idx]);
            ++idx;
        }
        AssEvent ev;
        ev.type = AssEventType::Dialogue;
        ev.start = AssTime(*startOpt);
        ev.end = AssTime(std::max(*startOpt, *endOpt));
        ev.style = "Default";
        ev.text = std::move(text);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    if (doc.eventCount() == 0) {
        doc.insertEvent(0, AssEvent{});
    }
    return doc;
}

std::string exportToSbv(const AssDocument& doc) {
    std::ostringstream oss;
    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) continue;
        const std::string visible = replaceAssLineBreaks(ev.visibleText());
        if (visible.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        oss << formatSrtTime(ev.start.milliseconds(), '.') << ","
            << formatSrtTime(ev.end.milliseconds(), '.') << "\n"
            << visible << "\n\n";
    }
    return oss.str();
}

AssDocument importFromMicroDvdSub(std::string_view subContent, double defaultFps) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) doc.removeEvent(0);

    double fps = (defaultFps > 1.0) ? defaultFps : 23.976;
    const std::string clean = stripBom(subContent);
    const auto lines = splitLinesCrLf(clean);
    for (const auto& ln : lines) {
        if (ln.empty() || ln[0] != '{') continue;
        const size_t c1 = ln.find('}', 1);
        if (c1 == std::string::npos || c1 + 1 >= ln.size() || ln[c1 + 1] != '{') continue;
        const size_t c2 = ln.find('}', c1 + 2);
        if (c2 == std::string::npos) continue;

        const auto startOpt = parseInt64Invariant(std::string_view(ln).substr(1, c1 - 1));
        const auto endOpt = parseInt64Invariant(std::string_view(ln).substr(c1 + 2, c2 - c1 - 2));
        if (!startOpt || !endOpt) {
            continue;
        }
        const int64_t startFrame = *startOpt;
        const int64_t endFrame = *endOpt;
        std::string body = ln.substr(c2 + 1);
        // Optional MicroDVD FPS declaration line: {1}{1}25.000
        if (startFrame == 1 && endFrame == 1) {
            if (const auto parsedFps = parseDoubleInvariant(body); parsedFps && *parsedFps > 5.0 && *parsedFps < 240.0) {
                fps = *parsedFps;
                continue;
            }
        }
        std::string assText;
        assText.reserve(body.size() + 8);
        for (const char ch : body) {
            if (ch == '|') assText += "\\N";
            else assText.push_back(ch);
        }
        const int64_t sMs = std::max<int64_t>(0, static_cast<int64_t>(std::llround(static_cast<double>(startFrame) * 1000.0 / fps)));
        const int64_t eMs = std::max<int64_t>(sMs + 10, static_cast<int64_t>(std::llround(static_cast<double>(endFrame) * 1000.0 / fps)));
        AssEvent ev;
        ev.type = AssEventType::Dialogue;
        ev.start = AssTime(sMs);
        ev.end = AssTime(eMs);
        ev.style = "Default";
        ev.text = std::move(assText);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    if (doc.eventCount() == 0) {
        doc.insertEvent(0, AssEvent{});
    }
    return doc;
}

AssDocument importFromLrc(std::string_view lrcContent) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) doc.removeEvent(0);

    struct LrcEntry {
        int64_t startMs{0};
        std::string rawText;
    };
    std::vector<LrcEntry> entries;

    const std::string clean = stripBom(lrcContent);
    const auto lines = splitLinesCrLf(clean);
    for (const auto& ln : lines) {
        size_t pos = 0;
        std::vector<int64_t> lineTimestamps;
        while (pos < ln.size() && ln[pos] == '[') {
            const size_t close = ln.find(']', pos + 1);
            if (close == std::string::npos) break;
            const auto ts = parseLrcBracketTime(std::string_view(ln).substr(pos + 1, close - pos - 1));
            if (!ts) {
                // Metadata tag like [ti:...], [ar:...], skip line if no timestamps yet
                break;
            }
            lineTimestamps.push_back(*ts);
            pos = close + 1;
        }
        if (lineTimestamps.empty()) continue;
        std::string text = ln.substr(pos);
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(text.begin());
        if (text.empty()) continue;
        for (const int64_t t : lineTimestamps) {
            entries.push_back(LrcEntry{t, text});
        }
    }

    std::stable_sort(entries.begin(), entries.end(), [](const LrcEntry& a, const LrcEntry& b) {
        return a.startMs < b.startMs;
    });

    for (size_t i = 0; i < entries.size(); ++i) {
        const int64_t sMs = entries[i].startMs;
        int64_t eMs = (i + 1 < entries.size() && entries[i + 1].startMs > sMs)
                          ? entries[i + 1].startMs
                          : (sMs + 4000);
        if (eMs - sMs > 12000) {
            eMs = sMs + 6000;
        }

        // Convert Enhanced LRC inline <mm:ss.xx> tags to ASS {\kf...} karaoke tags when present
        std::string assText;
        const std::string& raw = entries[i].rawText;
        if (raw.find('<') != std::string::npos && raw.find('>') != std::string::npos) {
            struct WordSpan {
                int64_t tMs{0};
                std::string text;
            };
            std::vector<WordSpan> spans;
            size_t p = 0;
            int64_t curT = sMs;
            while (p < raw.size()) {
                const size_t lt = raw.find('<', p);
                if (lt == std::string::npos) {
                    if (p < raw.size()) spans.push_back(WordSpan{curT, raw.substr(p)});
                    break;
                }
                if (lt > p) {
                    spans.push_back(WordSpan{curT, raw.substr(p, lt - p)});
                }
                const size_t gt = raw.find('>', lt + 1);
                if (gt == std::string::npos) {
                    spans.push_back(WordSpan{curT, raw.substr(lt)});
                    break;
                }
                if (const auto wt = parseLrcBracketTime(std::string_view(raw).substr(lt + 1, gt - lt - 1))) {
                    curT = *wt;
                }
                p = gt + 1;
            }
            if (!spans.empty()) {
                for (size_t k = 0; k < spans.size(); ++k) {
                    const int64_t nextT = (k + 1 < spans.size()) ? spans[k + 1].tMs : std::max(eMs, spans[k].tMs + 200);
                    const int durCs = static_cast<int>(std::max<int64_t>(1, (nextT - spans[k].tMs + 5) / 10));
                    assText += "{\\kf" + std::to_string(durCs) + "}" + spans[k].text;
                    if (k + 1 == spans.size() && nextT > eMs) {
                        eMs = nextT;
                    }
                }
            }
        }
        if (assText.empty()) {
            assText = raw;
        }

        AssEvent ev;
        ev.type = AssEventType::Dialogue;
        ev.start = AssTime(sMs);
        ev.end = AssTime(std::max(sMs + 10, eMs));
        ev.style = "Default";
        ev.text = std::move(assText);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    if (doc.eventCount() == 0) {
        doc.insertEvent(0, AssEvent{});
    }
    return doc;
}

std::string exportToLrc(const AssDocument& doc, bool enhancedKaraoke) {
    std::ostringstream oss;
    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) continue;
        const std::string visible = replaceAssLineBreaks(ev.visibleText());
        if (visible.find_first_not_of(" \t\r\n") == std::string::npos) continue;

        oss << "[" << formatLrcTime(ev.start.milliseconds()) << "]";
        const auto syls = enhancedKaraoke ? parseKaraokeSyllables(ev.text) : std::vector<KaraokeSyllable>{};
        if (enhancedKaraoke && !syls.empty()) {
            int64_t cursorMs = ev.start.milliseconds();
            for (const auto& s : syls) {
                oss << "<" << formatLrcTime(cursorMs) << ">" << s.text;
                cursorMs += static_cast<int64_t>(std::max(1, s.durationCs)) * 10;
            }
            oss << "\n";
        } else {
            std::string singleLine = visible;
            std::replace(singleLine.begin(), singleLine.end(), '\n', ' ');
            oss << singleLine << "\n";
        }
    }
    return oss.str();
}

AssDocument importFromTtml(std::string_view ttmlContent) {
    AssDocument doc = AssDocument::createDefault();
    while (doc.eventCount() > 0) doc.removeEvent(0);

    const std::string clean = stripBom(ttmlContent);
    auto extractAttr = [](std::string_view attrs, std::string_view name) -> std::optional<std::string> {
        const std::string needle = std::string(name) + "=";
        size_t p = attrs.find(needle);
        while (p != std::string_view::npos) {
            if (p == 0 || std::isspace(static_cast<unsigned char>(attrs[p - 1]))) {
                size_t vStart = p + needle.size();
                if (vStart < attrs.size() && (attrs[vStart] == '"' || attrs[vStart] == '\'')) {
                    const char q = attrs[vStart++];
                    const size_t vEnd = attrs.find(q, vStart);
                    if (vEnd != std::string_view::npos) {
                        return std::string(attrs.substr(vStart, vEnd - vStart));
                    }
                }
            }
            p = attrs.find(needle, p + 1);
        }
        return std::nullopt;
    };

    size_t pos = 0;
    while (pos < clean.size()) {
        const size_t open = clean.find("<p", pos);
        if (open == std::string::npos) break;
        if (open + 2 >= clean.size() || !(std::isspace(static_cast<unsigned char>(clean[open + 2])) || clean[open + 2] == '>')) {
            pos = open + 2;
            continue;
        }
        const size_t tagEnd = clean.find('>', open + 2);
        if (tagEnd == std::string::npos) break;
        const size_t close = clean.find("</p>", tagEnd + 1);
        if (close == std::string::npos) break;

        const std::string_view attrs(clean.data() + open + 2, tagEnd - (open + 2));
        const auto beginStr = extractAttr(attrs, "begin");
        const auto endStr = extractAttr(attrs, "end");
        const auto durStr = extractAttr(attrs, "dur");
        pos = close + 4;

        if (!beginStr) continue;
        const auto startOpt = parseSrtTimestamp(*beginStr);
        if (!startOpt) continue;
        int64_t endMs = *startOpt + 3000;
        if (endStr) {
            if (const auto e = parseSrtTimestamp(*endStr)) endMs = std::max(*startOpt + 10, *e);
        } else if (durStr) {
            if (const auto d = parseSrtTimestamp(*durStr)) endMs = *startOpt + std::max<int64_t>(10, *d);
        }

        // Strip inner XML tags while turning <br/> into \N
        const std::string_view body(clean.data() + tagEnd + 1, close - (tagEnd + 1));
        std::string text;
        text.reserve(body.size());
        for (size_t i = 0; i < body.size(); ++i) {
            if (body[i] == '<') {
                const size_t gt = body.find('>', i + 1);
                if (gt != std::string_view::npos) {
                    const std::string tag = toLowerAscii(body.substr(i + 1, gt - i - 1));
                    if (tag.rfind("br", 0) == 0) text += "\\N";
                    i = gt;
                    continue;
                }
            }
            if (body[i] == '\r' || body[i] == '\n') {
                if (!text.empty() && text.back() != ' ') text.push_back(' ');
            } else {
                text.push_back(body[i]);
            }
        }
        text = xmlUnescape(text);
        while (!text.empty() && text.front() == ' ') text.erase(text.begin());
        while (!text.empty() && text.back() == ' ') text.pop_back();

        AssEvent ev;
        ev.type = AssEventType::Dialogue;
        ev.start = AssTime(*startOpt);
        ev.end = AssTime(endMs);
        ev.style = "Default";
        ev.text = std::move(text);
        doc.insertEvent(doc.eventCount(), std::move(ev));
    }

    if (doc.eventCount() == 0) {
        doc.insertEvent(0, AssEvent{});
    }
    return doc;
}

std::string exportToTtml(const AssDocument& doc) {
    std::ostringstream oss;
    oss << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<tt xml:lang=\"en\" xmlns=\"http://www.w3.org/ns/ttml\">\n"
        << "  <body>\n"
        << "    <div>\n";
    for (const auto& ev : doc.events()) {
        if (ev.type != AssEventType::Dialogue) continue;
        const std::string visible = replaceAssLineBreaks(ev.visibleText());
        if (visible.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        std::string escaped = xmlEscape(visible);
        std::string withBr;
        withBr.reserve(escaped.size() + 16);
        for (const char c : escaped) {
            if (c == '\n') withBr += "<br/>";
            else withBr.push_back(c);
        }
        oss << "      <p begin=\"" << formatSrtTime(ev.start.milliseconds(), '.')
            << "\" end=\"" << formatSrtTime(ev.end.milliseconds(), '.') << "\">"
            << withBr << "</p>\n";
    }
    oss << "    </div>\n"
        << "  </body>\n"
        << "</tt>\n";
    return oss.str();
}

AssDocument importSubtitleByExtension(
    std::string_view content,
    std::string_view extensionLower,
    double defaultFps
) {
    if (extensionLower == "ass" || extensionLower == "ssa") {
        return AssDocument::parse(content);
    }
    if (extensionLower == "vtt") {
        return importFromVtt(content);
    }
    if (extensionLower == "sbv") {
        return importFromSbv(content);
    }
    if (extensionLower == "sub") {
        return importFromMicroDvdSub(content, defaultFps);
    }
    if (extensionLower == "lrc") {
        return importFromLrc(content);
    }
    if (extensionLower == "ttml" || extensionLower == "dfxp" || extensionLower == "xml") {
        return importFromTtml(content);
    }
    if (extensionLower == "txt") {
        return importFromPlainText(content);
    }
    if (extensionLower == "srt") {
        return importFromSrt(content);
    }
    // Auto-detect fallback
    if (content.find("[Script Info]") != std::string_view::npos || content.find("[Events]") != std::string_view::npos) {
        return AssDocument::parse(content);
    }
    if (content.find("WEBVTT") != std::string_view::npos) {
        return importFromVtt(content);
    }
    if (content.find("<tt") != std::string_view::npos && content.find("<p") != std::string_view::npos) {
        return importFromTtml(content);
    }
    return importFromSrt(content);
}

bool writeUtf8TextFile(const std::string& path, std::string_view content, std::string* errorOut) {
    std::ofstream ofs(pathFromUtf8(path), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errorOut) *errorOut = "Could not open file for writing: " + path;
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!ofs.good()) {
        if (errorOut) *errorOut = "Error while writing file: " + path;
        return false;
    }
    return true;
}

std::optional<std::string> readUtf8TextFile(const std::string& path, std::string* errorOut) {
    std::ifstream ifs(pathFromUtf8(path), std::ios::binary);
    if (!ifs.is_open()) {
        if (errorOut) *errorOut = "Could not open file for reading: " + path;
        return std::nullopt;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

} // namespace aegicut::core

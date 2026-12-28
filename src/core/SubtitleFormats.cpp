#include "core/SubtitleFormats.hpp"

#include "core/KaraokeEngine.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <vector>

namespace aegicut::core {

namespace {

std::filesystem::path utf8ToPath(std::string_view utf8Path) {
    std::u8string u8;
    u8.reserve(utf8Path.size());
    for (const char c : utf8Path) {
        u8.push_back(static_cast<char8_t>(static_cast<unsigned char>(c)));
    }
    return std::filesystem::path(std::move(u8));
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
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    int h = 0, m = 0, s = 0, ms = 0;
    std::string copy(sv);
    for (char& c : copy) {
        if (c == ',') c = '.';
    }
    if (std::sscanf(copy.c_str(), "%d:%d:%d.%d", &h, &m, &s, &ms) == 4) {
        return static_cast<int64_t>(h) * 3600000 + static_cast<int64_t>(m) * 60000 +
               static_cast<int64_t>(s) * 1000 + static_cast<int64_t>(ms);
    }
    return std::nullopt;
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
                std::string tag(text.substr(i + 1, close - i - 1));
                std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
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

bool writeUtf8TextFile(const std::string& path, std::string_view content, std::string* errorOut) {
    std::ofstream ofs(utf8ToPath(path), std::ios::binary | std::ios::trunc);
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
    std::ifstream ifs(utf8ToPath(path), std::ios::binary);
    if (!ifs.is_open()) {
        if (errorOut) *errorOut = "Could not open file for reading: " + path;
        return std::nullopt;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

} // namespace aegicut::core

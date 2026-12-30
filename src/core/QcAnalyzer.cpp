#include "core/QcAnalyzer.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

namespace aegicut::core {

namespace {

int countWrappedLines(std::string_view text) {
    int lines = 1;
    for (size_t i = 0; i + 1 < text.size(); ++i) {
        if (text[i] == '\\' && (text[i + 1] == 'N' || text[i + 1] == 'n')) {
            ++lines;
            ++i;
        }
    }
    return lines;
}

std::string formatDecimal(double v, int prec = 1) {
    return formatDoubleInvariant(v, prec, false);
}

int maxLineCplUtf8(std::string_view text) {
    int maxLen = 0;
    int cur = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (i + 1 < text.size() && text[i] == '\\' && (text[i + 1] == 'N' || text[i + 1] == 'n')) {
            maxLen = std::max(maxLen, cur);
            cur = 0;
            ++i;
            continue;
        }
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
            ++cur;
        }
    }
    return std::max(maxLen, cur);
}

bool isUtf8Continuation(unsigned char b) noexcept {
    return (b & 0xC0u) == 0x80u;
}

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

size_t countVisibleWords(std::string_view utf8) noexcept {
    size_t words = 0;
    bool inWord = false;
    for (size_t i = 0; i < utf8.size();) {
        if (utf8[i] == '\\' && i + 1 < utf8.size() &&
            (utf8[i + 1] == 'N' || utf8[i + 1] == 'n' || utf8[i + 1] == 'h')) {
            inWord = false;
            i += 2;
            continue;
        }
        const unsigned char ch = static_cast<unsigned char>(utf8[i]);
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            inWord = false;
            ++i;
            continue;
        }
        if (!inWord) {
            inWord = true;
            ++words;
        }
        i += validatedUtf8SequenceLength(utf8, i);
    }
    return words;
}

size_t countUtf8Codepoints(std::string_view s) noexcept {
    size_t count = 0;
    for (size_t i = 0; i < s.size();) {
        i += validatedUtf8SequenceLength(s, i);
        ++count;
    }
    return count;
}

bool isVectorDrawingEvent(std::string_view text) noexcept {
    size_t pos = text.find("\\p");
    while (pos != std::string_view::npos) {
        if (pos + 2 < text.size() && text[pos + 2] >= '1' && text[pos + 2] <= '9') {
            return true;
        }
        pos = text.find("\\p", pos + 2);
    }
    return false;
}

std::vector<std::string_view> splitAssLines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t start = 0;
    for (size_t i = 0; i + 1 < text.size(); ++i) {
        if (text[i] == '\\' && (text[i + 1] == 'N' || text[i + 1] == 'n')) {
            lines.push_back(text.substr(start, i - start));
            start = i + 2;
            ++i;
        }
    }
    lines.push_back(text.substr(start));
    return lines;
}

size_t findLeadingOverrideEnd(std::string_view text) noexcept {
    size_t pos = 0;
    while (pos < text.size() && text[pos] == '{') {
        const size_t closeBrace = text.find('}', pos + 1);
        if (closeBrace == std::string_view::npos) {
            break;
        }
        pos = closeBrace + 1;
    }
    return pos;
}

std::string collapseSpacesTrimmed(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool prevSpace = true;
    for (char ch : s) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            if (!prevSpace) {
                out.push_back(' ');
                prevSpace = true;
            }
        } else {
            out.push_back(ch);
            prevSpace = false;
        }
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string trimOuterVisibleSpaces(std::string_view text, bool& changed) {
    std::string result(text);
    size_t leadStart = 0;
    while (leadStart < result.size() && result[leadStart] == '{') {
        const size_t closeBrace = result.find('}', leadStart + 1);
        if (closeBrace == std::string::npos) {
            leadStart = result.size();
            break;
        }
        leadStart = closeBrace + 1;
    }
    size_t leadEnd = leadStart;
    while (leadEnd < result.size() && (result[leadEnd] == ' ' || result[leadEnd] == '\t')) {
        ++leadEnd;
    }
    if (leadEnd > leadStart) {
        result.erase(leadStart, leadEnd - leadStart);
        changed = true;
    }

    size_t tailEnd = result.size();
    while (tailEnd > 0 && result[tailEnd - 1] == '}') {
        const size_t openBrace = result.rfind('{', tailEnd - 1);
        if (openBrace == std::string::npos) {
            tailEnd = 0;
            break;
        }
        tailEnd = openBrace;
    }
    size_t tailStart = tailEnd;
    while (tailStart > 0 && (result[tailStart - 1] == ' ' || result[tailStart - 1] == '\t')) {
        --tailStart;
    }
    if (tailStart < tailEnd) {
        result.erase(tailStart, tailEnd - tailStart);
        changed = true;
    }
    return result;
}

std::string stripHiFromPlainSegment(std::string_view seg) {
    std::string out;
    out.reserve(seg.size());

    // First remove (...) and [...] blocks (including nested if simple)
    size_t i = 0;
    while (i < seg.size()) {
        if (seg[i] == '[') {
            const size_t close = seg.find(']', i + 1);
            if (close != std::string_view::npos) {
                i = close + 1;
                continue;
            }
        } else if (seg[i] == '(') {
            const size_t close = seg.find(')', i + 1);
            if (close != std::string_view::npos) {
                i = close + 1;
                continue;
            }
        }
        out.push_back(seg[i]);
        ++i;
    }

    // Now strip uppercase speaker labels like "JOHN: " or "MARY JONES: " at start of line or after \N
    std::string finalOut;
    finalOut.reserve(out.size());
    size_t lineStart = 0;
    while (lineStart <= out.size()) {
        size_t breakPos = std::string::npos;
        for (size_t k = lineStart; k + 1 < out.size(); ++k) {
            if (out[k] == '\\' && (out[k + 1] == 'N' || out[k + 1] == 'n')) {
                breakPos = k;
                break;
            }
        }
        std::string_view line = (breakPos == std::string::npos)
                                    ? std::string_view(out).substr(lineStart)
                                    : std::string_view(out).substr(lineStart, breakPos - lineStart);

        // Trim leading spaces around optional "- "
        std::string prefix;
        size_t p = 0;
        while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
        if (p < line.size() && line[p] == '-') {
            prefix = "- ";
            ++p;
            while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
        }
        std::string_view rest = line.substr(p);

        // Check for speaker label: 2+ chars consisting of uppercase letters, digits, spaces, apostrophes, dots, followed by ':'
        const size_t colonPos = rest.find(':');
        if (colonPos != std::string_view::npos && colonPos > 0 && colonPos <= 32) {
            bool allLabel = true;
            bool hasAlpha = false;
            for (size_t c = 0; c < colonPos; ++c) {
                const unsigned char ch = static_cast<unsigned char>(rest[c]);
                if (ch >= 'A' && ch <= 'Z') {
                    hasAlpha = true;
                } else if ((ch >= '0' && ch <= '9') || ch == ' ' || ch == '\'' || ch == '.' || ch == '-') {
                    // allowed in speaker labels
                } else {
                    allLabel = false;
                    break;
                }
            }
            if (allLabel && hasAlpha) {
                size_t afterColon = colonPos + 1;
                while (afterColon < rest.size() && (rest[afterColon] == ' ' || rest[afterColon] == '\t')) {
                    ++afterColon;
                }
                rest = rest.substr(afterColon);
            }
        }

        const std::string cleaned = collapseSpacesTrimmed(rest);
        if (!cleaned.empty()) {
            finalOut += prefix;
            finalOut += cleaned;
        }

        if (breakPos == std::string::npos) {
            break;
        }
        finalOut += out.substr(breakPos, 2);
        lineStart = breakPos + 2;
    }

    // Clean up leading/trailing \N left empty after stripping an HI-only line
    while (finalOut.size() >= 2 && finalOut[0] == '\\' && (finalOut[1] == 'N' || finalOut[1] == 'n')) {
        finalOut.erase(0, 2);
    }
    while (finalOut.size() >= 2 && finalOut[finalOut.size() - 2] == '\\' &&
           (finalOut.back() == 'N' || finalOut.back() == 'n')) {
        finalOut.erase(finalOut.size() - 2);
    }
    return finalOut;
}

std::string normalizeDashLine(std::string_view line) {
    size_t p = 0;
    while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
    if (p < line.size() && line[p] == '-') {
        while (p < line.size() && line[p] == '-') ++p;
        while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
        const std::string rest = collapseSpacesTrimmed(line.substr(p));
        return rest.empty() ? std::string("-") : ("- " + rest);
    }
    return std::string(line);
}

bool isPositionedEvent(const AssEvent& ev, const AssRichText& rt) noexcept {
    return rt.pos().has_value() || ev.text.find("\\move(") != std::string::npos ||
           ev.effect == "takari-fx" || ev.effect.starts_with("takari-lua:");
}

} // namespace

QcThresholds qcThresholdsForProfile(QcProfile profile) noexcept {
    switch (profile) {
        case QcProfile::Fansub:
            return QcThresholds{20.0, 700, 7000, 2, 0, 0, 0.0, 0};
        case QcProfile::Netflix:
            return QcThresholds{17.0, 833, 7000, 2, 42, 83, 0.0, 0};
        case QcProfile::Broadcast:
            return QcThresholds{15.0, 1000, 6000, 2, 38, 80, 0.0, 0};
        case QcProfile::Karaoke:
            return QcThresholds{35.0, 300, 12000, 3, 0, 0, 0.0, 0};
    }
    return QcThresholds{};
}

QcReport analyzeDocumentQc(const AssDocument& doc, const QcThresholds& thresholds) {
    QcOptions opts;
    opts.thresholds = thresholds;
    return analyzeDocumentQc(doc, opts);
}

QcReport analyzeDocumentQc(const AssDocument& doc, const QcOptions& options) {
    const auto& thresholds = options.thresholds;
    QcReport report;
    const size_t n = doc.eventCount();
    double cpsSum = 0.0;
    size_t cpsCount = 0;
    double wpmSum = 0.0;
    size_t wpmCount = 0;

    auto pushIssue = [&](QcIssue issue) {
        if (issue.severity == QcSeverity::Error) ++report.errorCount;
        else if (issue.severity == QcSeverity::Warning) ++report.warningCount;
        else ++report.infoCount;
        report.issues.push_back(std::move(issue));
    };

    struct LayerSpan {
        size_t row{0};
        int64_t startMs{0};
        int64_t endMs{0};
    };
    std::map<int, std::vector<LayerSpan>> layerSpans;

    for (size_t i = 0; i < n; ++i) {
        const auto& ev = doc.eventAt(i);
        if (ev.type == AssEventType::Comment) {
            ++report.commentLines;
            continue;
        }
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        ++report.dialogueLines;

        const int64_t startMs = ev.start.milliseconds();
        const int64_t endMs = ev.end.milliseconds();
        const int64_t durMs = endMs - startMs;
        const auto rt = ev.richText();
        const std::string visible = rt.plainText();

        if (rt.hasUnclosedBraces()) {
            pushIssue(QcIssue{
                i, startMs, QcSeverity::Error, QcCategory::UnclosedBrace,
                "Unclosed '{' override tag",
                "Missing closing '}' will hide following dialogue text in libass."
            });
        }

        if (durMs <= 0) {
            pushIssue(QcIssue{
                i, startMs, QcSeverity::Error, QcCategory::InvalidTiming,
                "Zero or negative duration",
                "End time must be strictly after Start time."
            });
        }

        const AssStyle* stylePtr = ev.style.empty() ? nullptr : doc.findStyle(ev.style);
        if (!ev.style.empty() && stylePtr == nullptr) {
            pushIssue(QcIssue{
                i, startMs, QcSeverity::Error, QcCategory::UndefinedStyle,
                "Undefined style \"" + ev.style + "\"",
                "Style is not declared in [V4+ Styles]; renderer will fall back to default."
            });
        }

        const bool isVectorDrawing = isVectorDrawingEvent(ev.text);

        if (!isVectorDrawing && visible.find_first_not_of(" \t") == std::string::npos) {
            pushIssue(QcIssue{
                i, startMs, QcSeverity::Warning, QcCategory::EmptyDialogue,
                "Empty dialogue line",
                "Line has no visible text (consider removing or marking as Comment)."
            });
        } else if (!isVectorDrawing && durMs > 0) {
            const size_t visibleChars = countVisibleCodepoints(visible);
            const double cps = static_cast<double>(visibleChars) / (static_cast<double>(durMs) / 1000.0);
            cpsSum += cps;
            ++cpsCount;
            report.peakCps = std::max(report.peakCps, cps);

            const size_t visibleWords = countVisibleWords(visible);
            const double wpm = static_cast<double>(visibleWords) / (static_cast<double>(durMs) / 60000.0);
            wpmSum += wpm;
            ++wpmCount;
            report.peakWpm = std::max(report.peakWpm, wpm);

            if (cps > thresholds.maxCps) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Warning, QcCategory::HighCps,
                    "High reading speed (" + formatDecimal(cps) + " CPS)",
                    "Exceeds " + formatDecimal(thresholds.maxCps, 0) + " CPS readability target."
                });
            }

            if (thresholds.maxWpm > 0.0 && wpm > thresholds.maxWpm) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Warning, QcCategory::HighWpm,
                    "High reading speed (" + formatDecimal(wpm) + " WPM)",
                    "Exceeds " + formatDecimal(thresholds.maxWpm, 0) + " WPM readability target."
                });
            }

            if (durMs < thresholds.minDurationMs) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Warning, QcCategory::TooShort,
                    "Very short duration (" + formatDecimal(static_cast<double>(durMs) / 1000.0, 2) + "s)",
                    "Subtitles shorter than " + formatDecimal(static_cast<double>(thresholds.minDurationMs) / 1000.0, 2) + "s flash too quickly for comfortable reading."
                });
            } else if (durMs > thresholds.maxDurationMs) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Info, QcCategory::TooLong,
                    "Long duration (" + formatDecimal(static_cast<double>(durMs) / 1000.0, 2) + "s)",
                    "Consider splitting long lines over " + formatDecimal(static_cast<double>(thresholds.maxDurationMs) / 1000.0, 1) + "s."
                });
            }

            const int lineCount = countWrappedLines(visible);
            if (lineCount > thresholds.maxVisibleLines) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Warning, QcCategory::TooManyLines,
                    std::to_string(lineCount) + " wrapped lines",
                    "Standard subtitles should stay within " + std::to_string(thresholds.maxVisibleLines) + " lines."
                });
            }

            if (thresholds.maxCpl > 0) {
                const int cpl = maxLineCplUtf8(visible);
                if (cpl > thresholds.maxCpl) {
                    pushIssue(QcIssue{
                        i, startMs, QcSeverity::Warning, QcCategory::HighCpl,
                        "Line too wide (" + std::to_string(cpl) + " CPL)",
                        "Exceeds " + std::to_string(thresholds.maxCpl) + " characters-per-line profile limit."
                    });
                }
            }

            if (options.measureLineWidthPx && thresholds.maxLineWidthPx > 0) {
                AssStyle fallbackStyle;
                const AssStyle& effectiveStyle = stylePtr
                                                     ? *stylePtr
                                                     : (!doc.styles().empty() ? doc.styles().front() : fallbackStyle);
                double maxPx = 0.0;
                for (const std::string_view line : splitAssLines(visible)) {
                    maxPx = std::max(maxPx, options.measureLineWidthPx(line, effectiveStyle));
                }
                if (maxPx > static_cast<double>(thresholds.maxLineWidthPx)) {
                    pushIssue(QcIssue{
                        i, startMs, QcSeverity::Warning, QcCategory::LineWidthPxExceeded,
                        "Line exceeds max pixel width (" + formatDecimal(maxPx, 0) + " px)",
                        "Measured width exceeds " + std::to_string(thresholds.maxLineWidthPx) + " px limit."
                    });
                }
            }

            if (!visible.empty() && (visible.front() == ' ' || visible.back() == ' ')) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Info, QcCategory::OuterWhitespace,
                    "Leading or trailing space",
                    "Extra outer spaces shift centered subtitle alignment."
                });
            }
        }

        const bool isPositioned = isPositionedEvent(ev, rt);
        if (!isPositioned && durMs > 0) {
            layerSpans[ev.layer].push_back(LayerSpan{i, startMs, endMs});
        }
    }

    for (auto& [layer, spans] : layerSpans) {
        std::sort(spans.begin(), spans.end(), [](const LayerSpan& a, const LayerSpan& b) {
            if (a.startMs != b.startMs) return a.startMs < b.startMs;
            return a.row < b.row;
        });
        if (!spans.empty()) {
            int64_t maxEndMs = spans[0].endMs;
            size_t maxEndRow = spans[0].row;
            for (size_t k = 1; k < spans.size(); ++k) {
                if (spans[k].startMs < maxEndMs) {
                    const int64_t overlapMs = maxEndMs - spans[k].startMs;
                    pushIssue(QcIssue{
                        spans[k].row,
                        spans[k].startMs,
                        QcSeverity::Warning,
                        QcCategory::SameLayerOverlap,
                        "Overlap on Layer " + std::to_string(layer) + " (" + std::to_string(overlapMs) + " ms)",
                        "Overlaps with line #" + std::to_string(maxEndRow + 1) + " on the same layer."
                    });
                } else if (thresholds.minGapMs > 0) {
                    const int64_t gapMs = spans[k].startMs - maxEndMs;
                    if (gapMs > 0 && gapMs < thresholds.minGapMs) {
                        pushIssue(QcIssue{
                            spans[k].row,
                            spans[k].startMs,
                            QcSeverity::Info,
                            QcCategory::ShortGap,
                            "Tight gap (" + std::to_string(gapMs) + " ms)",
                            "Gap after line #" + std::to_string(maxEndRow + 1) + " is below " +
                                std::to_string(thresholds.minGapMs) + " ms profile minimum."
                        });
                    }
                }
                if (spans[k].endMs > maxEndMs) {
                    maxEndMs = spans[k].endMs;
                    maxEndRow = spans[k].row;
                }
            }
        }
    }

    report.averageCps = (cpsCount > 0) ? (cpsSum / static_cast<double>(cpsCount)) : 0.0;
    report.averageWpm = (wpmCount > 0) ? (wpmSum / static_cast<double>(wpmCount)) : 0.0;

    std::stable_sort(report.issues.begin(), report.issues.end(), [](const QcIssue& a, const QcIssue& b) {
        if (a.severity != b.severity) {
            return static_cast<int>(a.severity) < static_cast<int>(b.severity);
        }
        return a.row < b.row;
    });

    return report;
}

std::string unbreakLine(std::string_view text) {
    const size_t leadEnd = findLeadingOverrideEnd(text);
    const std::string_view leading = text.substr(0, leadEnd);
    const std::string_view body = text.substr(leadEnd);

    std::string out(leading);
    bool inBraces = false;
    bool prevSpace = false;
    for (size_t i = 0; i < body.size(); ++i) {
        const char ch = body[i];
        if (ch == '{') {
            inBraces = true;
            out.push_back(ch);
            prevSpace = false;
            continue;
        }
        if (ch == '}') {
            inBraces = false;
            out.push_back(ch);
            continue;
        }
        if (!inBraces && ch == '\\' && i + 1 < body.size() && (body[i + 1] == 'N' || body[i + 1] == 'n')) {
            if (!out.empty() && !prevSpace && out.size() > leading.size()) {
                out.push_back(' ');
                prevSpace = true;
            }
            ++i;
            continue;
        }
        if (!inBraces && (ch == ' ' || ch == '\t')) {
            if (!prevSpace) {
                out.push_back(' ');
                prevSpace = true;
            }
            continue;
        }
        out.push_back(ch);
        prevSpace = false;
    }
    while (out.size() > leading.size() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string autoBalanceLineBreaks(std::string_view text, int maxLineChars) {
    const size_t leadEnd = findLeadingOverrideEnd(text);
    const std::string_view leading = text.substr(0, leadEnd);
    const std::string unbroken = unbreakLine(text.substr(leadEnd));
    const std::string collapsed = collapseSpacesTrimmed(unbroken);

    if (collapsed.empty()) {
        return std::string(leading);
    }

    const int limit = maxLineChars > 0 ? maxLineChars : 42;
    const size_t totalCp = countUtf8Codepoints(collapsed);
    if (totalCp <= static_cast<size_t>(limit)) {
        return std::string(leading) + collapsed;
    }

    // Find space positions in byte offsets along with preceding codepoint count
    std::vector<std::pair<size_t, size_t>> spaces;
    size_t cp = 0;
    for (size_t i = 0; i < collapsed.size();) {
        if (collapsed[i] == ' ') {
            spaces.emplace_back(i, cp);
        }
        i += validatedUtf8SequenceLength(collapsed, i);
        ++cp;
    }

    if (spaces.empty()) {
        return std::string(leading) + collapsed;
    }

    // Choose split point closest to the midpoint that minimizes imbalance
    const double mid = static_cast<double>(totalCp) / 2.0;
    size_t bestIdx = spaces.front().first;
    double bestDist = std::numeric_limits<double>::max();
    for (const auto& [bytePos, cpPos] : spaces) {
        const double dist = std::abs(static_cast<double>(cpPos) - mid);
        if (dist < bestDist) {
            bestDist = dist;
            bestIdx = bytePos;
        }
    }

    std::string left = collapseSpacesTrimmed(std::string_view(collapsed).substr(0, bestIdx));
    std::string right = collapseSpacesTrimmed(std::string_view(collapsed).substr(bestIdx + 1));

    std::string out(leading);
    out += left;
    out += "\\N";
    out += right;
    return out;
}

std::string stripHearingImpairedTags(std::string_view text) {
    std::string out;
    out.reserve(text.size());

    size_t pos = 0;
    while (pos < text.size()) {
        const size_t openBrace = text.find('{', pos);
        if (openBrace == std::string_view::npos) {
            out += stripHiFromPlainSegment(text.substr(pos));
            break;
        }
        if (openBrace > pos) {
            out += stripHiFromPlainSegment(text.substr(pos, openBrace - pos));
        }
        const size_t closeBrace = text.find('}', openBrace + 1);
        if (closeBrace == std::string_view::npos) {
            out += text.substr(openBrace);
            break;
        }
        out += text.substr(openBrace, closeBrace - openBrace + 1);
        pos = closeBrace + 1;
    }
    return out;
}

std::string fixDialogueDashes(std::string_view text) {
    const size_t leadEnd = findLeadingOverrideEnd(text);
    std::string out(text.substr(0, leadEnd));
    const std::string_view body = text.substr(leadEnd);

    const auto lines = splitAssLines(body);
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            out += "\\N";
        }
        out += normalizeDashLine(lines[i]);
    }
    return out;
}

bool fixSingleIssue(AssDocument& doc, const QcIssue& issue, const QcOptions& opts) {
    if (issue.row >= doc.eventCount()) {
        return false;
    }

    const int64_t minGap = std::max<int64_t>(0, opts.thresholds.minGapMs);
    AssEvent ev = doc.eventAt(issue.row);

    switch (issue.category) {
        case QcCategory::EmptyDialogue:
            doc.removeEvent(issue.row);
            return true;

        case QcCategory::UndefinedStyle: {
            std::string fallback = doc.styles().empty() ? "Default" : doc.styles().front().name;
            if (ev.style == fallback) {
                return false;
            }
            ev.style = std::move(fallback);
            doc.setEvent(issue.row, std::move(ev));
            return true;
        }

        case QcCategory::InvalidTiming: {
            const int64_t startMs = ev.start.milliseconds();
            const int64_t targetDur = std::max<int64_t>(opts.thresholds.minDurationMs, 1000);
            int64_t nextStart = std::numeric_limits<int64_t>::max();
            for (size_t i = 0; i < doc.eventCount(); ++i) {
                if (i == issue.row) continue;
                const auto& other = doc.eventAt(i);
                if (other.type == AssEventType::Dialogue && other.layer == ev.layer &&
                    other.start.milliseconds() > startMs) {
                    nextStart = std::min(nextStart, other.start.milliseconds());
                }
            }
            const int64_t desiredEnd = startMs + targetDur;
            const int64_t safeEnd = (nextStart < desiredEnd)
                                        ? std::max(startMs + 10, nextStart - minGap)
                                        : desiredEnd;
            ev.end = AssTime(safeEnd);
            doc.setEvent(issue.row, std::move(ev));
            return true;
        }

        case QcCategory::TooShort: {
            const int64_t startMs = ev.start.milliseconds();
            const int64_t targetEnd = startMs + std::max<int64_t>(opts.thresholds.minDurationMs, 700);
            int64_t nextStart = std::numeric_limits<int64_t>::max();
            for (size_t i = 0; i < doc.eventCount(); ++i) {
                if (i == issue.row) continue;
                const auto& other = doc.eventAt(i);
                if (other.type == AssEventType::Dialogue && other.layer == ev.layer &&
                    other.start.milliseconds() > startMs) {
                    nextStart = std::min(nextStart, other.start.milliseconds());
                }
            }
            int64_t newEnd = targetEnd;
            if (nextStart != std::numeric_limits<int64_t>::max()) {
                newEnd = std::min(newEnd, std::max(ev.end.milliseconds(), nextStart - minGap));
            }
            if (newEnd <= ev.end.milliseconds()) {
                return false;
            }
            ev.end = AssTime(newEnd);
            doc.setEvent(issue.row, std::move(ev));
            return true;
        }

        case QcCategory::TooLong: {
            const int64_t startMs = ev.start.milliseconds();
            const int64_t maxDur = opts.thresholds.maxDurationMs > 0 ? opts.thresholds.maxDurationMs : 7000;
            const int64_t newEnd = startMs + maxDur;
            if (newEnd >= ev.end.milliseconds()) {
                return false;
            }
            ev.end = AssTime(newEnd);
            doc.setEvent(issue.row, std::move(ev));
            return true;
        }

        case QcCategory::SameLayerOverlap:
        case QcCategory::ShortGap: {
            const int64_t curStart = ev.start.milliseconds();
            const int64_t desiredPrevEnd = std::max<int64_t>(0, curStart - minGap);
            bool modified = false;
            for (size_t i = 0; i < doc.eventCount(); ++i) {
                if (i == issue.row) continue;
                const auto& other = doc.eventAt(i);
                if (other.type != AssEventType::Dialogue || other.layer != ev.layer) continue;
                if (other.start.milliseconds() >= curStart) continue;
                if (other.end.milliseconds() > desiredPrevEnd) {
                    AssEvent updated = other;
                    updated.end = AssTime(std::max(other.start.milliseconds(), desiredPrevEnd));
                    doc.setEvent(i, std::move(updated));
                    modified = true;
                }
            }
            return modified;
        }

        case QcCategory::HighCpl:
        case QcCategory::TooManyLines:
        case QcCategory::LineWidthPxExceeded: {
            const int maxChars = opts.thresholds.maxCpl > 0 ? opts.thresholds.maxCpl : 42;
            std::string balanced = autoBalanceLineBreaks(ev.text, maxChars);
            if (balanced == ev.text) {
                return false;
            }
            ev.text = std::move(balanced);
            doc.setEvent(issue.row, std::move(ev));
            return true;
        }

        case QcCategory::OuterWhitespace: {
            bool changed = false;
            std::string trimmed = trimOuterVisibleSpaces(ev.text, changed);
            if (!changed) {
                return false;
            }
            ev.text = std::move(trimmed);
            doc.setEvent(issue.row, std::move(ev));
            return true;
        }

        case QcCategory::UnclosedBrace:
        case QcCategory::HighCps:
        case QcCategory::HighWpm:
            return false;
    }
    return false;
}

QcAutoFixResult applySafeQcCleanups(AssDocument& doc, bool removeEmptyDialogue) {
    QcAutoFixResult res;
    const size_t n = doc.eventCount();

    std::map<int, std::vector<int64_t>> layerStarts;
    for (size_t i = 0; i < n; ++i) {
        const auto& ev = doc.eventAt(i);
        if (ev.type == AssEventType::Dialogue) {
            layerStarts[ev.layer].push_back(ev.start.milliseconds());
        }
    }
    for (auto& [layer, starts] : layerStarts) {
        (void)layer;
        std::sort(starts.begin(), starts.end());
    }

    std::vector<size_t> toRemove;
    for (size_t i = 0; i < n; ++i) {
        AssEvent ev = doc.eventAt(i);
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        bool modified = false;

        if (ev.end <= ev.start) {
            const int64_t startMs = ev.start.milliseconds();
            int64_t nextSameLayerStart = std::numeric_limits<int64_t>::max();
            if (const auto layerIt = layerStarts.find(ev.layer); layerIt != layerStarts.end()) {
                const auto& starts = layerIt->second;
                const auto nextIt = std::upper_bound(starts.begin(), starts.end(), startMs);
                if (nextIt != starts.end()) {
                    nextSameLayerStart = *nextIt;
                }
            }
            const int64_t desiredEnd = startMs + 1000;
            const int64_t safeEnd = (nextSameLayerStart < desiredEnd)
                                        ? std::max(startMs + 10, nextSameLayerStart)
                                        : desiredEnd;
            ev.end = AssTime(safeEnd);
            modified = true;
            ++res.fixedDurations;
        }

        bool spaceChanged = false;
        std::string trimmed = trimOuterVisibleSpaces(ev.text, spaceChanged);
        if (spaceChanged) {
            ev.text = std::move(trimmed);
            modified = true;
            ++res.trimmedSpaces;
        }

        if (removeEmptyDialogue && !isVectorDrawingEvent(ev.text) &&
            ev.visibleText().find_first_not_of(" \t") == std::string::npos) {
            toRemove.push_back(i);
            ++res.removedEmpty;
            continue;
        }

        if (modified) {
            doc.setEvent(i, std::move(ev));
        }
    }

    if (!toRemove.empty()) {
        doc.removeEvents(toRemove);
    }
    return res;
}

} // namespace aegicut::core

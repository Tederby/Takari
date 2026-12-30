#include "core/QcAnalyzer.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <cmath>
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

} // namespace

QcThresholds qcThresholdsForProfile(QcProfile profile) noexcept {
    switch (profile) {
        case QcProfile::Fansub:
            return QcThresholds{20.0, 700, 7000, 2, 0, 0};
        case QcProfile::Netflix:
            return QcThresholds{17.0, 833, 7000, 2, 42, 83};
        case QcProfile::Broadcast:
            return QcThresholds{15.0, 1000, 6000, 2, 38, 80};
        case QcProfile::Karaoke:
            return QcThresholds{35.0, 300, 12000, 3, 0, 0};
    }
    return QcThresholds{};
}

QcReport analyzeDocumentQc(const AssDocument& doc, const QcThresholds& thresholds) {
    QcReport report;
    const size_t n = doc.eventCount();
    double cpsSum = 0.0;
    size_t cpsCount = 0;

    auto pushIssue = [&](QcIssue issue) {
        if (issue.severity == QcSeverity::Error) ++report.errorCount;
        else if (issue.severity == QcSeverity::Warning) ++report.warningCount;
        else ++report.infoCount;
        report.issues.push_back(std::move(issue));
    };

    // Track intervals per layer for same-layer overlap detection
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

        if (!ev.style.empty() && doc.findStyle(ev.style) == nullptr) {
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

            if (cps > thresholds.maxCps) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Warning, QcCategory::HighCps,
                    "High reading speed (" + formatDecimal(cps) + " CPS)",
                    "Exceeds " + formatDecimal(thresholds.maxCps, 0) + " CPS readability target."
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

            if (!visible.empty() && (visible.front() == ' ' || visible.back() == ' ')) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Info, QcCategory::OuterWhitespace,
                    "Leading or trailing space",
                    "Extra outer spaces shift centered subtitle alignment."
                });
            }
        }

        // Only check overlap for standard non-positioned dialogue (skip \pos/\move signs, takari-fx, and takari-lua:<id>)
        const bool isPositioned = rt.pos().has_value() || ev.text.find("\\move(") != std::string::npos ||
                                  ev.effect == "takari-fx" || ev.effect.starts_with("takari-lua:");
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

    // Sort issues by severity (Error -> Warning -> Info), then by row index
    std::stable_sort(report.issues.begin(), report.issues.end(), [](const QcIssue& a, const QcIssue& b) {
        if (a.severity != b.severity) {
            return static_cast<int>(a.severity) < static_cast<int>(b.severity);
        }
        return a.row < b.row;
    });

    return report;
}

QcAutoFixResult applySafeQcCleanups(AssDocument& doc, bool removeEmptyDialogue) {
    QcAutoFixResult res;
    const size_t n = doc.eventCount();

    // Pre-index sorted dialogue start times per layer so duration repairs run in O(log N) instead of O(N).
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

        // Trim outer whitespace in visible text even when wrapped by leading/trailing {...} override blocks
        {
            size_t leadStart = 0;
            while (leadStart < ev.text.size() && ev.text[leadStart] == '{') {
                const size_t closeBrace = ev.text.find('}', leadStart + 1);
                if (closeBrace == std::string::npos) {
                    leadStart = ev.text.size();
                    break;
                }
                leadStart = closeBrace + 1;
            }
            size_t leadEnd = leadStart;
            while (leadEnd < ev.text.size() && (ev.text[leadEnd] == ' ' || ev.text[leadEnd] == '\t')) {
                ++leadEnd;
            }
            if (leadEnd > leadStart) {
                ev.text.erase(leadStart, leadEnd - leadStart);
                modified = true;
                ++res.trimmedSpaces;
            }

            size_t tailEnd = ev.text.size();
            while (tailEnd > 0 && ev.text[tailEnd - 1] == '}') {
                const size_t openBrace = ev.text.rfind('{', tailEnd - 1);
                if (openBrace == std::string::npos) {
                    tailEnd = 0;
                    break;
                }
                tailEnd = openBrace;
            }
            size_t tailStart = tailEnd;
            while (tailStart > 0 && (ev.text[tailStart - 1] == ' ' || ev.text[tailStart - 1] == '\t')) {
                --tailStart;
            }
            if (tailStart < tailEnd) {
                ev.text.erase(tailStart, tailEnd - tailStart);
                modified = true;
                ++res.trimmedSpaces;
            }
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

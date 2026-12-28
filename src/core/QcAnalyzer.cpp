#include "core/QcAnalyzer.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <sstream>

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
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    return oss.str();
}

} // namespace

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
        const std::string visible = ev.visibleText();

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

        const bool isVectorDrawing = ev.text.find("\\p1") != std::string::npos ||
                                     ev.text.find("\\p2") != std::string::npos ||
                                     ev.text.find("\\p4") != std::string::npos;

        if (!isVectorDrawing && visible.find_first_not_of(" \t") == std::string::npos) {
            pushIssue(QcIssue{
                i, startMs, QcSeverity::Warning, QcCategory::EmptyDialogue,
                "Empty dialogue line",
                "Line has no visible text (consider removing or marking as Comment)."
            });
        } else if (!isVectorDrawing && durMs > 0) {
            const double cps = ev.charactersPerSecond();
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
                    "Subtitles shorter than 0.70s flash too quickly for comfortable reading."
                });
            } else if (durMs > thresholds.maxDurationMs) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Info, QcCategory::TooLong,
                    "Long duration (" + formatDecimal(static_cast<double>(durMs) / 1000.0, 2) + "s)",
                    "Consider splitting long lines over 7 seconds."
                });
            }

            const int lineCount = countWrappedLines(visible);
            if (lineCount > thresholds.maxVisibleLines) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Warning, QcCategory::TooManyLines,
                    std::to_string(lineCount) + " wrapped lines",
                    "Standard subtitles should stay within 2 lines."
                });
            }

            if (!visible.empty() && (visible.front() == ' ' || visible.back() == ' ')) {
                pushIssue(QcIssue{
                    i, startMs, QcSeverity::Info, QcCategory::OuterWhitespace,
                    "Leading or trailing space",
                    "Extra outer spaces shift centered subtitle alignment."
                });
            }
        }

        // Only check overlap for standard non-positioned dialogue (skip \pos/\move signs & takari-fx)
        const bool isPositioned = rt.pos().has_value() || ev.text.find("\\move(") != std::string::npos ||
                                  ev.effect == "takari-fx";
        if (!isPositioned && durMs > 0) {
            layerSpans[ev.layer].push_back(LayerSpan{i, startMs, endMs});
        }
    }

    for (auto& [layer, spans] : layerSpans) {
        std::sort(spans.begin(), spans.end(), [](const LayerSpan& a, const LayerSpan& b) {
            if (a.startMs != b.startMs) return a.startMs < b.startMs;
            return a.row < b.row;
        });
        for (size_t k = 1; k < spans.size(); ++k) {
            if (spans[k].startMs < spans[k - 1].endMs) {
                const int64_t overlapMs = spans[k - 1].endMs - spans[k].startMs;
                pushIssue(QcIssue{
                    spans[k].row,
                    spans[k].startMs,
                    QcSeverity::Warning,
                    QcCategory::SameLayerOverlap,
                    "Overlap on Layer " + std::to_string(layer) + " (" + std::to_string(overlapMs) + " ms)",
                    "Overlaps with line #" + std::to_string(spans[k - 1].row + 1) + " on the same layer."
                });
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
    for (size_t i = doc.eventCount(); i-- > 0;) {
        AssEvent ev = doc.eventAt(i);
        if (ev.type != AssEventType::Dialogue) {
            continue;
        }
        bool modified = false;

        if (ev.end < ev.start) {
            ev.end = ev.start + 1000;
            modified = true;
            ++res.fixedDurations;
        }

        // Trim outer whitespace on plain text (only when no trailing/leading override braces interfere)
        if (!ev.text.empty() && ev.text.front() != '{') {
            size_t lead = 0;
            while (lead < ev.text.size() && (ev.text[lead] == ' ' || ev.text[lead] == '\t')) {
                ++lead;
            }
            if (lead > 0) {
                ev.text.erase(0, lead);
                modified = true;
                ++res.trimmedSpaces;
            }
        }
        if (!ev.text.empty() && ev.text.back() != '}') {
            size_t tail = ev.text.size();
            while (tail > 0 && (ev.text[tail - 1] == ' ' || ev.text[tail - 1] == '\t')) {
                --tail;
            }
            if (tail < ev.text.size()) {
                ev.text.erase(tail);
                modified = true;
                ++res.trimmedSpaces;
            }
        }

        if (removeEmptyDialogue && ev.visibleText().find_first_not_of(" \t") == std::string::npos &&
            ev.text.find("\\p1") == std::string::npos) {
            doc.removeEvent(i);
            ++res.removedEmpty;
            continue;
        }

        if (modified) {
            doc.setEvent(i, std::move(ev));
        }
    }
    return res;
}

} // namespace aegicut::core

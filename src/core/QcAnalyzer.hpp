#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aegicut::core {

enum class QcSeverity {
    Error,
    Warning,
    Info
};

enum class QcCategory {
    UnclosedBrace,
    InvalidTiming,
    UndefinedStyle,
    EmptyDialogue,
    HighCps,
    TooShort,
    TooLong,
    SameLayerOverlap,
    TooManyLines,
    OuterWhitespace
};

struct QcIssue {
    size_t row{0};
    int64_t timestampMs{0};
    QcSeverity severity{QcSeverity::Warning};
    QcCategory category{QcCategory::HighCps};
    std::string summary;
    std::string detail;
};

struct QcThresholds {
    double maxCps{20.0};
    int64_t minDurationMs{700};
    int64_t maxDurationMs{7000};
    int maxVisibleLines{2};
};

struct QcReport {
    std::vector<QcIssue> issues;
    size_t errorCount{0};
    size_t warningCount{0};
    size_t infoCount{0};
    size_t dialogueLines{0};
    size_t commentLines{0};
    double averageCps{0.0};
    double peakCps{0.0};
};

[[nodiscard]] QcReport analyzeDocumentQc(
    const AssDocument& doc,
    const QcThresholds& thresholds = {}
);

// Safe automated cleanups: trims outer whitespace, clamps negative durations, removes empty dialogue lines (optional)
struct QcAutoFixResult {
    size_t trimmedSpaces{0};
    size_t fixedDurations{0};
    size_t removedEmpty{0};
    [[nodiscard]] bool anyChanged() const noexcept {
        return (trimmedSpaces + fixedDurations + removedEmpty) > 0;
    }
};

[[nodiscard]] QcAutoFixResult applySafeQcCleanups(
    AssDocument& doc,
    bool removeEmptyDialogue = false
);

} // namespace aegicut::core

#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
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
    OuterWhitespace,
    HighCpl,
    ShortGap,
    HighWpm,
    LineWidthPxExceeded
};

enum class QcProfile {
    Fansub = 0,
    Netflix,
    Broadcast,
    Karaoke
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
    int maxCpl{0};           // 0 = disabled; 42 for Netflix/Broadcast
    int64_t minGapMs{0};     // 0 = disabled; 83ms (~2 frames @ 24fps) for Netflix
    double maxWpm{0.0};      // 0 = disabled; words-per-minute ceiling
    int maxLineWidthPx{0};   // 0 = disabled; pixel width ceiling (requires callback)
};

using TextWidthCallback = std::function<double(std::string_view lineText, const AssStyle& style)>;

struct QcOptions {
    QcThresholds thresholds;
    TextWidthCallback measureLineWidthPx; // optional; safely skipped when null
};

[[nodiscard]] QcThresholds qcThresholdsForProfile(QcProfile profile) noexcept;

struct QcReport {
    std::vector<QcIssue> issues;
    size_t errorCount{0};
    size_t warningCount{0};
    size_t infoCount{0};
    size_t dialogueLines{0};
    size_t commentLines{0};
    double averageCps{0.0};
    double peakCps{0.0};
    double averageWpm{0.0};
    double peakWpm{0.0};
};

[[nodiscard]] QcReport analyzeDocumentQc(
    const AssDocument& doc,
    const QcThresholds& thresholds = {}
);

[[nodiscard]] QcReport analyzeDocumentQc(
    const AssDocument& doc,
    const QcOptions& options
);

// Pure text / line helpers (preserve leading {...} override blocks safely)
[[nodiscard]] std::string autoBalanceLineBreaks(std::string_view text, int maxLineChars);
[[nodiscard]] std::string unbreakLine(std::string_view text);
[[nodiscard]] std::string stripHearingImpairedTags(std::string_view text);
[[nodiscard]] std::string fixDialogueDashes(std::string_view text);

// 1-click auto-fixer for individual QC issues (returns true if document was modified).
[[nodiscard]] bool fixSingleIssue(
    AssDocument& doc,
    const QcIssue& issue,
    const QcOptions& opts = {}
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

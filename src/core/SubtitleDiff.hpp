#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace aegicut::core {

enum class DiffKind {
    Unchanged,
    Added,
    Removed,
    Modified
};

struct DiffEntry {
    DiffKind kind{DiffKind::Unchanged};
    std::optional<size_t> baseIndex;
    std::optional<size_t> targetIndex;
    int64_t startDeltaMs{0};
    int64_t endDeltaMs{0};
    bool timingChanged{false};
    bool textChanged{false};
    bool metadataChanged{false};
    std::string baseText;
    std::string targetText;
    std::string summary;
};

struct DiffSummary {
    size_t unchangedCount{0};
    size_t addedCount{0};
    size_t removedCount{0};
    size_t modifiedCount{0};
};

// Compares two AssDocuments at event-line level, detecting Unchanged, Added,
// Removed, and Modified lines with timing deltas and text diff summaries.
[[nodiscard]] std::vector<DiffEntry> diffDocuments(
    const AssDocument& base,
    const AssDocument& target
);

[[nodiscard]] DiffSummary summarizeDiff(const std::vector<DiffEntry>& entries) noexcept;

} // namespace aegicut::core

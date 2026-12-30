#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

enum class ReplaceScope {
    All,
    DialogueOnly,
    SelectedOnly
};

struct BatchReplaceRule {
    std::string find;
    std::string replace;
    bool useRegex{false};
    bool caseSensitive{false};
    bool enabled{true};
    std::string description;
};

struct BatchReplaceGroup {
    std::string name;
    bool enabled{true};
    ReplaceScope scope{ReplaceScope::All};
    std::vector<BatchReplaceRule> rules;
};

struct BatchReplaceResult {
    size_t modifiedLines{0};
    size_t totalReplacements{0};
    std::vector<size_t> modifiedIndices;
    std::string error;
};

// Applies ordered groups of regex/literal find-and-replace rules to `doc`.
// When `dryRun` is true, computes counts and modifiedIndices without mutating `doc`.
BatchReplaceResult applyBatchReplace(
    AssDocument& doc,
    const std::vector<BatchReplaceGroup>& groups,
    const std::vector<size_t>& selectedRows = {},
    bool dryRun = false
);

// Non-mutating dry-run preview helper.
[[nodiscard]] BatchReplaceResult previewBatchReplace(
    const AssDocument& doc,
    const std::vector<BatchReplaceGroup>& groups,
    const std::vector<size_t>& selectedRows = {}
);

// Strips named ASS override tags (e.g. "blur", "c", "\\fn") inside {...} blocks.
// Preserves \pos, \move, and \org when `preservePos` is true.
[[nodiscard]] std::string stripNamedTags(
    std::string_view text,
    const std::vector<std::string>& tagsToStrip,
    bool preservePos = true
);

} // namespace aegicut::core

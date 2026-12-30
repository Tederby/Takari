#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace aegicut::core {

enum class SortKey {
    Start,
    End,
    Duration,
    Layer,
    Style,
    Actor,
    Effect,
    Text,
    MarginL,
    MarginR,
    MarginV
};

struct SortCriterion {
    SortKey key{SortKey::Start};
    bool ascending{true};
};

// Multi-key stable sort of all events in `doc`.
void sortEvents(AssDocument& doc, const std::vector<SortCriterion>& criteria);

enum class SelectionMatchField {
    Text,
    Style,
    Actor,
    Effect,
    Layer
};

enum class SelectionMatchMode {
    Substring,
    Exact,
    Regex
};

enum class SelectionSetOp {
    Set,
    Add,
    Subtract,
    Intersect
};

enum class SelectionLineTypeFilter {
    Any,
    DialogueOnly,
    CommentOnly
};

struct SelectionQuery {
    SelectionMatchField field{SelectionMatchField::Text};
    SelectionMatchMode mode{SelectionMatchMode::Substring};
    std::string pattern;
    bool caseSensitive{false};
    bool invertMatch{false};
    SelectionLineTypeFilter lineType{SelectionLineTypeFilter::Any};
    SelectionSetOp setOp{SelectionSetOp::Set};
};

// Evaluates `query` against all events in `doc` and combines matches with
// `currentSelection` using `query.setOp`. Returns sorted, deduplicated row indices.
[[nodiscard]] std::vector<size_t> applySelectionQuery(
    const AssDocument& doc,
    const std::vector<size_t>& currentSelection,
    const SelectionQuery& query
);

} // namespace aegicut::core

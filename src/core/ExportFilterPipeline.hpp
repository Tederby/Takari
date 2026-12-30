#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace aegicut::core {

struct ExportFilterOptions {
    // Drop Comment lines and any event whose layer is listed in hiddenLayers.
    bool visibleOnly{false};
    std::vector<int> hiddenLayers;

    // Strip empty {} blocks and redundant consecutive identical override tags.
    bool cleanTags{false};

    // Strip editor-only keys from [Script Info] / [Aegisub Project Garbage].
    bool cleanScriptInfo{false};

    // Remap undefined event styles to "Default" and optionally prune unused styles.
    bool fixStyles{false};
    bool pruneUnusedStyles{true};

    // Scale event timestamps from sourceFps to targetFps around anchorMs.
    bool transformFramerate{false};
    double sourceFps{23.976};
    double targetFps{25.0};
    int64_t anchorMs{0};
};

struct ExportFilterStats {
    size_t droppedEvents{0};
    size_t cleanedTagLines{0};
    size_t removedScriptInfoKeys{0};
    size_t remappedStyles{0};
    size_t prunedStyles{0};
    size_t retimedEvents{0};
};

struct ExportFilterResult {
    AssDocument document;
    ExportFilterStats stats;
};

// Runs the composable non-destructive export transform pipeline on a copy of `input`.
[[nodiscard]] ExportFilterResult runExportFilterPipeline(
    const AssDocument& input,
    const ExportFilterOptions& options
);

} // namespace aegicut::core

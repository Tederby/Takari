#pragma once

#include "automation/AutomationHost.hpp"
#include "core/AssDocument.hpp"

#include <atomic>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::automation {

struct LuaScriptTemplate {
    std::string id;
    std::string name;
    std::string category;
    std::string description;
    std::string sourceCode;
};

struct LuaRunOptions {
    AutomationHost* host{nullptr};
    LuaParamMap paramValues;
    std::vector<std::string> includePaths;
    std::string scriptId;
    std::string chunkName{"takari_lua_script"};
    std::string macroName;   // Empty => first registered macro (or apply() / top-level)
    std::string filterName;  // Used by runLuaFilter()
    std::atomic<bool>* cancelFlag{nullptr};
    int timeoutMs{15000};
    bool previewMode{false};
};

struct LuaExecutionResult {
    bool ok{false};
    bool changed{false};
    bool cancelled{false};
    std::string undoDescription;
    std::string outputLog;
    std::string errorMessage;
    int errorLine{-1};
    double elapsedMs{0.0};
    size_t stylesModified{0};
    size_t linesModified{0};
    std::optional<std::vector<size_t>> newSelectedRows;
    std::optional<int> newActiveRow;
    std::vector<LuaParamDef> declaredParams;
};

struct LuaValidationResult {
    bool enabled{true};
    std::string dynamicDescription;
    std::string errorMessage;
};

// Prefix used by takari.emit_fx() for idempotent per-script generated FX lines & archived sources.
inline constexpr std::string_view kTakariLuaFxPrefix = "takari-lua:";
inline constexpr std::string_view kTakariLuaSrcPrefix = "takari-lua-src:";

// Returns bundled LuaJIT style, typesetting, karaoke & Automation 4 templates.
[[nodiscard]] std::vector<LuaScriptTemplate> builtinLuaScriptTemplates();

// Inspects a script's metadata, registered macros, export filters, and takari.params() schema
// without mutating any document.
[[nodiscard]] LuaScriptMetadata inspectLuaScript(
    std::string_view scriptSource,
    const LuaRunOptions& options = {}
);

// Runs a macro's optional validation function in read-only mode.
[[nodiscard]] LuaValidationResult validateLuaMacro(
    const core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource,
    std::string_view macroName,
    const LuaRunOptions& options = {}
);

// Executes a sandboxed LuaJIT Automation 4 / Takari script against `doc` with full host options.
[[nodiscard]] LuaExecutionResult runLuaScript(
    core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource,
    const LuaRunOptions& options
);

// Convenience overload preserving backward compatibility for headless/default execution.
[[nodiscard]] LuaExecutionResult runLuaScript(
    core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource
);

// Executes a registered Aegisub export filter (`aegisub.register_filter`) against `doc`.
[[nodiscard]] LuaExecutionResult runLuaFilter(
    core::AssDocument& doc,
    std::string_view scriptSource,
    std::string_view filterName,
    const LuaRunOptions& options = {}
);

// Removes all lines with Effect == "takari-lua:<scriptId>" (or all "takari-lua:*" if scriptId empty)
// and restores archived Comment lines with matching "takari-lua-src:<scriptId>" back to Dialogue.
[[nodiscard]] size_t revertLuaScriptFx(core::AssDocument& doc, std::string_view scriptId = {});

// Generates an ASS \p1 vector drawing string for common shapes ("circle", "star", "diamond",
// "petal", "heart", "sparkle", "square") centered around (0, 0).
[[nodiscard]] std::string generateAssVectorShape(std::string_view shapeKind, double radiusPx = 12.0);

} // namespace aegicut::automation

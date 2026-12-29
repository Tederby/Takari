#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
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

struct LuaExecutionResult {
    bool ok{false};
    bool changed{false};
    std::string undoDescription;
    std::string outputLog;
    std::string errorMessage;
    size_t stylesModified{0};
    size_t linesModified{0};
};

// Returns bundled LuaJIT style & karaoke FX script templates ready to run or customize.
[[nodiscard]] std::vector<LuaScriptTemplate> builtinLuaScriptTemplates();

// Executes a sandboxed LuaJIT Automation / Style / FX script against `doc`.
// Supports both Aegisub Automation 4 `aegisub.register_macro(name, desc, fn)` scripts
// and Takari `apply(subtitles, selected_lines, styles)` / top-level style scripts.
// Enforces an instruction-count watchdog so infinite loops never hang the UI.
[[nodiscard]] LuaExecutionResult runLuaScript(
    core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource
);

} // namespace aegicut::automation

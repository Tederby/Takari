#pragma once

#include "automation/AutomationHost.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace aegicut::automation {

// Registers Aegisub Automation 4 standard modules (`aegisub.util`, `aegisub.unicode`,
// `aegisub.re`, `aegisub.clipboard`), global `include(filename)`, `require(...)` searchers
// for configured include paths, and `ipairs` userdata metamethod dispatch.
void registerAutomationStdLib(
    lua_State* L,
    AutomationHost* host,
    const std::vector<std::string>& includePaths
);

// Returns the source code of a built-in virtual include module if found
// (e.g. "karaskel.lua", "karaskel-auto4.lua", "utils.lua", "unicode.lua", "re.lua", "cleantags.lua").
[[nodiscard]] std::optional<std::string> builtinIncludeModule(std::string_view name);

// Returns the bundled Aegisub Automation 4 Kara-Templater script source.
[[nodiscard]] std::string builtinKaraTemplaterSource();

} // namespace aegicut::automation

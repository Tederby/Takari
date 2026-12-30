#pragma once

#include "automation/AutomationHost.hpp"
#include "automation/LuaScriptEngine.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace aegicut::automation {

enum class ScriptOrigin {
    BuiltIn,
    UserScript,
    Autoload,
    DocumentLocal
};

enum class ScriptTrustPolicy {
    AllowAll,
    DenyDocumentLocal,
    PromptOrExplicitAllow
};

struct LoadedLuaScript {
    std::string id;
    std::string filePath; // Empty for built-in scripts
    std::string category;
    ScriptOrigin origin{ScriptOrigin::BuiltIn};
    std::string sourceCode;
    LuaScriptMetadata metadata;
    bool enabled{true};
};

// Pure C++20 script library & autoload registry (zero Qt dependency).
// Discovers `.lua` files from user scripts, autoload, and include folders, parses
// Automation 4 metadata + registered macros/filters + `takari.params(...)`, and caches results.
class LuaScriptRegistry {
public:
    void setSearchDirectories(
        std::vector<std::string> autoloadDirs,
        std::vector<std::string> userScriptDirs,
        std::vector<std::string> includeDirs
    );

    [[nodiscard]] const std::vector<std::string>& autoloadDirs() const noexcept { return m_autoloadDirs; }
    [[nodiscard]] const std::vector<std::string>& userScriptDirs() const noexcept { return m_userScriptDirs; }
    [[nodiscard]] const std::vector<std::string>& includeDirs() const noexcept { return m_includeDirs; }

    void setTrustPolicy(ScriptTrustPolicy policy) noexcept { m_trustPolicy = policy; }
    [[nodiscard]] ScriptTrustPolicy trustPolicy() const noexcept { return m_trustPolicy; }
    void setDocumentLocalTrusted(bool trusted) noexcept { m_documentLocalTrusted = trusted; }
    [[nodiscard]] bool isDocumentLocalTrusted() const noexcept { return m_documentLocalTrusted; }
    void explicitlyAllowScript(std::string_view filePath);
    [[nodiscard]] bool isOriginAllowed(ScriptOrigin origin, std::string_view filePath) const;

    // Reloads built-in templates + all discovered disk scripts.
    void rescanAll(AutomationHost* host = nullptr);

    // Loads or reloads a single external `.lua` file into the registry (e.g. from Automation Manager or hot-reload).
    [[nodiscard]] const LoadedLuaScript* loadOrReloadFile(
        const std::string& filePath,
        ScriptOrigin origin = ScriptOrigin::UserScript,
        AutomationHost* host = nullptr
    );

    bool unloadScriptByPath(std::string_view filePath);
    bool setScriptEnabled(std::string_view idOrPath, bool enabled);

    [[nodiscard]] const std::vector<LoadedLuaScript>& scripts() const noexcept { return m_scripts; }
    [[nodiscard]] std::vector<const LoadedLuaScript*> scriptsInCategory(std::string_view category) const;
    [[nodiscard]] const LoadedLuaScript* findById(std::string_view id) const noexcept;
    [[nodiscard]] const LoadedLuaScript* findByPath(std::string_view filePath) const noexcept;

    struct MacroEntry {
        std::string scriptId;
        std::string scriptPath;
        std::string scriptName;
        LuaMacroInfo macro;
        ScriptOrigin origin{ScriptOrigin::BuiltIn};
    };

    struct FilterEntry {
        std::string scriptId;
        std::string scriptPath;
        std::string scriptName;
        LuaFilterInfo filter;
        ScriptOrigin origin{ScriptOrigin::BuiltIn};
    };

    [[nodiscard]] std::vector<MacroEntry> allEnabledMacros() const;
    [[nodiscard]] std::vector<FilterEntry> allEnabledFilters() const;

private:
    void scanDirectory(const std::string& dirPath, ScriptOrigin origin, AutomationHost* host);

    std::vector<std::string> m_autoloadDirs;
    std::vector<std::string> m_userScriptDirs;
    std::vector<std::string> m_includeDirs;
    std::vector<std::string> m_explicitlyAllowedPaths;
    std::vector<LoadedLuaScript> m_scripts;
    ScriptTrustPolicy m_trustPolicy{ScriptTrustPolicy::DenyDocumentLocal};
    bool m_documentLocalTrusted{false};
};

} // namespace aegicut::automation

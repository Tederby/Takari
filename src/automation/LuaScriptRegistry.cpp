#include "automation/LuaScriptRegistry.hpp"

#include "core/LocaleSafeText.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace aegicut::automation {

namespace {

std::filesystem::path utf8Path(std::string_view s) {
    return core::pathFromUtf8(s);
}

std::string pathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    std::string out;
    out.reserve(u8.size());
    for (const char8_t c : u8) {
        out.push_back(static_cast<char>(c));
    }
    return out;
}

std::string toLowerAscii(std::string_view sv) {
    return core::toLowerAscii(sv);
}

bool containsNullByte(std::string_view s) noexcept {
    return s.find('\0') != std::string_view::npos;
}

bool isPathWithinDirectory(const std::filesystem::path& candidate, const std::filesystem::path& baseDir) {
    std::error_code ec;
    const auto baseCanon = std::filesystem::weakly_canonical(baseDir, ec);
    if (ec) return false;
    const auto candCanon = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) return false;
    const auto rel = candCanon.lexically_relative(baseCanon);
    return !rel.empty() && *rel.begin() != "..";
}

std::string readFileText(const std::filesystem::path& p, bool& ok) {
    ok = false;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string s = oss.str();
    const std::string_view stripped = core::stripUtf8Bom(s);
    if (stripped.size() != s.size()) {
        s.erase(0, s.size() - stripped.size());
    }
    ok = true;
    return s;
}

std::string makeSlugId(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (const char c : raw) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if ((uc >= '0' && uc <= '9') || (uc >= 'A' && uc <= 'Z') || (uc >= 'a' && uc <= 'z')) {
            out.push_back(core::toLowerAsciiChar(uc));
        } else if (c == '_' || c == '-') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    return out.empty() ? "script" : out;
}

} // namespace

void LuaScriptRegistry::setSearchDirectories(
    std::vector<std::string> autoloadDirs,
    std::vector<std::string> userScriptDirs,
    std::vector<std::string> includeDirs
) {
    m_autoloadDirs = std::move(autoloadDirs);
    m_userScriptDirs = std::move(userScriptDirs);
    m_includeDirs = std::move(includeDirs);
}

void LuaScriptRegistry::explicitlyAllowScript(std::string_view filePath) {
    if (filePath.empty() || containsNullByte(filePath)) return;
    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(utf8Path(filePath), ec);
    const std::string key = ec ? std::string(filePath) : pathToUtf8(canon);
    if (std::find(m_explicitlyAllowedPaths.begin(), m_explicitlyAllowedPaths.end(), key) ==
        m_explicitlyAllowedPaths.end()) {
        m_explicitlyAllowedPaths.push_back(key);
    }
}

bool LuaScriptRegistry::isOriginAllowed(ScriptOrigin origin, std::string_view filePath) const {
    if (origin != ScriptOrigin::DocumentLocal) {
        return true;
    }
    switch (m_trustPolicy) {
        case ScriptTrustPolicy::AllowAll:
            return true;
        case ScriptTrustPolicy::DenyDocumentLocal:
            return false;
        case ScriptTrustPolicy::PromptOrExplicitAllow: {
            if (m_documentLocalTrusted) {
                return true;
            }
            if (filePath.empty() || containsNullByte(filePath)) {
                return false;
            }
            std::error_code ec;
            const auto canon = std::filesystem::weakly_canonical(utf8Path(filePath), ec);
            const std::string key = ec ? std::string(filePath) : pathToUtf8(canon);
            return std::find(m_explicitlyAllowedPaths.begin(), m_explicitlyAllowedPaths.end(), key) !=
                   m_explicitlyAllowedPaths.end();
        }
    }
    return false;
}

void LuaScriptRegistry::rescanAll(AutomationHost* host) {
    m_scripts.clear();

    // 1. Register built-in templates (including official Kara-Templater)
    for (const auto& tpl : builtinLuaScriptTemplates()) {
        LoadedLuaScript item;
        item.id = tpl.id;
        item.category = tpl.category;
        item.origin = ScriptOrigin::BuiltIn;
        item.sourceCode = tpl.sourceCode;

        LuaRunOptions opt;
        opt.host = host;
        opt.includePaths = m_includeDirs;
        opt.scriptId = tpl.id;
        opt.chunkName = tpl.id + ".lua";
        item.metadata = inspectLuaScript(tpl.sourceCode, opt);
        if (item.metadata.scriptName.empty()) {
            item.metadata.scriptName = tpl.name;
        }
        if (item.metadata.scriptDescription.empty()) {
            item.metadata.scriptDescription = tpl.description;
        }
        if (!item.metadata.scriptCategory.empty()) {
            item.category = item.metadata.scriptCategory;
        }
        m_scripts.push_back(std::move(item));
    }

    // 2. Scan autoload directories
    for (const auto& dir : m_autoloadDirs) {
        scanDirectory(dir, ScriptOrigin::Autoload, host);
    }

    // 3. Scan user script directories
    for (const auto& dir : m_userScriptDirs) {
        scanDirectory(dir, ScriptOrigin::UserScript, host);
    }
}

void LuaScriptRegistry::scanDirectory(const std::string& dirPath, ScriptOrigin origin, AutomationHost* host) {
    if (dirPath.empty() || containsNullByte(dirPath)) return;
    const auto p = utf8Path(dirPath);
    std::error_code ec;
    if (!std::filesystem::is_directory(p, ec)) return;
    const auto baseCanon = std::filesystem::weakly_canonical(p, ec);
    if (ec) return;

    std::vector<std::filesystem::path> luaFiles;
    std::filesystem::recursive_directory_iterator it(
        p, std::filesystem::directory_options::skip_permission_denied, ec);
    std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        const auto name = pathToUtf8(it->path().filename());
        if (!name.empty() && name.front() == '.') {
            if (it->is_directory(ec)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = toLowerAscii(pathToUtf8(it->path().extension()));
        if (ext != ".lua") continue;
        const std::string fileUtf8 = pathToUtf8(it->path());
        if (containsNullByte(fileUtf8)) continue;
        if (!isPathWithinDirectory(it->path(), baseCanon)) continue;
        luaFiles.push_back(it->path());
    }
    std::sort(luaFiles.begin(), luaFiles.end());

    for (const auto& file : luaFiles) {
        (void)loadOrReloadFile(pathToUtf8(file), origin, host);
    }
}

const LoadedLuaScript* LuaScriptRegistry::loadOrReloadFile(
    const std::string& filePath,
    ScriptOrigin origin,
    AutomationHost* host
) {
    if (filePath.empty() || containsNullByte(filePath)) {
        return nullptr;
    }
    if (!isOriginAllowed(origin, filePath)) {
        return nullptr;
    }

    const auto p = utf8Path(filePath);
    // When search directories are configured for Autoload, block symlinks or '..' escapes outside them.
    if (origin == ScriptOrigin::Autoload && (!m_autoloadDirs.empty() || !m_includeDirs.empty())) {
        bool allowed = false;
        for (const auto& dir : m_autoloadDirs) {
            if (!dir.empty() && !containsNullByte(dir) && isPathWithinDirectory(p, utf8Path(dir))) {
                allowed = true;
                break;
            }
        }
        if (!allowed) {
            for (const auto& dir : m_includeDirs) {
                if (!dir.empty() && !containsNullByte(dir) && isPathWithinDirectory(p, utf8Path(dir))) {
                    allowed = true;
                    break;
                }
            }
        }
        if (!allowed) {
            return nullptr;
        }
    }

    bool readOk = false;
    std::string src = readFileText(p, readOk);

    LoadedLuaScript item;
    item.filePath = filePath;
    item.origin = origin;
    item.category = (origin == ScriptOrigin::Autoload) ? "Autoload" : "User";
    item.id = makeSlugId(pathToUtf8(p.stem()));
    item.sourceCode = std::move(src);

    if (!readOk) {
        item.metadata.filePath = filePath;
        item.metadata.ok = false;
        item.metadata.errorMessage = "Failed to read file: " + filePath;
        item.metadata.scriptName = pathToUtf8(p.filename());
    } else {
        LuaRunOptions opt;
        opt.host = host;
        opt.includePaths = m_includeDirs;
        const std::string parentDir = pathToUtf8(p.parent_path());
        if (!parentDir.empty()) {
            opt.includePaths.insert(opt.includePaths.begin(), parentDir);
        }
        opt.scriptId = item.id;
        opt.chunkName = pathToUtf8(p.filename());
        item.metadata = inspectLuaScript(item.sourceCode, opt);
        item.metadata.filePath = filePath;
        if (item.metadata.scriptName.empty()) {
            item.metadata.scriptName = pathToUtf8(p.filename());
        }
        if (!item.metadata.scriptCategory.empty()) {
            item.category = item.metadata.scriptCategory;
        } else {
            const std::string parentName = toLowerAscii(pathToUtf8(p.parent_path().filename()));
            if (parentName == "karaoke" || parentName == "word-fx" ||
                parentName == "dialogue" || parentName == "title" || parentName == "fx") {
                item.category = parentName;
            }
        }
    }

    for (auto& existing : m_scripts) {
        if (!existing.filePath.empty() && existing.filePath == filePath) {
            item.enabled = existing.enabled;
            existing = std::move(item);
            return &existing;
        }
    }

    m_scripts.push_back(std::move(item));
    return &m_scripts.back();
}

bool LuaScriptRegistry::unloadScriptByPath(std::string_view filePath) {
    const auto it = std::remove_if(m_scripts.begin(), m_scripts.end(), [&](const LoadedLuaScript& s) {
        return !s.filePath.empty() && s.filePath == filePath;
    });
    if (it == m_scripts.end()) return false;
    m_scripts.erase(it, m_scripts.end());
    return true;
}

bool LuaScriptRegistry::setScriptEnabled(std::string_view idOrPath, bool enabled) {
    for (auto& s : m_scripts) {
        if (s.id == idOrPath || (!s.filePath.empty() && s.filePath == idOrPath)) {
            s.enabled = enabled;
            return true;
        }
    }
    return false;
}

const LoadedLuaScript* LuaScriptRegistry::findById(std::string_view id) const noexcept {
    for (const auto& s : m_scripts) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

std::vector<const LoadedLuaScript*> LuaScriptRegistry::scriptsInCategory(std::string_view category) const {
    std::vector<const LoadedLuaScript*> out;
    const std::string wanted = toLowerAscii(category);
    for (const auto& s : m_scripts) {
        if (!s.enabled) continue;
        if (wanted.empty() || toLowerAscii(s.category) == wanted ||
            toLowerAscii(s.metadata.scriptCategory) == wanted) {
            out.push_back(&s);
        }
    }
    return out;
}

const LoadedLuaScript* LuaScriptRegistry::findByPath(std::string_view filePath) const noexcept {
    for (const auto& s : m_scripts) {
        if (!s.filePath.empty() && s.filePath == filePath) return &s;
    }
    return nullptr;
}

std::vector<LuaScriptRegistry::MacroEntry> LuaScriptRegistry::allEnabledMacros() const {
    std::vector<MacroEntry> out;
    for (const auto& s : m_scripts) {
        if (!s.enabled || !s.metadata.ok) continue;
        for (const auto& m : s.metadata.macros) {
            out.push_back(MacroEntry{s.id, s.filePath, s.metadata.scriptName, m, s.origin});
        }
    }
    return out;
}

std::vector<LuaScriptRegistry::FilterEntry> LuaScriptRegistry::allEnabledFilters() const {
    std::vector<FilterEntry> out;
    for (const auto& s : m_scripts) {
        if (!s.enabled || !s.metadata.ok) continue;
        for (const auto& f : s.metadata.filters) {
            out.push_back(FilterEntry{s.id, s.filePath, s.metadata.scriptName, f, s.origin});
        }
    }
    std::sort(out.begin(), out.end(), [](const FilterEntry& a, const FilterEntry& b) {
        return a.filter.priority > b.filter.priority;
    });
    return out;
}

} // namespace aegicut::automation

#include "automation/LuaScriptEngine.hpp"

#include "automation/AssSubsProxy.hpp"
#include "automation/LuaStdLib.hpp"
#include "core/AssColor.hpp"
#include "core/AudioSyncAnalyzer.hpp"
#include "core/KaraokeEngine.hpp"
#include "core/KeyframeEngine.hpp"
#include "core/LocaleSafeText.hpp"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <luajit.h>
#include <lualib.h>
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace aegicut::automation {

namespace {

constexpr const char* kCtxRegistryKey = "takari_run_ctx";
constexpr const char* kCancelSentinel = "__TAKARI_USER_CANCELLED__";
constexpr size_t kMaxLuaStateMemoryBytes = size_t{256} * 1024u * 1024u; // 256 MB per-state cap

struct BoundedLuaAllocState {
    size_t usedBytes{0};
    size_t limitBytes{kMaxLuaStateMemoryBytes};
};

void* boundedLuaAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* st = static_cast<BoundedLuaAllocState*>(ud);
    if (nsize == 0) {
        if (ptr != nullptr) {
            std::free(ptr);
            if (st != nullptr) {
                st->usedBytes = (st->usedBytes >= osize) ? (st->usedBytes - osize) : 0;
            }
        }
        return nullptr;
    }

    const size_t currentUsed = (st != nullptr) ? st->usedBytes : 0;
    const size_t accountedOld = (ptr != nullptr) ? osize : 0;
    const size_t baseAfterFree = (currentUsed >= accountedOld) ? (currentUsed - accountedOld) : 0;
    if (st != nullptr && (baseAfterFree > st->limitBytes || nsize > st->limitBytes - baseAfterFree)) {
        return nullptr;
    }

    void* next = std::realloc(ptr, nsize);
    if (next != nullptr && st != nullptr) {
        st->usedBytes = baseAfterFree + nsize;
    }
    return next;
}

lua_State* createBoundedLuaState(BoundedLuaAllocState& allocState) {
    return lua_newstate(&boundedLuaAlloc, &allocState);
}

struct RegisteredMacro {
    std::string name;
    std::string description;
    int procRef{LUA_NOREF};
    int validateRef{LUA_NOREF};
    int activeRef{LUA_NOREF};
};

struct RegisteredFilter {
    std::string name;
    std::string description;
    int priority{0};
    int procRef{LUA_NOREF};
    int configRef{LUA_NOREF};
};

struct RunContext {
    AutomationHost* host{nullptr};
    std::atomic<bool>* cancelFlag{nullptr};
    std::chrono::steady_clock::time_point startTime;
    int timeoutMs{15000};
    bool previewMode{false};
    bool cancelled{false};
    std::string scriptId;
    LuaParamMap paramValues;
    std::vector<LuaParamDef> declaredParams;

    std::ostringstream log;
    std::string undoDescription;
    std::vector<RegisteredMacro> macros;
    std::vector<RegisteredFilter> filters;
};

RunContext* getRunContext(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kCtxRegistryKey);
    auto* ctx = static_cast<RunContext*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return ctx;
}

void releaseRefs(lua_State* L, RunContext& ctx) {
    for (auto& m : ctx.macros) {
        if (m.procRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, m.procRef);
        if (m.validateRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, m.validateRef);
        if (m.activeRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, m.activeRef);
    }
    for (auto& f : ctx.filters) {
        if (f.procRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, f.procRef);
        if (f.configRef != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, f.configRef);
    }
    ctx.macros.clear();
    ctx.filters.clear();
}

void watchdogHook(lua_State* L, lua_Debug* /*ar*/) {
    auto* ctx = getRunContext(L);
    if (!ctx) return;
    if ((ctx->cancelFlag && ctx->cancelFlag->load(std::memory_order_relaxed)) ||
        (ctx->host && ctx->host->isCancelled())) {
        ctx->cancelled = true;
        luaL_error(L, "%s", kCancelSentinel);
        return;
    }
    if (ctx->timeoutMs > 0) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - ctx->startTime
        ).count();
        if (elapsed > ctx->timeoutMs) {
            luaL_error(L, "Script aborted: execution timeout (%d ms) exceeded (possible infinite loop)", ctx->timeoutMs);
        }
    }
}

void openSafeLib(lua_State* L, const char* name, lua_CFunction fn) {
    lua_pushcfunction(L, fn);
    lua_pushstring(L, name);
    lua_call(L, 1, 0);
}

int parseLuaErrorLine(std::string_view err) {
    // Lua error messages follow "<chunkname>:<line>: <msg>"
    const size_t firstColon = err.find(':');
    if (firstColon == std::string_view::npos) return -1;
    // Handle Windows drive prefix like "C:\..."
    size_t searchFrom = firstColon + 1;
    if (firstColon == 1 && searchFrom < err.size() && (err[searchFrom] == '\\' || err[searchFrom] == '/')) {
        const size_t nextColon = err.find(':', searchFrom);
        if (nextColon == std::string_view::npos) return -1;
        searchFrom = nextColon + 1;
    }
    size_t endDigits = searchFrom;
    while (endDigits < err.size() && err[endDigits] >= '0' && err[endDigits] <= '9') {
        ++endDigits;
    }
    if (endDigits > searchFrom && endDigits < err.size() && err[endDigits] == ':') {
        return core::parseIntInvariant(err.substr(searchFrom, endDigits - searchFrom)).value_or(-1);
    }
    return -1;
}

bool isLuaBytecodeChunk(const char* data, size_t len) noexcept {
    return data != nullptr && len > 0 && static_cast<unsigned char>(data[0]) == 0x1Bu;
}

// Loads a Lua text-only chunk, rejecting LuaJIT/Lua binary bytecode (0x1B LUA_SIGNATURE).
int loadTextOnlyBuffer(lua_State* L, std::string_view src, const char* chunkName) {
    if (isLuaBytecodeChunk(src.data(), src.size())) {
        lua_pushliteral(L, "attempt to load a binary chunk (mode is 't')");
        return LUA_ERRSYNTAX;
    }
    return luaL_loadbuffer(L, src.data(), src.size(), chunkName);
}

int luaSafeLoadstring(lua_State* L) {
    size_t len = 0;
    const char* src = luaL_checklstring(L, 1, &len);
    const char* chunkName = luaL_optstring(L, 2, src);
    if (isLuaBytecodeChunk(src, len)) {
        lua_pushnil(L);
        lua_pushliteral(L, "attempt to load a binary chunk (mode is 't')");
        return 2;
    }
    if (luaL_loadbuffer(L, src, len, chunkName) != 0) {
        lua_pushnil(L);
        lua_insert(L, -2);
        return 2;
    }
    return 1;
}

int luaSafeLoad(lua_State* L) {
    // Lua 5.1: load(func [, chunkname])
    // Lua 5.2 / LuaJIT: load(ld [, source [, mode [, env]]])
    // Enforce text-only mode ('t') so binary bytecode chunks can never bypass the sandbox.
    const bool hasEnv = !lua_isnoneornil(L, 4);
    if (hasEnv) {
        luaL_checktype(L, 4, LUA_TTABLE);
    }

    if (!lua_isnoneornil(L, 3)) {
        size_t modeLen = 0;
        const char* modeStr = luaL_checklstring(L, 3, &modeLen);
        const std::string_view mode(modeStr, modeLen);
        if (mode.find('b') != std::string_view::npos || mode.find('t') == std::string_view::npos) {
            lua_pushnil(L);
            lua_pushliteral(L, "attempt to load a binary chunk (mode is 't')");
            return 2;
        }
    }

    std::string sourceBuf;
    const char* chunkName = "=(load)";

    if (lua_isstring(L, 1)) {
        size_t len = 0;
        const char* src = lua_tolstring(L, 1, &len);
        chunkName = luaL_optstring(L, 2, src ? src : "=(load)");
        if (src && len > 0) {
            sourceBuf.assign(src, len);
        }
    } else if (lua_isfunction(L, 1)) {
        chunkName = luaL_optstring(L, 2, "=(load)");
        constexpr size_t kMaxChunkBytes = size_t{16} * 1024u * 1024u;
        while (true) {
            lua_pushvalue(L, 1);
            if (lua_pcall(L, 0, 1, 0) != 0) {
                lua_pushnil(L);
                lua_insert(L, -2);
                return 2;
            }
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                break;
            }
            if (!lua_isstring(L, -1)) {
                lua_pop(L, 1);
                lua_pushnil(L);
                lua_pushliteral(L, "reader function must return a string");
                return 2;
            }
            size_t partLen = 0;
            const char* part = lua_tolstring(L, -1, &partLen);
            if (partLen == 0) {
                lua_pop(L, 1);
                break;
            }
            if (sourceBuf.empty() && isLuaBytecodeChunk(part, partLen)) {
                lua_pop(L, 1);
                lua_pushnil(L);
                lua_pushliteral(L, "attempt to load a binary chunk (mode is 't')");
                return 2;
            }
            if (sourceBuf.size() + partLen > kMaxChunkBytes) {
                lua_pop(L, 1);
                lua_pushnil(L);
                lua_pushliteral(L, "chunk exceeds maximum sandbox size");
                return 2;
            }
            sourceBuf.append(part, partLen);
            lua_pop(L, 1);
        }
    } else {
        return luaL_argerror(L, 1, "string or function expected");
    }

    if (isLuaBytecodeChunk(sourceBuf.data(), sourceBuf.size())) {
        lua_pushnil(L);
        lua_pushliteral(L, "attempt to load a binary chunk (mode is 't')");
        return 2;
    }

    if (luaL_loadbuffer(L, sourceBuf.data(), sourceBuf.size(), chunkName) != 0) {
        lua_pushnil(L);
        lua_insert(L, -2);
        return 2;
    }

    if (hasEnv) {
        lua_pushvalue(L, 4);
        lua_setfenv(L, -2);
    }
    return 1;
}

std::string formatLuaDebugArgs(lua_State* L, int startArg, int& outLevel) {
    const int n = lua_gettop(L);
    outLevel = 3;
    int firstMsgArg = startArg;
    if (n >= startArg + 1 && lua_type(L, startArg) == LUA_TNUMBER && lua_type(L, startArg + 1) == LUA_TSTRING) {
        outLevel = static_cast<int>(lua_tointeger(L, startArg));
        firstMsgArg = startArg + 1;
    }

    // If first message arg is a string and there are extra args, try string.format (Aegisub style)
    if (firstMsgArg <= n && lua_type(L, firstMsgArg) == LUA_TSTRING && firstMsgArg < n) {
        lua_getglobal(L, "string");
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "format");
            if (lua_isfunction(L, -1)) {
                const int fmtArgs = n - firstMsgArg + 1;
                for (int i = firstMsgArg; i <= n; ++i) {
                    lua_pushvalue(L, i);
                }
                if (lua_pcall(L, fmtArgs, 1, 0) == 0) {
                    size_t len = 0;
                    const char* s = lua_tolstring(L, -1, &len);
                    std::string formatted = s ? std::string(s, len) : std::string{};
                    lua_pop(L, 2); // result + string table
                    return formatted;
                }
                lua_pop(L, 1); // error msg
            } else {
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1); // string table
    }

    std::ostringstream oss;
    for (int i = firstMsgArg; i <= n; ++i) {
        if (i > firstMsgArg) oss << " ";
        if (const char* s = lua_tostring(L, i)) {
            oss << s;
        } else if (lua_isboolean(L, i)) {
            oss << (lua_toboolean(L, i) ? "true" : "false");
        } else if (lua_isnil(L, i)) {
            oss << "nil";
        } else {
            oss << luaL_typename(L, i);
        }
    }
    return oss.str();
}

int luaPrint(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (!ctx) return 0;
    const int n = lua_gettop(L);
    std::ostringstream oss;
    for (int i = 1; i <= n; ++i) {
        if (i > 1) oss << "\t";
        if (const char* s = lua_tostring(L, i)) oss << s;
        else if (lua_isboolean(L, i)) oss << (lua_toboolean(L, i) ? "true" : "false");
        else if (lua_isnil(L, i)) oss << "nil";
        else oss << luaL_typename(L, i);
    }
    const std::string line = oss.str();
    ctx->log << line << "\n";
    if (ctx->host) ctx->host->log(3, line);
    return 0;
}

int luaDebugOut(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (!ctx) return 0;
    int level = 3;
    std::string msg = formatLuaDebugArgs(L, 1, level);
    ctx->log << msg;
    if (msg.empty() || msg.back() != '\n') {
        ctx->log << "\n";
    }
    if (ctx->host) {
        ctx->host->log(level, msg);
    }
    return 0;
}

int luaSetUndoPoint(lua_State* L) {
    if (auto* ctx = getRunContext(L)) {
        if (const char* desc = lua_tostring(L, 1)) {
            ctx->undoDescription = desc;
        }
    }
    return 0;
}

int luaCancel(lua_State* L) {
    if (auto* ctx = getRunContext(L)) {
        ctx->cancelled = true;
    }
    return luaL_error(L, "%s", kCancelSentinel);
}

int luaRegisterMacro(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (!ctx) return 0;
    const char* name = luaL_optstring(L, 1, "Lua Macro");
    const char* desc = luaL_optstring(L, 2, "");
    if (!lua_isfunction(L, 3)) {
        return luaL_error(L, "aegisub.register_macro expects a processing function as argument #3");
    }

    RegisteredMacro m;
    m.name = name ? name : "Lua Macro";
    m.description = desc ? desc : "";
    lua_pushvalue(L, 3);
    m.procRef = luaL_ref(L, LUA_REGISTRYINDEX);
    if (lua_isfunction(L, 4)) {
        lua_pushvalue(L, 4);
        m.validateRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    if (lua_isfunction(L, 5)) {
        lua_pushvalue(L, 5);
        m.activeRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    ctx->macros.push_back(std::move(m));
    return 0;
}

int luaRegisterFilter(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (!ctx) return 0;
    const char* name = luaL_optstring(L, 1, "Lua Filter");
    const char* desc = luaL_optstring(L, 2, "");
    const int priority = static_cast<int>(luaL_optinteger(L, 3, 0));
    if (!lua_isfunction(L, 4)) {
        return luaL_error(L, "aegisub.register_filter expects a processing function as argument #4");
    }

    RegisteredFilter f;
    f.name = name ? name : "Lua Filter";
    f.description = desc ? desc : "";
    f.priority = priority;
    lua_pushvalue(L, 4);
    f.procRef = luaL_ref(L, LUA_REGISTRYINDEX);
    if (lua_isfunction(L, 5)) {
        lua_pushvalue(L, 5);
        f.configRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    ctx->filters.push_back(std::move(f));
    return 0;
}

int luaTextExtents(lua_State* L) {
    auto* ctx = getRunContext(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    size_t len = 0;
    const char* txt = luaL_checklstring(L, 2, &len);
    const core::AssStyle st = AssSubsProxy::readStyleTable(L, 1);

    AutomationHost fallbackHost;
    AutomationHost& host = (ctx && ctx->host) ? *ctx->host : fallbackHost;
    const TextExtents ext = host.measureTextExtents(st, std::string_view(txt, len));

    lua_pushnumber(L, ext.width);
    lua_pushnumber(L, ext.height);
    lua_pushnumber(L, ext.descent);
    lua_pushnumber(L, ext.extLead);
    return 4;
}

int luaFrameFromMs(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t ms = static_cast<int64_t>(std::llround(luaL_checknumber(L, 1)));
    if (ctx && ctx->host) {
        if (const auto frame = ctx->host->frameFromMs(ms)) {
            lua_pushinteger(L, static_cast<lua_Integer>(*frame));
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int luaMsFromFrame(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t frame = static_cast<int64_t>(luaL_checkinteger(L, 1));
    if (ctx && ctx->host) {
        if (const auto ms = ctx->host->msFromFrame(frame)) {
            lua_pushinteger(L, static_cast<lua_Integer>(*ms));
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int luaVideoSize(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (ctx && ctx->host) {
        if (const auto info = ctx->host->videoSize()) {
            lua_pushinteger(L, static_cast<lua_Integer>(info->width));
            lua_pushinteger(L, static_cast<lua_Integer>(info->height));
            lua_pushnumber(L, info->aspectRatio);
            lua_pushinteger(L, static_cast<lua_Integer>(info->aspectType));
            return 4;
        }
    }
    lua_pushnil(L);
    return 1;
}

int luaKeyframes(lua_State* L) {
    auto* ctx = getRunContext(L);
    lua_newtable(L);
    if (ctx && ctx->host) {
        const auto kfs = ctx->host->keyframes();
        for (size_t i = 0; i < kfs.size(); ++i) {
            lua_pushinteger(L, static_cast<lua_Integer>(kfs[i]));
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
    }
    return 1;
}

int luaProjectProperties(lua_State* L) {
    auto* ctx = getRunContext(L);
    ProjectProperties p;
    if (ctx && ctx->host) {
        p = ctx->host->projectProperties();
    }
    lua_newtable(L);
    lua_pushlstring(L, p.audioFile.data(), p.audioFile.size()); lua_setfield(L, -2, "audio_file");
    lua_pushlstring(L, p.videoFile.data(), p.videoFile.size()); lua_setfield(L, -2, "video_file");
    lua_pushlstring(L, p.timecodesFile.data(), p.timecodesFile.size()); lua_setfield(L, -2, "timecodes_file");
    lua_pushlstring(L, p.keyframesFile.data(), p.keyframesFile.size()); lua_setfield(L, -2, "keyframes_file");
    lua_pushinteger(L, static_cast<lua_Integer>(p.videoPosition)); lua_setfield(L, -2, "video_position");
    lua_pushnumber(L, p.videoZoom); lua_setfield(L, -2, "video_zoom");
    lua_pushnumber(L, p.arValue); lua_setfield(L, -2, "ar_value");
    lua_pushinteger(L, static_cast<lua_Integer>(p.arMode)); lua_setfield(L, -2, "ar_mode");
    lua_pushinteger(L, static_cast<lua_Integer>(p.scrollPosition)); lua_setfield(L, -2, "scroll_position");
    lua_pushinteger(L, static_cast<lua_Integer>(p.activeRow)); lua_setfield(L, -2, "active_row");
    lua_pushlstring(L, p.automationScripts.data(), p.automationScripts.size()); lua_setfield(L, -2, "automation_scripts");
    lua_pushlstring(L, p.exportFilters.data(), p.exportFilters.size()); lua_setfield(L, -2, "export_filters");
    lua_pushlstring(L, p.exportEncoding.data(), p.exportEncoding.size()); lua_setfield(L, -2, "export_encoding");
    lua_pushlstring(L, p.styleStorage.data(), p.styleStorage.size()); lua_setfield(L, -2, "style_storage");
    return 1;
}

int luaGetAudioSelection(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (ctx && ctx->host) {
        if (const auto sel = ctx->host->audioSelection()) {
            lua_pushinteger(L, static_cast<lua_Integer>(sel->startMs));
            lua_pushinteger(L, static_cast<lua_Integer>(sel->endMs));
            return 2;
        }
    }
    lua_pushnil(L);
    return 1;
}

int luaFileName(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (ctx && ctx->host) {
        const std::string fn = ctx->host->fileName();
        if (!fn.empty()) {
            lua_pushlstring(L, fn.data(), fn.size());
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int luaDecodePath(lua_State* L) {
    size_t len = 0;
    const char* p = luaL_checklstring(L, 1, &len);
    auto* ctx = getRunContext(L);
    if (ctx && ctx->host) {
        const std::string out = ctx->host->decodePath(std::string_view(p, len));
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }
    lua_pushlstring(L, p, len);
    return 1;
}

int luaGetText(lua_State* L) {
    luaL_checktype(L, 1, LUA_TSTRING);
    lua_pushvalue(L, 1);
    return 1;
}

int luaSetStatusText(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_optlstring(L, 1, "", &len);
    if (auto* ctx = getRunContext(L); ctx && ctx->host && s) {
        ctx->host->setStatusText(std::string_view(s, len));
    }
    return 0;
}

int luaProgressSet(lua_State* L) {
    const double pct = luaL_optnumber(L, 1, 0.0);
    if (auto* ctx = getRunContext(L); ctx && ctx->host) {
        ctx->host->progressSet(pct);
    }
    return 0;
}

int luaProgressTask(lua_State* L) {
    int level = 3;
    const std::string msg = formatLuaDebugArgs(L, 1, level);
    if (auto* ctx = getRunContext(L); ctx && ctx->host) {
        ctx->host->progressTask(msg);
    }
    return 0;
}

int luaProgressTitle(lua_State* L) {
    int level = 3;
    const std::string msg = formatLuaDebugArgs(L, 1, level);
    if (auto* ctx = getRunContext(L); ctx && ctx->host) {
        ctx->host->progressTitle(msg);
    }
    return 0;
}

int luaProgressIsCancelled(lua_State* L) {
    auto* ctx = getRunContext(L);
    const bool c = ctx && ((ctx->cancelFlag && ctx->cancelFlag->load(std::memory_order_relaxed)) ||
                           (ctx->host && ctx->host->isCancelled()) || ctx->cancelled);
    lua_pushboolean(L, c ? 1 : 0);
    return 1;
}

DialogControlClass parseDialogControlClass(std::string_view s) {
    if (s == "edit") return DialogControlClass::Edit;
    if (s == "intedit") return DialogControlClass::IntEdit;
    if (s == "floatedit") return DialogControlClass::FloatEdit;
    if (s == "textbox") return DialogControlClass::TextBox;
    if (s == "dropdown") return DialogControlClass::Dropdown;
    if (s == "checkbox") return DialogControlClass::Checkbox;
    if (s == "color") return DialogControlClass::Color;
    if (s == "coloralpha") return DialogControlClass::ColorAlpha;
    if (s == "alpha") return DialogControlClass::Alpha;
    return DialogControlClass::Label;
}

int luaDialogDisplay(lua_State* L) {
    auto* ctx = getRunContext(L);
    luaL_checktype(L, 1, LUA_TTABLE);

    DialogSpec spec;
    spec.title = (ctx && !ctx->undoDescription.empty()) ? ctx->undoDescription : "Lua Script Options";

    const size_t nControls = lua_objlen(L, 1);
    spec.controls.reserve(nControls);
    for (size_t i = 1; i <= nControls; ++i) {
        lua_rawgeti(L, 1, static_cast<int>(i));
        if (lua_istable(L, -1)) {
            DialogControlSpec c;
            auto getStr = [&](const char* f) -> std::string {
                lua_getfield(L, -1, f);
                std::string r;
                if (lua_isstring(L, -1)) {
                    size_t len = 0;
                    if (const char* p = lua_tolstring(L, -1, &len)) r.assign(p, len);
                }
                lua_pop(L, 1);
                return r;
            };
            auto getOptNum = [&](const char* f) -> std::optional<double> {
                lua_getfield(L, -1, f);
                std::optional<double> r;
                if (lua_isnumber(L, -1)) {
                    const double v = lua_tonumber(L, -1);
                    if (std::isfinite(v)) r = v;
                }
                lua_pop(L, 1);
                return r;
            };

            c.kind = parseDialogControlClass(getStr("class"));
            c.name = getStr("name");
            c.label = getStr("label");
            c.hint = getStr("hint");
            c.x = std::max(0, static_cast<int>(std::lround(getOptNum("x").value_or(0.0))));
            c.y = std::max(0, static_cast<int>(std::lround(getOptNum("y").value_or(0.0))));
            c.width = std::max(1, static_cast<int>(std::lround(getOptNum("width").value_or(1.0))));
            c.height = std::max(1, static_cast<int>(std::lround(getOptNum("height").value_or(1.0))));
            c.textValue = getStr("text");
            if (c.textValue.empty()) {
                c.textValue = getStr("value");
            }
            c.numberValue = getOptNum("value").value_or(0.0);
            c.minValue = getOptNum("min");
            c.maxValue = getOptNum("max");
            c.stepValue = getOptNum("step");

            lua_getfield(L, -1, "value");
            if (lua_isboolean(L, -1)) {
                c.boolValue = (lua_toboolean(L, -1) != 0);
            }
            lua_pop(L, 1);

            lua_getfield(L, -1, "items");
            if (lua_istable(L, -1)) {
                const size_t ni = lua_objlen(L, -1);
                for (size_t k = 1; k <= ni; ++k) {
                    lua_rawgeti(L, -1, static_cast<int>(k));
                    if (lua_isstring(L, -1)) {
                        size_t len = 0;
                        if (const char* p = lua_tolstring(L, -1, &len)) {
                            c.items.emplace_back(p, len);
                        }
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);

            spec.controls.push_back(std::move(c));
        }
        lua_pop(L, 1);
    }

    if (lua_gettop(L) >= 2 && lua_istable(L, 2)) {
        const size_t nb = lua_objlen(L, 2);
        for (size_t i = 1; i <= nb; ++i) {
            lua_rawgeti(L, 2, static_cast<int>(i));
            if (lua_isstring(L, -1)) {
                size_t len = 0;
                if (const char* p = lua_tolstring(L, -1, &len)) {
                    spec.buttons.emplace_back(p, len);
                }
            }
            lua_pop(L, 1);
        }
    }

    if (lua_gettop(L) >= 3 && lua_istable(L, 3)) {
        lua_pushnil(L);
        while (lua_next(L, 3) != 0) {
            if (lua_isstring(L, -2) && lua_isstring(L, -1)) {
                spec.buttonIds[lua_tostring(L, -2)] = lua_tostring(L, -1);
            }
            lua_pop(L, 1);
        }
    }

    DialogResult res;
    if (ctx && ctx->previewMode) {
        // In non-destructive live preview mode, never block with modal dialogs; return defaults immediately
        res.accepted = true;
        res.hasCustomButtons = !spec.buttons.empty();
        if (!spec.buttons.empty()) res.clickedButton = spec.buttons.front();
        for (const auto& c : spec.controls) {
            if (c.name.empty()) continue;
            switch (c.kind) {
                case DialogControlClass::IntEdit:
                    res.values[c.name] = static_cast<int64_t>(std::llround(c.numberValue));
                    break;
                case DialogControlClass::FloatEdit:
                    res.values[c.name] = c.numberValue;
                    break;
                case DialogControlClass::Checkbox:
                    res.values[c.name] = c.boolValue;
                    break;
                case DialogControlClass::Label:
                    break;
                default:
                    res.values[c.name] = c.textValue;
                    break;
            }
        }
    } else if (ctx && ctx->host) {
        res = ctx->host->showDialog(spec);
    }

    if (res.hasCustomButtons) {
        if (res.accepted) {
            lua_pushlstring(L, res.clickedButton.data(), res.clickedButton.size());
        } else {
            lua_pushboolean(L, 0);
        }
    } else {
        lua_pushboolean(L, res.accepted ? 1 : 0);
    }

    lua_newtable(L);
    for (const auto& [k, v] : res.values) {
        if (const auto* s = std::get_if<std::string>(&v)) {
            lua_pushlstring(L, s->data(), s->size());
        } else if (const auto* d = std::get_if<double>(&v)) {
            lua_pushnumber(L, *d);
        } else if (const auto* i64 = std::get_if<int64_t>(&v)) {
            lua_pushinteger(L, static_cast<lua_Integer>(*i64));
        } else if (const auto* b = std::get_if<bool>(&v)) {
            lua_pushboolean(L, *b ? 1 : 0);
        } else {
            lua_pushnil(L);
        }
        lua_setfield(L, -2, k.c_str());
    }
    return 2;
}

// ---------------- Takari Extensions ----------------

LuaParamType parseParamType(std::string_view s) {
    if (s == "int" || s == "integer") return LuaParamType::Int;
    if (s == "bool" || s == "boolean") return LuaParamType::Bool;
    if (s == "string" || s == "text") return LuaParamType::String;
    if (s == "color") return LuaParamType::Color;
    if (s == "font") return LuaParamType::Font;
    if (s == "enum" || s == "dropdown") return LuaParamType::Enum;
    if (s == "easing") return LuaParamType::Easing;
    if (s == "pos" || s == "point") return LuaParamType::Pos;
    return LuaParamType::Float;
}

void pushParamValueToLua(lua_State* L, const LuaParamValue& val) {
    switch (val.type) {
        case LuaParamType::Float:
            lua_pushnumber(L, val.floatVal);
            break;
        case LuaParamType::Int:
            lua_pushinteger(L, static_cast<lua_Integer>(val.intVal));
            break;
        case LuaParamType::Bool:
            lua_pushboolean(L, val.boolVal ? 1 : 0);
            break;
        case LuaParamType::Pos:
            lua_newtable(L);
            lua_pushnumber(L, val.posX); lua_setfield(L, -2, "x");
            lua_pushnumber(L, val.posY); lua_setfield(L, -2, "y");
            break;
        case LuaParamType::Color:
        case LuaParamType::String:
        case LuaParamType::Font:
        case LuaParamType::Enum:
        case LuaParamType::Easing:
            lua_pushlstring(L, val.stringVal.data(), val.stringVal.size());
            break;
    }
}

int luaTakariParams(lua_State* L) {
    auto* ctx = getRunContext(L);
    luaL_checktype(L, 1, LUA_TTABLE);

    lua_newtable(L); // Return resolved param map { [id] = value }
    const int resultTableIdx = lua_gettop(L);

    const size_t n = lua_objlen(L, 1);
    for (size_t i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, static_cast<int>(i));
        if (lua_istable(L, -1)) {
            const int entryIdx = lua_gettop(L);
            auto getStr = [&](const char* f, const std::string& def = {}) -> std::string {
                lua_getfield(L, entryIdx, f);
                std::string r = def;
                if (lua_isstring(L, -1)) {
                    size_t len = 0;
                    if (const char* p = lua_tolstring(L, -1, &len)) r.assign(p, len);
                }
                lua_pop(L, 1);
                return r;
            };
            auto getNum = [&](const char* f, double def) -> double {
                lua_getfield(L, entryIdx, f);
                double r = def;
                if (lua_isnumber(L, -1)) {
                    const double v = lua_tonumber(L, -1);
                    if (std::isfinite(v)) r = v;
                }
                lua_pop(L, 1);
                return r;
            };

            LuaParamDef def;
            def.id = getStr("id");
            if (def.id.empty()) def.id = getStr("name");
            if (def.id.empty()) {
                lua_pop(L, 1);
                continue;
            }
            def.label = getStr("label", def.id);
            def.hint = getStr("hint");
            def.group = getStr("group", "Parameters");
            def.type = parseParamType(getStr("type", "float"));
            def.minVal = getNum("min", -10000.0);
            def.maxVal = getNum("max", 10000.0);
            def.step = getNum("step", def.type == LuaParamType::Int ? 1.0 : 0.1);

            lua_getfield(L, entryIdx, "items");
            if (lua_istable(L, -1)) {
                const size_t ni = lua_objlen(L, -1);
                for (size_t k = 1; k <= ni; ++k) {
                    lua_rawgeti(L, -1, static_cast<int>(k));
                    if (lua_isstring(L, -1)) {
                        size_t len = 0;
                        if (const char* p = lua_tolstring(L, -1, &len)) def.items.emplace_back(p, len);
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);

            LuaParamValue dv;
            dv.type = def.type;
            lua_getfield(L, entryIdx, "default");
            switch (def.type) {
                case LuaParamType::Float:
                    dv.floatVal = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0;
                    break;
                case LuaParamType::Int:
                    dv.intVal = lua_isnumber(L, -1) ? static_cast<int64_t>(std::llround(lua_tonumber(L, -1))) : 0;
                    break;
                case LuaParamType::Bool:
                    dv.boolVal = (lua_toboolean(L, -1) != 0);
                    break;
                case LuaParamType::Pos:
                    if (lua_istable(L, -1)) {
                        lua_getfield(L, -1, "x"); dv.posX = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0; lua_pop(L, 1);
                        lua_getfield(L, -1, "y"); dv.posY = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0; lua_pop(L, 1);
                    }
                    break;
                case LuaParamType::Color:
                case LuaParamType::String:
                case LuaParamType::Font:
                case LuaParamType::Enum:
                case LuaParamType::Easing:
                    if (lua_isstring(L, -1)) {
                        size_t len = 0;
                        if (const char* p = lua_tolstring(L, -1, &len)) dv.stringVal.assign(p, len);
                    }
                    break;
            }
            lua_pop(L, 1);
            def.defaultValue = dv;

            LuaParamValue resolved = dv;
            if (ctx) {
                if (const auto it = ctx->paramValues.find(def.id); it != ctx->paramValues.end()) {
                    resolved = it->second;
                    resolved.type = def.type;
                } else {
                    ctx->paramValues[def.id] = dv;
                }
                // Deduplicate parameter declaration if re-invoked
                auto existing = std::find_if(ctx->declaredParams.begin(), ctx->declaredParams.end(),
                                             [&](const LuaParamDef& d) { return d.id == def.id; });
                if (existing != ctx->declaredParams.end()) {
                    *existing = def;
                } else {
                    ctx->declaredParams.push_back(def);
                }
            }

            pushParamValueToLua(L, resolved);
            lua_setfield(L, resultTableIdx, def.id.c_str());
        }
        lua_pop(L, 1);
    }
    return 1;
}

int luaTakariParam(lua_State* L) {
    auto* ctx = getRunContext(L);
    const char* id = luaL_checkstring(L, 1);
    if (ctx && id) {
        if (const auto it = ctx->paramValues.find(id); it != ctx->paramValues.end()) {
            pushParamValueToLua(L, it->second);
            return 1;
        }
    }
    if (lua_gettop(L) >= 2) {
        lua_pushvalue(L, 2);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

int luaTakariColor(lua_State* L) {
    // Accepts either (r, g, b) or ("#RRGGBB")
    if (lua_isstring(L, 1)) {
        const char* s = lua_tostring(L, 1);
        if (s) {
            std::string sv(s);
            if (sv.size() >= 7 && sv[0] == '#') {
                const int r = core::parseIntInvariant(std::string_view(sv).substr(1, 2), 16).value_or(0);
                const int g = core::parseIntInvariant(std::string_view(sv).substr(3, 2), 16).value_or(0);
                const int b = core::parseIntInvariant(std::string_view(sv).substr(5, 2), 16).value_or(0);
                const core::AssColor col{static_cast<uint8_t>(std::clamp(r, 0, 255)),
                                         static_cast<uint8_t>(std::clamp(g, 0, 255)),
                                         static_cast<uint8_t>(std::clamp(b, 0, 255)), 0};
                const std::string out = col.toAssOverrideColor();
                lua_pushlstring(L, out.data(), out.size());
                return 1;
            }
            if (const auto parsed = core::AssColor::parse(sv)) {
                const std::string out = parsed->toAssOverrideColor();
                lua_pushlstring(L, out.data(), out.size());
                return 1;
            }
        }
    }
    const int r = std::clamp(static_cast<int>(luaL_checkinteger(L, 1)), 0, 255);
    const int g = std::clamp(static_cast<int>(luaL_checkinteger(L, 2)), 0, 255);
    const int b = std::clamp(static_cast<int>(luaL_checkinteger(L, 3)), 0, 255);
    const core::AssColor col{static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), 0};
    const std::string out = col.toAssOverrideColor();
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int luaTakariStyleColor(lua_State* L) {
    if (lua_isstring(L, 1)) {
        const char* s = lua_tostring(L, 1);
        const int a = std::clamp(static_cast<int>(luaL_optinteger(L, 2, 0)), 0, 255);
        if (s) {
            std::string sv(s);
            if (sv.size() >= 7 && sv[0] == '#') {
                const int r = core::parseIntInvariant(std::string_view(sv).substr(1, 2), 16).value_or(0);
                const int g = core::parseIntInvariant(std::string_view(sv).substr(3, 2), 16).value_or(0);
                const int b = core::parseIntInvariant(std::string_view(sv).substr(5, 2), 16).value_or(0);
                const core::AssColor col{static_cast<uint8_t>(std::clamp(r, 0, 255)),
                                         static_cast<uint8_t>(std::clamp(g, 0, 255)),
                                         static_cast<uint8_t>(std::clamp(b, 0, 255)),
                                         static_cast<uint8_t>(a)};
                const std::string out = col.toAssStyleString();
                lua_pushlstring(L, out.data(), out.size());
                return 1;
            }
        }
    }
    const int r = std::clamp(static_cast<int>(luaL_checkinteger(L, 1)), 0, 255);
    const int g = std::clamp(static_cast<int>(luaL_checkinteger(L, 2)), 0, 255);
    const int b = std::clamp(static_cast<int>(luaL_checkinteger(L, 3)), 0, 255);
    const int a = std::clamp(static_cast<int>(luaL_optinteger(L, 4, 0)), 0, 255);
    const core::AssColor col{
        static_cast<uint8_t>(r), static_cast<uint8_t>(g),
        static_cast<uint8_t>(b), static_cast<uint8_t>(a)
    };
    const std::string out = col.toAssStyleString();
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int luaTakariEasing(lua_State* L) {
    const char* id = luaL_optstring(L, 1, "lin");
    const double t = luaL_checknumber(L, 2);
    const double acc = luaL_optnumber(L, 3, 1.0);
    const auto easing = core::keyframeEasingFromId(id ? id : "lin").value_or(core::KeyframeEasing::Linear);
    lua_pushnumber(L, core::evaluateEasing(easing, t, acc));
    return 1;
}

int luaTakariParseKaraoke(lua_State* L) {
    const char* raw = luaL_optstring(L, 1, "");
    const auto syls = core::parseKaraokeSyllables(raw ? raw : "");
    lua_newtable(L);
    int64_t offsetMs = 0;
    for (size_t i = 0; i < syls.size(); ++i) {
        lua_newtable(L);
        lua_pushlstring(L, syls[i].text.data(), syls[i].text.size());
        lua_setfield(L, -2, "text");
        lua_pushinteger(L, static_cast<lua_Integer>(syls[i].durationCs));
        lua_setfield(L, -2, "duration_cs");
        const int64_t durMs = static_cast<int64_t>(std::max(0, syls[i].durationCs)) * 10;
        lua_pushinteger(L, static_cast<lua_Integer>(offsetMs));
        lua_setfield(L, -2, "start_ms");
        lua_pushinteger(L, static_cast<lua_Integer>(offsetMs + durMs));
        lua_setfield(L, -2, "end_ms");
        offsetMs += durMs;
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int luaTakariVectorShape(lua_State* L) {
    const char* kind = luaL_optstring(L, 1, "circle");
    const double radius = luaL_optnumber(L, 2, 12.0);
    const std::string path = generateAssVectorShape(kind ? kind : "circle", radius);
    lua_pushlstring(L, path.data(), path.size());
    return 1;
}

// takari.emit_fx(line_table, script_id?) -> tags line.effect = "takari-lua:<id>" and returns line_table
int luaTakariEmitFx(lua_State* L) {
    auto* ctx = getRunContext(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    std::string id;
    if (lua_isstring(L, 2)) {
        id = lua_tostring(L, 2);
    } else if (ctx && !ctx->scriptId.empty()) {
        id = ctx->scriptId;
    } else {
        id = "fx";
    }
    const std::string tag = std::string(kTakariLuaFxPrefix) + id;
    lua_pushstring(L, "dialogue");
    lua_setfield(L, 1, "class");
    lua_pushboolean(L, 0);
    lua_setfield(L, 1, "comment");
    lua_pushlstring(L, tag.data(), tag.size());
    lua_setfield(L, 1, "effect");
    lua_pushvalue(L, 1);
    return 1;
}

// takari.archive_source(line_table, script_id?) -> marks source line as Comment + Effect="takari-lua-src:<id>"
int luaTakariArchiveSource(lua_State* L) {
    auto* ctx = getRunContext(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    std::string id;
    if (lua_isstring(L, 2)) {
        id = lua_tostring(L, 2);
    } else if (ctx && !ctx->scriptId.empty()) {
        id = ctx->scriptId;
    } else {
        id = "fx";
    }
    const std::string tag = std::string(kTakariLuaSrcPrefix) + id;
    lua_pushboolean(L, 1);
    lua_setfield(L, 1, "comment");
    lua_pushlstring(L, tag.data(), tag.size());
    lua_setfield(L, 1, "effect");
    lua_pushvalue(L, 1);
    return 1;
}

// takari.cleanup_fx(subs, script_id?, sel?) -> removes previous takari-lua:<id> lines,
// restores archived sources in-place, and when `sel` is passed returns (removedCount, remappedSel).
int luaTakariCleanupFx(lua_State* L) {
    auto* ctx = getRunContext(L);
    std::string id;
    if (lua_isstring(L, 2)) {
        id = lua_tostring(L, 2);
    } else if (ctx && !ctx->scriptId.empty()) {
        id = ctx->scriptId;
    } else {
        id = "fx";
    }
    const bool hasSelArg = (lua_gettop(L) >= 3 && lua_istable(L, 3));
    std::vector<int> origSel;
    if (hasSelArg) {
        const size_t sn = lua_objlen(L, 3);
        origSel.reserve(sn);
        for (size_t k = 1; k <= sn; ++k) {
            lua_rawgeti(L, 3, static_cast<int>(k));
            if (lua_isnumber(L, -1)) {
                origSel.push_back(static_cast<int>(lua_tointeger(L, -1)));
            }
            lua_pop(L, 1);
        }
    }

    const std::string fxTag = std::string(kTakariLuaFxPrefix) + id;
    const std::string srcTag = std::string(kTakariLuaSrcPrefix) + id;

    // Works on both `subs` userdata (Lua 5.1/LuaJIT requires invoking __len metamethod, not lua_objlen!)
    // and legacy `subtitles` plain table.
    size_t n = 0;
    if (luaL_callmeta(L, 1, "__len") != 0) {
        n = static_cast<size_t>(std::max<lua_Integer>(0, lua_tointeger(L, -1)));
        lua_pop(L, 1);
    } else {
        n = lua_objlen(L, 1);
    }
    int removed = 0;
    std::vector<int> deletedIndices;
    std::vector<int> restoredIndices;
    for (size_t i = n; i >= 1; --i) {
        lua_pushinteger(L, static_cast<lua_Integer>(i));
        lua_gettable(L, 1);
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "class");
            const char* cls = lua_tostring(L, -1);
            const bool isDialogue = (!cls || std::strcmp(cls, "dialogue") == 0);
            lua_pop(L, 1);

            if (isDialogue) {
                lua_getfield(L, -1, "effect");
                const char* eff = lua_tostring(L, -1);
                const std::string effStr = eff ? eff : "";
                lua_pop(L, 1);

                if (effStr == fxTag) {
                    lua_pop(L, 1);
                    if (lua_isuserdata(L, 1)) {
                        lua_getfield(L, 1, "delete");
                        lua_pushinteger(L, static_cast<lua_Integer>(i));
                        lua_call(L, 1, 0);
                    } else {
                        lua_getglobal(L, "table");
                        lua_getfield(L, -1, "remove");
                        lua_pushvalue(L, 1);
                        lua_pushinteger(L, static_cast<lua_Integer>(i));
                        lua_call(L, 2, 0);
                        lua_pop(L, 1);
                    }
                    deletedIndices.push_back(static_cast<int>(i));
                    ++removed;
                    continue;
                }
                if (effStr == srcTag) {
                    lua_pushboolean(L, 0);
                    lua_setfield(L, -2, "comment");
                    lua_pushstring(L, "");
                    lua_setfield(L, -2, "effect");
                    lua_pushinteger(L, static_cast<lua_Integer>(i));
                    lua_pushvalue(L, -2);
                    lua_settable(L, 1);
                    restoredIndices.push_back(static_cast<int>(i));
                }
            }
        }
        lua_pop(L, 1);
    }

    lua_pushinteger(L, static_cast<lua_Integer>(removed));
    if (!hasSelArg) {
        return 1;
    }

    // Remap original `sel` indices after deleting `deletedIndices` so callers never target shifted rows
    std::sort(deletedIndices.begin(), deletedIndices.end());
    std::sort(restoredIndices.begin(), restoredIndices.end());

    auto remapIndex = [&](int idx) -> int {
        const auto it = std::lower_bound(deletedIndices.begin(), deletedIndices.end(), idx);
        if (it != deletedIndices.end() && *it == idx) {
            return -1; // Row itself was deleted (e.g. user selected an FX row)
        }
        const int shift = static_cast<int>(it - deletedIndices.begin());
        return idx - shift;
    };

    std::vector<int> remapped;
    remapped.reserve(origSel.size());
    bool anySelectedWasDeletedFx = false;
    for (const int idx : origSel) {
        const int mapped = remapIndex(idx);
        if (mapped > 0) {
            if (std::find(remapped.begin(), remapped.end(), mapped) == remapped.end()) {
                remapped.push_back(mapped);
            }
        } else {
            anySelectedWasDeletedFx = true;
        }
    }
    // If user ran re-apply while selecting generated FX rows, seamlessly target the restored source rows
    if (remapped.empty() && anySelectedWasDeletedFx && !restoredIndices.empty()) {
        for (const int rIdx : restoredIndices) {
            const int mapped = remapIndex(rIdx);
            if (mapped > 0 && std::find(remapped.begin(), remapped.end(), mapped) == remapped.end()) {
                remapped.push_back(mapped);
            }
        }
    }

    lua_newtable(L);
    for (size_t k = 0; k < remapped.size(); ++k) {
        lua_pushinteger(L, static_cast<lua_Integer>(remapped[k]));
        lua_rawseti(L, -2, static_cast<int>(k + 1));
    }
    return 2;
}

// ---------------- takari.audio.* (Audio-Reactive Lua API) ----------------

core::AudioFeatureView makeAudioFeatureView(const AudioFeaturesSnapshot& snap) noexcept {
    core::AudioFeatureView v;
    v.durationMs = snap.durationMs;
    v.peaksPerSecond = snap.peaksPerSecond;
    v.peakMax = snap.peakMax;
    v.spectrogramBins = snap.spectrogramBins;
    v.spectrogramColsPerSecond = snap.spectrogramColsPerSecond;
    v.spectrogramData = snap.spectrogramData;
    v.sampleRateHz = snap.sampleRateHz > 0 ? snap.sampleRateHz : 16000;
    return v;
}

int luaTakariAudioAvailable(lua_State* L) {
    auto* ctx = getRunContext(L);
    const AudioFeaturesSnapshot* snap = (ctx && ctx->host) ? ctx->host->audioFeatures() : nullptr;
    const bool ok = snap && (!snap->peakMax.empty() || !snap->spectrogramData.empty());
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int luaTakariAudioRms(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t ms = static_cast<int64_t>(std::llround(luaL_optnumber(L, 1, 0.0)));
    const int64_t winMs = static_cast<int64_t>(std::llround(luaL_optnumber(L, 2, 40.0)));
    if (ctx && ctx->host) {
        if (const auto* snap = ctx->host->audioFeatures()) {
            const auto view = makeAudioFeatureView(*snap);
            lua_pushnumber(L, core::sampleAudioRms(view, ms, winMs));
            return 1;
        }
    }
    lua_pushnumber(L, 0.0);
    return 1;
}

int luaTakariAudioPeak(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t ms = static_cast<int64_t>(std::llround(luaL_optnumber(L, 1, 0.0)));
    const int64_t winMs = static_cast<int64_t>(std::llround(luaL_optnumber(L, 2, 40.0)));
    if (ctx && ctx->host) {
        if (const auto* snap = ctx->host->audioFeatures()) {
            const auto view = makeAudioFeatureView(*snap);
            lua_pushnumber(L, core::sampleAudioPeak(view, ms, winMs));
            return 1;
        }
    }
    lua_pushnumber(L, 0.0);
    return 1;
}

int luaTakariAudioBand(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t ms = static_cast<int64_t>(std::llround(luaL_optnumber(L, 1, 0.0)));
    if (ctx && ctx->host) {
        if (const auto* snap = ctx->host->audioFeatures()) {
            const auto view = makeAudioFeatureView(*snap);
            // Support both takari.audio.band(ms, loHz, hiHz) and takari.audio.band(ms, "bass"|"mid"|"high"|"vocal")
            if (lua_type(L, 2) == LUA_TNUMBER) {
                const double loHz = lua_tonumber(L, 2);
                const double nyquistHz = static_cast<double>(view.sampleRateHz > 0 ? view.sampleRateHz : 16000) * 0.5;
                const double hiHz = luaL_optnumber(L, 3, nyquistHz);
                lua_pushnumber(L, core::sampleAudioBandEnergyHz(view, ms, loHz, hiHz));
                return 1;
            }
            const char* band = luaL_optstring(L, 2, "vocal");
            lua_pushnumber(L, core::sampleAudioBandEnergy(view, ms, band ? band : "vocal"));
            return 1;
        }
    }
    lua_pushnumber(L, 0.0);
    return 1;
}

int luaTakariAudioOnsets(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t startMs = static_cast<int64_t>(std::llround(luaL_optnumber(L, 1, 0.0)));
    const int64_t endMs = static_cast<int64_t>(std::llround(luaL_optnumber(L, 2, 0.0)));
    const bool hasExplicitSens = (lua_gettop(L) >= 3 && !lua_isnil(L, 3));
    const double sens = luaL_optnumber(L, 3, 0.55);
    lua_newtable(L);
    if (ctx && ctx->host) {
        if (const auto* snap = ctx->host->audioFeatures()) {
            if (!snap->onsetTimesMs.empty() && !hasExplicitSens) {
                int outIdx = 1;
                for (const int64_t t : snap->onsetTimesMs) {
                    if (t >= startMs && (endMs <= startMs || t <= endMs)) {
                        lua_pushinteger(L, static_cast<lua_Integer>(t));
                        lua_rawseti(L, -2, outIdx++);
                    }
                }
                return 1;
            }
            const auto view = makeAudioFeatureView(*snap);
            const int64_t effEnd = (endMs > startMs) ? endMs : snap->durationMs;
            const auto onsets = core::detectVocalOnsets(view, startMs, effEnd, sens);
            for (size_t i = 0; i < onsets.size(); ++i) {
                lua_pushinteger(L, static_cast<lua_Integer>(onsets[i]));
                lua_rawseti(L, -2, static_cast<int>(i + 1));
            }
        }
    }
    return 1;
}

int luaTakariAudioBpm(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int64_t startMs = static_cast<int64_t>(std::llround(luaL_optnumber(L, 1, 0.0)));
    const int64_t endMs = static_cast<int64_t>(std::llround(luaL_optnumber(L, 2, 0.0)));
    if (ctx && ctx->host) {
        if (const auto* snap = ctx->host->audioFeatures()) {
            const auto view = makeAudioFeatureView(*snap);
            lua_pushnumber(L, core::estimateAudioBpm(view, snap->onsetTimesMs, startMs, endMs));
            return 1;
        }
    }
    lua_pushnumber(L, 0.0);
    return 1;
}

int luaTakariAudioDuration(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (ctx && ctx->host) {
        if (const auto* snap = ctx->host->audioFeatures()) {
            lua_pushnumber(L, static_cast<lua_Number>(std::max<int64_t>(0, snap->durationMs)));
            return 1;
        }
    }
    lua_pushnumber(L, 0.0);
    return 1;
}

int luaTracebackErrorHandler(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    std::string out = msg ? msg : "(error object is not a string)";
    if (out.find(kCancelSentinel) != std::string::npos ||
        out.find("stack traceback:") != std::string::npos) {
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }
    out += "\nstack traceback:";
    lua_Debug ar{};
    for (int level = 1; level <= 24 && lua_getstack(L, level, &ar); ++level) {
        if (!lua_getinfo(L, "Snl", &ar)) {
            continue;
        }
        out += "\n\t";
        out += (ar.short_src[0] != '\0') ? ar.short_src : "[?]";
        out += ':';
        if (ar.currentline > 0) {
            out += std::to_string(ar.currentline);
            out += ':';
        }
        out += " in ";
        const std::string_view what = ar.what ? std::string_view(ar.what) : std::string_view();
        if (what == "main") {
            out += "main chunk";
        } else if (ar.name && ar.name[0] != '\0') {
            out += "function '";
            out += ar.name;
            out += '\'';
        } else if (what == "C") {
            out += "C function";
        } else {
            out += "anonymous function";
        }
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int pcallWithTraceback(lua_State* L, int nargs, int nresults) {
    const int funcIdx = lua_gettop(L) - nargs;
    lua_pushcfunction(L, &luaTracebackErrorHandler);
    lua_insert(L, funcIdx);
    const int status = lua_pcall(L, nargs, nresults, funcIdx);
    lua_remove(L, funcIdx);
    return status;
}

void setupLuaEnvironment(
    lua_State* L,
    RunContext& ctx,
    const LuaRunOptions& options,
    int playResX,
    int playResY
) {
    lua_pushlightuserdata(L, &ctx);
    lua_setfield(L, LUA_REGISTRYINDEX, kCtxRegistryKey);

    // Safe standard libraries (no io / os / debug arbitrary filesystem/shell access)
    lua_pushcfunction(L, luaopen_base);
    lua_call(L, 0, 0);
    openSafeLib(L, LUA_TABLIBNAME, luaopen_table);
    openSafeLib(L, LUA_STRLIBNAME, luaopen_string);
    openSafeLib(L, LUA_MATHLIBNAME, luaopen_math);
    openSafeLib(L, LUA_BITLIBNAME, luaopen_bit);

    // Strip unsafe raw file loaders; replaced by sandboxed include()
    lua_pushnil(L); lua_setglobal(L, "dofile");
    lua_pushnil(L); lua_setglobal(L, "loadfile");

    // Restrict load() and loadstring() to text-only chunks ('t' mode) to prevent bytecode injection
    lua_pushcfunction(L, &luaSafeLoad); lua_setglobal(L, "load");
    lua_pushcfunction(L, &luaSafeLoadstring); lua_setglobal(L, "loadstring");

    // Redirect print() to output log
    lua_pushcfunction(L, &luaPrint);
    lua_setglobal(L, "print");

    // Register Aegisub stdlib (`include`, `require`, `aegisub.util/unicode/re/clipboard`, `ipairs`)
    registerAutomationStdLib(L, options.host, options.includePaths);

    // Build full Aegisub Automation 4 `aegisub` global table
    lua_newtable(L);
    lua_pushinteger(L, 4); lua_setfield(L, -2, "lua_automation_version");
    lua_pushcfunction(L, &luaRegisterMacro); lua_setfield(L, -2, "register_macro");
    lua_pushcfunction(L, &luaRegisterFilter); lua_setfield(L, -2, "register_filter");
    lua_pushcfunction(L, &luaSetUndoPoint); lua_setfield(L, -2, "set_undo_point");
    lua_pushcfunction(L, &luaCancel); lua_setfield(L, -2, "cancel");
    lua_pushcfunction(L, &luaTextExtents); lua_setfield(L, -2, "text_extents");
    lua_pushcfunction(L, &AssSubsProxy::luaParseKaraokeData); lua_setfield(L, -2, "parse_karaoke_data");
    lua_pushcfunction(L, &luaFrameFromMs); lua_setfield(L, -2, "frame_from_ms");
    lua_pushcfunction(L, &luaMsFromFrame); lua_setfield(L, -2, "ms_from_frame");
    lua_pushcfunction(L, &luaVideoSize); lua_setfield(L, -2, "video_size");
    lua_pushcfunction(L, &luaKeyframes); lua_setfield(L, -2, "keyframes");
    lua_pushcfunction(L, &luaProjectProperties); lua_setfield(L, -2, "project_properties");
    lua_pushcfunction(L, &luaGetAudioSelection); lua_setfield(L, -2, "get_audio_selection");
    lua_pushcfunction(L, &luaFileName); lua_setfield(L, -2, "file_name");
    lua_pushcfunction(L, &luaDecodePath); lua_setfield(L, -2, "decode_path");
    lua_pushcfunction(L, &luaGetText); lua_setfield(L, -2, "gettext");
    lua_pushcfunction(L, &luaSetStatusText); lua_setfield(L, -2, "set_status_text");
    lua_pushcfunction(L, &luaDebugOut); lua_setfield(L, -2, "log");

    // aegisub.debug
    lua_newtable(L);
    lua_pushcfunction(L, &luaDebugOut);
    lua_setfield(L, -2, "out");
    lua_setfield(L, -2, "debug");

    // aegisub.progress
    lua_newtable(L);
    lua_pushcfunction(L, &luaProgressSet); lua_setfield(L, -2, "set");
    lua_pushcfunction(L, &luaProgressTask); lua_setfield(L, -2, "task");
    lua_pushcfunction(L, &luaProgressTitle); lua_setfield(L, -2, "title");
    lua_pushcfunction(L, &luaProgressIsCancelled); lua_setfield(L, -2, "is_cancelled");
    lua_setfield(L, -2, "progress");

    // aegisub.dialog
    lua_newtable(L);
    lua_pushcfunction(L, &luaDialogDisplay);
    lua_setfield(L, -2, "display");
    lua_setfield(L, -2, "dialog");

    lua_setglobal(L, "aegisub");

    // Build `takari` native extension library
    lua_newtable(L);
    lua_pushcfunction(L, &luaTakariParams); lua_setfield(L, -2, "params");
    lua_pushcfunction(L, &luaTakariParam); lua_setfield(L, -2, "param");
    lua_pushcfunction(L, &luaTakariColor); lua_setfield(L, -2, "color");
    lua_pushcfunction(L, &luaTakariStyleColor); lua_setfield(L, -2, "style_color");
    lua_pushcfunction(L, &luaTakariEasing); lua_setfield(L, -2, "easing");
    lua_pushcfunction(L, &luaTakariParseKaraoke); lua_setfield(L, -2, "parse_karaoke");
    lua_pushcfunction(L, &luaTakariVectorShape); lua_setfield(L, -2, "vector_shape");
    lua_pushcfunction(L, &luaTakariEmitFx); lua_setfield(L, -2, "emit_fx");
    lua_pushcfunction(L, &luaTakariArchiveSource); lua_setfield(L, -2, "archive_source");
    lua_pushcfunction(L, &luaTakariCleanupFx); lua_setfield(L, -2, "cleanup_fx");

    // takari.audio
    lua_newtable(L);
    lua_pushcfunction(L, &luaTakariAudioAvailable); lua_setfield(L, -2, "available");
    lua_pushcfunction(L, &luaTakariAudioRms); lua_setfield(L, -2, "rms");
    lua_pushcfunction(L, &luaTakariAudioPeak); lua_setfield(L, -2, "peak");
    lua_pushcfunction(L, &luaTakariAudioBand); lua_setfield(L, -2, "band");
    lua_pushcfunction(L, &luaTakariAudioOnsets); lua_setfield(L, -2, "onsets");
    lua_pushcfunction(L, &luaTakariAudioBpm); lua_setfield(L, -2, "bpm");
    lua_pushcfunction(L, &luaTakariAudioDuration); lua_setfield(L, -2, "duration");
    lua_setfield(L, -2, "audio");

    lua_setglobal(L, "takari");

    // Convenience resolution globals
    lua_pushinteger(L, static_cast<lua_Integer>(playResX));
    lua_setglobal(L, "play_res_x");
    lua_pushinteger(L, static_cast<lua_Integer>(playResY));
    lua_setglobal(L, "play_res_y");
}

std::pair<int, int> resolvePlayRes(const core::AssDocument& doc) {
    int rx = 1920;
    int ry = 1080;
    if (const auto sx = doc.scriptInfo("PlayResX")) {
        const int v = core::parseIntInvariant(*sx).value_or(0);
        if (v > 0) rx = v;
    }
    if (const auto sy = doc.scriptInfo("PlayResY")) {
        const int v = core::parseIntInvariant(*sy).value_or(0);
        if (v > 0) ry = v;
    }
    return {rx, ry};
}

std::string getGlobalStr(lua_State* L, const char* name) {
    lua_getglobal(L, name);
    std::string out;
    if (lua_isstring(L, -1)) {
        size_t len = 0;
        if (const char* s = lua_tolstring(L, -1, &len)) out.assign(s, len);
    }
    lua_pop(L, 1);
    return out;
}

void pushLegacyTables(
    lua_State* L,
    const core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow
) {
    lua_newtable(L);
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        AssSubsProxy::pushEventTable(L, doc.eventAt(i), true);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "subtitles");

    lua_newtable(L);
    for (size_t i = 0; i < doc.styles().size(); ++i) {
        AssSubsProxy::pushStyleTable(L, doc.styles()[i], false);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "styles");

    lua_newtable(L);
    for (size_t i = 0; i < selectedRows.size(); ++i) {
        lua_pushinteger(L, static_cast<lua_Integer>(selectedRows[i] + 1));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "selected_lines");
    lua_pushinteger(L, static_cast<lua_Integer>(activeRow >= 0 ? activeRow + 1 : 0));
    lua_setglobal(L, "active_line");
}

void syncLegacyTablesBack(lua_State* L, core::AssDocument& doc, LuaExecutionResult& result) {
    lua_getglobal(L, "styles");
    if (lua_istable(L, -1)) {
        const size_t newStyleCount = lua_objlen(L, -1);
        const auto styleFmt = core::AssStyle::defaultV4PlusFormat();
        for (size_t i = 0; i < newStyleCount; ++i) {
            lua_rawgeti(L, -1, static_cast<int>(i + 1));
            if (lua_istable(L, -1)) {
                core::AssStyle parsed = AssSubsProxy::readStyleTable(L, lua_gettop(L));
                if (!parsed.name.empty()) {
                    const int existingIdx = doc.findStyleIndex(parsed.name);
                    if (existingIdx >= 0) {
                        const auto& cur = doc.styles()[static_cast<size_t>(existingIdx)];
                        if (cur.serialize(styleFmt, doc.isV4Plus()) != parsed.serialize(styleFmt, doc.isV4Plus())) {
                            doc.setStyle(static_cast<size_t>(existingIdx), std::move(parsed));
                            ++result.stylesModified;
                        }
                    } else {
                        doc.addStyle(std::move(parsed));
                        ++result.stylesModified;
                    }
                }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getglobal(L, "subtitles");
    if (lua_istable(L, -1)) {
        const size_t newLineCount = lua_objlen(L, -1);
        std::vector<core::AssEvent> nextEvents;
        nextEvents.reserve(newLineCount);
        for (size_t i = 0; i < newLineCount; ++i) {
            lua_rawgeti(L, -1, static_cast<int>(i + 1));
            if (lua_istable(L, -1)) {
                nextEvents.push_back(AssSubsProxy::readEventTable(L, lua_gettop(L)));
            }
            lua_pop(L, 1);
        }

        const size_t oldCount = doc.eventCount();
        const size_t common = std::min(oldCount, nextEvents.size());
        for (size_t i = 0; i < common; ++i) {
            const auto& oldEv = doc.eventAt(i);
            const auto& newEv = nextEvents[i];
            if (oldEv.type != newEv.type || oldEv.layer != newEv.layer ||
                oldEv.start != newEv.start || oldEv.end != newEv.end ||
                oldEv.style != newEv.style || oldEv.actor != newEv.actor ||
                oldEv.marginL != newEv.marginL || oldEv.marginR != newEv.marginR ||
                oldEv.marginV != newEv.marginV || oldEv.effect != newEv.effect ||
                oldEv.text != newEv.text) {
                doc.setEvent(i, newEv);
                ++result.linesModified;
            }
        }
        if (nextEvents.size() > oldCount) {
            for (size_t i = oldCount; i < nextEvents.size(); ++i) {
                doc.insertEvent(doc.eventCount(), nextEvents[i]);
                ++result.linesModified;
            }
        } else if (nextEvents.size() < oldCount) {
            for (size_t i = oldCount; i-- > nextEvents.size();) {
                doc.removeEvent(i);
                ++result.linesModified;
            }
        }
    }
    lua_pop(L, 1);
}

} // namespace

std::string generateAssVectorShape(std::string_view shapeKind, double radiusPx) {
    const double r = std::clamp(std::isfinite(radiusPx) ? radiusPx : 12.0, 1.0, 500.0);
    auto fmt = [](double v) -> std::string {
        return core::formatDoubleInvariant(v, 1, false);
    };

    if (shapeKind == "square") {
        const std::string a = fmt(-r);
        const std::string b = fmt(r);
        return "m " + a + " " + a + " l " + b + " " + a + " " + b + " " + b + " " + a + " " + b;
    }
    if (shapeKind == "diamond") {
        const std::string nr = fmt(-r);
        const std::string pr = fmt(r);
        return "m 0 " + nr + " l " + pr + " 0 0 " + pr + " " + nr + " 0";
    }
    if (shapeKind == "sparkle") {
        const double inner = r * 0.24;
        std::ostringstream oss;
        oss << "m 0 " << fmt(-r)
            << " b " << fmt(inner) << " " << fmt(-inner) << " " << fmt(inner) << " " << fmt(-inner) << " " << fmt(r) << " 0"
            << " " << fmt(inner) << " " << fmt(inner) << " " << fmt(inner) << " " << fmt(inner) << " 0 " << fmt(r)
            << " " << fmt(-inner) << " " << fmt(inner) << " " << fmt(-inner) << " " << fmt(inner) << " " << fmt(-r) << " 0"
            << " " << fmt(-inner) << " " << fmt(-inner) << " " << fmt(-inner) << " " << fmt(-inner) << " 0 " << fmt(-r);
        return oss.str();
    }
    if (shapeKind == "star") {
        std::ostringstream oss;
        constexpr double kPi = 3.14159265358979323846;
        const double inner = r * 0.42;
        for (int i = 0; i < 10; ++i) {
            const double ang = -kPi * 0.5 + static_cast<double>(i) * (kPi / 5.0);
            const double rad = (i % 2 == 0) ? r : inner;
            const double x = std::cos(ang) * rad;
            const double y = std::sin(ang) * rad;
            oss << (i == 0 ? "m " : (i == 1 ? " l " : " ")) << fmt(x) << " " << fmt(y);
        }
        return oss.str();
    }
    if (shapeKind == "petal") {
        std::ostringstream oss;
        oss << "m 0 " << fmt(-r)
            << " b " << fmt(r * 0.9) << " " << fmt(-r * 0.35) << " " << fmt(r * 0.8) << " " << fmt(r * 0.65) << " 0 " << fmt(r)
            << " " << fmt(-r * 0.8) << " " << fmt(r * 0.65) << " " << fmt(-r * 0.9) << " " << fmt(-r * 0.35) << " 0 " << fmt(-r);
        return oss.str();
    }
    if (shapeKind == "heart") {
        std::ostringstream oss;
        oss << "m 0 " << fmt(r)
            << " b " << fmt(-r * 1.15) << " " << fmt(r * 0.2) << " " << fmt(-r * 1.1) << " " << fmt(-r * 0.95) << " 0 " << fmt(-r * 0.25)
            << " " << fmt(r * 1.1) << " " << fmt(-r * 0.95) << " " << fmt(r * 1.15) << " " << fmt(r * 0.2) << " 0 " << fmt(r);
        return oss.str();
    }
    // Default: smooth Bezier circle
    const double k = r * 0.5522847498;
    std::ostringstream oss;
    oss << "m 0 " << fmt(-r)
        << " b " << fmt(k) << " " << fmt(-r) << " " << fmt(r) << " " << fmt(-k) << " " << fmt(r) << " 0"
        << " " << fmt(r) << " " << fmt(k) << " " << fmt(k) << " " << fmt(r) << " 0 " << fmt(r)
        << " " << fmt(-k) << " " << fmt(r) << " " << fmt(-r) << " " << fmt(k) << " " << fmt(-r) << " 0"
        << " " << fmt(-r) << " " << fmt(-k) << " " << fmt(-k) << " " << fmt(-r) << " 0 " << fmt(-r);
    return oss.str();
}

size_t revertLuaScriptFx(core::AssDocument& doc, std::string_view scriptId) {
    const std::string exactFx = scriptId.empty() ? std::string{} : (std::string(kTakariLuaFxPrefix) + std::string(scriptId));
    const std::string exactSrc = scriptId.empty() ? std::string{} : (std::string(kTakariLuaSrcPrefix) + std::string(scriptId));

    size_t touched = 0;
    for (size_t i = doc.eventCount(); i-- > 0;) {
        const auto& ev = doc.eventAt(i);
        const bool matchFx = scriptId.empty()
            ? (ev.effect.rfind(kTakariLuaFxPrefix, 0) == 0)
            : (ev.effect == exactFx);
        if (matchFx) {
            doc.removeEvent(i);
            ++touched;
            continue;
        }
        const bool matchSrc = scriptId.empty()
            ? (ev.effect.rfind(kTakariLuaSrcPrefix, 0) == 0)
            : (ev.effect == exactSrc);
        if (matchSrc && ev.type == core::AssEventType::Comment) {
            core::AssEvent restored = ev;
            restored.type = core::AssEventType::Dialogue;
            restored.effect.clear();
            restored.dirty = true;
            doc.setEvent(i, std::move(restored));
            ++touched;
        }
    }
    return touched;
}

std::vector<LuaScriptTemplate> builtinLuaScriptTemplates() {
    return {
        LuaScriptTemplate{
            "anime_style_pack",
            "Anime Dialogue & OP/ED Style Pack",
            "Style",
            "Creates/updates crisp Fansub Dialogue and OP_Romaji styles in [V4+ Styles] with reactive parameters.",
            R"lua(script_name = "Anime Style Pack"
script_description = "Creates clean Dialogue_Anime and OP_Romaji styles"
script_author = "Takari"
script_version = "2.0"

local P = takari.params({
    { id = "font",    type = "font",  label = "Dialogue Font", default = "Trebuchet MS" },
    { id = "size",    type = "float", label = "Font Size",     min = 16, max = 140, step = 1, default = 54 },
    { id = "accent",  type = "color", label = "OP Highlight",  default = "#FFC248" },
    { id = "outline", type = "float", label = "Outline Width", min = 0, max = 12, step = 0.2, default = 2.6 },
})

function apply(subtitles, selected, styles)
    local function upsert_style(def)
        for i = 1, #styles do
            if styles[i].name == def.name then
                styles[i] = def
                return
            end
        end
        styles[#styles + 1] = def
    end

    upsert_style({
        name = "Dialogue_Anime",
        fontname = P.font,
        fontsize = P.size,
        color1 = takari.style_color(255, 255, 255, 0),
        color2 = takari.style_color(P.accent, 0),
        color3 = takari.style_color(20, 24, 34, 0),
        color4 = takari.style_color(0, 0, 0, 128),
        bold = true,
        outline = P.outline,
        shadow = 1.4,
        align = 2,
        margin_l = 40, margin_r = 40, margin_v = 36
    })

    upsert_style({
        name = "OP_Romaji",
        fontname = "Segoe UI",
        fontsize = math.max(20, P.size - 10),
        color1 = takari.style_color(P.accent, 0),
        color2 = takari.style_color(235, 242, 255, 0),
        color3 = takari.style_color(38, 86, 168, 0),
        color4 = takari.style_color(0, 0, 0, 160),
        bold = true,
        outline = 2.2,
        shadow = 0.0,
        align = 8,
        margin_l = 30, margin_r = 30, margin_v = 28
    })

    for _, idx in ipairs(selected) do
        if subtitles[idx] then
            subtitles[idx].style = "Dialogue_Anime"
        end
    end

    aegisub.set_undo_point("Lua: Apply Anime Style Pack")
    aegisub.debug.out("Upserted Dialogue_Anime & OP_Romaji styles and styled %d selected line(s).", #selected)
end
)lua"
        },
        LuaScriptTemplate{
            "karaskel_wave_fx",
            "Karaskel Syllable Wave & Sparkles (Automation 4)",
            "Karaoke FX",
            "Full Aegisub karaskel + text_extents syllable wave FX with vector sparkle particles and live parameters.",
            R"lua(script_name = "Karaskel Syllable Wave & Sparkles"
script_description = "Precision karaskel per-syllable wave highlight + optional vector sparkles"
script_author = "Takari"
script_version = "2.0"
script_category = "karaoke"

include("karaskel.lua")

local P = takari.params({
    { id = "accent",    type = "color", label = "Highlight Color", default = "#FFC648" },
    { id = "glow",      type = "color", label = "Glow Color",      default = "#409CFF" },
    { id = "pop_scale", type = "float", label = "Pop Scale (%)",   min = 100, max = 180, step = 1, default = 122 },
    { id = "wave_amp",  type = "float", label = "Wave Amplitude",  min = 0, max = 40, step = 1, default = 10 },
    { id = "sparkles",  type = "int",   label = "Sparkles / Syl",  min = 0, max = 12, step = 1, default = 3 },
})

local function run_wave_fx(subs, sel)
    local _, remapped_sel = takari.cleanup_fx(subs, "karaskel_wave", sel)
    sel = remapped_sel or sel
    local meta, styles = karaskel.collect_head(subs, false)
    local hi = takari.color(P.accent)
    local glow = takari.color(P.glow)
    local sparkle_path = takari.vector_shape("sparkle", 7)
    local generated = 0

    for _, i in ipairs(sel) do
        local line = subs[i]
        if line and line.class == "dialogue" and not line.comment then
            karaskel.preproc_line(subs, meta, styles, line)
            if line.kara and line.kara.n >= 1 then
                local archived = table.copy(line)
                takari.archive_source(archived, "karaskel_wave")
                subs[i] = archived

                for k = 1, line.kara.n do
                    local syl = line.kara[k]
                    if syl.text_stripped:match("%S") then
                        local sx = line.left + syl.center
                        local sy = line.middle - math.sin(k * 0.8) * P.wave_amp
                        local t1 = syl.start_time
                        local t_mid = t1 + math.max(30, math.floor(syl.duration * 0.45))
                        local t2 = math.max(t_mid + 20, syl.end_time)

                        local out = table.copy(line)
                        out.layer = line.layer + 2
                        out.text = string.format(
                            "{\\an5\\pos(%.1f,%.1f)\\fad(160,160)\\3c%s\\blur0.8" ..
                            "\\t(%d,%d,0.5,\\1c%s\\fscx%.0f\\fscy%.0f\\blur3.2)" ..
                            "\\t(%d,%d,1.2,\\fscx100\\fscy100\\blur0.8)}%s",
                            sx, sy, glow, t1, t_mid, hi, P.pop_scale, P.pop_scale, t_mid, t2, syl.text_stripped
                        )
                        takari.emit_fx(out, "karaskel_wave")
                        subs.append(out)
                        generated = generated + 1

                        for p = 1, P.sparkles do
                            local ang = (p / math.max(1, P.sparkles)) * math.pi * 2 + k * 0.9
                            local dx = math.cos(ang) * (24 + (p % 3) * 10)
                            local dy = math.sin(ang) * (18 + (p % 2) * 12) - 10
                            local part = table.copy(line)
                            part.layer = line.layer + 3
                            part.start_time = line.start_time + t1
                            part.end_time = line.start_time + math.max(t2 + 220, t1 + 380)
                            part.text = string.format(
                                "{\\an5\\p1\\bord0\\shad0\\blur1.6\\1c%s\\fad(40,200)\\move(%.1f,%.1f,%.1f,%.1f)}%s",
                                hi, sx, sy, sx + dx, sy + dy, sparkle_path
                            )
                            takari.emit_fx(part, "karaskel_wave")
                            subs.append(part)
                            generated = generated + 1
                        end
                    end
                end
            end
        end
    end

    aegisub.set_undo_point("Lua: Karaskel Syllable Wave FX")
    aegisub.debug.out("Generated %d precision karaskel FX lines.", generated)
end

aegisub.register_macro(script_name, script_description, run_wave_fx)
)lua"
        },
        LuaScriptTemplate{
            "neon_bloom_dual_layer",
            "Neon Bloom Dual-Layer Styler (Reactive)",
            "Style / FX",
            "Idempotent dual-layer glowing underlay + crisp foreground with reactive color, blur, and border sliders.",
            R"lua(script_name = "Neon Bloom Dual-Layer Styler"
script_description = "Creates soft blurred glow underlay behind selected subtitles"
script_author = "Takari"
script_version = "2.0"

include("utils.lua")

local P = takari.params({
    { id = "glow",   type = "color", label = "Neon Glow",    default = "#48A8FF" },
    { id = "fg",     type = "color", label = "Core Color",   default = "#FFFFFF" },
    { id = "blur",   type = "float", label = "Glow Blur",    min = 0.5, max = 24, step = 0.5, default = 6.5 },
    { id = "border", type = "float", label = "Glow Spread",  min = 1, max = 20, step = 0.5, default = 6.0 },
})

local function apply_neon(subs, sel)
    local _, remapped_sel = takari.cleanup_fx(subs, "neon_bloom", sel)
    sel = remapped_sel or sel
    local glow_col = takari.color(P.glow)
    local fg_col = takari.color(P.fg)
    local count = 0

    for _, idx in ipairs(sel) do
        local line = subs[idx]
        if line and line.class == "dialogue" and not line.comment then
            local src = table.copy(line)
            takari.archive_source(src, "neon_bloom")
            subs[idx] = src

            local underlay = table.copy(line)
            underlay.layer = math.max(0, line.layer)
            underlay.text = string.format(
                "{\\1c%s\\3c%s\\bord%.1f\\shad0\\blur%.1f\\1a&H60&\\3a&H50&}%s",
                glow_col, glow_col, P.border, P.blur, line.plain_text
            )
            takari.emit_fx(underlay, "neon_bloom")
            subs.append(underlay)

            local fg = table.copy(line)
            fg.layer = line.layer + 1
            fg.text = string.format("{\\1c%s\\3c%s\\bord2\\blur0.5}%s", fg_col, glow_col, line.plain_text)
            takari.emit_fx(fg, "neon_bloom")
            subs.append(fg)
            count = count + 1
        end
    end

    aegisub.set_undo_point("Lua: Neon Bloom Dual-Layer")
    aegisub.debug.out("Applied Neon Bloom to %d line(s).", count)
end

aegisub.register_macro(script_name, script_description, apply_neon)
)lua"
        },
        LuaScriptTemplate{
            "smooth_pop_entrance",
            "Aegisub Macro: Smooth Pop-In Entrance",
            "Animation",
            "Aegisub Automation 4 macro with reactive overshoot scale pop + fade timing.",
            R"lua(script_name = "Smooth Pop-In Entrance"
script_description = "Adds smooth eased scale pop + fade to selected lines"
script_author = "Takari"
script_version = "2.0"

local P = takari.params({
    { id = "start_scale", type = "float", label = "Start Scale (%)", min = 10, max = 200, step = 1, default = 82 },
    { id = "peak_scale",  type = "float", label = "Peak Scale (%)",  min = 50, max = 200, step = 1, default = 108 },
    { id = "fade_in",     type = "int",   label = "Fade In (ms)",    min = 0, max = 2000, step = 10, default = 120 },
    { id = "fade_out",    type = "int",   label = "Fade Out (ms)",   min = 0, max = 2000, step = 10, default = 160 },
})

function pop_in_macro(subs, sel)
    local count = 0
    for _, i in ipairs(sel) do
        local line = subs[i]
        if line and line.class == "dialogue" and not line.comment then
            local dur = math.max(200, line.end_time - line.start_time)
            local t1 = math.min(140, math.floor(dur * 0.25))
            local t2 = math.min(280, math.floor(dur * 0.45))
            line.text = string.format(
                "{\\fad(%d,%d)\\fscx%.0f\\fscy%.0f\\t(0,%d,0.5,\\fscx%.0f\\fscy%.0f)\\t(%d,%d,1.2,\\fscx100\\fscy100)}%s",
                P.fade_in, P.fade_out, P.start_scale, P.start_scale,
                t1, P.peak_scale, P.peak_scale, t1, t2, line.plain_text
            )
            subs[i] = line
            count = count + 1
        end
    end
    aegisub.set_undo_point("Lua Macro: Smooth Pop-In")
    aegisub.debug.out("Animated %d line(s).", count)
    return sel
end

aegisub.register_macro(script_name, script_description, pop_in_macro)
)lua"
        },
        LuaScriptTemplate{
            "aegisub_dialog_batch_shift",
            "Aegisub Dialog Demo: Regex & Tag Batch Tool",
            "Automation 4",
            "Demonstrates aegisub.dialog.display + aegisub.re Unicode regex replacement on selected lines.",
            R"lua(script_name = "Regex Batch Replace (Aegisub Dialog)"
script_description = "Shows an Automation 4 config dialog and runs aegisub.re.sub on selected lines"
script_author = "Takari"
script_version = "1.0"

local re = require("aegisub.re")

local function regex_replace_macro(subs, sel)
    local dlg = {
        { class = "label", label = "Pattern (regex):", x = 0, y = 0, width = 1, height = 1 },
        { class = "edit",  name = "pat", text = "\\s+", x = 1, y = 0, width = 3, height = 1 },
        { class = "label", label = "Replacement:", x = 0, y = 1, width = 1, height = 1 },
        { class = "edit",  name = "rep", text = " ", x = 1, y = 1, width = 3, height = 1 },
        { class = "checkbox", name = "icase", label = "Case-insensitive", value = true, x = 1, y = 2, width = 2, height = 1 },
    }
    local ok, res = aegisub.dialog.display(dlg, { "Apply", "Cancel" })
    if ok ~= "Apply" or not res.pat or res.pat == "" then
        aegisub.cancel()
        return
    end

    local expr = res.icase and re.compile(res.pat, re.ICASE) or re.compile(res.pat)
    local changed = 0
    for _, i in ipairs(sel) do
        local line = subs[i]
        if line and line.class == "dialogue" then
            local updated, n = expr:sub(line.text, res.rep or "")
            if n > 0 and updated ~= line.text then
                line.text = updated
                subs[i] = line
                changed = changed + 1
            end
        end
    end
    aegisub.set_undo_point("Lua: Regex Replace")
    aegisub.debug.out("Regex replaced text in %d line(s).", changed)
    return sel
end

aegisub.register_macro(script_name, script_description, regex_replace_macro)
)lua"
        },
        LuaScriptTemplate{
            "aegisub_kara_templater",
            "Aegisub Karaoke Templater (Official Auto4)",
            "Automation 4",
            "Official Aegisub Automation 4 Karaoke Templater executing comment 'code'/'template' lines.",
            builtinKaraTemplaterSource()
        }
    };
}

LuaScriptMetadata inspectLuaScript(std::string_view scriptSource, const LuaRunOptions& options) {
    LuaScriptMetadata meta;
    BoundedLuaAllocState allocState;
    lua_State* L = createBoundedLuaState(allocState);
    if (!L) {
        meta.errorMessage = "Failed to allocate LuaJIT VM state.";
        return meta;
    }

    RunContext ctx;
    ctx.host = options.host;
    ctx.cancelFlag = options.cancelFlag;
    ctx.startTime = std::chrono::steady_clock::now();
    ctx.timeoutMs = std::min(options.timeoutMs > 0 ? options.timeoutMs : 3000, 3000);
    ctx.previewMode = true;
    ctx.scriptId = options.scriptId;
    ctx.paramValues = options.paramValues;

    setupLuaEnvironment(L, ctx, options, 1920, 1080);
    lua_sethook(L, &watchdogHook, LUA_MASKCOUNT, 50000);

    const std::string chunk = "@" + (options.chunkName.empty() ? std::string("takari_inspect") : options.chunkName);
    if (loadTextOnlyBuffer(L, scriptSource, chunk.c_str()) != 0) {
        const char* err = lua_tostring(L, -1);
        meta.errorMessage = err ? err : "Lua syntax error";
        releaseRefs(L, ctx);
        lua_close(L);
        return meta;
    }

    if (pcallWithTraceback(L, 0, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        meta.errorMessage = err ? err : "Lua initialization error";
        releaseRefs(L, ctx);
        lua_close(L);
        return meta;
    }

    meta.scriptName = getGlobalStr(L, "script_name");
    meta.scriptDescription = getGlobalStr(L, "script_description");
    meta.scriptAuthor = getGlobalStr(L, "script_author");
    meta.scriptVersion = getGlobalStr(L, "script_version");
    meta.scriptCategory = getGlobalStr(L, "script_category");

    for (const auto& m : ctx.macros) {
        meta.macros.push_back(LuaMacroInfo{
            m.name,
            m.description,
            m.validateRef != LUA_NOREF,
            m.activeRef != LUA_NOREF
        });
    }
    for (const auto& f : ctx.filters) {
        meta.filters.push_back(LuaFilterInfo{
            f.name,
            f.description,
            f.priority,
            f.configRef != LUA_NOREF
        });
    }
    meta.params = ctx.declaredParams;
    meta.ok = true;

    releaseRefs(L, ctx);
    lua_close(L);
    return meta;
}

LuaValidationResult validateLuaMacro(
    const core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource,
    std::string_view macroName,
    const LuaRunOptions& options
) {
    LuaValidationResult out;
    BoundedLuaAllocState allocState;
    lua_State* L = createBoundedLuaState(allocState);
    if (!L) {
        out.enabled = false;
        out.errorMessage = "Failed to allocate LuaJIT VM state.";
        return out;
    }

    RunContext ctx;
    ctx.host = options.host;
    ctx.cancelFlag = options.cancelFlag;
    ctx.startTime = std::chrono::steady_clock::now();
    ctx.timeoutMs = 1500;
    ctx.previewMode = true;
    ctx.scriptId = options.scriptId;
    ctx.paramValues = options.paramValues;

    const auto [rx, ry] = resolvePlayRes(doc);
    setupLuaEnvironment(L, ctx, options, rx, ry);
    lua_sethook(L, &watchdogHook, LUA_MASKCOUNT, 50000);

    const std::string chunk = "@" + (options.chunkName.empty() ? std::string("takari_validate") : options.chunkName);
    if (loadTextOnlyBuffer(L, scriptSource, chunk.c_str()) != 0 ||
        pcallWithTraceback(L, 0, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        out.enabled = false;
        out.errorMessage = err ? err : "Lua validation load error";
        releaseRefs(L, ctx);
        lua_close(L);
        return out;
    }

    const RegisteredMacro* target = nullptr;
    for (const auto& m : ctx.macros) {
        if (macroName.empty() || m.name == macroName) {
            target = &m;
            break;
        }
    }
    if (!target || target->validateRef == LUA_NOREF) {
        releaseRefs(L, ctx);
        lua_close(L);
        return out;
    }

    core::AssDocument readOnlyCopy = doc;
    AssSubsProxy proxy(readOnlyCopy, false);
    const auto aegiSel = proxy.eventRowsToSubsIndices(selectedRows);
    const int aegiActive = activeRow >= 0 ? proxy.eventRowToSubsIndex(static_cast<size_t>(activeRow)) : 0;

    lua_rawgeti(L, LUA_REGISTRYINDEX, target->validateRef);
    proxy.pushToLua(L);
    lua_newtable(L);
    for (size_t i = 0; i < aegiSel.size(); ++i) {
        lua_pushinteger(L, static_cast<lua_Integer>(aegiSel[i]));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    if (aegiActive > 0) lua_pushinteger(L, static_cast<lua_Integer>(aegiActive));
    else lua_pushnil(L);

    if (pcallWithTraceback(L, 3, 2) != 0) {
        const char* err = lua_tostring(L, -1);
        out.enabled = false;
        out.errorMessage = err ? err : "Lua validation runtime error";
    } else {
        out.enabled = (lua_toboolean(L, -2) != 0);
        if (lua_isstring(L, -1)) {
            out.dynamicDescription = lua_tostring(L, -1);
        }
        lua_pop(L, 2);
    }

    releaseRefs(L, ctx);
    lua_close(L);
    return out;
}

LuaExecutionResult runLuaScript(
    core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource,
    const LuaRunOptions& options
) {
    const auto t0 = std::chrono::steady_clock::now();
    LuaExecutionResult result;
    BoundedLuaAllocState allocState;
    lua_State* L = createBoundedLuaState(allocState);
    if (!L) {
        result.errorMessage = "Failed to allocate LuaJIT VM state.";
        return result;
    }

    RunContext ctx;
    ctx.host = options.host;
    ctx.cancelFlag = options.cancelFlag;
    ctx.startTime = t0;
    ctx.timeoutMs = options.timeoutMs > 0 ? options.timeoutMs : 15000;
    ctx.previewMode = options.previewMode;
    ctx.scriptId = options.scriptId;
    ctx.paramValues = options.paramValues;

    const auto [rx, ry] = resolvePlayRes(doc);
    setupLuaEnvironment(L, ctx, options, rx, ry);

    // Expose both full Aegisub `subs` proxy AND legacy Takari tables (`subtitles`, `styles`, `selected_lines`)
    AssSubsProxy subsProxy(doc, true);
    subsProxy.pushToLua(L);
    lua_setglobal(L, "subs");
    pushLegacyTables(L, doc, selectedRows, activeRow);

    lua_sethook(L, &watchdogHook, LUA_MASKCOUNT, 50000);

    auto finishElapsed = [&]() {
        const auto dt = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0);
        result.elapsedMs = dt.count();
        result.outputLog = ctx.log.str();
        result.declaredParams = ctx.declaredParams;
    };

    auto handleLuaError = [&](const char* fallback) {
        const char* err = lua_tostring(L, -1);
        const std::string errStr = err ? err : fallback;
        if (ctx.cancelled || errStr.find(kCancelSentinel) != std::string::npos) {
            result.ok = true;
            result.cancelled = true;
            result.changed = false;
        } else {
            result.ok = false;
            result.errorMessage = errStr;
            result.errorLine = parseLuaErrorLine(errStr);
        }
        finishElapsed();
        releaseRefs(L, ctx);
        lua_close(L);
    };

    const std::string chunk = "@" + (options.chunkName.empty() ? std::string("takari_lua_script") : options.chunkName);

    // 1. Load & execute top-level chunk (text-only; rejects binary bytecode)
    if (loadTextOnlyBuffer(L, scriptSource, chunk.c_str()) != 0) {
        handleLuaError("Lua syntax error");
        return result;
    }
    if (pcallWithTraceback(L, 0, 0) != 0) {
        handleLuaError("Lua runtime error");
        return result;
    }

    // 2. Dispatch:
    //    (a) If script registered Aegisub macro(s), invoke matching (or first) macro with (subs, aegi_sel, aegi_active).
    //    (b) Else if script defined Takari `apply(subtitles, selected_lines, styles)`, invoke it.
    //    (c) Else treat top-level execution as the script body.
    bool usedSubsProxy = false;
    std::string activeMacroName;

    if (!ctx.macros.empty()) {
        const RegisteredMacro* chosen = &ctx.macros.front();
        if (!options.macroName.empty()) {
            for (const auto& m : ctx.macros) {
                if (m.name == options.macroName) {
                    chosen = &m;
                    break;
                }
            }
        }
        activeMacroName = chosen->name;
        usedSubsProxy = true;

        const auto aegiSel = subsProxy.eventRowsToSubsIndices(selectedRows);
        const int aegiActive = activeRow >= 0 ? subsProxy.eventRowToSubsIndex(static_cast<size_t>(activeRow)) : 0;

        lua_rawgeti(L, LUA_REGISTRYINDEX, chosen->procRef);
        subsProxy.pushToLua(L);

        lua_newtable(L);
        for (size_t i = 0; i < aegiSel.size(); ++i) {
            lua_pushinteger(L, static_cast<lua_Integer>(aegiSel[i]));
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
        if (aegiActive > 0) lua_pushinteger(L, static_cast<lua_Integer>(aegiActive));
        else lua_pushnil(L);

        if (pcallWithTraceback(L, 3, 2) != 0) {
            handleLuaError("Lua macro runtime error");
            return result;
        }

        // Capture optional Automation 4 return values: (new_sel_table, new_active_index)
        if (lua_istable(L, -2)) {
            const size_t nSel = lua_objlen(L, -2);
            std::vector<int> returnedSubsIndices;
            returnedSubsIndices.reserve(nSel);
            for (size_t i = 1; i <= nSel; ++i) {
                lua_rawgeti(L, -2, static_cast<int>(i));
                if (lua_isnumber(L, -1)) {
                    returnedSubsIndices.push_back(static_cast<int>(lua_tointeger(L, -1)));
                }
                lua_pop(L, 1);
            }
            result.newSelectedRows = subsProxy.subsIndicesToEventRows(returnedSubsIndices);
        }
        if (lua_isnumber(L, -1)) {
            const int mapped = subsProxy.subsIndexToEventRow(static_cast<int>(lua_tointeger(L, -1)));
            if (mapped >= 0) {
                result.newActiveRow = mapped;
            }
        }
        lua_pop(L, 2);
    } else {
        lua_getglobal(L, "apply");
        if (lua_isfunction(L, -1)) {
            lua_getglobal(L, "subtitles");
            lua_getglobal(L, "selected_lines");
            lua_getglobal(L, "styles");
            if (pcallWithTraceback(L, 3, 0) != 0) {
                handleLuaError("Lua apply() runtime error");
                return result;
            }
        } else {
            lua_pop(L, 1);
        }
    }

    // 3. Commit mutations back to AssDocument
    if (usedSubsProxy || subsProxy.isModified()) {
        const auto stats = subsProxy.commitToDocument();
        result.changed = stats.changed;
        result.stylesModified = stats.stylesModified;
        result.linesModified = stats.linesModified;
    } else {
        const std::string beforeSerialized = doc.serialize();
        syncLegacyTablesBack(L, doc, result);
        result.changed = (doc.serialize() != beforeSerialized);
    }

    result.ok = true;
    if (!ctx.undoDescription.empty()) {
        result.undoDescription = ctx.undoDescription;
    } else if (!activeMacroName.empty()) {
        result.undoDescription = "Lua: " + activeMacroName;
    } else {
        const std::string sn = getGlobalStr(L, "script_name");
        result.undoDescription = sn.empty() ? "Run Lua Script" : ("Lua: " + sn);
    }

    finishElapsed();
    releaseRefs(L, ctx);
    lua_close(L);
    return result;
}

LuaExecutionResult runLuaScript(
    core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource
) {
    return runLuaScript(doc, selectedRows, activeRow, scriptSource, LuaRunOptions{});
}

LuaExecutionResult runLuaFilter(
    core::AssDocument& doc,
    std::string_view scriptSource,
    std::string_view filterName,
    const LuaRunOptions& options
) {
    const auto t0 = std::chrono::steady_clock::now();
    LuaExecutionResult result;
    BoundedLuaAllocState allocState;
    lua_State* L = createBoundedLuaState(allocState);
    if (!L) {
        result.errorMessage = "Failed to allocate LuaJIT VM state.";
        return result;
    }

    RunContext ctx;
    ctx.host = options.host;
    ctx.cancelFlag = options.cancelFlag;
    ctx.startTime = t0;
    ctx.timeoutMs = options.timeoutMs > 0 ? options.timeoutMs : 30000;
    ctx.previewMode = options.previewMode;
    ctx.scriptId = options.scriptId;
    ctx.paramValues = options.paramValues;

    const auto [rx, ry] = resolvePlayRes(doc);
    setupLuaEnvironment(L, ctx, options, rx, ry);

    AssSubsProxy subsProxy(doc, true);
    lua_sethook(L, &watchdogHook, LUA_MASKCOUNT, 50000);

    auto finishElapsed = [&]() {
        const auto dt = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0);
        result.elapsedMs = dt.count();
        result.outputLog = ctx.log.str();
        result.declaredParams = ctx.declaredParams;
    };

    const std::string chunk = "@" + (options.chunkName.empty() ? std::string("takari_lua_filter") : options.chunkName);
    if (loadTextOnlyBuffer(L, scriptSource, chunk.c_str()) != 0 ||
        pcallWithTraceback(L, 0, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        result.errorMessage = err ? err : "Lua filter load error";
        result.errorLine = parseLuaErrorLine(result.errorMessage);
        finishElapsed();
        releaseRefs(L, ctx);
        lua_close(L);
        return result;
    }

    const RegisteredFilter* target = nullptr;
    for (const auto& f : ctx.filters) {
        if (filterName.empty() || f.name == filterName) {
            target = &f;
            break;
        }
    }
    if (!target) {
        result.errorMessage = "No matching export filter registered in script.";
        finishElapsed();
        releaseRefs(L, ctx);
        lua_close(L);
        return result;
    }

    lua_rawgeti(L, LUA_REGISTRYINDEX, target->procRef);
    subsProxy.pushToLua(L);
    lua_newtable(L); // empty config table (or populated via config dialog if needed)
    if (pcallWithTraceback(L, 2, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        const std::string errStr = err ? err : "Lua filter runtime error";
        if (ctx.cancelled || errStr.find(kCancelSentinel) != std::string::npos) {
            result.ok = true;
            result.cancelled = true;
        } else {
            result.errorMessage = errStr;
            result.errorLine = parseLuaErrorLine(errStr);
        }
        finishElapsed();
        releaseRefs(L, ctx);
        lua_close(L);
        return result;
    }

    const auto stats = subsProxy.commitToDocument();
    result.ok = true;
    result.changed = stats.changed;
    result.stylesModified = stats.stylesModified;
    result.linesModified = stats.linesModified;
    result.undoDescription = "Lua Filter: " + target->name;
    finishElapsed();
    releaseRefs(L, ctx);
    lua_close(L);
    return result;
}

} // namespace aegicut::automation

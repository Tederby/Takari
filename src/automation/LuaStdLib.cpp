#include "automation/LuaStdLib.hpp"

#include "automation/LuaBundledAegisub.hpp"
#include "core/LocaleSafeText.hpp"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace aegicut::automation {

namespace {

constexpr const char* kStdLibHostKey = "takari_stdlib_host";
constexpr const char* kStdLibIncludePathsKey = "takari_stdlib_include_paths";

// Bitmask flags matching Aegisub's aegisub.re constants
constexpr int kReFlagICase = 1 << 0;
constexpr int kReFlagNoSub = 1 << 1;
constexpr int kReFlagNewlineAlt = 1 << 2;
constexpr int kReFlagNoModM = 1 << 3;
constexpr int kReFlagModS = 1 << 4;

AutomationHost* getStdLibHost(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kStdLibHostKey);
    auto* host = static_cast<AutomationHost*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return host;
}

std::filesystem::path utf8ToPath(std::string_view utf8) {
    return core::pathFromUtf8(utf8);
}

bool containsNullByte(std::string_view s) noexcept {
    return s.find('\0') != std::string_view::npos;
}

std::optional<std::string> readTextFileUtf8(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return std::nullopt;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string content = oss.str();
    const std::string_view stripped = core::stripUtf8Bom(content);
    if (stripped.size() != content.size()) {
        content.erase(0, content.size() - stripped.size());
    }
    return content;
}

// Fallback std::regex matching when no Qt/host regex bridge is supplied
RegexMatchResult stdRegexMatch(
    std::string_view pattern,
    std::string_view subject,
    int flags,
    size_t startByteOffset
) {
    RegexMatchResult out;
    if (startByteOffset > subject.size()) {
        return out;
    }
    try {
        auto syntaxFlags = std::regex::ECMAScript;
        if ((flags & kReFlagICase) != 0) {
            syntaxFlags |= std::regex::icase;
        }
        const std::regex re(std::string(pattern), syntaxFlags);
        std::cmatch cm;
        const char* begin = subject.data() + startByteOffset;
        const char* end = subject.data() + subject.size();
        if (std::regex_search(begin, end, cm, re)) {
            out.matched = true;
            const size_t groupCount = ((flags & kReFlagNoSub) != 0) ? 1u : cm.size();
            out.groups.reserve(groupCount);
            for (size_t i = 0; i < groupCount; ++i) {
                RegexCapture cap;
                if (cm[i].matched) {
                    const size_t pos = startByteOffset + static_cast<size_t>(cm.position(i));
                    const size_t len = static_cast<size_t>(cm.length(i));
                    cap.first = static_cast<int64_t>(pos + 1);
                    cap.last = static_cast<int64_t>(pos + len);
                    cap.text = cm[i].str();
                } else {
                    cap.first = 0;
                    cap.last = 0;
                }
                out.groups.push_back(std::move(cap));
            }
        }
    } catch (const std::regex_error&) {
        out.matched = false;
    }
    return out;
}

std::pair<std::string, int> stdRegexReplace(
    std::string_view pattern,
    std::string_view replacement,
    std::string_view subject,
    int flags,
    int maxCount
) {
    try {
        auto syntaxFlags = std::regex::ECMAScript;
        if ((flags & kReFlagICase) != 0) {
            syntaxFlags |= std::regex::icase;
        }
        const std::regex re(std::string(pattern), syntaxFlags);

        std::string result;
        int count = 0;
        size_t pos = 0;
        const char* base = subject.data();
        const char* end = base + subject.size();

        while (pos <= subject.size()) {
            if (maxCount > 0 && count >= maxCount) {
                break;
            }
            std::cmatch cm;
            if (!std::regex_search(base + pos, end, cm, re)) {
                break;
            }
            const size_t matchStart = pos + static_cast<size_t>(cm.position(0));
            const size_t matchLen = static_cast<size_t>(cm.length(0));
            result.append(subject.substr(pos, matchStart - pos));

            // Expand \0..\9 and & backreferences (Aegisub/Boost style)
            for (size_t i = 0; i < replacement.size(); ++i) {
                if (replacement[i] == '\\' && i + 1 < replacement.size()) {
                    const char next = replacement[i + 1];
                    if (next >= '0' && next <= '9') {
                        const size_t idx = static_cast<size_t>(next - '0');
                        if (idx < cm.size() && cm[idx].matched) {
                            result.append(cm[idx].str());
                        }
                        ++i;
                        continue;
                    }
                    if (next == '\\' || next == '&') {
                        result.push_back(next);
                        ++i;
                        continue;
                    }
                } else if (replacement[i] == '&') {
                    result.append(cm[0].str());
                    continue;
                }
                result.push_back(replacement[i]);
            }

            ++count;
            if (matchLen == 0) {
                if (matchStart < subject.size()) {
                    result.push_back(subject[matchStart]);
                    pos = matchStart + 1;
                } else {
                    pos = subject.size() + 1;
                    break;
                }
            } else {
                pos = matchStart + matchLen;
            }
        }
        if (pos <= subject.size()) {
            result.append(subject.substr(pos));
        }
        return {std::move(result), count};
    } catch (const std::regex_error&) {
        return {std::string(subject), 0};
    }
}

int luaReMatchImpl(lua_State* L) {
    size_t patLen = 0;
    const char* pat = luaL_checklstring(L, 1, &patLen);
    size_t subjLen = 0;
    const char* subj = luaL_checklstring(L, 2, &subjLen);
    const int flags = static_cast<int>(luaL_optinteger(L, 3, 0));
    const lua_Integer start1 = luaL_optinteger(L, 4, 1);
    if (start1 < 1 || static_cast<size_t>(start1 - 1) > subjLen) {
        lua_pushnil(L);
        return 1;
    }
    const size_t start0 = static_cast<size_t>(start1 - 1);

    RegexMatchResult res;
    if (auto* host = getStdLibHost(L)) {
        if (auto hostRes = host->regexMatch(
                std::string_view(pat, patLen), std::string_view(subj, subjLen), flags, start0)) {
            res = std::move(*hostRes);
        } else {
            res = stdRegexMatch(std::string_view(pat, patLen), std::string_view(subj, subjLen), flags, start0);
        }
    } else {
        res = stdRegexMatch(std::string_view(pat, patLen), std::string_view(subj, subjLen), flags, start0);
    }

    if (!res.matched) {
        lua_pushnil(L);
        return 1;
    }

    lua_newtable(L);
    for (size_t i = 0; i < res.groups.size(); ++i) {
        lua_newtable(L);
        lua_pushlstring(L, res.groups[i].text.data(), res.groups[i].text.size());
        lua_setfield(L, -2, "str");
        lua_pushinteger(L, static_cast<lua_Integer>(res.groups[i].first));
        lua_setfield(L, -2, "first");
        lua_pushinteger(L, static_cast<lua_Integer>(res.groups[i].last));
        lua_setfield(L, -2, "last");
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int luaReReplaceImpl(lua_State* L) {
    size_t patLen = 0;
    const char* pat = luaL_checklstring(L, 1, &patLen);
    size_t repLen = 0;
    const char* rep = luaL_checklstring(L, 2, &repLen);
    size_t subjLen = 0;
    const char* subj = luaL_checklstring(L, 3, &subjLen);
    const int flags = static_cast<int>(luaL_optinteger(L, 4, 0));
    const int maxCount = static_cast<int>(luaL_optinteger(L, 5, 0));

    std::pair<std::string, int> out;
    if (auto* host = getStdLibHost(L)) {
        if (auto hostRes = host->regexReplace(
                std::string_view(pat, patLen),
                std::string_view(rep, repLen),
                std::string_view(subj, subjLen),
                flags,
                maxCount)) {
            out = std::move(*hostRes);
        } else {
            out = stdRegexReplace(
                std::string_view(pat, patLen),
                std::string_view(rep, repLen),
                std::string_view(subj, subjLen),
                flags,
                maxCount
            );
        }
    } else {
        out = stdRegexReplace(
            std::string_view(pat, patLen),
            std::string_view(rep, repLen),
            std::string_view(subj, subjLen),
            flags,
            maxCount
        );
    }

    lua_pushlstring(L, out.first.data(), out.first.size());
    lua_pushinteger(L, static_cast<lua_Integer>(out.second));
    return 2;
}

int luaUnicodeToUpper(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    if (auto* host = getStdLibHost(L)) {
        if (auto res = host->unicodeToUpper(std::string_view(s, len))) {
            lua_pushlstring(L, res->data(), res->size());
            return 1;
        }
    }
    std::string out(s, len);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int luaUnicodeToLower(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    if (auto* host = getStdLibHost(L)) {
        if (auto res = host->unicodeToLower(std::string_view(s, len))) {
            lua_pushlstring(L, res->data(), res->size());
            return 1;
        }
    }
    std::string out(s, len);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int luaClipboardGet(lua_State* L) {
    if (auto* host = getStdLibHost(L)) {
        const std::string text = host->clipboardGet();
        if (!text.empty()) {
            lua_pushlstring(L, text.data(), text.size());
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int luaClipboardSet(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    bool ok = false;
    if (auto* host = getStdLibHost(L)) {
        ok = host->clipboardSet(std::string_view(s, len));
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// Pure Lua 5.1 implementation of `aegisub.util` (compatible with Aegisub util.moon / utils-auto4.lua)
constexpr std::array<std::string_view, 2> kAegisubUtilChunks = {{
R"lua(-- Aegisub-compatible aegisub.util module (BSD/MIT compatible implementation)
local util = {}

function util.copy(tbl)
    if type(tbl) ~= "table" then return tbl end
    local out = {}
    for k, v in pairs(tbl) do out[k] = v end
    return out
end

function util.deep_copy(tbl)
    local seen = {}
    local function do_copy(val)
        if type(val) ~= "table" then return val end
        if seen[val] then return seen[val] end
        local res = {}
        seen[val] = res
        for k, v in pairs(val) do
            res[k] = do_copy(v)
        end
        return res
    end
    return do_copy(tbl)
end

function util.clamp(val, lo, hi)
    if val < lo then return lo end
    if val > hi then return hi end
    return val
end

function util.ass_color(r, g, b)
    return string.format("&H%02X%02X%02X&",
        math.floor(util.clamp(b or 0, 0, 255) + 0.5),
        math.floor(util.clamp(g or 0, 0, 255) + 0.5),
        math.floor(util.clamp(r or 0, 0, 255) + 0.5))
end

function util.ass_alpha(a)
    return string.format("&H%02X&", math.floor(util.clamp(a or 0, 0, 255) + 0.5))
end

function util.ass_style_color(r, g, b, a)
    return string.format("&H%02X%02X%02X%02X",
        math.floor(util.clamp(a or 0, 0, 255) + 0.5),
        math.floor(util.clamp(b or 0, 0, 255) + 0.5),
        math.floor(util.clamp(g or 0, 0, 255) + 0.5),
        math.floor(util.clamp(r or 0, 0, 255) + 0.5))
end

function util.extract_color(s)
    if type(s) ~= "string" then return nil end
    local a, b, g, r = s:match("&H(%x%x)(%x%x)(%x%x)(%x%x)")
    if a then
        return tonumber(r, 16), tonumber(g, 16), tonumber(b, 16), tonumber(a, 16)
    end
    b, g, r = s:match("&H(%x%x)(%x%x)(%x%x)&")
    if b then
        return tonumber(r, 16), tonumber(g, 16), tonumber(b, 16), 0
    end
    a = s:match("&H(%x%x)&")
    if a then
        return 0, 0, 0, tonumber(a, 16)
    end
    local hr, hg, hb, ha = s:match("#(%x%x)(%x?%x?)(%x?%x?)(%x?%x?)")
    if hr then
        return tonumber(hr, 16), tonumber(hg, 16) or 0, tonumber(hb, 16) or 0, tonumber(ha, 16) or 0
    end
    return nil
end

function util.alpha_from_style(scolor)
    local _, _, _, a = util.extract_color(scolor)
    return util.ass_alpha(a or 0)
end

function util.color_from_style(scolor)
    local r, g, b = util.extract_color(scolor)
    return util.ass_color(r or 0, g or 0, b or 0)
end
)lua",
R"lua(function util.HSV_to_RGB(H, S, V)
    local r, g, b = 0, 0, 0
    if S == 0 then
        r = util.clamp(V * 255, 0, 255)
        g, b = r, r
    else
        H = math.abs(H) % 360
        local Hi = math.floor(H / 60)
        local f = H / 60.0 - Hi
        local p = V * (1 - S)
        local q = V * (1 - f * S)
        local t = V * (1 - (1 - f) * S)
        if Hi == 0 then r, g, b = V * 255, t * 255, p * 255
        elseif Hi == 1 then r, g, b = q * 255, V * 255, p * 255
        elseif Hi == 2 then r, g, b = p * 255, V * 255, t * 255
        elseif Hi == 3 then r, g, b = p * 255, q * 255, V * 255
        elseif Hi == 4 then r, g, b = t * 255, p * 255, V * 255
        else r, g, b = V * 255, p * 255, q * 255
        end
    end
    return r, g, b
end

function util.HSL_to_RGB(H, S, L)
    H = math.abs(H) % 360
    S = util.clamp(S, 0, 1)
    L = util.clamp(L, 0, 1)
    if S == 0 then
        local v = util.clamp(L * 255, 0, 255)
        return v, v, v
    end
    local Q = (L < 0.5) and (L * (1 + S)) or (L + S - L * S)
    local P = 2 * L - Q
    local Hk = H / 360
    local function comp(T)
        if T < 0 then T = T + 1 end
        if T > 1 then T = T - 1 end
        if T < 1/6 then return P + (Q - P) * 6 * T
        elseif T < 0.5 then return Q
        elseif T < 2/3 then return P + (Q - P) * (2/3 - T) * 6
        else return P end
    end
    return comp(Hk + 1/3) * 255, comp(Hk) * 255, comp(Hk - 1/3) * 255
end

function util.interpolate(pct, first, last)
    return first + (last - first) * pct
end

function util.interpolate_color(pct, first, last)
    local r1, g1, b1 = util.extract_color(first)
    local r2, g2, b2 = util.extract_color(last)
    if not r1 or not r2 then return first end
    return util.ass_color(
        util.interpolate(pct, r1, r2),
        util.interpolate(pct, g1, g2),
        util.interpolate(pct, b1, b2)
    )
end

function util.interpolate_alpha(pct, first, last)
    local _, _, _, a1 = util.extract_color(first)
    local _, _, _, a2 = util.extract_color(last)
    return util.ass_alpha(util.interpolate(pct, a1 or 0, a2 or 0))
end

function util.trim(s)
    return (s:gsub("^[ \t]+", ""):gsub("[ \t]+$", ""))
end

function util.headtail(s)
    local a, b = s:find("[ \t]+")
    if a then
        return s:sub(1, a - 1), s:sub(b + 1)
    end
    return s, ""
end

function util.words(s)
    return s:gmatch("[^ \t]+")
end

return util
)lua"
}};

// Pure Lua 5.1 implementation of `aegisub.unicode`
constexpr std::string_view kAegisubUnicodeLua = R"lua(
local unicode = {}

function unicode.charwidth(s, i)
    local b = s:byte(i or 1)
    if not b then return 1
    elseif b < 128 then return 1
    elseif b < 224 then return 2
    elseif b < 240 then return 3
    else return 4 end
end

function unicode.chars(s)
    local curchar, i = 0, 1
    local slen = #s
    return function()
        if i > slen then return nil end
        local j = i
        curchar = curchar + 1
        i = i + unicode.charwidth(s, i)
        return s:sub(j, i - 1), curchar
    end
end

function unicode.len(s)
    local n = 0
    for _ in unicode.chars(s) do n = n + 1 end
    return n
end

function unicode.codepoint(s)
    local b = s:byte(1)
    if not b then return 0 end
    if b < 128 then return b end
    local res, w
    if b < 224 then res, w = b - 192, 2
    elseif b < 240 then res, w = b - 224, 3
    else res, w = b - 240, 4 end
    for k = 2, w do
        local bk = s:byte(k)
        if not bk then break end
        res = res * 64 + (bk - 128)
    end
    return res
end

unicode.to_upper_case = __takari_unicode_upper
unicode.to_lower_case = __takari_unicode_lower
unicode.to_fold_case = __takari_unicode_lower

return unicode
)lua";

// Pure Lua 5.1 implementation of `aegisub.re` backed by C++ __takari_re_match / __takari_re_replace
constexpr std::array<std::string_view, 2> kAegisubReChunks = {{
R"lua(
local re = {}
re.ICASE = 1
re.NOSUB = 2
re.NEWLINE_ALT = 4
re.NO_MOD_M = 8
re.MOD_S = 16

local function combine_flags(...)
    local f = 0
    for i = 1, select("#", ...) do
        local v = select(i, ...)
        if type(v) == "number" then f = bit.bor(f, v) end
    end
    return f
end

local RegexObj = {}
RegexObj.__index = RegexObj

function RegexObj:match(str, start_pos)
    return __takari_re_match(self._pattern, str, self._flags, start_pos or 1)
end

function RegexObj:find(str, start_pos)
    local matches = self:match(str, start_pos or 1)
    if not matches then return nil end
    local out = {}
    for i = 1, #matches do out[i] = matches[i] end
    return out
end

function RegexObj:gmatch(str)
    local pos = 1
    local slen = #str
    return function()
        if pos > slen + 1 then return nil end
        local m = self:match(str, pos)
        if not m then return nil end
        local m0 = m[1]
        if m0.last < m0.first then
            pos = m0.first + 1
        else
            pos = m0.last + 1
        end
        return m
    end
end

function RegexObj:gfind(str)
    local iter = self:gmatch(str)
    return function()
        local m = iter()
        if not m then return nil end
        return m[1].str, m[1].first, m[1].last
    end
end
)lua",
R"lua(
function RegexObj:split(str, skip_empty, max_splits)
    local out = {}
    local pos = 1
    local splits = 0
    local slen = #str
    while pos <= slen + 1 do
        if max_splits and splits >= max_splits then break end
        local m = self:match(str, pos)
        if not m then break end
        local seg = str:sub(pos, m[1].first - 1)
        if not skip_empty or #seg > 0 then
            out[#out + 1] = seg
        end
        splits = splits + 1
        if m[1].last < m[1].first then
            pos = m[1].first + 1
        else
            pos = m[1].last + 1
        end
    end
    if pos <= slen + 1 then
        local tail = str:sub(pos)
        if not skip_empty or #tail > 0 then
            out[#out + 1] = tail
        end
    end
    return out
end

function RegexObj:gsplit(str, skip_empty, max_splits)
    local parts = self:split(str, skip_empty, max_splits)
    local i = 0
    return function()
        i = i + 1
        return parts[i]
    end
end

function RegexObj:sub(str, repl, max_count)
    if type(repl) == "string" then
        return __takari_re_replace(self._pattern, repl, str, self._flags, max_count or 0)
    elseif type(repl) == "function" then
        local out = {}
        local pos = 1
        local count = 0
        local slen = #str
        while pos <= slen + 1 do
            if max_count and max_count > 0 and count >= max_count then break end
            local m = self:match(str, pos)
            if not m then break end
            out[#out + 1] = str:sub(pos, m[1].first - 1)
            local r = repl(m[1].str, m[1].first, m[1].last)
            out[#out + 1] = (type(r) == "string") and r or m[1].str
            count = count + 1
            if m[1].last < m[1].first then
                if m[1].first <= slen then
                    out[#out + 1] = str:sub(m[1].first, m[1].first)
                end
                pos = m[1].first + 1
            else
                pos = m[1].last + 1
            end
        end
        if pos <= slen then out[#out + 1] = str:sub(pos) end
        return table.concat(out), count
    end
    return str, 0
end

function re.compile(pattern, ...)
    return setmetatable({ _pattern = pattern, _flags = combine_flags(...) }, RegexObj)
end

function re.match(str, pattern, ...) return re.compile(pattern, ...):match(str) end
function re.find(str, pattern, ...) return re.compile(pattern, ...):find(str) end
function re.gmatch(str, pattern, ...) return re.compile(pattern, ...):gmatch(str) end
function re.gfind(str, pattern, ...) return re.compile(pattern, ...):gfind(str) end
function re.split(str, pattern, ...) return re.compile(pattern, ...):split(str) end
function re.gsplit(str, pattern, ...) return re.compile(pattern, ...):gsplit(str) end
function re.sub(str, pattern, repl, ...) return re.compile(pattern, ...):sub(str, repl) end

return re
)lua"
}};

constexpr std::string_view kAegisubClipboardLua = R"lua(
local clipboard = {}
clipboard.get = __takari_clipboard_get
clipboard.set = __takari_clipboard_set
return clipboard
)lua";

constexpr std::string_view kUtilsAuto4Lua = R"lua(
util = require("aegisub.util")
table.copy = util.copy
copy_line = util.copy
table.copy_deep = util.deep_copy
ass_color = util.ass_color
ass_alpha = util.ass_alpha
ass_style_color = util.ass_style_color
extract_color = util.extract_color
alpha_from_style = util.alpha_from_style
color_from_style = util.color_from_style
HSV_to_RGB = util.HSV_to_RGB
HSL_to_RGB = util.HSL_to_RGB
clamp = util.clamp
interpolate = util.interpolate
interpolate_color = util.interpolate_color
interpolate_alpha = util.interpolate_alpha
string.headtail = util.headtail
string.trim = util.trim
string.words = util.words
)lua";

constexpr std::string_view kUtilsLua = R"lua(include("utils-auto4.lua"))lua";
constexpr std::string_view kUnicodeLua = R"lua(_G.unicode = require("aegisub.unicode"); return _G.unicode)lua";
constexpr std::string_view kReLua = R"lua(_G.re = require("aegisub.re"); return _G.re)lua";
constexpr std::string_view kKaraskelLua = R"lua(include("karaskel-auto4.lua"))lua";

int preloadChunkedModule(lua_State* L, const char* name, std::string_view src) {
    if (luaL_loadbuffer(L, src.data(), src.size(), name) != 0) {
        return lua_error(L);
    }
    lua_call(L, 0, 1);
    return 1;
}

int preloadAegisubUtil(lua_State* L) {
    const std::string src = bundled::joinChunks(kAegisubUtilChunks);
    return preloadChunkedModule(L, "@aegisub.util", src);
}

int preloadAegisubUnicode(lua_State* L) {
    return preloadChunkedModule(L, "@aegisub.unicode", kAegisubUnicodeLua);
}

int preloadAegisubRe(lua_State* L) {
    const std::string src = bundled::joinChunks(kAegisubReChunks);
    return preloadChunkedModule(L, "@aegisub.re", src);
}

int preloadAegisubClipboard(lua_State* L) {
    return preloadChunkedModule(L, "@aegisub.clipboard", kAegisubClipboardLua);
}

std::vector<std::string> getIncludePaths(lua_State* L) {
    std::vector<std::string> out;
    lua_getfield(L, LUA_REGISTRYINDEX, kStdLibIncludePathsKey);
    if (lua_istable(L, -1)) {
        const size_t n = lua_objlen(L, -1);
        out.reserve(n);
        for (size_t i = 1; i <= n; ++i) {
            lua_rawgeti(L, -1, static_cast<int>(i));
            if (lua_isstring(L, -1)) {
                size_t len = 0;
                if (const char* s = lua_tolstring(L, -1, &len)) {
                    out.emplace_back(s, len);
                }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return out;
}

std::optional<std::string> resolveIncludeSource(lua_State* L, std::string_view filename) {
    if (filename.empty() || containsNullByte(filename)) {
        return std::nullopt;
    }
    // 1. Check disk include search paths first so users can override bundled modules
    // Reject absolute paths or parent-directory traversal so untrusted scripts stay inside includePaths
    const auto relPath = utf8ToPath(filename);
    bool safeRelative = !relPath.empty() && !relPath.is_absolute();
    if (safeRelative) {
        for (const auto& part : relPath) {
            if (part == "..") {
                safeRelative = false;
                break;
            }
        }
    }
    if (safeRelative) {
        const auto paths = getIncludePaths(L);
        for (const auto& dir : paths) {
            if (dir.empty() || containsNullByte(dir)) continue;
            std::error_code ec;
            const auto baseCanon = std::filesystem::weakly_canonical(utf8ToPath(dir), ec);
            if (ec) continue;
            const auto candCanon = std::filesystem::weakly_canonical(baseCanon / relPath, ec);
            if (ec) continue;
            const auto relCheck = candCanon.lexically_relative(baseCanon);
            if (relCheck.empty() || *relCheck.begin() == "..") continue;
            if (std::filesystem::is_regular_file(candCanon, ec)) {
                if (auto content = readTextFileUtf8(candCanon)) {
                    return content;
                }
            }
        }
    }
    // 2. Fallback to bundled Aegisub standard modules
    return builtinIncludeModule(filename);
}

int luaInclude(lua_State* L) {
    size_t len = 0;
    const char* rawName = luaL_checklstring(L, 1, &len);
    const std::string_view filenameView(rawName, len);
    if (containsNullByte(filenameView)) {
        return luaL_error(L, "Lua include path rejected: embedded null byte");
    }
    const std::string filename(filenameView);

    const auto src = resolveIncludeSource(L, filename);
    if (!src) {
        return luaL_error(L, "Lua include not found: '%s'", filename.c_str());
    }

    const std::string chunkName = "@" + filename;
    if (!src->empty() && static_cast<unsigned char>((*src)[0]) == 0x1Bu) {
        return luaL_error(L, "attempt to load a binary chunk (mode is 't'): '%s'", filename.c_str());
    }
    if (luaL_loadbuffer(L, src->data(), src->size(), chunkName.c_str()) != 0) {
        return lua_error(L);
    }

    const int preTop = lua_gettop(L) - 1;
    lua_call(L, 0, LUA_MULTRET);
    return lua_gettop(L) - preTop;
}

int luaRequireIncludeSearcher(lua_State* L) {
    size_t len = 0;
    const char* rawMod = luaL_checklstring(L, 1, &len);
    const std::string_view modView(rawMod, len);
    if (containsNullByte(modView)) {
        const std::string msg = "\n\tinvalid module name (embedded null byte rejected)";
        lua_pushlstring(L, msg.data(), msg.size());
        return 1;
    }
    std::string modName(modView);

    // Convert dotted module name to relative path ("foo.bar" -> "foo/bar.lua")
    std::string relPath = modName;
    std::replace(relPath.begin(), relPath.end(), '.', '/');
    const std::vector<std::string> candidates = {
        relPath + ".lua",
        relPath + "/init.lua",
        modName + ".lua",
        modName
    };

    for (const auto& cand : candidates) {
        if (const auto src = resolveIncludeSource(L, cand)) {
            if (!src->empty() && static_cast<unsigned char>((*src)[0]) == 0x1Bu) {
                return luaL_error(L, "attempt to load a binary chunk (mode is 't'): '%s'", cand.c_str());
            }
            const std::string chunkName = "@" + cand;
            if (luaL_loadbuffer(L, src->data(), src->size(), chunkName.c_str()) != 0) {
                return lua_error(L);
            }
            return 1;
        }
    }

    const std::string msg = "\n\tno Takari/Aegisub module '" + modName + "'";
    lua_pushlstring(L, msg.data(), msg.size());
    return 1;
}

constexpr std::string_view kIpairsBootstrapLua = R"lua(
local raw_ipairs = ipairs
function ipairs(t)
    local mt = getmetatable(t)
    if mt and mt.__ipairs then
        return mt.__ipairs(t)
    end
    return raw_ipairs(t)
end
)lua";

} // namespace

std::optional<std::string> builtinIncludeModule(std::string_view name) {
    // Strip leading path separators if any
    while (!name.empty() && (name.front() == '/' || name.front() == '\\')) {
        name.remove_prefix(1);
    }
    if (name == "karaskel.lua") return std::string(kKaraskelLua);
    if (name == "karaskel-auto4.lua") return bundled::joinChunks(bundled::kKaraskelAuto4Chunks);
    if (name == "utils.lua") return std::string(kUtilsLua);
    if (name == "utils-auto4.lua") return std::string(kUtilsAuto4Lua);
    if (name == "unicode.lua") return std::string(kUnicodeLua);
    if (name == "re.lua") return std::string(kReLua);
    if (name == "cleantags.lua") return bundled::joinChunks(bundled::kCleanTagsChunks);
    if (name == "aegisub/util.lua") return bundled::joinChunks(kAegisubUtilChunks);
    if (name == "aegisub/unicode.lua") return std::string(kAegisubUnicodeLua);
    if (name == "aegisub/re.lua") return bundled::joinChunks(kAegisubReChunks);
    if (name == "aegisub/clipboard.lua") return std::string(kAegisubClipboardLua);
    return std::nullopt;
}

std::string builtinKaraTemplaterSource() {
    return bundled::joinChunks(bundled::kKaraTemplaterChunks);
}

void registerAutomationStdLib(
    lua_State* L,
    AutomationHost* host,
    const std::vector<std::string>& includePaths
) {
    // Store host & include paths in Lua registry
    lua_pushlightuserdata(L, host);
    lua_setfield(L, LUA_REGISTRYINDEX, kStdLibHostKey);

    lua_newtable(L);
    for (size_t i = 0; i < includePaths.size(); ++i) {
        lua_pushlstring(L, includePaths[i].data(), includePaths[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, LUA_REGISTRYINDEX, kStdLibIncludePathsKey);

    // Internal C bridges used by bundled pure-Lua modules
    lua_pushcfunction(L, &luaReMatchImpl);
    lua_setglobal(L, "__takari_re_match");
    lua_pushcfunction(L, &luaReReplaceImpl);
    lua_setglobal(L, "__takari_re_replace");
    lua_pushcfunction(L, &luaUnicodeToUpper);
    lua_setglobal(L, "__takari_unicode_upper");
    lua_pushcfunction(L, &luaUnicodeToLower);
    lua_setglobal(L, "__takari_unicode_lower");
    lua_pushcfunction(L, &luaClipboardGet);
    lua_setglobal(L, "__takari_clipboard_get");
    lua_pushcfunction(L, &luaClipboardSet);
    lua_setglobal(L, "__takari_clipboard_set");

    // Global Aegisub include()
    lua_pushcfunction(L, &luaInclude);
    lua_setglobal(L, "include");

    // Open sandboxed `package` library (preload + safe include searcher only; no C DLL loading)
    lua_pushcfunction(L, luaopen_package);
    lua_pushstring(L, LUA_LOADLIBNAME);
    lua_call(L, 1, 0);

    lua_getglobal(L, "package");
    if (lua_istable(L, -1)) {
        // Disable unsafe C library loader
        lua_pushnil(L);
        lua_setfield(L, -2, "loadlib");
        lua_pushstring(L, "");
        lua_setfield(L, -2, "cpath");

        // Register preload modules
        lua_getfield(L, -1, "preload");
        if (lua_istable(L, -1)) {
            lua_pushcfunction(L, &preloadAegisubUtil);
            lua_setfield(L, -2, "aegisub.util");
            lua_pushcfunction(L, &preloadAegisubUnicode);
            lua_setfield(L, -2, "aegisub.unicode");
            lua_pushcfunction(L, &preloadAegisubRe);
            lua_setfield(L, -2, "aegisub.re");
            lua_pushcfunction(L, &preloadAegisubClipboard);
            lua_setfield(L, -2, "aegisub.clipboard");
        }
        lua_pop(L, 1);

        // Replace package.loaders with [preload_loader, takari_include_searcher]
        lua_getfield(L, -1, "loaders");
        if (lua_istable(L, -1)) {
            lua_rawgeti(L, -1, 1); // keep preload loader
            lua_newtable(L);
            lua_pushvalue(L, -2);
            lua_rawseti(L, -2, 1);
            lua_pushcfunction(L, &luaRequireIncludeSearcher);
            lua_rawseti(L, -2, 2);
            lua_setfield(L, -4, "loaders");
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);

    // Wrap global require() so embedded null bytes are rejected before LuaJIT's C-string truncation.
    lua_getglobal(L, "require");
    if (lua_isfunction(L, -1)) {
        lua_pushcclosure(L, [](lua_State* state) -> int {
            size_t len = 0;
            const char* rawMod = luaL_checklstring(state, 1, &len);
            if (containsNullByte(std::string_view(rawMod, len))) {
                return luaL_error(state, "Lua require module name rejected: embedded null byte");
            }
            lua_pushvalue(state, lua_upvalueindex(1));
            lua_insert(state, 1);
            lua_call(state, lua_gettop(state) - 1, LUA_MULTRET);
            return lua_gettop(state);
        }, 1);
        lua_setglobal(L, "require");
    } else {
        lua_pop(L, 1);
    }

    // Ensure ipairs(subs) invokes __ipairs metamethod even without LUAJIT_ENABLE_LUA52COMPAT
    if (luaL_loadbuffer(L, kIpairsBootstrapLua.data(), kIpairsBootstrapLua.size(), "@takari_ipairs") == 0) {
        lua_pcall(L, 0, 0, 0);
    } else {
        lua_pop(L, 1);
    }
}

} // namespace aegicut::automation

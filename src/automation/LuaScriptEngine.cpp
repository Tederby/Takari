#include "automation/LuaScriptEngine.hpp"

#include "core/AssColor.hpp"
#include "core/KaraokeEngine.hpp"
#include "core/KeyframeEngine.hpp"
#include "core/OverrideTag.hpp"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <luajit.h>
#include <lualib.h>
}

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace aegicut::automation {

namespace {

struct RunContext {
    std::ostringstream log;
    std::string undoDescription;
    int macroFuncRef{LUA_NOREF};
    std::string macroName;
    int hookTicks{0};
    static constexpr int kMaxHookTicks = 60; // 60 * 50,000 = 3,000,000 VM instructions
};

constexpr const char* kCtxRegistryKey = "takari_run_ctx";

RunContext* getRunContext(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kCtxRegistryKey);
    auto* ctx = static_cast<RunContext*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return ctx;
}

void watchdogHook(lua_State* L, lua_Debug* /*ar*/) {
    if (auto* ctx = getRunContext(L)) {
        ++ctx->hookTicks;
        if (ctx->hookTicks > RunContext::kMaxHookTicks) {
            luaL_error(L, "Script aborted: instruction limit exceeded (possible infinite loop)");
        }
    }
}

void openSafeLib(lua_State* L, const char* name, lua_CFunction fn) {
    lua_pushcfunction(L, fn);
    lua_pushstring(L, name);
    lua_call(L, 1, 0);
}

int luaDebugOut(lua_State* L) {
    auto* ctx = getRunContext(L);
    const int n = lua_gettop(L);
    if (ctx) {
        for (int i = 1; i <= n; ++i) {
            if (i > 1) ctx->log << " ";
            if (const char* s = lua_tostring(L, i)) {
                ctx->log << s;
            } else if (lua_isboolean(L, i)) {
                ctx->log << (lua_toboolean(L, i) ? "true" : "false");
            } else if (lua_isnil(L, i)) {
                ctx->log << "nil";
            } else {
                ctx->log << luaL_typename(L, i);
            }
        }
        ctx->log << "\n";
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

int luaRegisterMacro(lua_State* L) {
    auto* ctx = getRunContext(L);
    if (!ctx) return 0;
    const char* name = luaL_optstring(L, 1, "Lua Macro");
    if (!lua_isfunction(L, 3)) {
        return luaL_error(L, "aegisub.register_macro expects a processing function as argument #3");
    }
    if (ctx->macroFuncRef != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, ctx->macroFuncRef);
    }
    lua_pushvalue(L, 3);
    ctx->macroFuncRef = luaL_ref(L, LUA_REGISTRYINDEX);
    ctx->macroName = name ? name : "Lua Macro";
    return 0;
}

int luaTakariColor(lua_State* L) {
    const int r = std::clamp(static_cast<int>(luaL_checkinteger(L, 1)), 0, 255);
    const int g = std::clamp(static_cast<int>(luaL_checkinteger(L, 2)), 0, 255);
    const int b = std::clamp(static_cast<int>(luaL_checkinteger(L, 3)), 0, 255);
    const core::AssColor col{static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), 0};
    const std::string out = col.toAssOverrideColor();
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int luaTakariStyleColor(lua_State* L) {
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

void pushEventTable(lua_State* L, const core::AssEvent& ev) {
    lua_newtable(L);
    lua_pushstring(L, "dialogue");
    lua_setfield(L, -2, "class");
    lua_pushboolean(L, ev.type == core::AssEventType::Comment ? 1 : 0);
    lua_setfield(L, -2, "comment");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.layer));
    lua_setfield(L, -2, "layer");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.start.milliseconds()));
    lua_setfield(L, -2, "start_time");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.end.milliseconds()));
    lua_setfield(L, -2, "end_time");
    lua_pushlstring(L, ev.style.data(), ev.style.size());
    lua_setfield(L, -2, "style");
    lua_pushlstring(L, ev.actor.data(), ev.actor.size());
    lua_setfield(L, -2, "actor");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.marginL));
    lua_setfield(L, -2, "margin_l");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.marginR));
    lua_setfield(L, -2, "margin_r");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.marginV));
    lua_setfield(L, -2, "margin_v");
    lua_pushlstring(L, ev.effect.data(), ev.effect.size());
    lua_setfield(L, -2, "effect");
    lua_pushlstring(L, ev.text.data(), ev.text.size());
    lua_setfield(L, -2, "text");

    const std::string plain = ev.visibleText();
    lua_pushlstring(L, plain.data(), plain.size());
    lua_setfield(L, -2, "plain_text");

    // Pre-parsed karaoke syllables for effortless Lua karaoke FX scripting
    const auto syls = core::parseKaraokeSyllables(ev.text);
    lua_newtable(L);
    int64_t offsetMs = 0;
    for (size_t k = 0; k < syls.size(); ++k) {
        lua_newtable(L);
        lua_pushlstring(L, syls[k].text.data(), syls[k].text.size());
        lua_setfield(L, -2, "text");
        lua_pushinteger(L, static_cast<lua_Integer>(syls[k].durationCs));
        lua_setfield(L, -2, "duration_cs");
        const int64_t durMs = static_cast<int64_t>(std::max(0, syls[k].durationCs)) * 10;
        lua_pushinteger(L, static_cast<lua_Integer>(offsetMs));
        lua_setfield(L, -2, "start_ms");
        lua_pushinteger(L, static_cast<lua_Integer>(offsetMs + durMs));
        lua_setfield(L, -2, "end_ms");
        offsetMs += durMs;
        lua_rawseti(L, -2, static_cast<int>(k + 1));
    }
    lua_setfield(L, -2, "syllables");
}

core::AssEvent readEventTable(lua_State* L, int idx) {
    core::AssEvent ev;
    auto getStr = [&](const char* field, const std::string& def) -> std::string {
        lua_getfield(L, idx, field);
        std::string res = def;
        if (lua_isstring(L, -1)) {
            size_t len = 0;
            if (const char* s = lua_tolstring(L, -1, &len)) {
                res.assign(s, len);
            }
        }
        lua_pop(L, 1);
        return res;
    };
    auto getInt64 = [&](const char* field, int64_t def) -> int64_t {
        lua_getfield(L, idx, field);
        int64_t res = def;
        if (lua_isnumber(L, -1)) {
            res = static_cast<int64_t>(std::llround(lua_tonumber(L, -1)));
        }
        lua_pop(L, 1);
        return res;
    };
    auto getBool = [&](const char* field, bool def) -> bool {
        lua_getfield(L, idx, field);
        bool res = def;
        if (!lua_isnil(L, -1)) {
            res = (lua_toboolean(L, -1) != 0);
        }
        lua_pop(L, 1);
        return res;
    };

    ev.type = getBool("comment", false) ? core::AssEventType::Comment : core::AssEventType::Dialogue;
    ev.layer = std::max(0, static_cast<int>(getInt64("layer", 0)));
    ev.start = core::AssTime(std::max<int64_t>(0, getInt64("start_time", 0)));
    ev.end = core::AssTime(std::max<int64_t>(ev.start.milliseconds(), getInt64("end_time", 0)));
    ev.style = getStr("style", "Default");
    ev.actor = getStr("actor", "");
    ev.marginL = std::max(0, static_cast<int>(getInt64("margin_l", 0)));
    ev.marginR = std::max(0, static_cast<int>(getInt64("margin_r", 0)));
    ev.marginV = std::max(0, static_cast<int>(getInt64("margin_v", 0)));
    ev.effect = getStr("effect", "");
    ev.text = getStr("text", "");
    ev.dirty = true;
    return ev;
}

void pushStyleTable(lua_State* L, const core::AssStyle& st) {
    lua_newtable(L);
    lua_pushstring(L, "style");
    lua_setfield(L, -2, "class");
    lua_pushlstring(L, st.name.data(), st.name.size());
    lua_setfield(L, -2, "name");
    lua_pushlstring(L, st.fontName.data(), st.fontName.size());
    lua_setfield(L, -2, "fontname");
    lua_pushnumber(L, st.fontSize);
    lua_setfield(L, -2, "fontsize");

    const std::string c1 = st.primaryColor.toAssStyleString();
    const std::string c2 = st.secondaryColor.toAssStyleString();
    const std::string c3 = st.outlineColor.toAssStyleString();
    const std::string c4 = st.backColor.toAssStyleString();
    lua_pushlstring(L, c1.data(), c1.size()); lua_setfield(L, -2, "color1");
    lua_pushlstring(L, c2.data(), c2.size()); lua_setfield(L, -2, "color2");
    lua_pushlstring(L, c3.data(), c3.size()); lua_setfield(L, -2, "color3");
    lua_pushlstring(L, c4.data(), c4.size()); lua_setfield(L, -2, "color4");

    lua_pushboolean(L, st.bold ? 1 : 0);      lua_setfield(L, -2, "bold");
    lua_pushboolean(L, st.italic ? 1 : 0);    lua_setfield(L, -2, "italic");
    lua_pushboolean(L, st.underline ? 1 : 0); lua_setfield(L, -2, "underline");
    lua_pushboolean(L, st.strikeOut ? 1 : 0); lua_setfield(L, -2, "strikeout");
    lua_pushnumber(L, st.scaleX);             lua_setfield(L, -2, "scale_x");
    lua_pushnumber(L, st.scaleY);             lua_setfield(L, -2, "scale_y");
    lua_pushnumber(L, st.spacing);            lua_setfield(L, -2, "spacing");
    lua_pushnumber(L, st.angle);              lua_setfield(L, -2, "angle");
    lua_pushinteger(L, static_cast<lua_Integer>(st.borderStyle)); lua_setfield(L, -2, "borderstyle");
    lua_pushnumber(L, st.outline);            lua_setfield(L, -2, "outline");
    lua_pushnumber(L, st.shadow);             lua_setfield(L, -2, "shadow");
    lua_pushinteger(L, static_cast<lua_Integer>(st.alignment));   lua_setfield(L, -2, "align");
    lua_pushinteger(L, static_cast<lua_Integer>(st.marginL));     lua_setfield(L, -2, "margin_l");
    lua_pushinteger(L, static_cast<lua_Integer>(st.marginR));     lua_setfield(L, -2, "margin_r");
    lua_pushinteger(L, static_cast<lua_Integer>(st.marginV));     lua_setfield(L, -2, "margin_v");
}

core::AssStyle readStyleTable(lua_State* L, int idx) {
    core::AssStyle st;
    auto getStr = [&](const char* field, const std::string& def) -> std::string {
        lua_getfield(L, idx, field);
        std::string res = def;
        if (lua_isstring(L, -1)) {
            size_t len = 0;
            if (const char* s = lua_tolstring(L, -1, &len)) res.assign(s, len);
        }
        lua_pop(L, 1);
        return res;
    };
    auto getNum = [&](const char* field, double def) -> double {
        lua_getfield(L, idx, field);
        double res = def;
        if (lua_isnumber(L, -1)) {
            const double v = lua_tonumber(L, -1);
            if (std::isfinite(v)) res = v;
        }
        lua_pop(L, 1);
        return res;
    };
    auto getBool = [&](const char* field, bool def) -> bool {
        lua_getfield(L, idx, field);
        bool res = def;
        if (!lua_isnil(L, -1)) res = (lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
        return res;
    };

    st.name = getStr("name", "Default");
    st.fontName = getStr("fontname", "Arial");
    st.fontSize = std::clamp(getNum("fontsize", 48.0), 4.0, 600.0);
    if (const auto c1 = core::AssColor::parse(getStr("color1", "&H00FFFFFF"))) st.primaryColor = *c1;
    if (const auto c2 = core::AssColor::parse(getStr("color2", "&H000000FF"))) st.secondaryColor = *c2;
    if (const auto c3 = core::AssColor::parse(getStr("color3", "&H00000000"))) st.outlineColor = *c3;
    if (const auto c4 = core::AssColor::parse(getStr("color4", "&H80000000"))) st.backColor = *c4;
    st.bold = getBool("bold", false);
    st.italic = getBool("italic", false);
    st.underline = getBool("underline", false);
    st.strikeOut = getBool("strikeout", false);
    st.scaleX = std::clamp(getNum("scale_x", 100.0), 1.0, 1000.0);
    st.scaleY = std::clamp(getNum("scale_y", 100.0), 1.0, 1000.0);
    st.spacing = getNum("spacing", 0.0);
    st.angle = getNum("angle", 0.0);
    st.borderStyle = std::clamp(static_cast<int>(std::lround(getNum("borderstyle", 1.0))), 1, 3);
    st.outline = std::max(0.0, getNum("outline", 2.0));
    st.shadow = std::max(0.0, getNum("shadow", 2.0));
    st.alignment = std::clamp(static_cast<int>(std::lround(getNum("align", 2.0))), 1, 9);
    st.marginL = std::max(0, static_cast<int>(std::lround(getNum("margin_l", 20.0))));
    st.marginR = std::max(0, static_cast<int>(std::lround(getNum("margin_r", 20.0))));
    st.marginV = std::max(0, static_cast<int>(std::lround(getNum("margin_v", 20.0))));
    st.dirty = true;
    return st;
}

} // namespace

std::vector<LuaScriptTemplate> builtinLuaScriptTemplates() {
    return {
        LuaScriptTemplate{
            "anime_style_pack",
            "Anime Dialogue & OP/ED Style Pack",
            "Style",
            "Creates/updates crisp Fansub Dialogue, Signs, and OP_Romaji styles in [V4+ Styles] via Lua.",
            R"lua(script_name = "Anime Style Pack"
script_description = "Creates clean Dialogue, Signs, and OP_Romaji styles"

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
        fontname = "Trebuchet MS",
        fontsize = 54,
        color1 = takari.style_color(255, 255, 255, 0),
        color2 = takari.style_color(255, 194, 72, 0),
        color3 = takari.style_color(20, 24, 34, 0),
        color4 = takari.style_color(0, 0, 0, 128),
        bold = true,
        outline = 2.6,
        shadow = 1.4,
        align = 2,
        margin_l = 40, margin_r = 40, margin_v = 36
    })

    upsert_style({
        name = "OP_Romaji",
        fontname = "Segoe UI",
        fontsize = 44,
        color1 = takari.style_color(255, 210, 96, 0),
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
    aegisub.debug.out("Upserted Dialogue_Anime & OP_Romaji styles and styled " .. tostring(#selected) .. " selected line(s).")
end
)lua"
        },
        LuaScriptTemplate{
            "karaoke_wave_fx",
            "Karaoke Syllable Wave FX (Lua)",
            "Karaoke FX",
            "Generates smooth per-syllable sine-wave bounce & color sweep FX from timed \\k/\\kf lines.",
            R"lua(script_name = "Karaoke Syllable Wave FX"
script_description = "Per-syllable wave bounce with amber highlight"

function apply(subtitles, selected, styles)
    local targets = (#selected > 0) and selected or {}
    if #targets == 0 then
        for i = 1, #subtitles do targets[#targets + 1] = i end
    end

    local generated = 0
    local cx = play_res_x * 0.5
    local base_y = play_res_y * 0.89
    local hi = takari.color(255, 198, 72)
    local base = takari.color(240, 244, 255)
    local glow = takari.color(64, 156, 255)

    for _, idx in ipairs(targets) do
        local line = subtitles[idx]
        if line and not line.comment and #line.syllables >= 2 then
            line.comment = true
            line.effect = "karaoke"

            local total_w = 0
            local widths = {}
            for k, syl in ipairs(line.syllables) do
                local w = math.max(18, #syl.text * 22)
                widths[k] = w
                total_w = total_w + w
            end

            local cur_x = cx - total_w * 0.5
            for k, syl in ipairs(line.syllables) do
                local sx = cur_x + widths[k] * 0.5
                cur_x = cur_x + widths[k]
                if syl.text:match("%S") then
                    local t1 = syl.start_ms
                    local t_mid = syl.start_ms + math.max(30, math.floor((syl.end_ms - syl.start_ms) * 0.45))
                    local t2 = math.max(t_mid + 20, syl.end_ms)
                    local wave_y = base_y - math.sin(k * 0.7) * 8.0
                    local tags = string.format(
                        "{\\an5\\pos(%.1f,%.1f)\\fad(160,160)\\1c%s\\3c%s\\blur0.8" ..
                        "\\t(%d,%d,0.6,\\1c%s\\fscx118\\fscy118\\blur3.2)" ..
                        "\\t(%d,%d,1.2,\\fscx100\\fscy100\\blur0.8)}%s",
                        sx, wave_y, base, glow, t1, t_mid, hi, t_mid, t2, syl.text
                    )
                    subtitles[#subtitles + 1] = {
                        comment = false,
                        layer = line.layer + 2,
                        start_time = line.start_time,
                        end_time = line.end_time,
                        style = line.style,
                        actor = line.actor,
                        effect = "takari-fx",
                        text = tags
                    }
                    generated = generated + 1
                end
            end
        end
    end

    aegisub.set_undo_point("Lua: Karaoke Syllable Wave FX")
    aegisub.debug.out("Generated " .. tostring(generated) .. " karaoke syllable FX lines.")
end
)lua"
        },
        LuaScriptTemplate{
            "glow_bloom_styler",
            "Neon Bloom Dual-Layer Styler",
            "Style / FX",
            "Wraps selected subtitles with a blurred glowing underlay layer + sharp foreground.",
            R"lua(script_name = "Neon Bloom Dual-Layer Styler"
script_description = "Creates soft blurred glow layer behind selected subtitles"

function apply(subtitles, selected, styles)
    local glow_col = takari.color(72, 168, 255)
    local fg_col = takari.color(255, 255, 255)
    local count = 0

    for _, idx in ipairs(selected) do
        local line = subtitles[idx]
        if line and not line.comment then
            local glow_line = {
                comment = false,
                layer = math.max(0, line.layer),
                start_time = line.start_time,
                end_time = line.end_time,
                style = line.style,
                actor = line.actor,
                effect = "takari-lua-glow",
                text = string.format("{\\1c%s\\3c%s\\bord6\\shad0\\blur6\\1a&H60&\\3a&H50&}%s",
                                     glow_col, glow_col, line.plain_text)
            }
            line.layer = line.layer + 1
            line.text = string.format("{\\1c%s\\3c%s\\bord2\\blur0.5}%s", fg_col, glow_col, line.plain_text)
            subtitles[#subtitles + 1] = glow_line
            count = count + 1
        end
    end

    aegisub.set_undo_point("Lua: Neon Bloom Dual-Layer")
    aegisub.debug.out("Applied Neon Bloom to " .. tostring(count) .. " selected line(s).")
end
)lua"
        },
        LuaScriptTemplate{
            "smooth_pop_entrance",
            "Aegisub Macro: Smooth Pop-In Entrance",
            "Animation",
            "Aegisub Automation 4 compatible register_macro script adding eased scale pop + fade.",
            R"lua(script_name = "Smooth Pop-In Entrance"
script_description = "Adds smooth 82% -> 106% -> 100% eased scale pop to selected lines"

function pop_in_macro(subtitles, sel)
    local count = 0
    for _, i in ipairs(sel) do
        local line = subtitles[i]
        if line and not line.comment then
            local dur = math.max(200, line.end_time - line.start_time)
            local t1 = math.min(140, math.floor(dur * 0.25))
            local t2 = math.min(280, math.floor(dur * 0.45))
            line.text = string.format(
                "{\\fad(120,160)\\fscx82\\fscy82\\t(0,%d,0.5,\\fscx106\\fscy106)\\t(%d,%d,1.2,\\fscx100\\fscy100)}%s",
                t1, t1, t2, line.plain_text
            )
            count = count + 1
        end
    end
    aegisub.set_undo_point("Lua Macro: Smooth Pop-In")
    aegisub.debug.out("Animated " .. tostring(count) .. " line(s).")
end

aegisub.register_macro(script_name, script_description, pop_in_macro)
)lua"
        }
    };
}

LuaExecutionResult runLuaScript(
    core::AssDocument& doc,
    const std::vector<size_t>& selectedRows,
    int activeRow,
    std::string_view scriptSource
) {
    LuaExecutionResult result;
    lua_State* L = luaL_newstate();
    if (!L) {
        result.errorMessage = "Failed to allocate LuaJIT VM state.";
        return result;
    }

    RunContext ctx;
    lua_pushlightuserdata(L, &ctx);
    lua_setfield(L, LUA_REGISTRYINDEX, kCtxRegistryKey);

    // Open safe Lua 5.1 / LuaJIT standard libraries (no io/os/package file access)
    lua_pushcfunction(L, luaopen_base);
    lua_call(L, 0, 0);
    openSafeLib(L, LUA_TABLIBNAME, luaopen_table);
    openSafeLib(L, LUA_STRLIBNAME, luaopen_string);
    openSafeLib(L, LUA_MATHLIBNAME, luaopen_math);
    openSafeLib(L, LUA_BITLIBNAME, luaopen_bit);

    // Strip file-loading globals from base
    lua_pushnil(L); lua_setglobal(L, "dofile");
    lua_pushnil(L); lua_setglobal(L, "loadfile");

    // Redirect print() to output log
    lua_pushcfunction(L, luaDebugOut);
    lua_setglobal(L, "print");

    // Expose `aegisub` compatibility table
    lua_newtable(L);
    lua_pushcfunction(L, luaRegisterMacro);
    lua_setfield(L, -2, "register_macro");
    lua_pushcfunction(L, luaSetUndoPoint);
    lua_setfield(L, -2, "set_undo_point");
    lua_newtable(L);
    lua_pushcfunction(L, luaDebugOut);
    lua_setfield(L, -2, "out");
    lua_setfield(L, -2, "debug");
    lua_setglobal(L, "aegisub");

    // Expose `takari` helper library
    lua_newtable(L);
    lua_pushcfunction(L, luaTakariColor);
    lua_setfield(L, -2, "color");
    lua_pushcfunction(L, luaTakariStyleColor);
    lua_setfield(L, -2, "style_color");
    lua_pushcfunction(L, luaTakariEasing);
    lua_setfield(L, -2, "easing");
    lua_pushcfunction(L, luaTakariParseKaraoke);
    lua_setfield(L, -2, "parse_karaoke");
    lua_setglobal(L, "takari");

    // Expose PlayRes globals
    int playResX = 1920;
    int playResY = 1080;
    if (const auto sx = doc.scriptInfo("PlayResX")) {
        const int v = std::atoi(sx->c_str());
        if (v > 0) playResX = v;
    }
    if (const auto sy = doc.scriptInfo("PlayResY")) {
        const int v = std::atoi(sy->c_str());
        if (v > 0) playResY = v;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(playResX));
    lua_setglobal(L, "play_res_x");
    lua_pushinteger(L, static_cast<lua_Integer>(playResY));
    lua_setglobal(L, "play_res_y");

    // Push `subtitles` table (1-based)
    lua_newtable(L);
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        pushEventTable(L, doc.eventAt(i));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "subtitles");

    // Push `styles` table (1-based)
    lua_newtable(L);
    for (size_t i = 0; i < doc.styles().size(); ++i) {
        pushStyleTable(L, doc.styles()[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "styles");

    // Push `selected_lines` (1-based) & `active_line`
    lua_newtable(L);
    for (size_t i = 0; i < selectedRows.size(); ++i) {
        lua_pushinteger(L, static_cast<lua_Integer>(selectedRows[i] + 1));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "selected_lines");
    lua_pushinteger(L, static_cast<lua_Integer>(activeRow >= 0 ? activeRow + 1 : 0));
    lua_setglobal(L, "active_line");

    // Install instruction watchdog before running user script
    lua_sethook(L, &watchdogHook, LUA_MASKCOUNT, 50000);

    // 1. Load & execute top-level chunk
    if (luaL_loadbuffer(L, scriptSource.data(), scriptSource.size(), "takari_lua_script") != 0) {
        const char* err = lua_tostring(L, -1);
        result.errorMessage = err ? err : "Lua syntax error";
        lua_close(L);
        return result;
    }
    if (lua_pcall(L, 0, 0, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        result.errorMessage = err ? err : "Lua runtime error";
        result.outputLog = ctx.log.str();
        lua_close(L);
        return result;
    }

    // 2. If script registered an Aegisub macro, call macro(subtitles, selected_lines, active_line).
    //    Otherwise if script defined global `apply(subtitles, selected_lines, styles)`, invoke it.
    if (ctx.macroFuncRef != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, ctx.macroFuncRef);
        lua_getglobal(L, "subtitles");
        lua_getglobal(L, "selected_lines");
        lua_getglobal(L, "active_line");
        if (lua_pcall(L, 3, 0, 0) != 0) {
            const char* err = lua_tostring(L, -1);
            result.errorMessage = err ? err : "Lua macro runtime error";
            result.outputLog = ctx.log.str();
            lua_close(L);
            return result;
        }
    } else {
        lua_getglobal(L, "apply");
        if (lua_isfunction(L, -1)) {
            lua_getglobal(L, "subtitles");
            lua_getglobal(L, "selected_lines");
            lua_getglobal(L, "styles");
            if (lua_pcall(L, 3, 0, 0) != 0) {
                const char* err = lua_tostring(L, -1);
                result.errorMessage = err ? err : "Lua apply() runtime error";
                result.outputLog = ctx.log.str();
                lua_close(L);
                return result;
            }
        } else {
            lua_pop(L, 1);
        }
    }

    // 3. Sync `styles` table back into AssDocument
    const std::string beforeSerialized = doc.serialize();

    lua_getglobal(L, "styles");
    if (lua_istable(L, -1)) {
        const size_t newStyleCount = lua_objlen(L, -1);
        for (size_t i = 0; i < newStyleCount; ++i) {
            lua_rawgeti(L, -1, static_cast<int>(i + 1));
            if (lua_istable(L, -1)) {
                core::AssStyle parsed = readStyleTable(L, lua_gettop(L));
                if (!parsed.name.empty()) {
                    const int existingIdx = doc.findStyleIndex(parsed.name);
                    if (existingIdx >= 0) {
                        const auto& cur = doc.styles()[static_cast<size_t>(existingIdx)];
                        const auto styleFmt = core::AssStyle::defaultV4PlusFormat();
                        if (cur.serialize(styleFmt, true) != parsed.serialize(styleFmt, true)) {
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

    // 4. Sync `subtitles` table back into AssDocument
    lua_getglobal(L, "subtitles");
    if (lua_istable(L, -1)) {
        const size_t newLineCount = lua_objlen(L, -1);
        std::vector<core::AssEvent> nextEvents;
        nextEvents.reserve(newLineCount);
        for (size_t i = 0; i < newLineCount; ++i) {
            lua_rawgeti(L, -1, static_cast<int>(i + 1));
            if (lua_istable(L, -1)) {
                nextEvents.push_back(readEventTable(L, lua_gettop(L)));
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

    if (ctx.macroFuncRef != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, ctx.macroFuncRef);
    }
    lua_close(L);

    result.ok = true;
    result.changed = (doc.serialize() != beforeSerialized);
    result.outputLog = ctx.log.str();
    if (!ctx.undoDescription.empty()) {
        result.undoDescription = ctx.undoDescription;
    } else if (!ctx.macroName.empty()) {
        result.undoDescription = "Lua: " + ctx.macroName;
    } else {
        result.undoDescription = "Run Lua Style / FX Script";
    }
    return result;
}

} // namespace aegicut::automation

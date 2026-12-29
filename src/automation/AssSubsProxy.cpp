#include "automation/AssSubsProxy.hpp"

#include "core/AssColor.hpp"
#include "core/KaraokeEngine.hpp"
#include "core/OverrideTag.hpp"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>

namespace aegicut::automation {

namespace {

constexpr const char* kSubsMetatableName = "takari.aegisub.subs";

std::string toLowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string getTableString(lua_State* L, int idx, const char* field, const std::string& def) {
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
}

double getTableNumber(lua_State* L, int idx, const char* field, double def) {
    lua_getfield(L, idx, field);
    double res = def;
    if (lua_isnumber(L, -1)) {
        const double v = lua_tonumber(L, -1);
        if (std::isfinite(v)) {
            res = v;
        }
    }
    lua_pop(L, 1);
    return res;
}

int64_t getTableInt64(lua_State* L, int idx, const char* field, int64_t def) {
    lua_getfield(L, idx, field);
    int64_t res = def;
    if (lua_isnumber(L, -1)) {
        const double v = lua_tonumber(L, -1);
        if (std::isfinite(v)) {
            res = static_cast<int64_t>(std::llround(v));
        }
    }
    lua_pop(L, 1);
    return res;
}

bool getTableBool(lua_State* L, int idx, const char* field, bool def) {
    lua_getfield(L, idx, field);
    bool res = def;
    if (!lua_isnil(L, -1)) {
        if (lua_isboolean(L, -1)) {
            res = (lua_toboolean(L, -1) != 0);
        } else if (lua_isnumber(L, -1)) {
            res = (lua_tonumber(L, -1) != 0.0);
        }
    }
    lua_pop(L, 1);
    return res;
}

bool hasTableField(lua_State* L, int idx, const char* field) {
    lua_getfield(L, idx, field);
    const bool present = !lua_isnil(L, -1);
    lua_pop(L, 1);
    return present;
}

std::string formatStyleColorForAegisub(const core::AssColor& col, bool trailingAmp) {
    std::string s = col.toAssStyleString();
    if (trailingAmp && (s.empty() || s.back() != '&')) {
        s.push_back('&');
    }
    return s;
}

bool stylesEqual(const core::AssStyle& a, const core::AssStyle& b, bool isV4Plus) {
    const auto fmt = core::AssStyle::defaultV4PlusFormat();
    return a.serialize(fmt, isV4Plus) == b.serialize(fmt, isV4Plus);
}

bool eventsEqual(const core::AssEvent& a, const core::AssEvent& b) {
    return a.type == b.type && a.layer == b.layer && a.start == b.start && a.end == b.end &&
           a.style == b.style && a.actor == b.actor && a.marginL == b.marginL &&
           a.marginR == b.marginR && a.marginV == b.marginV && a.effect == b.effect &&
           a.text == b.text;
}

// Parses Aegisub-style karaoke syllables preserving raw tags and 0-based pre-tag slot.
struct ParsedAegiKaraokeSyl {
    int64_t durationMs{0};
    int64_t startMs{0};
    int64_t endMs{0};
    std::string tag;
    std::string text;
    std::string textStripped;
};

std::vector<ParsedAegiKaraokeSyl> parseAegisubKaraokeData(std::string_view rawText) {
    std::vector<ParsedAegiKaraokeSyl> out;

    // Index 0: empty pre-syllable slot matching Aegisub 3.2+ LuaAssFile::LuaParseKaraokeData
    out.push_back(ParsedAegiKaraokeSyl{0, 0, 0, "", "", ""});

    const auto rich = core::AssRichText::parse(rawText);
    bool hasAnyKaraokeTag = false;
    for (const auto& seg : rich.segments()) {
        if (!seg.isOverrideBlock) continue;
        for (const auto& tag : seg.tags) {
            if (!tag.isComment &&
                (tag.name == "k" || tag.name == "K" || tag.name == "kf" || tag.name == "ko" || tag.name == "kt")) {
                hasAnyKaraokeTag = true;
                break;
            }
        }
        if (hasAnyKaraokeTag) break;
    }

    if (!hasAnyKaraokeTag) {
        // Single plain syllable spanning full text (duration 0 if untimed)
        ParsedAegiKaraokeSyl syl;
        syl.text = std::string(rawText);
        syl.textStripped = rich.plainText();
        out.push_back(std::move(syl));
        return out;
    }

    int64_t cursorMs = 0;
    ParsedAegiKaraokeSyl current;
    bool startedFirstSyl = false;
    std::string leadingPrefix;

    auto flushCurrent = [&]() {
        if (!startedFirstSyl) return;
        current.textStripped = core::AssRichText::parse(current.text).plainText();
        out.push_back(std::move(current));
        current = ParsedAegiKaraokeSyl{};
    };

    for (const auto& seg : rich.segments()) {
        if (!seg.isOverrideBlock) {
            if (startedFirstSyl) {
                current.text += seg.text;
            } else {
                leadingPrefix += seg.text;
            }
            continue;
        }

        // Split override block around karaoke tags so non-karaoke tags stay attached cleanly
        std::string pendingTags;
        auto flushPendingTags = [&](std::string& dst) {
            if (!pendingTags.empty()) {
                dst += "{" + pendingTags + "}";
                pendingTags.clear();
            }
        };

        for (const auto& tag : seg.tags) {
            const bool isKt = !tag.isComment && tag.name == "kt";
            const bool isK = !tag.isComment &&
                             (tag.name == "k" || tag.name == "K" || tag.name == "kf" || tag.name == "ko");
            if (isKt) {
                if (startedFirstSyl) {
                    flushPendingTags(current.text);
                    flushCurrent();
                    startedFirstSyl = false;
                } else if (!leadingPrefix.empty()) {
                    flushPendingTags(leadingPrefix);
                    out[0].text += leadingPrefix;
                    out[0].textStripped = core::AssRichText::parse(out[0].text).plainText();
                    leadingPrefix.clear();
                } else {
                    flushPendingTags(leadingPrefix);
                }
                const int cs = std::max(0, std::atoi(tag.value.c_str()));
                cursorMs = static_cast<int64_t>(cs) * 10;
            } else if (isK) {
                if (startedFirstSyl) {
                    flushPendingTags(current.text);
                    flushCurrent();
                } else {
                    flushPendingTags(leadingPrefix);
                    if (!leadingPrefix.empty()) {
                        out[0].text += leadingPrefix;
                        out[0].textStripped = core::AssRichText::parse(out[0].text).plainText();
                        leadingPrefix.clear();
                    }
                    startedFirstSyl = true;
                }
                const int cs = std::max(0, std::atoi(tag.value.c_str()));
                const int64_t durMs = static_cast<int64_t>(cs) * 10;
                current.durationMs = durMs;
                current.startMs = cursorMs;
                current.endMs = cursorMs + durMs;
                current.tag = (tag.name == "K") ? "kf" : tag.name;
                cursorMs += durMs;
            } else {
                pendingTags += tag.serialize();
            }
        }

        if (startedFirstSyl) {
            flushPendingTags(current.text);
        } else {
            flushPendingTags(leadingPrefix);
        }
    }

    if (startedFirstSyl) {
        flushCurrent();
    } else if (!leadingPrefix.empty()) {
        // Standalone \kt without a following \k tag: emit single 0-duration syllable at cursorMs
        if (cursorMs > 0) {
            ParsedAegiKaraokeSyl syl;
            syl.durationMs = 0;
            syl.startMs = cursorMs;
            syl.endMs = cursorMs;
            syl.tag = "kt";
            syl.text = leadingPrefix;
            syl.textStripped = core::AssRichText::parse(leadingPrefix).plainText();
            out.push_back(std::move(syl));
        } else {
            out[0].text += leadingPrefix;
            out[0].textStripped = core::AssRichText::parse(out[0].text).plainText();
        }
    }

    return out;
}

} // namespace

AssSubsProxy::AssSubsProxy(core::AssDocument& doc, bool canModify)
    : m_doc(doc), m_canModify(canModify) {
    populateFromDocument();
}

void AssSubsProxy::populateFromDocument() {
    m_entries.clear();
    m_initialInfoCount = 0;
    m_initialStyleCount = 0;

    // 1. [Script Info] key/value entries (exact Aegisub 3.2+ ordering: info -> style -> dialogue)
    for (const auto& sec : m_doc.sections()) {
        if (toLowerAscii(sec.header) == "[script info]") {
            for (const auto& line : sec.lines) {
                if (line.kind == core::SectionLineKind::KeyValue) {
                    Entry e;
                    e.kind = EntryKind::Info;
                    e.section = sec.header;
                    e.infoKey = line.key;
                    e.infoValue = line.value;
                    m_entries.push_back(std::move(e));
                    ++m_initialInfoCount;
                }
            }
            break;
        }
    }

    // 2. [V4+ Styles] entries
    const std::string styleHeader = m_doc.isV4Plus() ? "[V4+ Styles]" : "[V4 Styles]";
    for (const auto& st : m_doc.styles()) {
        Entry e;
        e.kind = EntryKind::Style;
        e.section = styleHeader;
        e.style = st;
        m_entries.push_back(std::move(e));
        ++m_initialStyleCount;
    }

    // 3. [Events] entries
    for (size_t i = 0; i < m_doc.eventCount(); ++i) {
        Entry e;
        e.kind = EntryKind::Dialogue;
        e.section = "[Events]";
        e.event = m_doc.eventAt(i);
        e.originalEventIndex = static_cast<int>(i);
        m_entries.push_back(std::move(e));
    }
}

int AssSubsProxy::eventRowToSubsIndex(size_t eventRow) const noexcept {
    return static_cast<int>(m_initialInfoCount + m_initialStyleCount + eventRow + 1);
}

std::vector<int> AssSubsProxy::eventRowsToSubsIndices(const std::vector<size_t>& rows) const {
    std::vector<int> out;
    out.reserve(rows.size());
    for (const size_t r : rows) {
        out.push_back(eventRowToSubsIndex(r));
    }
    return out;
}

int AssSubsProxy::subsIndexToEventRow(int subsIndex) const noexcept {
    if (subsIndex <= 0 || static_cast<size_t>(subsIndex) > m_entries.size()) {
        return -1;
    }
    const size_t target = static_cast<size_t>(subsIndex - 1);
    if (m_entries[target].kind != EntryKind::Dialogue) {
        return -1;
    }
    int eventRow = 0;
    for (size_t i = 0; i < target; ++i) {
        if (m_entries[i].kind == EntryKind::Dialogue) {
            ++eventRow;
        }
    }
    return eventRow;
}

std::vector<size_t> AssSubsProxy::subsIndicesToEventRows(const std::vector<int>& subsIndices) const {
    std::vector<size_t> out;
    std::set<size_t> seen;
    for (const int idx : subsIndices) {
        const int r = subsIndexToEventRow(idx);
        if (r >= 0) {
            const size_t ur = static_cast<size_t>(r);
            if (seen.insert(ur).second) {
                out.push_back(ur);
            }
        }
    }
    return out;
}

void AssSubsProxy::pushStyleTable(lua_State* L, const core::AssStyle& st, bool aegisubColorTrailingAmp) {
    lua_newtable(L);
    lua_pushstring(L, "style");
    lua_setfield(L, -2, "class");
    lua_pushstring(L, "[V4+ Styles]");
    lua_setfield(L, -2, "section");
    lua_pushlstring(L, st.name.data(), st.name.size());
    lua_setfield(L, -2, "name");
    lua_pushlstring(L, st.fontName.data(), st.fontName.size());
    lua_setfield(L, -2, "fontname");
    lua_pushnumber(L, st.fontSize);
    lua_setfield(L, -2, "fontsize");

    const std::string c1 = formatStyleColorForAegisub(st.primaryColor, aegisubColorTrailingAmp);
    const std::string c2 = formatStyleColorForAegisub(st.secondaryColor, aegisubColorTrailingAmp);
    const std::string c3 = formatStyleColorForAegisub(st.outlineColor, aegisubColorTrailingAmp);
    const std::string c4 = formatStyleColorForAegisub(st.backColor, aegisubColorTrailingAmp);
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
    lua_pushinteger(L, static_cast<lua_Integer>(st.marginV));     lua_setfield(L, -2, "margin_t");
    lua_pushinteger(L, static_cast<lua_Integer>(st.marginV));     lua_setfield(L, -2, "margin_b");
    lua_pushinteger(L, static_cast<lua_Integer>(st.marginV));     lua_setfield(L, -2, "margin_v");
    lua_pushinteger(L, static_cast<lua_Integer>(st.encoding));    lua_setfield(L, -2, "encoding");
    lua_pushinteger(L, 2);                                        lua_setfield(L, -2, "relative_to");
}

core::AssStyle AssSubsProxy::readStyleTable(lua_State* L, int idx) {
    core::AssStyle st;
    st.name = getTableString(L, idx, "name", "Default");
    st.fontName = getTableString(L, idx, "fontname", "Arial");
    st.fontSize = std::clamp(getTableNumber(L, idx, "fontsize", 48.0), 4.0, 600.0);
    if (const auto c1 = core::AssColor::parse(getTableString(L, idx, "color1", "&H00FFFFFF"))) st.primaryColor = *c1;
    if (const auto c2 = core::AssColor::parse(getTableString(L, idx, "color2", "&H000000FF"))) st.secondaryColor = *c2;
    if (const auto c3 = core::AssColor::parse(getTableString(L, idx, "color3", "&H00000000"))) st.outlineColor = *c3;
    if (const auto c4 = core::AssColor::parse(getTableString(L, idx, "color4", "&H80000000"))) st.backColor = *c4;
    st.bold = getTableBool(L, idx, "bold", false);
    st.italic = getTableBool(L, idx, "italic", false);
    st.underline = getTableBool(L, idx, "underline", false);
    st.strikeOut = getTableBool(L, idx, "strikeout", false);
    st.scaleX = std::clamp(getTableNumber(L, idx, "scale_x", 100.0), 1.0, 1000.0);
    st.scaleY = std::clamp(getTableNumber(L, idx, "scale_y", 100.0), 1.0, 1000.0);
    st.spacing = getTableNumber(L, idx, "spacing", 0.0);
    st.angle = getTableNumber(L, idx, "angle", 0.0);
    st.borderStyle = std::clamp(static_cast<int>(std::lround(getTableNumber(L, idx, "borderstyle", 1.0))), 1, 3);
    st.outline = std::max(0.0, getTableNumber(L, idx, "outline", 2.0));
    st.shadow = std::max(0.0, getTableNumber(L, idx, "shadow", 2.0));
    st.alignment = std::clamp(static_cast<int>(std::lround(getTableNumber(L, idx, "align", 2.0))), 1, 9);
    st.marginL = std::max(0, static_cast<int>(std::lround(getTableNumber(L, idx, "margin_l", 20.0))));
    st.marginR = std::max(0, static_cast<int>(std::lround(getTableNumber(L, idx, "margin_r", 20.0))));
    if (hasTableField(L, idx, "margin_t")) {
        st.marginV = std::max(0, static_cast<int>(std::lround(getTableNumber(L, idx, "margin_t", 20.0))));
    } else if (hasTableField(L, idx, "margin_v")) {
        st.marginV = std::max(0, static_cast<int>(std::lround(getTableNumber(L, idx, "margin_v", 20.0))));
    } else if (hasTableField(L, idx, "margin_b")) {
        st.marginV = std::max(0, static_cast<int>(std::lround(getTableNumber(L, idx, "margin_b", 20.0))));
    }
    st.encoding = std::max(0, static_cast<int>(std::lround(getTableNumber(L, idx, "encoding", 1.0))));
    st.dirty = true;
    return st;
}

void AssSubsProxy::pushEventTable(lua_State* L, const core::AssEvent& ev, bool includeTakariExtras) {
    lua_newtable(L);
    lua_pushstring(L, "dialogue");
    lua_setfield(L, -2, "class");
    lua_pushstring(L, "[Events]");
    lua_setfield(L, -2, "section");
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
    lua_setfield(L, -2, "margin_t");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.marginV));
    lua_setfield(L, -2, "margin_b");
    lua_pushinteger(L, static_cast<lua_Integer>(ev.marginV));
    lua_setfield(L, -2, "margin_v");
    lua_pushlstring(L, ev.effect.data(), ev.effect.size());
    lua_setfield(L, -2, "effect");
    lua_pushlstring(L, ev.text.data(), ev.text.size());
    lua_setfield(L, -2, "text");

    lua_newtable(L);
    lua_setfield(L, -2, "extra");

    if (includeTakariExtras) {
        const std::string plain = ev.visibleText();
        lua_pushlstring(L, plain.data(), plain.size());
        lua_setfield(L, -2, "plain_text");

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
}

core::AssEvent AssSubsProxy::readEventTable(lua_State* L, int idx) {
    core::AssEvent ev;
    ev.type = getTableBool(L, idx, "comment", false) ? core::AssEventType::Comment : core::AssEventType::Dialogue;
    ev.layer = std::max(0, static_cast<int>(getTableInt64(L, idx, "layer", 0)));
    ev.start = core::AssTime(std::max<int64_t>(0, getTableInt64(L, idx, "start_time", 0)));
    ev.end = core::AssTime(std::max<int64_t>(ev.start.milliseconds(), getTableInt64(L, idx, "end_time", 0)));
    ev.style = getTableString(L, idx, "style", "Default");
    ev.actor = getTableString(L, idx, "actor", "");
    ev.marginL = std::max(0, static_cast<int>(getTableInt64(L, idx, "margin_l", 0)));
    ev.marginR = std::max(0, static_cast<int>(getTableInt64(L, idx, "margin_r", 0)));
    if (hasTableField(L, idx, "margin_t")) {
        ev.marginV = std::max(0, static_cast<int>(getTableInt64(L, idx, "margin_t", 0)));
    } else if (hasTableField(L, idx, "margin_v")) {
        ev.marginV = std::max(0, static_cast<int>(getTableInt64(L, idx, "margin_v", 0)));
    } else if (hasTableField(L, idx, "margin_b")) {
        ev.marginV = std::max(0, static_cast<int>(getTableInt64(L, idx, "margin_b", 0)));
    }
    ev.effect = getTableString(L, idx, "effect", "");
    ev.text = getTableString(L, idx, "text", "");
    ev.dirty = true;
    return ev;
}

void AssSubsProxy::pushEntryTable(lua_State* L, size_t zeroIdx) const {
    const Entry& e = m_entries[zeroIdx];
    switch (e.kind) {
        case EntryKind::Info: {
            lua_newtable(L);
            lua_pushstring(L, "info");
            lua_setfield(L, -2, "class");
            lua_pushlstring(L, e.section.data(), e.section.size());
            lua_setfield(L, -2, "section");
            lua_pushlstring(L, e.infoKey.data(), e.infoKey.size());
            lua_setfield(L, -2, "key");
            lua_pushlstring(L, e.infoValue.data(), e.infoValue.size());
            lua_setfield(L, -2, "value");
            const std::string raw = e.infoKey + ": " + e.infoValue;
            lua_pushlstring(L, raw.data(), raw.size());
            lua_setfield(L, -2, "raw");
            break;
        }
        case EntryKind::Style:
            pushStyleTable(L, e.style, true);
            break;
        case EntryKind::Dialogue:
            pushEventTable(L, e.event, true);
            break;
    }
}

AssSubsProxy::Entry AssSubsProxy::readEntryTable(lua_State* L, int idx) const {
    if (!lua_istable(L, idx)) {
        luaL_error(L, "Subtitle entry must be a table");
    }
    const int absIdx = (idx > 0) ? idx : (lua_gettop(L) + idx + 1);
    const std::string cls = toLowerAscii(getTableString(L, absIdx, "class", "dialogue"));

    Entry e;
    e.modified = true;
    if (cls == "info") {
        e.kind = EntryKind::Info;
        e.section = "[Script Info]";
        e.infoKey = getTableString(L, absIdx, "key", "");
        e.infoValue = getTableString(L, absIdx, "value", "");
    } else if (cls == "style") {
        e.kind = EntryKind::Style;
        e.section = m_doc.isV4Plus() ? "[V4+ Styles]" : "[V4 Styles]";
        e.style = readStyleTable(L, absIdx);
    } else if (cls == "dialogue") {
        e.kind = EntryKind::Dialogue;
        e.section = "[Events]";
        e.event = readEventTable(L, absIdx);
    } else {
        luaL_error(L, "Unsupported subtitle entry class: '%s'", cls.c_str());
    }
    return e;
}

AssSubsProxy* AssSubsProxy::checkSelf(lua_State* L, int idx) {
    auto** ud = static_cast<AssSubsProxy**>(luaL_checkudata(L, idx, kSubsMetatableName));
    if (!ud || !*ud) {
        luaL_error(L, "Invalid or expired subtitles object");
        return nullptr;
    }
    return *ud;
}

void AssSubsProxy::pushToLua(lua_State* L) {
    auto** ud = static_cast<AssSubsProxy**>(lua_newuserdata(L, sizeof(AssSubsProxy*)));
    *ud = this;

    if (luaL_newmetatable(L, kSubsMetatableName) != 0) {
        lua_pushcfunction(L, &AssSubsProxy::luaIndex);
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, &AssSubsProxy::luaNewIndex);
        lua_setfield(L, -2, "__newindex");
        lua_pushcfunction(L, &AssSubsProxy::luaLen);
        lua_setfield(L, -2, "__len");
        lua_pushcfunction(L, &AssSubsProxy::luaIPairs);
        lua_setfield(L, -2, "__ipairs");
    }
    lua_setmetatable(L, -2);
}

int AssSubsProxy::luaLen(lua_State* L) {
    const auto* self = checkSelf(L, 1);
    lua_pushinteger(L, static_cast<lua_Integer>(self->m_entries.size()));
    return 1;
}

int AssSubsProxy::luaIPairs(lua_State* L) {
    lua_pushvalue(L, 1);
    lua_pushcclosure(L, &AssSubsProxy::luaIterNext, 1);
    lua_pushnil(L);
    lua_pushinteger(L, 0);
    return 3;
}

int AssSubsProxy::luaIterNext(lua_State* L) {
    const auto* self = checkSelf(L, lua_upvalueindex(1));
    const lua_Integer prev = luaL_checkinteger(L, 2);
    if (prev < 0) {
        lua_pushnil(L);
        return 1;
    }
    const size_t nextZero = static_cast<size_t>(prev);
    if (nextZero >= self->m_entries.size()) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(nextZero + 1));
    self->pushEntryTable(L, nextZero);
    return 2;
}

int AssSubsProxy::luaIndex(lua_State* L) {
    auto* self = checkSelf(L, 1);
    const int keyType = lua_type(L, 2);

    if (keyType == LUA_TNUMBER) {
        const lua_Integer idx = lua_tointeger(L, 2);
        if (idx <= 0 || static_cast<size_t>(idx) > self->m_entries.size()) {
            lua_pushnil(L);
            return 1;
        }
        self->pushEntryTable(L, static_cast<size_t>(idx - 1));
        return 1;
    }

    if (keyType == LUA_TSTRING) {
        const char* key = lua_tostring(L, 2);
        if (!key) {
            lua_pushnil(L);
            return 1;
        }
        if (std::strcmp(key, "n") == 0) {
            lua_pushinteger(L, static_cast<lua_Integer>(self->m_entries.size()));
            return 1;
        }
        lua_pushvalue(L, 1); // upvalue 1 = subs userdata
        if (std::strcmp(key, "append") == 0) {
            lua_pushcclosure(L, &AssSubsProxy::luaAppend, 1);
            return 1;
        }
        if (std::strcmp(key, "insert") == 0) {
            lua_pushcclosure(L, &AssSubsProxy::luaInsert, 1);
            return 1;
        }
        if (std::strcmp(key, "delete") == 0) {
            lua_pushcclosure(L, &AssSubsProxy::luaDelete, 1);
            return 1;
        }
        if (std::strcmp(key, "deleterange") == 0) {
            lua_pushcclosure(L, &AssSubsProxy::luaDeleteRange, 1);
            return 1;
        }
        if (std::strcmp(key, "script_resolution") == 0) {
            lua_pushcclosure(L, &AssSubsProxy::luaScriptResolution, 1);
            return 1;
        }
        lua_pop(L, 1);
        return luaL_error(L, "Invalid field '%s' on subtitles object", key);
    }

    return luaL_error(L, "Cannot index subtitles object with type '%s'", lua_typename(L, keyType));
}

int AssSubsProxy::luaNewIndex(lua_State* L) {
    auto* self = checkSelf(L, 1);
    if (!self->m_canModify) {
        return luaL_error(L, "Attempt to modify subtitles in a read-only context");
    }

    const lua_Integer idx = luaL_checkinteger(L, 2);
    if (lua_isnil(L, 3)) {
        if (idx <= 0 || static_cast<size_t>(idx) > self->m_entries.size()) {
            return luaL_error(L, "Out of range subtitle index for delete: %d", static_cast<int>(idx));
        }
        self->deleteIndices({static_cast<size_t>(idx - 1)});
        return 0;
    }

    Entry entry = self->readEntryTable(L, 3);
    if (idx == 0) {
        self->appendEntry(std::move(entry));
        return 0;
    }
    if (idx < 0) {
        const size_t pos = static_cast<size_t>(-idx);
        if (pos == 0 || pos > self->m_entries.size() + 1) {
            return luaL_error(L, "Out of range subtitle index for insert: %d", static_cast<int>(idx));
        }
        std::vector<Entry> single;
        single.push_back(std::move(entry));
        self->insertEntries(pos - 1, std::move(single));
        return 0;
    }

    const size_t zeroIdx = static_cast<size_t>(idx - 1);
    if (zeroIdx == self->m_entries.size()) {
        // Convenience: allow subs[#subs + 1] = line
        self->appendEntry(std::move(entry));
        return 0;
    }
    if (zeroIdx > self->m_entries.size()) {
        return luaL_error(L, "Out of range subtitle index: %d", static_cast<int>(idx));
    }

    const EntryKind oldKind = self->m_entries[zeroIdx].kind;
    if (oldKind == EntryKind::Info || entry.kind == EntryKind::Info) self->m_infoDirty = true;
    if (oldKind == EntryKind::Style || entry.kind == EntryKind::Style) self->m_stylesDirty = true;
    if (oldKind == EntryKind::Dialogue || entry.kind == EntryKind::Dialogue) self->m_eventsDirty = true;

    entry.originalEventIndex = self->m_entries[zeroIdx].originalEventIndex;
    self->m_entries[zeroIdx] = std::move(entry);
    self->m_dirty = true;
    return 0;
}

void AssSubsProxy::appendEntry(Entry entry) {
    if (entry.kind == EntryKind::Info) m_infoDirty = true;
    else if (entry.kind == EntryKind::Style) m_stylesDirty = true;
    else m_eventsDirty = true;

    // Insert at the end of its matching section group (exact Aegisub semantics)
    size_t insertPos = m_entries.size();
    for (size_t i = m_entries.size(); i > 0; --i) {
        if (m_entries[i - 1].kind == entry.kind) {
            insertPos = i;
            break;
        }
    }
    m_entries.insert(m_entries.begin() + static_cast<std::ptrdiff_t>(insertPos), std::move(entry));
    m_dirty = true;
}

void AssSubsProxy::insertEntries(size_t zeroPos, std::vector<Entry> entries) {
    for (const auto& e : entries) {
        if (e.kind == EntryKind::Info) m_infoDirty = true;
        else if (e.kind == EntryKind::Style) m_stylesDirty = true;
        else m_eventsDirty = true;
    }
    const size_t clamped = std::min(zeroPos, m_entries.size());
    m_entries.insert(
        m_entries.begin() + static_cast<std::ptrdiff_t>(clamped),
        std::make_move_iterator(entries.begin()),
        std::make_move_iterator(entries.end())
    );
    m_dirty = true;
}

void AssSubsProxy::deleteIndices(std::vector<size_t> zeroIndices) {
    if (zeroIndices.empty()) return;
    std::sort(zeroIndices.begin(), zeroIndices.end());
    zeroIndices.erase(std::unique(zeroIndices.begin(), zeroIndices.end()), zeroIndices.end());

    size_t delPtr = 0;
    size_t writePtr = 0;
    for (size_t i = 0; i < m_entries.size(); ++i) {
        if (delPtr < zeroIndices.size() && zeroIndices[delPtr] == i) {
            const EntryKind k = m_entries[i].kind;
            if (k == EntryKind::Info) m_infoDirty = true;
            else if (k == EntryKind::Style) m_stylesDirty = true;
            else m_eventsDirty = true;
            ++delPtr;
        } else {
            if (writePtr != i) {
                m_entries[writePtr] = std::move(m_entries[i]);
            }
            ++writePtr;
        }
    }
    m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(writePtr), m_entries.end());
    m_dirty = true;
}

void AssSubsProxy::deleteRange(size_t zeroStart, size_t zeroEndExclusive) {
    if (zeroStart >= zeroEndExclusive || zeroStart >= m_entries.size()) return;
    const size_t endClamped = std::min(zeroEndExclusive, m_entries.size());
    for (size_t i = zeroStart; i < endClamped; ++i) {
        const EntryKind k = m_entries[i].kind;
        if (k == EntryKind::Info) m_infoDirty = true;
        else if (k == EntryKind::Style) m_stylesDirty = true;
        else m_eventsDirty = true;
    }
    m_entries.erase(
        m_entries.begin() + static_cast<std::ptrdiff_t>(zeroStart),
        m_entries.begin() + static_cast<std::ptrdiff_t>(endClamped)
    );
    m_dirty = true;
}

int AssSubsProxy::luaAppend(lua_State* L) {
    auto* self = checkSelf(L, lua_upvalueindex(1));
    if (!self->m_canModify) {
        return luaL_error(L, "Attempt to modify subtitles in a read-only context");
    }
    const int n = lua_gettop(L);
    // Support both subs.append(line1, ...) and subs:append(line1, ...)
    const int startArg = (n >= 1 && lua_touserdata(L, 1) != nullptr) ? 2 : 1;
    for (int i = startArg; i <= n; ++i) {
        self->appendEntry(self->readEntryTable(L, i));
    }
    return 0;
}

int AssSubsProxy::luaInsert(lua_State* L) {
    auto* self = checkSelf(L, lua_upvalueindex(1));
    if (!self->m_canModify) {
        return luaL_error(L, "Attempt to modify subtitles in a read-only context");
    }
    const int n = lua_gettop(L);
    const int startArg = (n >= 1 && lua_touserdata(L, 1) != nullptr) ? 2 : 1;
    if (n < startArg) {
        return luaL_error(L, "subs.insert expects at least an index");
    }
    const lua_Integer before = luaL_checkinteger(L, startArg);
    if (before <= 0 || static_cast<size_t>(before) > self->m_entries.size() + 1) {
        return luaL_error(L, "subs.insert index out of range: %d", static_cast<int>(before));
    }
    if (static_cast<size_t>(before) == self->m_entries.size() + 1) {
        for (int i = startArg + 1; i <= n; ++i) {
            self->appendEntry(self->readEntryTable(L, i));
        }
        return 0;
    }
    std::vector<Entry> toInsert;
    toInsert.reserve(static_cast<size_t>(std::max(0, n - startArg)));
    for (int i = startArg + 1; i <= n; ++i) {
        toInsert.push_back(self->readEntryTable(L, i));
    }
    self->insertEntries(static_cast<size_t>(before - 1), std::move(toInsert));
    return 0;
}

int AssSubsProxy::luaDelete(lua_State* L) {
    auto* self = checkSelf(L, lua_upvalueindex(1));
    if (!self->m_canModify) {
        return luaL_error(L, "Attempt to modify subtitles in a read-only context");
    }
    const int n = lua_gettop(L);
    const int startArg = (n >= 1 && lua_touserdata(L, 1) != nullptr) ? 2 : 1;
    if (n < startArg) return 0;

    std::vector<size_t> zeroIndices;
    if (n == startArg && lua_istable(L, startArg)) {
        const size_t len = lua_objlen(L, startArg);
        zeroIndices.reserve(len);
        for (size_t i = 1; i <= len; ++i) {
            lua_rawgeti(L, startArg, static_cast<int>(i));
            const lua_Integer idx = luaL_checkinteger(L, -1);
            lua_pop(L, 1);
            if (idx <= 0 || static_cast<size_t>(idx) > self->m_entries.size()) {
                return luaL_error(L, "subs.delete index out of range: %d", static_cast<int>(idx));
            }
            zeroIndices.push_back(static_cast<size_t>(idx - 1));
        }
    } else {
        zeroIndices.reserve(static_cast<size_t>(std::max(0, n - startArg)) + 1u);
        for (int i = startArg; i <= n; ++i) {
            const lua_Integer idx = luaL_checkinteger(L, i);
            if (idx <= 0 || static_cast<size_t>(idx) > self->m_entries.size()) {
                return luaL_error(L, "subs.delete index out of range: %d", static_cast<int>(idx));
            }
            zeroIndices.push_back(static_cast<size_t>(idx - 1));
        }
    }
    self->deleteIndices(std::move(zeroIndices));
    return 0;
}

int AssSubsProxy::luaDeleteRange(lua_State* L) {
    auto* self = checkSelf(L, lua_upvalueindex(1));
    if (!self->m_canModify) {
        return luaL_error(L, "Attempt to modify subtitles in a read-only context");
    }
    const int n = lua_gettop(L);
    const int startArg = (n >= 1 && lua_touserdata(L, 1) != nullptr) ? 2 : 1;
    const lua_Integer a = luaL_checkinteger(L, startArg);
    const lua_Integer b = luaL_checkinteger(L, startArg + 1);
    if (b < a || b <= 0) return 0;
    const size_t zeroStart = static_cast<size_t>(std::max<lua_Integer>(1, a) - 1);
    const size_t zeroEnd = static_cast<size_t>(b);
    self->deleteRange(zeroStart, zeroEnd);
    return 0;
}

int AssSubsProxy::luaScriptResolution(lua_State* L) {
    const auto* self = checkSelf(L, lua_upvalueindex(1));
    int rx = 0;
    int ry = 0;
    for (const auto& e : self->m_entries) {
        if (e.kind == EntryKind::Info) {
            const std::string k = toLowerAscii(e.infoKey);
            if (k == "playresx") rx = std::atoi(e.infoValue.c_str());
            else if (k == "playresy") ry = std::atoi(e.infoValue.c_str());
        }
    }
    if (rx <= 0 && ry <= 0) {
        rx = 384;
        ry = 288;
    } else if (rx <= 0) {
        rx = (ry == 1024) ? 1280 : (ry * 4 / 3);
    } else if (ry <= 0) {
        ry = (rx == 1280) ? 1024 : (rx * 3 / 4);
    }
    lua_pushinteger(L, static_cast<lua_Integer>(rx));
    lua_pushinteger(L, static_cast<lua_Integer>(ry));
    return 2;
}

int AssSubsProxy::luaParseKaraokeData(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const std::string text = getTableString(L, 1, "text", "");
    const auto syls = parseAegisubKaraokeData(text);

    lua_newtable(L);
    for (size_t i = 0; i < syls.size(); ++i) {
        lua_newtable(L);
        lua_pushinteger(L, static_cast<lua_Integer>(syls[i].durationMs));
        lua_setfield(L, -2, "duration");
        lua_pushinteger(L, static_cast<lua_Integer>(syls[i].startMs));
        lua_setfield(L, -2, "start_time");
        lua_pushinteger(L, static_cast<lua_Integer>(syls[i].endMs));
        lua_setfield(L, -2, "end_time");
        lua_pushlstring(L, syls[i].tag.data(), syls[i].tag.size());
        lua_setfield(L, -2, "tag");
        lua_pushlstring(L, syls[i].text.data(), syls[i].text.size());
        lua_setfield(L, -2, "text");
        lua_pushlstring(L, syls[i].textStripped.data(), syls[i].textStripped.size());
        lua_setfield(L, -2, "text_stripped");
        lua_rawseti(L, -2, static_cast<int>(i)); // 0-based!
    }
    return 1;
}

AssSubsProxy::CommitStats AssSubsProxy::commitToDocument() {
    CommitStats stats;
    if (!m_dirty) {
        return stats;
    }

    const std::string beforeSerialized = m_doc.serialize();

    // 1. Apply [Script Info] mutations if modified
    if (m_infoDirty) {
        for (const auto& e : m_entries) {
            if (e.kind == EntryKind::Info && !e.infoKey.empty()) {
                const auto existing = m_doc.scriptInfo(e.infoKey);
                if (!existing || *existing != e.infoValue) {
                    m_doc.setScriptInfo(e.infoKey, e.infoValue);
                }
            }
        }
    }

    // 2. Apply [V4+ Styles] mutations if modified
    if (m_stylesDirty) {
        std::vector<core::AssStyle> nextStyles;
        for (const auto& e : m_entries) {
            if (e.kind == EntryKind::Style && !e.style.name.empty()) {
                nextStyles.push_back(e.style);
            }
        }
        const bool isV4Plus = m_doc.isV4Plus();
        const size_t oldCount = m_doc.styles().size();
        const size_t common = std::min(oldCount, nextStyles.size());
        for (size_t i = 0; i < common; ++i) {
            if (!stylesEqual(m_doc.styles()[i], nextStyles[i], isV4Plus)) {
                m_doc.setStyle(i, nextStyles[i]);
                ++stats.stylesModified;
            }
        }
        if (nextStyles.size() > oldCount) {
            for (size_t i = oldCount; i < nextStyles.size(); ++i) {
                m_doc.addStyle(nextStyles[i]);
                ++stats.stylesModified;
            }
        } else if (nextStyles.size() < oldCount) {
            for (size_t i = oldCount; i-- > nextStyles.size();) {
                m_doc.removeStyle(i);
                ++stats.stylesModified;
            }
        }
    }

    // 3. Apply [Events] mutations in one clean pass
    if (m_eventsDirty) {
        std::vector<core::AssEvent> nextEvents;
        nextEvents.reserve(m_entries.size());
        for (const auto& e : m_entries) {
            if (e.kind == EntryKind::Dialogue) {
                nextEvents.push_back(e.event);
            }
        }

        const size_t oldCount = m_doc.eventCount();
        const size_t common = std::min(oldCount, nextEvents.size());
        for (size_t i = 0; i < common; ++i) {
            if (!eventsEqual(m_doc.eventAt(i), nextEvents[i])) {
                m_doc.setEvent(i, nextEvents[i]);
                ++stats.linesModified;
            }
        }
        if (nextEvents.size() > oldCount) {
            for (size_t i = oldCount; i < nextEvents.size(); ++i) {
                m_doc.insertEvent(m_doc.eventCount(), nextEvents[i]);
                ++stats.linesModified;
            }
        } else if (nextEvents.size() < oldCount) {
            for (size_t i = oldCount; i-- > nextEvents.size();) {
                m_doc.removeEvent(i);
                ++stats.linesModified;
            }
        }
    }

    stats.changed = (m_doc.serialize() != beforeSerialized);
    return stats;
}

} // namespace aegicut::automation

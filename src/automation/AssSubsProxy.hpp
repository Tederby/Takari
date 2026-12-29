#pragma once

#include "core/AssDocument.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

struct lua_State;

namespace aegicut::automation {

// Full Aegisub Automation 4 `subs` userdata object wrapping core::AssDocument.
// Exposes linear 1-based indexing across [Script Info] ("info"), [V4+ Styles] ("style"),
// and [Events] ("dialogue"), supporting:
//   #subs, subs.n, subs[i], subs[i] = line, subs[i] = nil, subs[0] = line, subs[-i] = line,
//   subs.append(...), subs.insert(i, ...), subs.delete(...), subs.deleterange(a, b),
//   subs.script_resolution(), and ipairs(subs).
//
// Mutations are staged in-memory and committed in a single O(N) lossless batch pass back
// into core::AssDocument (preserving untouched sections, BOM, CRLF/LF, [Fonts], [Graphics],
// [Aegisub Project Garbage], and [Aegisub Extradata]).
class AssSubsProxy {
public:
    enum class EntryKind {
        Info,
        Style,
        Dialogue
    };

    struct Entry {
        EntryKind kind{EntryKind::Dialogue};
        std::string section;
        std::string infoKey;
        std::string infoValue;
        core::AssStyle style;
        core::AssEvent event;
        int originalEventIndex{-1}; // Tracks original event row for selection mapping
        bool modified{false};
    };

    explicit AssSubsProxy(core::AssDocument& doc, bool canModify = true);

    // Pushes a userdata pointing to this proxy onto the Lua stack with full metatable.
    void pushToLua(lua_State* L);

    // Maps Takari 0-based event rows to 1-based Aegisub `subs` indices (info + styles + row + 1).
    [[nodiscard]] int eventRowToSubsIndex(size_t eventRow) const noexcept;
    [[nodiscard]] std::vector<int> eventRowsToSubsIndices(const std::vector<size_t>& rows) const;

    // Maps 1-based Aegisub `subs` indices back to 0-based event rows (ignoring non-dialogue indices).
    [[nodiscard]] int subsIndexToEventRow(int subsIndex) const noexcept;
    [[nodiscard]] std::vector<size_t> subsIndicesToEventRows(const std::vector<int>& subsIndices) const;

    // Commits staged mutations back into `core::AssDocument` in one lossless batch pass.
    struct CommitStats {
        bool changed{false};
        size_t stylesModified{0};
        size_t linesModified{0};
    };
    [[nodiscard]] CommitStats commitToDocument();

    [[nodiscard]] bool isModified() const noexcept { return m_dirty; }
    [[nodiscard]] size_t size() const noexcept { return m_entries.size(); }
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return m_entries; }

    // Shared Lua table conversion helpers (reused by LuaScriptEngine for text_extents / parse_karaoke_data)
    static void pushStyleTable(lua_State* L, const core::AssStyle& st, bool aegisubColorTrailingAmp = true);
    static core::AssStyle readStyleTable(lua_State* L, int idx);
    static void pushEventTable(lua_State* L, const core::AssEvent& ev, bool includeTakariExtras = true);
    static core::AssEvent readEventTable(lua_State* L, int idx);

    // Aegisub-compatible aegisub.parse_karaoke_data(line) implementation
    static int luaParseKaraokeData(lua_State* L);

private:
    void populateFromDocument();
    void pushEntryTable(lua_State* L, size_t zeroIdx) const;
    Entry readEntryTable(lua_State* L, int idx) const;

    static AssSubsProxy* checkSelf(lua_State* L, int idx);
    static int luaIndex(lua_State* L);
    static int luaNewIndex(lua_State* L);
    static int luaLen(lua_State* L);
    static int luaIPairs(lua_State* L);
    static int luaIterNext(lua_State* L);
    static int luaAppend(lua_State* L);
    static int luaInsert(lua_State* L);
    static int luaDelete(lua_State* L);
    static int luaDeleteRange(lua_State* L);
    static int luaScriptResolution(lua_State* L);

    void appendEntry(Entry entry);
    void insertEntries(size_t zeroPos, std::vector<Entry> entries);
    void deleteIndices(std::vector<size_t> zeroIndices);
    void deleteRange(size_t zeroStart, size_t zeroEndExclusive);

    core::AssDocument& m_doc;
    bool m_canModify{true};
    bool m_dirty{false};
    bool m_infoDirty{false};
    bool m_stylesDirty{false};
    bool m_eventsDirty{false};
    size_t m_initialInfoCount{0};
    size_t m_initialStyleCount{0};
    std::vector<Entry> m_entries;
};

} // namespace aegicut::automation

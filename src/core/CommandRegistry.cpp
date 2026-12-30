#include "core/CommandRegistry.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <utility>

namespace aegicut::core {

namespace {

void appendJsonEscaped(std::string& out, std::string_view input) {
    out.push_back('"');
    for (const char ch : input) {
        const auto uch = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (uch < 0x20u) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kHex[(uch >> 4u) & 0x0Fu]);
                    out.push_back(kHex[uch & 0x0Fu]);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
}

class JsonCursor {
public:
    explicit JsonCursor(std::string_view src) noexcept : m_src(src) {}

    void skipWs() noexcept {
        while (m_pos < m_src.size() && std::isspace(static_cast<unsigned char>(m_src[m_pos]))) {
            ++m_pos;
        }
    }

    [[nodiscard]] bool eof() const noexcept { return m_pos >= m_src.size(); }

    [[nodiscard]] char peek() const noexcept {
        return m_pos < m_src.size() ? m_src[m_pos] : '\0';
    }

    bool consume(char expected) noexcept {
        skipWs();
        if (m_pos < m_src.size() && m_src[m_pos] == expected) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool parseHex4(uint32_t& outVal) noexcept {
        if (m_pos + 4 > m_src.size()) {
            return false;
        }
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_src[m_pos + static_cast<size_t>(i)];
            val <<= 4u;
            if (c >= '0' && c <= '9') {
                val |= static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                val |= static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                val |= static_cast<uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        m_pos += 4;
        outVal = val;
        return true;
    }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parseString(std::string& out, std::string* errorOut) {
        skipWs();
        if (eof() || m_src[m_pos] != '"') {
            if (errorOut) *errorOut = "Expected '\"' while parsing JSON string";
            return false;
        }
        ++m_pos;
        out.clear();
        while (m_pos < m_src.size()) {
            const char c = m_src[m_pos++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (m_pos >= m_src.size()) {
                    if (errorOut) *errorOut = "Unterminated escape sequence in JSON string";
                    return false;
                }
                const char esc = m_src[m_pos++];
                switch (esc) {
                    case '"':  out.push_back('"');  break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/');  break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(cp)) {
                            if (errorOut) *errorOut = "Invalid \\u escape sequence";
                            return false;
                        }
                        if (cp >= 0xD800u && cp <= 0xDBFFu &&
                            m_pos + 2 <= m_src.size() &&
                            m_src[m_pos] == '\\' && m_src[m_pos + 1] == 'u') {
                            m_pos += 2;
                            uint32_t low = 0;
                            if (!parseHex4(low) || low < 0xDC00u || low > 0xDFFFu) {
                                if (errorOut) *errorOut = "Invalid UTF-16 surrogate pair";
                                return false;
                            }
                            cp = 0x10000u + (((cp - 0xD800u) << 10u) | (low - 0xDC00u));
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default:
                        if (errorOut) *errorOut = "Unsupported JSON escape sequence";
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        if (errorOut) *errorOut = "Unterminated JSON string";
        return false;
    }

    bool skipValue(std::string* errorOut) {
        skipWs();
        if (eof()) {
            if (errorOut) *errorOut = "Unexpected end of JSON";
            return false;
        }
        const char c = peek();
        if (c == '"') {
            std::string dummy;
            return parseString(dummy, errorOut);
        }
        if (c == '{') {
            ++m_pos;
            skipWs();
            if (peek() == '}') {
                ++m_pos;
                return true;
            }
            while (true) {
                std::string k;
                if (!parseString(k, errorOut)) return false;
                if (!consume(':')) {
                    if (errorOut) *errorOut = "Expected ':' in JSON object";
                    return false;
                }
                if (!skipValue(errorOut)) return false;
                skipWs();
                if (peek() == ',') {
                    ++m_pos;
                    continue;
                }
                if (peek() == '}') {
                    ++m_pos;
                    return true;
                }
                if (errorOut) *errorOut = "Expected ',' or '}' in JSON object";
                return false;
            }
        }
        if (c == '[') {
            ++m_pos;
            skipWs();
            if (peek() == ']') {
                ++m_pos;
                return true;
            }
            while (true) {
                if (!skipValue(errorOut)) return false;
                skipWs();
                if (peek() == ',') {
                    ++m_pos;
                    continue;
                }
                if (peek() == ']') {
                    ++m_pos;
                    return true;
                }
                if (errorOut) *errorOut = "Expected ',' or ']' in JSON array";
                return false;
            }
        }
        // Number, bool, null
        while (m_pos < m_src.size()) {
            const char ch = m_src[m_pos];
            if (std::isspace(static_cast<unsigned char>(ch)) || ch == ',' || ch == '}' || ch == ']') {
                break;
            }
            ++m_pos;
        }
        return true;
    }

    bool parseStringMap(std::vector<std::pair<std::string, std::string>>& outPairs, std::string* errorOut) {
        if (!consume('{')) {
            if (errorOut) *errorOut = "Expected '{' for keymap JSON object";
            return false;
        }
        skipWs();
        if (peek() == '}') {
            ++m_pos;
            return true;
        }
        while (true) {
            std::string key;
            if (!parseString(key, errorOut)) return false;
            if (!consume(':')) {
                if (errorOut) *errorOut = "Expected ':' after JSON key";
                return false;
            }
            std::string val;
            if (!parseString(val, errorOut)) return false;
            outPairs.emplace_back(std::move(key), std::move(val));
            skipWs();
            if (peek() == ',') {
                ++m_pos;
                continue;
            }
            if (peek() == '}') {
                ++m_pos;
                return true;
            }
            if (errorOut) *errorOut = "Expected ',' or '}' in keymap JSON object";
            return false;
        }
    }

private:
    std::string_view m_src;
    size_t m_pos{0};
};

} // namespace

bool CommandRegistry::registerCommand(CommandDescriptor desc) {
    if (desc.id.empty()) {
        return false;
    }
    if (desc.activeShortcut.empty()) {
        desc.activeShortcut = desc.defaultShortcut;
    }
    if (auto* existing = findCommand(desc.id)) {
        *existing = std::move(desc);
        return true;
    }
    m_commands.push_back(std::move(desc));
    return true;
}

bool CommandRegistry::removeCommand(std::string_view id) {
    const auto it = std::find_if(m_commands.begin(), m_commands.end(),
                                 [id](const CommandDescriptor& c) { return c.id == id; });
    if (it == m_commands.end()) {
        return false;
    }
    m_commands.erase(it);
    return true;
}

void CommandRegistry::clear() noexcept {
    m_commands.clear();
}

const CommandDescriptor* CommandRegistry::findCommand(std::string_view id) const noexcept {
    const auto it = std::find_if(m_commands.begin(), m_commands.end(),
                                 [id](const CommandDescriptor& c) { return c.id == id; });
    return (it == m_commands.end()) ? nullptr : &(*it);
}

CommandDescriptor* CommandRegistry::findCommand(std::string_view id) noexcept {
    const auto it = std::find_if(m_commands.begin(), m_commands.end(),
                                 [id](const CommandDescriptor& c) { return c.id == id; });
    return (it == m_commands.end()) ? nullptr : &(*it);
}

bool CommandRegistry::setShortcut(std::string_view id, std::string_view shortcut) {
    auto* cmd = findCommand(id);
    if (!cmd) {
        return false;
    }
    cmd->activeShortcut = std::string(shortcut);
    return true;
}

bool CommandRegistry::setEnabled(std::string_view id, bool enabled) {
    auto* cmd = findCommand(id);
    if (!cmd) {
        return false;
    }
    cmd->enabled = enabled;
    return true;
}

void CommandRegistry::resetShortcuts() {
    for (auto& cmd : m_commands) {
        cmd.activeShortcut = cmd.defaultShortcut;
    }
}

std::string CommandRegistry::exportKeymapJson() const {
    std::string out;
    out.reserve(64 + m_commands.size() * 48);
    out += "{\n  \"version\": 1,\n  \"keymap\": {\n";
    for (size_t i = 0; i < m_commands.size(); ++i) {
        out += "    ";
        appendJsonEscaped(out, m_commands[i].id);
        out += ": ";
        appendJsonEscaped(out, m_commands[i].activeShortcut);
        if (i + 1 < m_commands.size()) {
            out.push_back(',');
        }
        out.push_back('\n');
    }
    out += "  }\n}\n";
    return out;
}

bool CommandRegistry::importKeymapJson(std::string_view json, std::string* errorOut) {
    JsonCursor cur(json);
    if (!cur.consume('{')) {
        if (errorOut) *errorOut = "Expected top-level '{' in keymap JSON";
        return false;
    }
    cur.skipWs();
    if (cur.peek() == '}') {
        return true;
    }

    std::vector<std::pair<std::string, std::string>> pairs;
    while (true) {
        std::string key;
        if (!cur.parseString(key, errorOut)) {
            return false;
        }
        if (!cur.consume(':')) {
            if (errorOut) *errorOut = "Expected ':' after top-level JSON key";
            return false;
        }
        cur.skipWs();
        if (key == "keymap" && cur.peek() == '{') {
            if (!cur.parseStringMap(pairs, errorOut)) {
                return false;
            }
        } else if (cur.peek() == '"') {
            std::string val;
            if (!cur.parseString(val, errorOut)) {
                return false;
            }
            pairs.emplace_back(std::move(key), std::move(val));
        } else {
            if (!cur.skipValue(errorOut)) {
                return false;
            }
        }
        cur.skipWs();
        if (cur.peek() == ',') {
            (void)cur.consume(',');
            continue;
        }
        if (cur.peek() == '}') {
            (void)cur.consume('}');
            break;
        }
        if (errorOut) *errorOut = "Expected ',' or '}' in top-level JSON object";
        return false;
    }

    cur.skipWs();
    if (!cur.eof()) {
        if (errorOut) *errorOut = "Unexpected trailing characters after JSON object";
        return false;
    }

    for (const auto& [id, shortcut] : pairs) {
        if (auto* cmd = findCommand(id)) {
            cmd->activeShortcut = shortcut;
        }
    }
    return true;
}

} // namespace aegicut::core

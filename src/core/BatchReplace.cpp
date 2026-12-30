#include "core/BatchReplace.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <unordered_set>

namespace aegicut::core {

namespace {

[[nodiscard]] std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

[[nodiscard]] std::string normalizeTagName(std::string_view raw) {
    while (!raw.empty() && (raw.front() == '\\' || std::isspace(static_cast<unsigned char>(raw.front())))) {
        raw.remove_prefix(1);
    }
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) {
        raw.remove_suffix(1);
    }
    return toLowerAscii(raw);
}

[[nodiscard]] bool isPositionTag(std::string_view lowerName) noexcept {
    return lowerName == "pos" || lowerName == "move" || lowerName == "org";
}

[[nodiscard]] size_t replaceLiteral(
    std::string& text,
    std::string_view find,
    std::string_view replacement,
    bool caseSensitive
) {
    if (find.empty()) {
        return 0;
    }
    const std::string hay = caseSensitive ? text : toLowerAscii(text);
    const std::string needle = caseSensitive ? std::string(find) : toLowerAscii(find);

    std::string result;
    result.reserve(text.size());
    size_t pos = 0;
    size_t count = 0;
    while (pos < hay.size()) {
        const size_t hit = hay.find(needle, pos);
        if (hit == std::string::npos) {
            result.append(text, pos, text.size() - pos);
            break;
        }
        result.append(text, pos, hit - pos);
        result.append(replacement);
        pos = hit + needle.size();
        ++count;
    }
    if (count > 0) {
        text = std::move(result);
    }
    return count;
}

[[nodiscard]] bool applyRegexRule(
    std::string& text,
    const std::regex& re,
    const std::string& replacement,
    size_t& outReplacements
) {
    std::string result;
    size_t lastPos = 0;
    size_t count = 0;
    auto begin = std::sregex_iterator(text.begin(), text.end(), re);
    auto end = std::sregex_iterator();
    for (auto it = begin; it != end; ++it) {
        const auto& m = *it;
        const auto pos = static_cast<size_t>(m.position());
        const auto len = static_cast<size_t>(m.length());
        result.append(text, lastPos, pos - lastPos);
        result.append(m.format(replacement));
        lastPos = pos + len;
        ++count;
    }
    if (count == 0) {
        return false;
    }
    result.append(text, lastPos, text.size() - lastPos);
    text = std::move(result);
    outReplacements += count;
    return true;
}

struct CompiledRule {
    const BatchReplaceRule* rule{nullptr};
    std::regex regex;
};

struct CompiledGroup {
    ReplaceScope scope{ReplaceScope::All};
    std::vector<CompiledRule> rules;
};

// Extracts the tag name (lowercase) immediately after a '\' inside an override block.
[[nodiscard]] std::string extractTagName(std::string_view token) {
    if (token.empty() || token.front() != '\\') {
        return {};
    }
    size_t i = 1;
    // Handle numeric color/alpha tags like \1c, \2a, \3c, \4c
    if (i < token.size() && (token[i] == '1' || token[i] == '2' || token[i] == '3' || token[i] == '4')) {
        ++i;
        if (i < token.size() && std::isalpha(static_cast<unsigned char>(token[i]))) {
            ++i;
            while (i < token.size() && std::isalpha(static_cast<unsigned char>(token[i]))) {
                ++i;
            }
        }
        return toLowerAscii(token.substr(1, i - 1));
    }
    while (i < token.size() && std::isalpha(static_cast<unsigned char>(token[i]))) {
        ++i;
    }
    return toLowerAscii(token.substr(1, i - 1));
}

} // namespace

BatchReplaceResult applyBatchReplace(
    AssDocument& doc,
    const std::vector<BatchReplaceGroup>& groups,
    const std::vector<size_t>& selectedRows,
    bool dryRun
) {
    BatchReplaceResult result;
    std::vector<CompiledGroup> compiledGroups;
    compiledGroups.reserve(groups.size());

    for (const auto& group : groups) {
        if (!group.enabled) {
            continue;
        }
        CompiledGroup cg;
        cg.scope = group.scope;
        for (const auto& rule : group.rules) {
            if (!rule.enabled || rule.find.empty()) {
                continue;
            }
            CompiledRule cr;
            cr.rule = &rule;
            if (rule.useRegex) {
                auto flags = std::regex_constants::ECMAScript;
                if (!rule.caseSensitive) {
                    flags |= std::regex_constants::icase;
                }
                try {
                    cr.regex = std::regex(rule.find, flags);
                } catch (const std::regex_error& ex) {
                    result.error = "Invalid regex '" + rule.find + "': " + ex.what();
                    return result;
                }
            }
            cg.rules.push_back(std::move(cr));
        }
        if (!cg.rules.empty()) {
            compiledGroups.push_back(std::move(cg));
        }
    }

    if (compiledGroups.empty()) {
        return result;
    }

    std::unordered_set<size_t> selectedSet(selectedRows.begin(), selectedRows.end());
    const size_t n = doc.eventCount();
    for (size_t i = 0; i < n; ++i) {
        const AssEvent& orig = doc.eventAt(i);
        std::string working = orig.text;
        size_t lineReplacements = 0;

        for (const auto& cg : compiledGroups) {
            if (cg.scope == ReplaceScope::DialogueOnly && orig.type != AssEventType::Dialogue) {
                continue;
            }
            if (cg.scope == ReplaceScope::SelectedOnly && !selectedSet.contains(i)) {
                continue;
            }
            for (const auto& cr : cg.rules) {
                if (cr.rule->useRegex) {
                    (void)applyRegexRule(working, cr.regex, cr.rule->replace, lineReplacements);
                } else {
                    lineReplacements += replaceLiteral(
                        working, cr.rule->find, cr.rule->replace, cr.rule->caseSensitive
                    );
                }
            }
        }

        if (working != orig.text || lineReplacements > 0) {
            if (working != orig.text) {
                ++result.modifiedLines;
                result.modifiedIndices.push_back(i);
                if (!dryRun) {
                    AssEvent updated = orig;
                    updated.text = std::move(working);
                    doc.setEvent(i, std::move(updated));
                }
            }
            result.totalReplacements += lineReplacements;
        }
    }

    return result;
}

BatchReplaceResult previewBatchReplace(
    const AssDocument& doc,
    const std::vector<BatchReplaceGroup>& groups,
    const std::vector<size_t>& selectedRows
) {
    AssDocument copy = doc;
    return applyBatchReplace(copy, groups, selectedRows, true);
}

std::string stripNamedTags(
    std::string_view text,
    const std::vector<std::string>& tagsToStrip,
    bool preservePos
) {
    std::unordered_set<std::string> stripSet;
    stripSet.reserve(tagsToStrip.size());
    for (const auto& tag : tagsToStrip) {
        const std::string norm = normalizeTagName(tag);
        if (norm.empty()) {
            continue;
        }
        if (preservePos && isPositionTag(norm)) {
            continue;
        }
        stripSet.insert(norm);
    }
    if (stripSet.empty()) {
        return std::string(text);
    }

    std::string out;
    out.reserve(text.size());

    size_t pos = 0;
    while (pos < text.size()) {
        const size_t openBrace = text.find('{', pos);
        if (openBrace == std::string_view::npos) {
            out.append(text.substr(pos));
            break;
        }
        out.append(text.substr(pos, openBrace - pos));

        const size_t closeBrace = text.find('}', openBrace + 1);
        if (closeBrace == std::string_view::npos) {
            out.append(text.substr(openBrace));
            break;
        }

        const std::string_view inner = text.substr(openBrace + 1, closeBrace - openBrace - 1);
        std::string rebuilt;
        rebuilt.reserve(inner.size());

        size_t p = 0;
        // Preserve any leading plain comment text before first backslash
        while (p < inner.size()) {
            const size_t bs = inner.find('\\', p);
            if (bs == std::string_view::npos) {
                rebuilt.append(inner.substr(p));
                break;
            }
            if (bs > p) {
                rebuilt.append(inner.substr(p, bs - p));
            }

            // Find end of this tag token (next '\' outside parentheses)
            size_t end = bs + 1;
            int parenDepth = 0;
            while (end < inner.size()) {
                const char ch = inner[end];
                if (ch == '(') {
                    ++parenDepth;
                } else if (ch == ')' && parenDepth > 0) {
                    --parenDepth;
                } else if (ch == '\\' && parenDepth == 0) {
                    break;
                }
                ++end;
            }

            const std::string_view token = inner.substr(bs, end - bs);
            const std::string tagName = extractTagName(token);
            const bool shouldKeep =
                (preservePos && isPositionTag(tagName)) ||
                !stripSet.contains(tagName);
            if (shouldKeep) {
                rebuilt.append(token);
            }
            p = end;
        }

        // Only emit braces if non-empty content remains
        bool hasContent = false;
        for (const char c : rebuilt) {
            if (!std::isspace(static_cast<unsigned char>(c))) {
                hasContent = true;
                break;
            }
        }
        if (hasContent) {
            out.push_back('{');
            out.append(rebuilt);
            out.push_back('}');
        }

        pos = closeBrace + 1;
    }

    return out;
}

} // namespace aegicut::core

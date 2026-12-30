#include "core/ExportFilterPipeline.hpp"

#include "core/SyncEngine.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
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

[[nodiscard]] std::string trimAscii(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

[[nodiscard]] bool isEditorOnlyInfoKey(std::string_view lowerKey) noexcept {
    return lowerKey == "last style storage" ||
           lowerKey == "audio file" ||
           lowerKey == "video file" ||
           lowerKey == "video aspect ratio" ||
           lowerKey == "video zoom" ||
           lowerKey == "video zoom percent" ||
           lowerKey == "video position" ||
           lowerKey == "scroll position" ||
           lowerKey == "active line" ||
           lowerKey == "audio uri" ||
           lowerKey == "video uri";
}

[[nodiscard]] std::string cleanEventTags(std::string_view text) {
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
        std::string cleanedInner;
        cleanedInner.reserve(inner.size());

        std::string prevToken;
        size_t p = 0;
        while (p < inner.size()) {
            const size_t bs = inner.find('\\', p);
            if (bs == std::string_view::npos) {
                cleanedInner.append(inner.substr(p));
                break;
            }
            if (bs > p) {
                cleanedInner.append(inner.substr(p, bs - p));
            }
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
            if (token != prevToken) {
                cleanedInner.append(token);
                prevToken = std::string(token);
            }
            p = end;
        }

        if (!trimAscii(cleanedInner).empty()) {
            out.push_back('{');
            out.append(cleanedInner);
            out.push_back('}');
        }

        pos = closeBrace + 1;
    }

    return out;
}

[[nodiscard]] AssDocument stripEditorOnlyScriptInfo(const AssDocument& doc, size_t& outRemovedCount) {
    const std::string serialized = doc.serialize();
    const std::string& eol = doc.lineEnding().empty() ? "\n" : doc.lineEnding();

    std::string rebuilt;
    rebuilt.reserve(serialized.size());

    std::string currentSection;
    size_t start = 0;
    while (start <= serialized.size()) {
        size_t nl = serialized.find('\n', start);
        const bool hasNl = (nl != std::string::npos);
        std::string_view line = hasNl
            ? std::string_view(serialized).substr(start, nl - start)
            : std::string_view(serialized).substr(start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        const std::string trimmed = trimAscii(line);
        bool drop = false;
        if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
            currentSection = toLowerAscii(trimmed);
        } else if (currentSection == "[script info]" || currentSection == "[aegisub project garbage]") {
            const size_t colon = trimmed.find(':');
            if (colon != std::string::npos && !trimmed.empty() && trimmed.front() != ';') {
                const std::string keyLower = toLowerAscii(trimAscii(std::string_view(trimmed).substr(0, colon)));
                if (isEditorOnlyInfoKey(keyLower)) {
                    drop = true;
                    ++outRemovedCount;
                }
            }
        }

        if (!drop) {
            rebuilt.append(line);
            if (hasNl) {
                rebuilt.append(eol);
            }
        }

        if (!hasNl) {
            break;
        }
        start = nl + 1;
    }

    return AssDocument::parse(rebuilt);
}

} // namespace

ExportFilterResult runExportFilterPipeline(
    const AssDocument& input,
    const ExportFilterOptions& options
) {
    ExportFilterResult result;
    result.document = input;

    // 1. visibleOnly: drop Comment lines and hidden layers
    if (options.visibleOnly) {
        std::unordered_set<int> hiddenSet(options.hiddenLayers.begin(), options.hiddenLayers.end());
        std::vector<size_t> toRemove;
        for (size_t i = 0; i < result.document.eventCount(); ++i) {
            const auto& ev = result.document.eventAt(i);
            if (ev.type == AssEventType::Comment || hiddenSet.contains(ev.layer)) {
                toRemove.push_back(i);
            }
        }
        if (!toRemove.empty()) {
            result.stats.droppedEvents = toRemove.size();
            result.document.removeEvents(toRemove);
        }
    }

    // 2. cleanTags: strip empty {} blocks and redundant consecutive identical tags
    if (options.cleanTags) {
        for (size_t i = 0; i < result.document.eventCount(); ++i) {
            const auto& ev = result.document.eventAt(i);
            std::string cleaned = cleanEventTags(ev.text);
            if (cleaned != ev.text) {
                AssEvent updated = ev;
                updated.text = std::move(cleaned);
                result.document.setEvent(i, std::move(updated));
                ++result.stats.cleanedTagLines;
            }
        }
    }

    // 3. cleanScriptInfo: strip editor-only metadata keys
    if (options.cleanScriptInfo) {
        result.document = stripEditorOnlyScriptInfo(result.document, result.stats.removedScriptInfoKeys);
    }

    // 4. fixStyles: remap undefined event styles to Default and optionally prune unused styles
    if (options.fixStyles) {
        const std::string fallbackStyle =
            result.document.findStyle("Default") != nullptr
                ? "Default"
                : (!result.document.styles().empty() ? result.document.styles().front().name : "Default");

        std::unordered_set<std::string> definedStyles;
        for (const auto& st : result.document.styles()) {
            definedStyles.insert(st.name);
        }

        std::unordered_set<std::string> usedStyles;
        for (size_t i = 0; i < result.document.eventCount(); ++i) {
            const auto& ev = result.document.eventAt(i);
            if (!definedStyles.contains(ev.style)) {
                AssEvent updated = ev;
                updated.style = fallbackStyle;
                result.document.setEvent(i, std::move(updated));
                usedStyles.insert(fallbackStyle);
                ++result.stats.remappedStyles;
            } else {
                usedStyles.insert(ev.style);
            }
        }

        if (options.pruneUnusedStyles && result.document.styles().size() > 1) {
            for (size_t i = result.document.styles().size(); i-- > 0;) {
                const auto& st = result.document.styles()[i];
                if (!usedStyles.contains(st.name) && result.document.styles().size() > 1) {
                    result.document.removeStyle(i);
                    ++result.stats.prunedStyles;
                }
            }
        }
    }

    // 5. transformFramerate: scale event timing via SyncEngine
    if (options.transformFramerate && options.sourceFps > 0.0 && options.targetFps > 0.0) {
        const SyncResult sr = changeDocumentFps(
            result.document, options.sourceFps, options.targetFps, options.anchorMs
        );
        result.stats.retimedEvents = sr.modifiedLines;
    }

    return result;
}

} // namespace aegicut::core

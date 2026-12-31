#include "core/TakariProject.hpp"

#include "core/LocaleSafeText.hpp"

#include <cmath>
#include <filesystem>

namespace aegicut::core {

namespace {

std::string pathToUtf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    std::string out;
    out.reserve(u8.size());
    for (const char8_t ch : u8) {
        out.push_back(static_cast<char>(ch));
    }
    return out;
}

bool containsCrOrLf(std::string_view s) noexcept {
    return s.find('\r') != std::string_view::npos || s.find('\n') != std::string_view::npos;
}

} // namespace

EmbeddedAssScript embedAssBytes(std::string_view rawBytes) {
    EmbeddedAssScript out;
    std::string_view body = rawBytes;

    if (hasUtf8Bom(body)) {
        out.bom = true;
        body = stripUtf8Bom(body);
    }

    if (body.find("\r\n") != std::string_view::npos) {
        out.eol = "\r\n";
    } else {
        out.eol = "\n";
    }

    if (body.empty()) {
        out.trailingNewline = false;
        return out;
    }

    const size_t eolLen = out.eol.size();
    if (body.size() >= eolLen && body.substr(body.size() - eolLen) == out.eol) {
        out.trailingNewline = true;
        body.remove_suffix(eolLen);
    } else {
        out.trailingNewline = false;
    }

    size_t pos = 0;
    while (true) {
        const size_t next = body.find(out.eol, pos);
        if (next == std::string_view::npos) {
            out.lines.emplace_back(body.substr(pos));
            break;
        }
        out.lines.emplace_back(body.substr(pos, next - pos));
        pos = next + eolLen;
    }

    bool losslessSplit = true;
    for (const auto& line : out.lines) {
        if (containsCrOrLf(line)) {
            losslessSplit = false;
            break;
        }
    }
    if (!losslessSplit || extractAssBytes(out) != rawBytes) {
        out.lines.clear();
        out.trailingNewline = false;
        out.rawFallback = std::string(rawBytes);
    }

    return out;
}

EmbeddedAssScript embedAssDocument(const AssDocument& doc) {
    return embedAssBytes(doc.serialize());
}

std::string extractAssBytes(const EmbeddedAssScript& script) {
    if (script.rawFallback.has_value()) {
        return *script.rawFallback;
    }

    const std::string_view eol = (script.eol == "\r\n") ? std::string_view("\r\n") : std::string_view("\n");
    size_t estimatedSize = script.bom ? 3u : 0u;
    for (const auto& line : script.lines) {
        estimatedSize += line.size() + eol.size();
    }

    std::string out;
    out.reserve(estimatedSize);
    if (script.bom) {
        out.append("\xEF\xBB\xBF", 3);
    }
    for (size_t i = 0; i < script.lines.size(); ++i) {
        if (i > 0) {
            out.append(eol);
        }
        out.append(script.lines[i]);
    }
    if (script.trailingNewline && !script.lines.empty()) {
        out.append(eol);
    }
    return out;
}

AssDocument extractAssDocument(const EmbeddedAssScript& script) {
    return AssDocument::parse(extractAssBytes(script));
}

ProjectValidationResult validateTakariProject(const TakariProject& project) {
    if (!project.format.empty() && project.format != kTakariProjectFormat) {
        return {
            false,
            ProjectValidationError::InvalidFormat,
            "Unrecognized project format identifier: '" + project.format + "'."
        };
    }
    if (project.schemaVersion > kTakariProjectSchemaVersion) {
        return {
            false,
            ProjectValidationError::UnsupportedFutureVersion,
            "Project schemaVersion " + std::to_string(project.schemaVersion) +
                " is newer than supported version " + std::to_string(kTakariProjectSchemaVersion) +
                ". Please upgrade Takari to open this project."
        };
    }
    if (project.schemaVersion < 1) {
        return {
            false,
            ProjectValidationError::InvalidSchemaVersion,
            "Invalid project schemaVersion: " + std::to_string(project.schemaVersion) + "."
        };
    }
    if (!project.script.rawFallback.has_value() &&
        project.script.eol != "\n" &&
        project.script.eol != "\r\n") {
        return {
            false,
            ProjectValidationError::InvalidScriptEol,
            "Invalid embedded script EOL setting (expected '\\n' or '\\r\\n')."
        };
    }
    if (!std::isfinite(project.viewState.timelineViewStartSec) ||
        !std::isfinite(project.viewState.timelineVisibleSec) ||
        project.viewState.timelineViewStartSec < 0.0 ||
        project.viewState.timelineVisibleSec <= 0.0 ||
        project.viewState.playheadMs < 0) {
        return {
            false,
            ProjectValidationError::InvalidViewState,
            "Invalid project viewState (non-finite or out-of-range timeline values)."
        };
    }
    return {};
}

std::vector<std::string> candidateMediaPaths(
    const ProjectMediaLink& link,
    std::string_view projectDirUtf8
) {
    std::vector<std::string> candidates;
    if (!link.relativePath.empty() && !projectDirUtf8.empty()) {
        const std::filesystem::path rel = pathFromUtf8(link.relativePath);
        const std::filesystem::path base = pathFromUtf8(projectDirUtf8);
        const std::filesystem::path joined = rel.is_absolute() ? rel : (base / rel).lexically_normal();
        const std::string resolved = pathToUtf8(joined);
        if (!resolved.empty()) {
            candidates.push_back(resolved);
        }
    }
    if (!link.absolutePath.empty()) {
        const std::string absNorm = pathToUtf8(pathFromUtf8(link.absolutePath).lexically_normal());
        if (candidates.empty() || candidates.front() != absNorm) {
            candidates.push_back(link.absolutePath);
        }
    }
    return candidates;
}

} // namespace aegicut::core

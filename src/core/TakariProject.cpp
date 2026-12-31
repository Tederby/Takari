#include "core/TakariProject.hpp"

#include "core/LocaleSafeText.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <unordered_map>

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

namespace {

constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime = 1099511628211ULL;

void fnvMixByte(uint64_t& h, unsigned char b) noexcept {
    h ^= static_cast<uint64_t>(b);
    h *= kFnvPrime;
}

void fnvMixUint64(uint64_t& h, uint64_t v) noexcept {
    for (int shift = 0; shift < 64; shift += 8) {
        fnvMixByte(h, static_cast<unsigned char>((v >> shift) & 0xFFu));
    }
}

void fnvMixString(uint64_t& h, std::string_view s) noexcept {
    fnvMixUint64(h, static_cast<uint64_t>(s.size()));
    for (const char ch : s) {
        fnvMixByte(h, static_cast<unsigned char>(ch));
    }
}

std::string formatHex64(uint64_t v) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<size_t>(i)] = kHex[v & 0xFu];
        v >>= 4u;
    }
    return out;
}

} // namespace

uint64_t computeEventNonTextSignature(const AssEvent& ev) noexcept {
    uint64_t h = kFnvOffsetBasis;
    fnvMixUint64(h, static_cast<uint64_t>(ev.type));
    fnvMixUint64(h, static_cast<uint64_t>(static_cast<int64_t>(ev.layer)));
    fnvMixString(h, ev.marked);
    fnvMixUint64(h, static_cast<uint64_t>(ev.start.milliseconds()));
    fnvMixUint64(h, static_cast<uint64_t>(ev.end.milliseconds()));
    fnvMixString(h, ev.style);
    fnvMixString(h, ev.actor);
    fnvMixUint64(h, static_cast<uint64_t>(static_cast<int64_t>(ev.marginL)));
    fnvMixUint64(h, static_cast<uint64_t>(static_cast<int64_t>(ev.marginR)));
    fnvMixUint64(h, static_cast<uint64_t>(static_cast<int64_t>(ev.marginV)));
    fnvMixString(h, ev.effect);
    return h;
}

std::string makeReferenceLineId(size_t rowIndex, const AssEvent& ev) {
    return "row:" + std::to_string(rowIndex) + ":sig:" + formatHex64(computeEventNonTextSignature(ev));
}

std::optional<ParsedReferenceLineId> parseReferenceLineId(std::string_view lineId) {
    static constexpr std::string_view kPrefix = "row:";
    static constexpr std::string_view kMid = ":sig:";
    if (!lineId.starts_with(kPrefix)) {
        return std::nullopt;
    }
    const size_t midPos = lineId.find(kMid, kPrefix.size());
    if (midPos == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view rowPart = lineId.substr(kPrefix.size(), midPos - kPrefix.size());
    const std::string_view sigPart = lineId.substr(midPos + kMid.size());
    if (rowPart.empty() || sigPart.size() != 16) {
        return std::nullopt;
    }

    size_t rowVal = 0;
    const auto rowRes = std::from_chars(rowPart.data(), rowPart.data() + rowPart.size(), rowVal, 10);
    if (rowRes.ec != std::errc{} || rowRes.ptr != rowPart.data() + rowPart.size()) {
        return std::nullopt;
    }

    uint64_t sigVal = 0;
    const auto sigRes = std::from_chars(sigPart.data(), sigPart.data() + sigPart.size(), sigVal, 16);
    if (sigRes.ec != std::errc{} || sigRes.ptr != sigPart.data() + sigPart.size()) {
        return std::nullopt;
    }

    return ParsedReferenceLineId{rowVal, sigVal};
}

std::vector<ProjectReferenceEntry> buildReferenceTrackEntries(
    const AssDocument& doc,
    const std::unordered_map<uint64_t, std::string>& originalByStableId
) {
    std::vector<ProjectReferenceEntry> entries;
    entries.reserve(std::min(doc.eventCount(), originalByStableId.size()));
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        const AssEvent& ev = doc.eventAt(i);
        if (ev.stableId == 0) {
            continue;
        }
        const auto it = originalByStableId.find(ev.stableId);
        if (it == originalByStableId.end()) {
            continue;
        }
        entries.push_back(ProjectReferenceEntry{makeReferenceLineId(i, ev), it->second});
    }
    return entries;
}

ReferenceReconcileResult reconcileReferenceTrack(
    const AssDocument& doc,
    const ProjectReferenceTrack& track
) {
    ReferenceReconcileResult res;
    const size_t n = doc.eventCount();
    std::vector<uint64_t> docSigs(n, 0);
    for (size_t i = 0; i < n; ++i) {
        docSigs[i] = computeEventNonTextSignature(doc.eventAt(i));
    }

    std::vector<bool> rowBound(n, false);
    std::vector<std::pair<size_t, ParsedReferenceLineId>> deferred;
    deferred.reserve(track.entries.size());

    // Pass 1: exact (rowIndex, non-Text signature) match.
    for (size_t ei = 0; ei < track.entries.size(); ++ei) {
        const auto parsed = parseReferenceLineId(track.entries[ei].lineId);
        if (!parsed.has_value()) {
            ++res.unmatchedEntryCount;
            continue;
        }
        if (parsed->rowIndex < n &&
            !rowBound[parsed->rowIndex] &&
            docSigs[parsed->rowIndex] == parsed->signature) {
            const uint64_t sid = doc.eventAt(parsed->rowIndex).stableId;
            if (sid != 0) {
                res.matchedByStableId[sid] = track.entries[ei].text;
                rowBound[parsed->rowIndex] = true;
                continue;
            }
        }
        deferred.emplace_back(ei, *parsed);
    }

    // Pass 2: unique non-Text signature fallback for reordered lines.
    if (!deferred.empty()) {
        std::unordered_map<uint64_t, std::vector<size_t>> unboundRowsBySig;
        for (size_t i = 0; i < n; ++i) {
            if (!rowBound[i]) {
                unboundRowsBySig[docSigs[i]].push_back(i);
            }
        }

        std::unordered_map<uint64_t, size_t> deferredCountBySig;
        for (const auto& [ei, parsed] : deferred) {
            (void)ei;
            ++deferredCountBySig[parsed.signature];
        }

        for (const auto& [ei, parsed] : deferred) {
            const auto rowIt = unboundRowsBySig.find(parsed.signature);
            if (rowIt == unboundRowsBySig.end() || rowIt->second.empty()) {
                ++res.unmatchedEntryCount;
                continue;
            }
            if (rowIt->second.size() == 1 && deferredCountBySig[parsed.signature] == 1) {
                const size_t targetRow = rowIt->second.front();
                const uint64_t sid = doc.eventAt(targetRow).stableId;
                if (!rowBound[targetRow] && sid != 0) {
                    res.matchedByStableId[sid] = track.entries[ei].text;
                    rowBound[targetRow] = true;
                    continue;
                }
            }
            ++res.ambiguousEntryCount;
        }
    }

    res.identityWarning = (res.unmatchedEntryCount > 0 || res.ambiguousEntryCount > 0);
    return res;
}

ReferenceReconcileResult reconcileReferenceDocument(
    const AssDocument& targetDoc,
    const AssDocument& refDoc
) {
    ProjectReferenceTrack synthetic;
    synthetic.id = std::string(kOriginalReferenceTrackId);
    synthetic.entries.reserve(refDoc.eventCount());
    for (size_t i = 0; i < refDoc.eventCount(); ++i) {
        const AssEvent& ev = refDoc.eventAt(i);
        synthetic.entries.push_back(ProjectReferenceEntry{makeReferenceLineId(i, ev), ev.text});
    }
    return reconcileReferenceTrack(targetDoc, synthetic);
}

} // namespace aegicut::core

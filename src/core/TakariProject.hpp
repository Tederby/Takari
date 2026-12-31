#pragma once

#include "core/AssDocument.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aegicut::core {

inline constexpr std::string_view kTakariProjectFormat = "takari-project";
inline constexpr int kTakariProjectSchemaVersion = 1;
inline constexpr std::string_view kTakariAppVersion = "0.3.0";
inline constexpr std::string_view kOriginalReferenceTrackId = "original";

struct EmbeddedAssScript {
    bool bom{false};
    std::string eol{"\n"}; // "\r\n" or "\n"
    std::vector<std::string> lines;
    bool trailingNewline{true};
    // Populated only when input bytes cannot be represented losslessly via uniform EOL line splitting
    // (for example, mixed CRLF/LF or bare CR).
    std::optional<std::string> rawFallback;
};

struct ProjectMediaLink {
    std::string relativePath;
    std::string absolutePath;

    [[nodiscard]] bool isEmpty() const noexcept {
        return relativePath.empty() && absolutePath.empty();
    }
};

struct ProjectMarker {
    int64_t timeMs{0};
    std::string label;
    std::string comment;
    std::string color{"#58ce8a"};
};

struct ProjectReferenceEntry {
    std::string lineId;
    std::string text;
};

struct ProjectReferenceTrack {
    std::string id;
    std::string label;
    std::string language;
    std::string relativePath;
    std::string absolutePath;
    std::vector<ProjectReferenceEntry> entries;
};

struct ProjectViewState {
    int activeRow{0};
    int64_t playheadMs{0};
    double timelineViewStartSec{0.0};
    double timelineVisibleSec{30.0};
};

struct TakariProject {
    std::string format{kTakariProjectFormat};
    int schemaVersion{kTakariProjectSchemaVersion};
    std::string appVersion{kTakariAppVersion};
    EmbeddedAssScript script;
    ProjectMediaLink videoMedia;
    ProjectMediaLink audioMedia;
    std::vector<ProjectMarker> markers;
    std::vector<ProjectReferenceTrack> referenceTracks;
    ProjectViewState viewState;
};

enum class ProjectValidationError {
    None = 0,
    UnsupportedFutureVersion,
    InvalidSchemaVersion,
    InvalidFormat,
    InvalidScriptEol,
    InvalidViewState
};

struct ProjectValidationResult {
    bool ok{true};
    ProjectValidationError code{ProjectValidationError::None};
    std::string message;
};

[[nodiscard]] EmbeddedAssScript embedAssBytes(std::string_view rawBytes);
[[nodiscard]] EmbeddedAssScript embedAssDocument(const AssDocument& doc);
[[nodiscard]] std::string extractAssBytes(const EmbeddedAssScript& script);
[[nodiscard]] AssDocument extractAssDocument(const EmbeddedAssScript& script);

[[nodiscard]] ProjectValidationResult validateTakariProject(const TakariProject& project);

// Returns candidate filesystem paths (UTF-8) to resolve a media link:
// 1) relativePath resolved against projectDirUtf8 (if relative and projectDirUtf8 is non-empty)
// 2) absolutePath (if non-empty and distinct from candidate 1)
[[nodiscard]] std::vector<std::string> candidateMediaPaths(
    const ProjectMediaLink& link,
    std::string_view projectDirUtf8
);

struct ParsedReferenceLineId {
    size_t rowIndex{0};
    uint64_t signature{0};
};

struct ReferenceReconcileResult {
    std::unordered_map<uint64_t, std::string> matchedByStableId;
    size_t unmatchedEntryCount{0};
    size_t ambiguousEntryCount{0};
    bool identityWarning{false};
};

// Computes a deterministic 64-bit FNV-1a signature over all non-Text fields of an AssEvent
// (type, layer, start, end, style, actor, margins, effect).
[[nodiscard]] uint64_t computeEventNonTextSignature(const AssEvent& ev) noexcept;

// Encodes/parses the schema v1 reference entry lineId ("row:<index>:sig:<16-hex>").
[[nodiscard]] std::string makeReferenceLineId(size_t rowIndex, const AssEvent& ev);
[[nodiscard]] std::optional<ParsedReferenceLineId> parseReferenceLineId(std::string_view lineId);

// Builds schema v1 reference track entries from the current document and in-memory stableId -> text map.
[[nodiscard]] std::vector<ProjectReferenceEntry> buildReferenceTrackEntries(
    const AssDocument& doc,
    const std::unordered_map<uint64_t, std::string>& originalByStableId
);

// Reconciles a persisted reference track back onto a loaded document's runtime stableIds.
// Never guesses on ambiguous or mismatched entries; sets identityWarning when any entry cannot be resolved.
[[nodiscard]] ReferenceReconcileResult reconcileReferenceTrack(
    const AssDocument& doc,
    const ProjectReferenceTrack& track
);

// Reconciles an external reference AssDocument onto targetDoc using non-Text signatures.
[[nodiscard]] ReferenceReconcileResult reconcileReferenceDocument(
    const AssDocument& targetDoc,
    const AssDocument& refDoc
);

} // namespace aegicut::core

#pragma once

#include "core/AssDocument.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

inline constexpr std::string_view kTakariProjectFormat = "takari-project";
inline constexpr int kTakariProjectSchemaVersion = 1;
inline constexpr std::string_view kTakariAppVersion = "0.3.0";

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

} // namespace aegicut::core

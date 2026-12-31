#pragma once

#include "core/TakariProject.hpp"

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <optional>
#include <vector>

namespace aegicut::ui {

struct TakariProjectDocument {
    core::TakariProject project;
    // Preserved parsed JSON objects so unknown keys survive load -> edit -> save losslessly.
    QJsonObject preservedRoot;
    std::vector<QJsonObject> preservedReferenceTracks;
};

struct TakariProjectLoadResult {
    std::optional<TakariProjectDocument> document;
    QString errorMessage;
    bool unsupportedFutureVersion{false};

    [[nodiscard]] bool ok() const noexcept { return document.has_value(); }
};

[[nodiscard]] QByteArray serializeTakariProjectJson(const TakariProjectDocument& doc);
[[nodiscard]] TakariProjectLoadResult parseTakariProjectJson(const QByteArray& rawBytes);

[[nodiscard]] bool saveTakariProjectToFile(
    const QString& filePath,
    const TakariProjectDocument& doc,
    QString* errorOut = nullptr
);
[[nodiscard]] TakariProjectLoadResult loadTakariProjectFromFile(const QString& filePath);

[[nodiscard]] core::ProjectMediaLink makeProjectMediaLink(
    const QString& mediaFilePath,
    const QString& projectFilePath
);

[[nodiscard]] QString resolveExistingMediaPath(
    const core::ProjectMediaLink& link,
    const QString& projectFilePath
);

} // namespace aegicut::ui

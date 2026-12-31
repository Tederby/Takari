#include "ui/models/TakariProjectIO.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>

#include <cmath>
#include <limits>

namespace aegicut::ui {

namespace {

bool readExactInt(const QJsonValue& v, int& out) noexcept {
    if (!v.isDouble()) {
        return false;
    }
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d) {
        return false;
    }
    if (d < static_cast<double>(std::numeric_limits<int>::min()) ||
        d > static_cast<double>(std::numeric_limits<int>::max())) {
        return false;
    }
    out = static_cast<int>(d);
    return true;
}

bool readExactInt64(const QJsonValue& v, int64_t& out) noexcept {
    if (!v.isDouble()) {
        return false;
    }
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d) {
        return false;
    }
    constexpr double kMaxExact = 9007199254740992.0; // 2^53
    if (d < -kMaxExact || d > kMaxExact) {
        return false;
    }
    out = static_cast<int64_t>(d);
    return true;
}

QJsonObject writeMediaLinkObj(const QJsonObject& base, const core::ProjectMediaLink& link) {
    QJsonObject obj = base;
    obj.insert(QStringLiteral("relativePath"), QString::fromStdString(link.relativePath));
    obj.insert(QStringLiteral("absolutePath"), QString::fromStdString(link.absolutePath));
    return obj;
}

core::ProjectMediaLink parseMediaLinkObj(const QJsonObject& obj) {
    core::ProjectMediaLink link;
    if (const QJsonValue rel = obj.value(QStringLiteral("relativePath")); rel.isString()) {
        link.relativePath = rel.toString().toStdString();
    }
    if (const QJsonValue abs = obj.value(QStringLiteral("absolutePath")); abs.isString()) {
        link.absolutePath = abs.toString().toStdString();
    }
    return link;
}

} // namespace

QByteArray serializeTakariProjectJson(const TakariProjectDocument& doc) {
    const core::TakariProject& p = doc.project;
    QJsonObject root = doc.preservedRoot;

    root.insert(
        QStringLiteral("format"),
        QString::fromStdString(p.format.empty() ? std::string(core::kTakariProjectFormat) : p.format)
    );
    root.insert(QStringLiteral("schemaVersion"), p.schemaVersion);
    root.insert(
        QStringLiteral("appVersion"),
        QString::fromStdString(p.appVersion.empty() ? std::string(core::kTakariAppVersion) : p.appVersion)
    );

    // Embedded lossless ASS script
    QJsonObject scriptObj = root.value(QStringLiteral("script")).toObject();
    scriptObj.insert(QStringLiteral("bom"), p.script.bom);
    scriptObj.insert(QStringLiteral("eol"), QString::fromStdString(p.script.eol));
    QJsonArray linesArr;
    for (const auto& line : p.script.lines) {
        linesArr.append(QString::fromStdString(line));
    }
    scriptObj.insert(QStringLiteral("lines"), linesArr);
    scriptObj.insert(QStringLiteral("trailingNewline"), p.script.trailingNewline);
    if (p.script.rawFallback.has_value()) {
        scriptObj.insert(QStringLiteral("raw"), QString::fromStdString(*p.script.rawFallback));
    } else {
        scriptObj.remove(QStringLiteral("raw"));
    }
    root.insert(QStringLiteral("script"), scriptObj);

    // Media links
    QJsonObject mediaObj = root.value(QStringLiteral("media")).toObject();
    mediaObj.insert(
        QStringLiteral("video"),
        writeMediaLinkObj(mediaObj.value(QStringLiteral("video")).toObject(), p.videoMedia)
    );
    mediaObj.insert(
        QStringLiteral("audio"),
        writeMediaLinkObj(mediaObj.value(QStringLiteral("audio")).toObject(), p.audioMedia)
    );
    root.insert(QStringLiteral("media"), mediaObj);

    // Timeline markers (preserve unknown per-marker keys when marker count & timestamp align)
    const QJsonArray prevMarkers = root.value(QStringLiteral("markers")).toArray();
    QJsonArray markersArr;
    for (size_t i = 0; i < p.markers.size(); ++i) {
        const auto& m = p.markers[i];
        QJsonObject mObj;
        const qsizetype qi = static_cast<qsizetype>(i);
        if (qi < prevMarkers.size() && prevMarkers[qi].isObject()) {
            const QJsonObject candidate = prevMarkers[qi].toObject();
            int64_t prevTime = -1;
            if (readExactInt64(candidate.value(QStringLiteral("timeMs")), prevTime) && prevTime == m.timeMs) {
                mObj = candidate;
            }
        }
        mObj.insert(QStringLiteral("timeMs"), static_cast<double>(m.timeMs));
        mObj.insert(QStringLiteral("label"), QString::fromStdString(m.label));
        mObj.insert(QStringLiteral("comment"), QString::fromStdString(m.comment));
        mObj.insert(QStringLiteral("color"), QString::fromStdString(m.color));
        markersArr.append(mObj);
    }
    root.insert(QStringLiteral("markers"), markersArr);

    // Reference tracks (empty until G5; preserve unknown keys per track)
    QJsonArray refArr;
    for (size_t i = 0; i < p.referenceTracks.size(); ++i) {
        const auto& rt = p.referenceTracks[i];
        QJsonObject rtObj = (i < doc.preservedReferenceTracks.size())
                                ? doc.preservedReferenceTracks[i]
                                : QJsonObject{};
        rtObj.insert(QStringLiteral("id"), QString::fromStdString(rt.id));
        rtObj.insert(QStringLiteral("label"), QString::fromStdString(rt.label));
        rtObj.insert(QStringLiteral("language"), QString::fromStdString(rt.language));
        rtObj.insert(QStringLiteral("relativePath"), QString::fromStdString(rt.relativePath));
        rtObj.insert(QStringLiteral("absolutePath"), QString::fromStdString(rt.absolutePath));
        if (!rt.entries.empty() || rtObj.contains(QStringLiteral("entries"))) {
            QJsonArray entriesArr;
            for (const auto& entry : rt.entries) {
                QJsonObject eObj;
                eObj.insert(QStringLiteral("lineId"), QString::fromStdString(entry.lineId));
                eObj.insert(QStringLiteral("text"), QString::fromStdString(entry.text));
                entriesArr.append(eObj);
            }
            rtObj.insert(QStringLiteral("entries"), entriesArr);
        }
        refArr.append(rtObj);
    }
    root.insert(QStringLiteral("referenceTracks"), refArr);

    // View state
    QJsonObject viewObj = root.value(QStringLiteral("viewState")).toObject();
    viewObj.insert(QStringLiteral("activeRow"), p.viewState.activeRow);
    viewObj.insert(QStringLiteral("playheadMs"), static_cast<double>(p.viewState.playheadMs));
    viewObj.insert(QStringLiteral("timelineViewStartSec"), p.viewState.timelineViewStartSec);
    viewObj.insert(QStringLiteral("timelineVisibleSec"), p.viewState.timelineVisibleSec);
    root.insert(QStringLiteral("viewState"), viewObj);

    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

TakariProjectLoadResult parseTakariProjectJson(const QByteArray& rawBytes) {
    TakariProjectLoadResult res;

    QJsonParseError parseErr{};
    const QJsonDocument jdoc = QJsonDocument::fromJson(rawBytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !jdoc.isObject()) {
        res.errorMessage = QStringLiteral("Invalid or corrupted .takari project file (%1).")
                               .arg(parseErr.error != QJsonParseError::NoError
                                        ? parseErr.errorString()
                                        : QStringLiteral("root JSON value is not an object"));
        return res;
    }

    const QJsonObject root = jdoc.object();
    TakariProjectDocument doc;
    doc.preservedRoot = root;

    // 1. Validate format identifier (if present) and schemaVersion FIRST so future versions get a clear error
    if (root.contains(QStringLiteral("format"))) {
        const QJsonValue fmtVal = root.value(QStringLiteral("format"));
        if (!fmtVal.isString()) {
            res.errorMessage = QStringLiteral("Invalid .takari project: 'format' must be a string.");
            return res;
        }
        doc.project.format = fmtVal.toString().toStdString();
        if (doc.project.format != core::kTakariProjectFormat) {
            res.errorMessage = QStringLiteral("Unrecognized project format: '%1'.")
                                   .arg(QString::fromStdString(doc.project.format));
            return res;
        }
    }

    int schemaVer = 0;
    if (!root.contains(QStringLiteral("schemaVersion")) ||
        !readExactInt(root.value(QStringLiteral("schemaVersion")), schemaVer)) {
        res.errorMessage = QStringLiteral("Invalid .takari project: missing or non-integer 'schemaVersion'.");
        return res;
    }
    doc.project.schemaVersion = schemaVer;

    if (schemaVer > core::kTakariProjectSchemaVersion) {
        res.unsupportedFutureVersion = true;
        res.errorMessage = QStringLiteral(
            "This project uses schema version %1, which is newer than supported version %2. "
            "Please upgrade Takari to open it."
        ).arg(schemaVer).arg(core::kTakariProjectSchemaVersion);
        return res;
    }
    if (schemaVer < 1) {
        res.errorMessage = QStringLiteral("Invalid .takari project: unsupported schemaVersion %1.").arg(schemaVer);
        return res;
    }

    if (const QJsonValue appVerVal = root.value(QStringLiteral("appVersion")); appVerVal.isString()) {
        doc.project.appVersion = appVerVal.toString().toStdString();
    }

    // 2. Embedded script (required)
    const QJsonValue scriptVal = root.value(QStringLiteral("script"));
    if (!scriptVal.isObject()) {
        res.errorMessage = QStringLiteral("Invalid .takari project: missing 'script' object.");
        return res;
    }
    const QJsonObject scriptObj = scriptVal.toObject();
    if (const QJsonValue rawVal = scriptObj.value(QStringLiteral("raw")); rawVal.isString()) {
        doc.project.script.rawFallback = rawVal.toString().toStdString();
    } else {
        if (scriptObj.contains(QStringLiteral("bom"))) {
            const QJsonValue bomVal = scriptObj.value(QStringLiteral("bom"));
            if (!bomVal.isBool()) {
                res.errorMessage = QStringLiteral("Invalid .takari project: 'script.bom' must be a boolean.");
                return res;
            }
            doc.project.script.bom = bomVal.toBool();
        }
        if (scriptObj.contains(QStringLiteral("eol"))) {
            const QJsonValue eolVal = scriptObj.value(QStringLiteral("eol"));
            if (!eolVal.isString()) {
                res.errorMessage = QStringLiteral("Invalid .takari project: 'script.eol' must be a string.");
                return res;
            }
            doc.project.script.eol = eolVal.toString().toStdString();
        }
        if (scriptObj.contains(QStringLiteral("trailingNewline"))) {
            const QJsonValue tnVal = scriptObj.value(QStringLiteral("trailingNewline"));
            if (!tnVal.isBool()) {
                res.errorMessage = QStringLiteral("Invalid .takari project: 'script.trailingNewline' must be a boolean.");
                return res;
            }
            doc.project.script.trailingNewline = tnVal.toBool();
        }
        const QJsonValue linesVal = scriptObj.value(QStringLiteral("lines"));
        if (!linesVal.isArray()) {
            res.errorMessage = QStringLiteral("Invalid .takari project: missing 'script.lines' array.");
            return res;
        }
        const QJsonArray linesArr = linesVal.toArray();
        doc.project.script.lines.reserve(static_cast<size_t>(linesArr.size()));
        for (const QJsonValue& item : linesArr) {
            if (!item.isString()) {
                res.errorMessage = QStringLiteral("Invalid .takari project: 'script.lines' entries must be strings.");
                return res;
            }
            doc.project.script.lines.push_back(item.toString().toStdString());
        }
    }

    // 3. Media links (optional)
    if (const QJsonValue mediaVal = root.value(QStringLiteral("media")); mediaVal.isObject()) {
        const QJsonObject mediaObj = mediaVal.toObject();
        if (const QJsonValue vidVal = mediaObj.value(QStringLiteral("video")); vidVal.isObject()) {
            doc.project.videoMedia = parseMediaLinkObj(vidVal.toObject());
        }
        if (const QJsonValue audVal = mediaObj.value(QStringLiteral("audio")); audVal.isObject()) {
            doc.project.audioMedia = parseMediaLinkObj(audVal.toObject());
        }
    }

    // 4. Markers (optional)
    if (const QJsonValue markersVal = root.value(QStringLiteral("markers")); markersVal.isArray()) {
        const QJsonArray arr = markersVal.toArray();
        doc.project.markers.reserve(static_cast<size_t>(arr.size()));
        for (const QJsonValue& item : arr) {
            if (!item.isObject()) {
                continue;
            }
            const QJsonObject mObj = item.toObject();
            core::ProjectMarker m;
            int64_t tMs = 0;
            if (readExactInt64(mObj.value(QStringLiteral("timeMs")), tMs) && tMs >= 0) {
                m.timeMs = tMs;
            }
            if (const QJsonValue lbl = mObj.value(QStringLiteral("label")); lbl.isString()) {
                m.label = lbl.toString().toStdString();
            }
            if (const QJsonValue cmt = mObj.value(QStringLiteral("comment")); cmt.isString()) {
                m.comment = cmt.toString().toStdString();
            }
            if (const QJsonValue col = mObj.value(QStringLiteral("color")); col.isString() && !col.toString().isEmpty()) {
                m.color = col.toString().toStdString();
            }
            doc.project.markers.push_back(std::move(m));
        }
    }

    // 5. Reference tracks (optional array, empty until G5)
    if (const QJsonValue refsVal = root.value(QStringLiteral("referenceTracks")); refsVal.isArray()) {
        const QJsonArray arr = refsVal.toArray();
        doc.project.referenceTracks.reserve(static_cast<size_t>(arr.size()));
        doc.preservedReferenceTracks.reserve(static_cast<size_t>(arr.size()));
        for (const QJsonValue& item : arr) {
            if (!item.isObject()) {
                continue;
            }
            const QJsonObject rObj = item.toObject();
            core::ProjectReferenceTrack track;
            if (const QJsonValue v = rObj.value(QStringLiteral("id")); v.isString()) {
                track.id = v.toString().toStdString();
            }
            if (const QJsonValue v = rObj.value(QStringLiteral("label")); v.isString()) {
                track.label = v.toString().toStdString();
            }
            if (const QJsonValue v = rObj.value(QStringLiteral("language")); v.isString()) {
                track.language = v.toString().toStdString();
            }
            if (const QJsonValue v = rObj.value(QStringLiteral("relativePath")); v.isString()) {
                track.relativePath = v.toString().toStdString();
            }
            if (const QJsonValue v = rObj.value(QStringLiteral("absolutePath")); v.isString()) {
                track.absolutePath = v.toString().toStdString();
            }
            if (const QJsonValue entriesVal = rObj.value(QStringLiteral("entries")); entriesVal.isArray()) {
                const QJsonArray eArr = entriesVal.toArray();
                track.entries.reserve(static_cast<size_t>(eArr.size()));
                for (const QJsonValue& ev : eArr) {
                    if (!ev.isObject()) {
                        continue;
                    }
                    const QJsonObject eObj = ev.toObject();
                    core::ProjectReferenceEntry entry;
                    if (const QJsonValue idVal = eObj.value(QStringLiteral("lineId")); idVal.isString()) {
                        entry.lineId = idVal.toString().toStdString();
                    }
                    if (const QJsonValue txtVal = eObj.value(QStringLiteral("text")); txtVal.isString()) {
                        entry.text = txtVal.toString().toStdString();
                    }
                    track.entries.push_back(std::move(entry));
                }
            }
            doc.project.referenceTracks.push_back(std::move(track));
            doc.preservedReferenceTracks.push_back(rObj);
        }
    }

    // 6. View state (optional)
    if (const QJsonValue viewVal = root.value(QStringLiteral("viewState")); viewVal.isObject()) {
        const QJsonObject viewObj = viewVal.toObject();
        int activeRow = 0;
        if (readExactInt(viewObj.value(QStringLiteral("activeRow")), activeRow)) {
            doc.project.viewState.activeRow = activeRow;
        }
        int64_t playheadMs = 0;
        if (readExactInt64(viewObj.value(QStringLiteral("playheadMs")), playheadMs) && playheadMs >= 0) {
            doc.project.viewState.playheadMs = playheadMs;
        }
        if (const QJsonValue startVal = viewObj.value(QStringLiteral("timelineViewStartSec")); startVal.isDouble()) {
            const double v = startVal.toDouble();
            if (std::isfinite(v) && v >= 0.0) {
                doc.project.viewState.timelineViewStartSec = v;
            }
        }
        if (const QJsonValue visVal = viewObj.value(QStringLiteral("timelineVisibleSec")); visVal.isDouble()) {
            const double v = visVal.toDouble();
            if (std::isfinite(v) && v > 0.0) {
                doc.project.viewState.timelineVisibleSec = v;
            }
        }
    }

    const core::ProjectValidationResult validation = core::validateTakariProject(doc.project);
    if (!validation.ok) {
        res.unsupportedFutureVersion = (validation.code == core::ProjectValidationError::UnsupportedFutureVersion);
        res.errorMessage = QString::fromStdString(validation.message);
        return res;
    }

    res.document = std::move(doc);
    return res;
}

bool saveTakariProjectToFile(
    const QString& filePath,
    const TakariProjectDocument& doc,
    QString* errorOut
) {
    if (filePath.isEmpty()) {
        if (errorOut) {
            *errorOut = QStringLiteral("Empty target path for saving .takari project.");
        }
        return false;
    }

    const core::ProjectValidationResult validation = core::validateTakariProject(doc.project);
    if (!validation.ok) {
        if (errorOut) {
            *errorOut = QString::fromStdString(validation.message);
        }
        return false;
    }

    const QByteArray payload = serializeTakariProjectJson(doc);
    QSaveFile out(filePath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to open project file for writing: %1 (%2)")
                            .arg(filePath, out.errorString());
        }
        return false;
    }

    const qint64 written = out.write(payload);
    if (written != payload.size() || !out.commit()) {
        out.cancelWriting();
        if (errorOut) {
            *errorOut = QStringLiteral("Failed to commit atomic write for project file: %1 (%2)")
                            .arg(filePath, out.errorString());
        }
        return false;
    }

    return true;
}

TakariProjectLoadResult loadTakariProjectFromFile(const QString& filePath) {
    TakariProjectLoadResult res;
    QFile in(filePath);
    if (!in.open(QIODevice::ReadOnly)) {
        res.errorMessage = QStringLiteral("Failed to open project file '%1': %2")
                               .arg(filePath, in.errorString());
        return res;
    }
    const QByteArray raw = in.readAll();
    in.close();
    return parseTakariProjectJson(raw);
}

core::ProjectMediaLink makeProjectMediaLink(
    const QString& mediaFilePath,
    const QString& projectFilePath
) {
    core::ProjectMediaLink link;
    if (mediaFilePath.isEmpty()) {
        return link;
    }
    const QString absMedia = QFileInfo(mediaFilePath).absoluteFilePath();
    link.absolutePath = absMedia.toStdString();
    if (!projectFilePath.isEmpty()) {
        const QDir projectDir(QFileInfo(projectFilePath).absolutePath());
        const QString rel = projectDir.relativeFilePath(absMedia);
        if (!rel.isEmpty() && !QFileInfo(rel).isAbsolute()) {
            link.relativePath = rel.toStdString();
        }
    }
    return link;
}

QString resolveExistingMediaPath(
    const core::ProjectMediaLink& link,
    const QString& projectFilePath
) {
    const QString projectDir = projectFilePath.isEmpty()
                                   ? QString()
                                   : QFileInfo(projectFilePath).absolutePath();
    const auto candidates = core::candidateMediaPaths(link, projectDir.toStdString());
    for (const std::string& candUtf8 : candidates) {
        const QString cand = QString::fromStdString(candUtf8);
        const QFileInfo fi(cand);
        if (fi.exists() && fi.isFile()) {
            return fi.absoluteFilePath();
        }
    }
    return {};
}

} // namespace aegicut::ui

#include "ui/models/SubtitleTableModel.hpp"

#include "core/TakariProject.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QBrush>
#include <QColor>
#include <QFont>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <map>

namespace aegicut::ui {

namespace {

double computeWpm(const core::AssEvent& ev) noexcept {
    const int64_t durMs = ev.durationMs();
    if (durMs <= 0 || ev.type != core::AssEventType::Dialogue) {
        return 0.0;
    }
    const std::string vis = ev.visibleText();
    size_t words = 0;
    bool inWord = false;
    for (size_t i = 0; i < vis.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(vis[i]);
        if (c == '\\' && i + 1 < vis.size() && (vis[i + 1] == 'N' || vis[i + 1] == 'n' || vis[i + 1] == 'h')) {
            inWord = false;
            ++i;
            continue;
        }
        if (std::isspace(c)) {
            inWord = false;
        } else if (!inWord) {
            inWord = true;
            ++words;
        }
    }
    return (static_cast<double>(words) * 60000.0) / static_cast<double>(durMs);
}

QString formatRawTextForDisplay(const std::string& raw, GridTagDisplayMode mode) {
    if (mode == GridTagDisplayMode::Raw) {
        return QString::fromStdString(raw);
    }
    if (mode == GridTagDisplayMode::Clean) {
        return QString::fromStdString(core::AssRichText::parse(raw).plainText());
    }
    // Icon mode (Aegisub-style): collapse each {...} block into a single subtle ◆ marker (UTF-8 safe)
    std::string utf8Out;
    utf8Out.reserve(raw.size());
    bool inBrace = false;
    for (const char ch : raw) {
        if (ch == '{' && !inBrace) {
            inBrace = true;
            utf8Out += "\xE2\x97\x86"; // UTF-8 ◆
        } else if (ch == '}' && inBrace) {
            inBrace = false;
        } else if (!inBrace) {
            utf8Out.push_back(ch);
        }
    }
    return QString::fromUtf8(utf8Out.data(), static_cast<qsizetype>(utf8Out.size()));
}

QString formatGridTextForDisplay(const core::AssEvent& ev, GridTagDisplayMode mode) {
    if (mode == GridTagDisplayMode::Clean) {
        return QString::fromStdString(ev.visibleText());
    }
    return formatRawTextForDisplay(ev.text, mode);
}

} // namespace

SubtitleTableModel::SubtitleTableModel(QObject* parent)
    : QAbstractTableModel(parent),
      m_document(core::AssDocument::createDefault()) {}

void SubtitleTableModel::setTagDisplayMode(GridTagDisplayMode mode) {
    if (m_tagDisplayMode == mode) {
        return;
    }
    m_tagDisplayMode = mode;
    if (rowCount() > 0) {
        emit dataChanged(index(0, ColText), index(rowCount() - 1, ColText), {Qt::DisplayRole});
    }
}

const SubtitleTableModel::RowDisplayCache& SubtitleTableModel::rowCache(int row) const {
    const size_t n = m_document.eventCount();
    if (m_rowCache.size() != n) {
        m_rowCache.assign(n, RowDisplayCache{});
    }
    auto& c = m_rowCache[static_cast<size_t>(row)];
    if (!c.valid) {
        const auto& ev = m_document.eventAt(static_cast<size_t>(row));
        c.cleanText = formatGridTextForDisplay(ev, GridTagDisplayMode::Clean);
        c.iconText = formatGridTextForDisplay(ev, GridTagDisplayMode::Icon);
        c.cps = ev.charactersPerSecond();
        c.wpm = computeWpm(ev);
        c.invalidTiming = (ev.type == core::AssEventType::Dialogue && ev.durationMs() <= 0);
        c.unclosedBrace = ev.richText().hasUnclosedBraces();
        c.valid = true;
    }
    return c;
}

void SubtitleTableModel::invalidateRowCache(int row) {
    if (row >= 0 && static_cast<size_t>(row) < m_rowCache.size()) {
        m_rowCache[static_cast<size_t>(row)].valid = false;
    }
    m_overlapCacheValid = false;
}

void SubtitleTableModel::ensureOverlapCache() const {
    const size_t n = m_document.eventCount();
    if (m_overlapCacheValid && m_overlapRows.size() == n) {
        return;
    }
    m_overlapRows.assign(n, false);
    std::map<int, std::vector<size_t>> byLayer;
    for (size_t i = 0; i < n; ++i) {
        const auto& ev = m_document.eventAt(i);
        if (ev.type == core::AssEventType::Dialogue && ev.end.milliseconds() > ev.start.milliseconds()) {
            byLayer[ev.layer].push_back(i);
        }
    }
    for (auto& [layer, indices] : byLayer) {
        (void)layer;
        if (indices.size() < 2) continue;
        std::sort(indices.begin(), indices.end(), [this](size_t a, size_t b) {
            return m_document.eventAt(a).start.milliseconds() < m_document.eventAt(b).start.milliseconds();
        });
        size_t maxEndIdx = indices[0];
        int64_t maxEndMs = m_document.eventAt(maxEndIdx).end.milliseconds();
        for (size_t k = 1; k < indices.size(); ++k) {
            const size_t curIdx = indices[k];
            const auto& cur = m_document.eventAt(curIdx);
            if (cur.start.milliseconds() < maxEndMs) {
                m_overlapRows[curIdx] = true;
                m_overlapRows[maxEndIdx] = true;
            }
            if (cur.end.milliseconds() > maxEndMs) {
                maxEndMs = cur.end.milliseconds();
                maxEndIdx = curIdx;
            }
        }
    }
    m_overlapCacheValid = true;
}

bool SubtitleTableModel::isRowOverlapping(int row) const {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return false;
    }
    ensureOverlapCache();
    return m_overlapRows[static_cast<size_t>(row)];
}

double SubtitleTableModel::rowWpm(int row) const {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return 0.0;
    }
    return rowCache(row).wpm;
}

void SubtitleTableModel::setReferenceDocument(std::shared_ptr<const core::AssDocument> refDoc) {
    m_refDoc = std::move(refDoc);
    m_referenceByStableId.clear();
    m_referenceIdentityWarning = false;
    m_referenceWarningMessage.clear();

    if (m_refDoc) {
        const auto reconciled = core::reconcileReferenceDocument(m_document, *m_refDoc);
        m_referenceByStableId = reconciled.matchedByStableId;

        // For external reference .ass files whose timing/actor metadata may differ from target,
        // bind remaining rows positionally up to min(eventCount), while flagging count mismatches.
        const size_t pairCount = std::min(m_document.eventCount(), m_refDoc->eventCount());
        for (size_t i = 0; i < pairCount; ++i) {
            const uint64_t sid = m_document.eventAt(i).stableId;
            if (sid != 0 && !m_referenceByStableId.contains(sid)) {
                m_referenceByStableId.emplace(sid, m_refDoc->eventAt(i).text);
            }
        }
        if (m_refDoc->eventCount() != m_document.eventCount()) {
            m_referenceIdentityWarning = true;
            m_referenceWarningMessage = QStringLiteral(
                "Reference script line count (%1) differs from active script (%2)."
            ).arg(m_refDoc->eventCount()).arg(m_document.eventCount());
        }
    }

    if (m_translatorMode && rowCount() > 0) {
        emit dataChanged(index(0, ColOriginal), index(rowCount() - 1, ColOriginal), {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole});
    }
    emit referenceTrackChanged();
}

void SubtitleTableModel::snapshotCurrentAsReference() {
    m_refDoc.reset();
    m_referenceByStableId.clear();
    m_referenceIdentityWarning = false;
    m_referenceWarningMessage.clear();

    const size_t n = m_document.eventCount();
    m_referenceByStableId.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const auto& ev = m_document.eventAt(i);
        if (ev.stableId != 0) {
            m_referenceByStableId.emplace(ev.stableId, ev.text);
        }
    }
    if (m_translatorMode && rowCount() > 0) {
        emit dataChanged(index(0, ColOriginal), index(rowCount() - 1, ColOriginal), {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole});
    }
    emit referenceTrackChanged();
}

void SubtitleTableModel::setReferenceMap(
    std::unordered_map<uint64_t, std::string> byStableId,
    bool identityWarning,
    QString warningMessage
) {
    m_refDoc.reset();
    m_referenceByStableId = std::move(byStableId);
    m_referenceIdentityWarning = identityWarning;
    m_referenceWarningMessage = std::move(warningMessage);
    if (m_translatorMode && rowCount() > 0) {
        emit dataChanged(index(0, ColOriginal), index(rowCount() - 1, ColOriginal), {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole});
    }
    emit referenceTrackChanged();
}

void SubtitleTableModel::clearReferenceMap() {
    m_refDoc.reset();
    m_referenceByStableId.clear();
    m_referenceIdentityWarning = false;
    m_referenceWarningMessage.clear();
    if (m_translatorMode && rowCount() > 0) {
        emit dataChanged(index(0, ColOriginal), index(rowCount() - 1, ColOriginal), {Qt::DisplayRole, Qt::EditRole, Qt::ToolTipRole});
    }
    emit referenceTrackChanged();
}

bool SubtitleTableModel::hasReferenceForRow(int row) const noexcept {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return false;
    }
    const uint64_t sid = m_document.eventAt(static_cast<size_t>(row)).stableId;
    return sid != 0 && m_referenceByStableId.contains(sid);
}

std::optional<std::string> SubtitleTableModel::rawReferenceTextForRow(int row) const {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return std::nullopt;
    }
    const uint64_t sid = m_document.eventAt(static_cast<size_t>(row)).stableId;
    if (sid == 0) {
        return std::nullopt;
    }
    const auto it = m_referenceByStableId.find(sid);
    if (it == m_referenceByStableId.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<QString> SubtitleTableModel::referenceTextForRow(int row, GridTagDisplayMode mode) const {
    const auto raw = rawReferenceTextForRow(row);
    if (!raw.has_value()) {
        return std::nullopt;
    }
    return formatRawTextForDisplay(*raw, mode);
}

void SubtitleTableModel::setTranslatorMode(bool enabled) {
    if (m_translatorMode == enabled) {
        return;
    }
    if (enabled) {
        beginInsertColumns(QModelIndex(), ColOriginal, ColOriginal);
        m_translatorMode = true;
        endInsertColumns();
    } else {
        beginRemoveColumns(QModelIndex(), ColOriginal, ColOriginal);
        m_translatorMode = false;
        endRemoveColumns();
    }
    emit translatorModeChanged(m_translatorMode);
}

void SubtitleTableModel::setEditOriginalEnabled(bool enabled) {
    m_editOriginalEnabled = enabled;
}

void SubtitleTableModel::setPlayheadMs(int64_t ms) {
    if (m_playheadMs == ms) {
        return;
    }
    m_playheadMs = ms;
    if (rowCount() > 0) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1), {Qt::BackgroundRole});
    }
}

void SubtitleTableModel::setDocument(core::AssDocument document) {
    beginResetModel();
    m_document = std::move(document);
    m_rowCache.clear();
    m_overlapRows.clear();
    m_overlapCacheValid = false;
    endResetModel();
    emit documentReset();
}

int SubtitleTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_document.eventCount());
}

int SubtitleTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return m_translatorMode ? ColCount : ColOriginal;
}

QVariant SubtitleTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 ||
        static_cast<size_t>(index.row()) >= m_document.eventCount()) {
        return {};
    }

    const auto& ev = m_document.eventAt(static_cast<size_t>(index.row()));

    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        switch (index.column()) {
            case ColIndex:
                return index.row() + 1;
            case ColLayer:
                return ev.layer;
            case ColStart:
                return QString::fromStdString(ev.start.toString());
            case ColEnd:
                return QString::fromStdString(ev.end.toString());
            case ColDuration:
                return (role == Qt::EditRole)
                           ? QString::number(static_cast<double>(ev.durationMs()) / 1000.0, 'f', 2)
                           : QString::number(static_cast<double>(ev.durationMs()) / 1000.0, 'f', 2) + QStringLiteral("s");
            case ColStyle:
                return QString::fromStdString(ev.style);
            case ColActor:
                return QString::fromStdString(ev.actor);
            case ColCps:
                return QString::number(rowCache(index.row()).cps, 'f', 1);
            case ColText:
                if (role == Qt::EditRole || m_tagDisplayMode == GridTagDisplayMode::Raw) {
                    return QString::fromStdString(ev.text);
                }
                return (m_tagDisplayMode == GridTagDisplayMode::Clean)
                           ? rowCache(index.row()).cleanText
                           : rowCache(index.row()).iconText;
            case ColOriginal: {
                const auto rawRef = rawReferenceTextForRow(index.row());
                if (!rawRef.has_value()) {
                    return QString();
                }
                if (role == Qt::EditRole || m_tagDisplayMode == GridTagDisplayMode::Raw) {
                    return QString::fromStdString(*rawRef);
                }
                return formatRawTextForDisplay(*rawRef, m_tagDisplayMode);
            }
            default:
                return {};
        }
    }

    if (role == Qt::ToolTipRole) {
        const auto& rc = rowCache(index.row());
        if (index.column() == ColCps || index.column() == ColText) {
            QString tip = QStringLiteral("CPS: %1 • WPM: %2")
                              .arg(rc.cps, 0, 'f', 1)
                              .arg(rc.wpm, 0, 'f', 0);
            if (rc.wpm > kWpmWarnThreshold) {
                tip += QStringLiteral("\n⚠ High WPM (>%1 WPM)").arg(static_cast<int>(kWpmWarnThreshold));
            }
            if (isRowOverlapping(index.row())) {
                tip += QStringLiteral("\n⚠ Same-layer overlap detected");
            }
            return tip;
        }
    }

    if (role == Qt::TextAlignmentRole) {
        switch (index.column()) {
            case ColIndex:
            case ColLayer:
            case ColDuration:
            case ColCps:
                return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
            case ColStart:
            case ColEnd:
                return static_cast<int>(Qt::AlignCenter);
            default:
                return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
        }
    }

    if (role == Qt::ForegroundRole) {
        if (ev.type == core::AssEventType::Comment) {
            return QBrush(QColor(130, 140, 165));
        }
        if (index.column() == ColOriginal) {
            return QBrush(QColor(172, 184, 208));
        }
        if (index.column() == ColCps) {
            const auto& rc = rowCache(index.row());
            if (rc.cps > kCpsErrorThreshold || rc.wpm > kWpmWarnThreshold) {
                return QBrush(QColor(235, 95, 95));
            }
            if (rc.cps > kCpsWarnThreshold) {
                return QBrush(QColor(235, 185, 85));
            }
            return QBrush(QColor(115, 200, 130));
        }
    }

    if (role == Qt::BackgroundRole) {
        const auto& rc = rowCache(index.row());
        if (rc.invalidTiming || rc.unclosedBrace) {
            return QBrush(QColor(110, 34, 42, 65));
        }
        if (isRowOverlapping(index.row())) {
            return QBrush(QColor(150, 92, 24, 52));
        }
        if (m_playheadMs >= 0 && ev.type == core::AssEventType::Dialogue &&
            m_playheadMs >= ev.start.milliseconds() && m_playheadMs < ev.end.milliseconds()) {
            return QBrush(QColor(59, 142, 234, 42));
        }
    }

    if (role == Qt::FontRole && ev.type == core::AssEventType::Comment) {
        QFont font;
        font.setItalic(true);
        return font;
    }

    return {};
}

Qt::ItemFlags SubtitleTableModel::flags(const QModelIndex& index) const {
    const Qt::ItemFlags base = QAbstractTableModel::flags(index);
    if (!index.isValid()) {
        return base;
    }
    // G5 Translate Loop safety: only Text can be edited in Translation Mode (timing/style/layer/actor locked).
    if (m_translatorMode) {
        if (index.column() == ColText) {
            return base | Qt::ItemIsEditable;
        }
        if (index.column() == ColOriginal && m_editOriginalEnabled) {
            return base | Qt::ItemIsEditable;
        }
        return base;
    }
    switch (index.column()) {
        case ColLayer:
        case ColStart:
        case ColEnd:
        case ColDuration:
        case ColStyle:
        case ColActor:
        case ColText:
            return base | Qt::ItemIsEditable;
        case ColOriginal:
            return m_editOriginalEnabled ? (base | Qt::ItemIsEditable) : base;
        default:
            return base;
    }
}

bool SubtitleTableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::EditRole || !index.isValid() || index.row() < 0 ||
        static_cast<size_t>(index.row()) >= m_document.eventCount()) {
        return false;
    }

    const int row = index.row();
    if (index.column() == ColOriginal) {
        if (!m_editOriginalEnabled) {
            return false;
        }
        const uint64_t sid = m_document.eventAt(static_cast<size_t>(row)).stableId;
        if (sid == 0 || !m_referenceByStableId.contains(sid)) {
            return false;
        }
        QString raw = value.toString();
        raw.replace(QStringLiteral("\r\n"), QStringLiteral("\\N"));
        raw.replace(QLatin1Char('\n'), QStringLiteral("\\N"));
        raw.replace(QLatin1Char('\r'), QStringLiteral("\\N"));
        const std::string newText = raw.toStdString();
        if (m_referenceByStableId[sid] == newText) {
            return false;
        }
        m_referenceByStableId[sid] = newText;
        if (m_refDoc && static_cast<size_t>(row) < m_refDoc->eventCount()) {
            auto nextRef = std::make_shared<core::AssDocument>(*m_refDoc);
            core::AssEvent refEv = nextRef->eventAt(static_cast<size_t>(row));
            refEv.text = newText;
            nextRef->setEvent(static_cast<size_t>(row), refEv);
            m_refDoc = std::move(nextRef);
        }
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
        emit referenceTrackChanged();
        return true;
    }

    if (m_translatorMode && index.column() != ColText) {
        return false;
    }

    const core::AssEvent before = m_document.eventAt(static_cast<size_t>(row));
    core::AssEvent after = before;
    const QString textVal = value.toString().trimmed();
    QString undoLabel = QStringLiteral("Edit Subtitle Cell");

    switch (index.column()) {
        case ColLayer: {
            bool ok = false;
            const int parsed = textVal.toInt(&ok);
            if (!ok) {
                return false;
            }
            after.layer = std::max(0, parsed);
            undoLabel = QStringLiteral("Edit Layer");
            break;
        }
        case ColStart: {
            const auto parsed = core::AssTime::parseFlexible(textVal.toStdString());
            if (!parsed) {
                return false;
            }
            after.start = *parsed;
            if (after.end < after.start) {
                after.end = after.start;
            }
            undoLabel = QStringLiteral("Edit Start Time");
            break;
        }
        case ColEnd: {
            const auto parsed = core::AssTime::parseFlexible(textVal.toStdString());
            if (!parsed) {
                return false;
            }
            after.end = std::max(after.start, *parsed);
            undoLabel = QStringLiteral("Edit End Time");
            break;
        }
        case ColDuration: {
            QString cleaned = textVal;
            bool isMs = false;
            if (cleaned.endsWith(QLatin1String("ms"), Qt::CaseInsensitive)) {
                cleaned.chop(2);
                isMs = true;
            } else if (cleaned.endsWith(QLatin1Char('s'), Qt::CaseInsensitive)) {
                cleaned.chop(1);
            }
            cleaned = cleaned.trimmed();
            bool ok = false;
            const double num = cleaned.toDouble(&ok);
            int64_t durMs = -1;
            const double scaledMs = isMs ? num : (num * 1000.0);
            if (ok && std::isfinite(scaledMs) && scaledMs >= 0.0 && scaledMs <= 86400000.0) {
                durMs = static_cast<int64_t>(std::llround(scaledMs));
            } else if (const auto parsed = core::AssTime::parseFlexible(textVal.toStdString())) {
                durMs = parsed->milliseconds();
            }
            if (durMs < 0) {
                return false;
            }
            after.end = after.start + durMs;
            undoLabel = QStringLiteral("Edit Duration");
            break;
        }
        case ColStyle:
            after.style = textVal.toStdString();
            undoLabel = QStringLiteral("Edit Style");
            break;
        case ColActor:
            after.actor = textVal.toStdString();
            undoLabel = QStringLiteral("Edit Actor");
            break;
        case ColText: {
            QString raw = value.toString();
            raw.replace(QStringLiteral("\r\n"), QStringLiteral("\\N"));
            raw.replace(QLatin1Char('\n'), QStringLiteral("\\N"));
            raw.replace(QLatin1Char('\r'), QStringLiteral("\\N"));
            after.text = raw.toStdString();
            undoLabel = QStringLiteral("Edit Subtitle Text");
            break;
        }
        default:
            return false;
    }

    if (after.layer == before.layer &&
        after.start == before.start &&
        after.end == before.end &&
        after.style == before.style &&
        after.actor == before.actor &&
        after.text == before.text) {
        return false;
    }

    if (m_undoStack) {
        m_undoStack->push(new EditEventCommand(this, row, before, after, undoLabel));
    } else {
        replaceEvent(row, after);
    }
    return true;
}

QVariant SubtitleTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole) {
        return {};
    }
    if (orientation == Qt::Horizontal) {
        switch (section) {
            case ColIndex: return QStringLiteral("#");
            case ColLayer: return QStringLiteral("L");
            case ColStart: return QStringLiteral("Start");
            case ColEnd: return QStringLiteral("End");
            case ColDuration: return QStringLiteral("Dur");
            case ColStyle: return QStringLiteral("Style");
            case ColActor: return QStringLiteral("Actor");
            case ColCps: return QStringLiteral("CPS");
            case ColText: return QStringLiteral("Text");
            case ColOriginal: return QStringLiteral("Original");
            default: return {};
        }
    }
    return section + 1;
}

const core::AssEvent* SubtitleTableModel::eventAt(int row) const noexcept {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return nullptr;
    }
    return &m_document.eventAt(static_cast<size_t>(row));
}

void SubtitleTableModel::replaceEvent(int row, const core::AssEvent& event) {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return;
    }
    m_document.setEvent(static_cast<size_t>(row), event);
    invalidateRowCache(row);
    emit dataChanged(index(row, 0), index(row, columnCount() - 1));
    emit eventModified(row);
}

void SubtitleTableModel::insertEvent(int row, const core::AssEvent& event) {
    const int clamped = std::clamp(row, 0, rowCount());
    beginInsertRows(QModelIndex(), clamped, clamped);
    m_document.insertEvent(static_cast<size_t>(clamped), event);
    if (m_rowCache.size() + 1 == m_document.eventCount()) {
        m_rowCache.insert(
            m_rowCache.begin() + static_cast<std::ptrdiff_t>(clamped),
            RowDisplayCache{}
        );
    } else if (!m_rowCache.empty()) {
        m_rowCache.clear();
    }
    m_overlapCacheValid = false;
    endInsertRows();
    emit eventModified(clamped);
}

void SubtitleTableModel::removeEvent(int row) {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return;
    }
    beginRemoveRows(QModelIndex(), row, row);
    m_document.removeEvent(static_cast<size_t>(row));
    if (m_rowCache.size() == m_document.eventCount() + 1) {
        m_rowCache.erase(m_rowCache.begin() + static_cast<std::ptrdiff_t>(row));
    } else if (!m_rowCache.empty()) {
        m_rowCache.clear();
    }
    m_overlapCacheValid = false;
    endRemoveRows();
}

} // namespace aegicut::ui

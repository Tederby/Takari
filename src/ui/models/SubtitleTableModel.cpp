#include "ui/models/SubtitleTableModel.hpp"

#include "ui/models/UndoCommands.hpp"

#include <QBrush>
#include <QColor>
#include <QFont>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aegicut::ui {

namespace {

QString formatGridTextForDisplay(const core::AssEvent& ev, GridTagDisplayMode mode) {
    if (mode == GridTagDisplayMode::Raw) {
        return QString::fromStdString(ev.text);
    }
    if (mode == GridTagDisplayMode::Clean) {
        return QString::fromStdString(ev.visibleText());
    }
    // Icon mode (Aegisub-style): collapse each {...} block into a single subtle ◆ marker (UTF-8 safe)
    const std::string& raw = ev.text;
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
}

void SubtitleTableModel::setDocument(core::AssDocument document) {
    beginResetModel();
    m_document = std::move(document);
    m_rowCache.clear();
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
    return ColCount;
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
            default:
                return {};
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
        if (index.column() == ColCps) {
            const double cps = rowCache(index.row()).cps;
            if (cps > kCpsErrorThreshold) {
                return QBrush(QColor(235, 95, 95));
            }
            if (cps > kCpsWarnThreshold) {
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
    switch (index.column()) {
        case ColLayer:
        case ColStart:
        case ColEnd:
        case ColDuration:
        case ColStyle:
        case ColActor:
        case ColText:
            return base | Qt::ItemIsEditable;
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
    emit dataChanged(index(row, 0), index(row, ColCount - 1));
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
    endRemoveRows();
}

} // namespace aegicut::ui

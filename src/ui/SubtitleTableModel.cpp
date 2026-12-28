#include "ui/SubtitleTableModel.hpp"

#include <QBrush>
#include <QColor>
#include <QFont>

namespace aegicut::ui {

SubtitleTableModel::SubtitleTableModel(QObject* parent)
    : QAbstractTableModel(parent),
      m_document(core::AssDocument::createDefault()) {}

void SubtitleTableModel::setDocument(core::AssDocument document) {
    beginResetModel();
    m_document = std::move(document);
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

    if (role == Qt::DisplayRole) {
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
                return QString::number(static_cast<double>(ev.durationMs()) / 1000.0, 'f', 2) + QStringLiteral("s");
            case ColStyle:
                return QString::fromStdString(ev.style);
            case ColActor:
                return QString::fromStdString(ev.actor);
            case ColCps:
                return QString::number(ev.charactersPerSecond(), 'f', 1);
            case ColText:
                return QString::fromStdString(ev.text);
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
            const double cps = ev.charactersPerSecond();
            if (cps > 20.0) {
                return QBrush(QColor(235, 95, 95));
            }
            if (cps > 15.0) {
                return QBrush(QColor(235, 185, 85));
            }
            return QBrush(QColor(115, 200, 130));
        }
    }

    if (role == Qt::FontRole && ev.type == core::AssEventType::Comment) {
        QFont font;
        font.setItalic(true);
        return font;
    }

    return {};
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
    emit dataChanged(index(row, 0), index(row, ColCount - 1));
    emit eventModified(row);
}

void SubtitleTableModel::insertEvent(int row, const core::AssEvent& event) {
    const int clamped = std::clamp(row, 0, rowCount());
    beginInsertRows(QModelIndex(), clamped, clamped);
    m_document.insertEvent(static_cast<size_t>(clamped), event);
    endInsertRows();
    emit eventModified(clamped);
}

void SubtitleTableModel::removeEvent(int row) {
    if (row < 0 || static_cast<size_t>(row) >= m_document.eventCount()) {
        return;
    }
    beginRemoveRows(QModelIndex(), row, row);
    m_document.removeEvent(static_cast<size_t>(row));
    endRemoveRows();
}

} // namespace aegicut::ui

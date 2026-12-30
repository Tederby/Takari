#include "ui/dialogs/CommandPaletteDialog.hpp"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace aegicut::ui {

namespace {

constexpr int kRoleCategory = Qt::UserRole + 1;
constexpr int kRoleTitle = Qt::UserRole + 2;
constexpr int kRoleSubtitle = Qt::UserRole + 3;
constexpr int kRoleShortcut = Qt::UserRole + 4;

class CommandPaletteDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(
        QPainter* painter,
        const QStyleOptionViewItem& option,
        const QModelIndex& index
    ) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        const QRect r = option.rect;
        const bool selected = (option.state & QStyle::State_Selected) != 0;
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;

        if (selected) {
            painter->fillRect(r, QColor(42, 68, 108));
        } else if (hovered) {
            painter->fillRect(r, QColor(36, 40, 50));
        }

        const QString category = index.data(kRoleCategory).toString();
        const QString title = index.data(kRoleTitle).toString();
        const QString subtitle = index.data(kRoleSubtitle).toString();
        const QString shortcut = index.data(kRoleShortcut).toString();

        int x = r.left() + 8;
        const int cy = r.center().y();

        // Category pill
        QFont catFont = option.font;
        catFont.setPointSizeF(7.5);
        catFont.setWeight(QFont::DemiBold);
        const QFontMetrics catFm(catFont);
        const int catW = std::max(54, catFm.horizontalAdvance(category) + 12);
        const int catH = 18;
        const QRect catRect(x, cy - catH / 2, catW, catH);
        painter->setPen(QColor(58, 66, 84));
        painter->setBrush(selected ? QColor(59, 142, 234, 70) : QColor(32, 36, 46));
        painter->drawRoundedRect(catRect, 3.0, 3.0);
        painter->setFont(catFont);
        painter->setPen(selected ? QColor(200, 224, 255) : QColor(148, 160, 184));
        painter->drawText(catRect, Qt::AlignCenter, category);
        x = catRect.right() + 10;

        // Right-aligned shortcut hint
        int rightLimit = r.right() - 10;
        if (!shortcut.isEmpty()) {
            QFont scFont = option.font;
            scFont.setPointSizeF(8.0);
            const QFontMetrics scFm(scFont);
            const int scW = scFm.horizontalAdvance(shortcut) + 12;
            const int scH = 18;
            const QRect scRect(rightLimit - scW, cy - scH / 2, scW, scH);
            painter->setPen(QColor(64, 70, 86));
            painter->setBrush(QColor(25, 28, 35));
            painter->drawRoundedRect(scRect, 3.0, 3.0);
            painter->setFont(scFont);
            painter->setPen(QColor(205, 212, 226));
            painter->drawText(scRect, Qt::AlignCenter, shortcut);
            rightLimit = scRect.left() - 10;
        }

        const int textW = std::max(40, rightLimit - x);
        QFont titleFont = option.font;
        titleFont.setPointSizeF(9.0);
        titleFont.setWeight(selected ? QFont::DemiBold : QFont::Normal);
        painter->setFont(titleFont);
        painter->setPen(selected ? QColor(242, 246, 255) : QColor(224, 228, 236));
        const QFontMetrics titleFm(titleFont);
        if (subtitle.isEmpty()) {
            painter->drawText(
                QRect(x, r.top(), textW, r.height()),
                Qt::AlignVCenter | Qt::AlignLeft,
                titleFm.elidedText(title, Qt::ElideRight, textW)
            );
        } else {
            const QString elidedTitle = titleFm.elidedText(title, Qt::ElideRight, textW);
            const int titleW = titleFm.horizontalAdvance(elidedTitle);
            painter->drawText(
                QRect(x, r.top(), titleW + 2, r.height()),
                Qt::AlignVCenter | Qt::AlignLeft,
                elidedTitle
            );
            const int subX = x + titleW + 10;
            const int subW = rightLimit - subX;
            if (subW > 24) {
                QFont subFont = option.font;
                subFont.setPointSizeF(8.0);
                painter->setFont(subFont);
                painter->setPen(selected ? QColor(186, 206, 235) : QColor(124, 132, 150));
                const QFontMetrics subFm(subFont);
                painter->drawText(
                    QRect(subX, r.top(), subW, r.height()),
                    Qt::AlignVCenter | Qt::AlignLeft,
                    subFm.elidedText(subtitle, Qt::ElideRight, subW)
                );
            }
        }

        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem& /*option*/, const QModelIndex& /*index*/) const override {
        return QSize(480, 30);
    }
};

bool isWordStart(const QString& text, qsizetype idx) {
    if (idx == 0) {
        return true;
    }
    const QChar prev = text[idx - 1];
    const QChar cur = text[idx];
    if (prev == QLatin1Char(' ') || prev == QLatin1Char('_') || prev == QLatin1Char('-') ||
        prev == QLatin1Char('/') || prev == QLatin1Char(':') || prev == QLatin1Char('(') ||
        prev == QLatin1Char('&')) {
        return true;
    }
    return prev.isLower() && cur.isUpper();
}

} // namespace

CommandPaletteDialog::CommandPaletteDialog(
    std::vector<CommandPaletteItem> items,
    QWidget* parent
)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint),
      m_items(std::move(items)) {
    setObjectName(QStringLiteral("CommandPaletteDialog"));
    setWindowTitle(QStringLiteral("Command Palette"));
    setModal(true);
    resize(560, 390);

    setStyleSheet(QStringLiteral(
        "#CommandPaletteDialog {"
        "  background-color: #1c1f26;"
        "  border: 1px solid #3b8eea;"
        "  border-radius: 6px;"
        "}"
        "QLineEdit {"
        "  background-color: #14161b;"
        "  color: #edf1f8;"
        "  border: 1px solid #2e3442;"
        "  border-radius: 4px;"
        "  padding: 6px 10px;"
        "  font-size: 13px;"
        "}"
        "QLineEdit:focus {"
        "  border-color: #3b8eea;"
        "}"
        "QListWidget {"
        "  background-color: #181a21;"
        "  border: 1px solid #262b36;"
        "  border-radius: 4px;"
        "  outline: 0;"
        "}"
    ));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 8);
    root->setSpacing(6);

    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(6);
    auto* titleLbl = new QLabel(QStringLiteral("Command Palette"), this);
    titleLbl->setStyleSheet(QStringLiteral("color: #9ba5b8; font-size: 11px; font-weight: 600;"));
    auto* hintLbl = new QLabel(QStringLiteral("↑↓ Navigate  •  Enter Execute  •  Esc Close"), this);
    hintLbl->setStyleSheet(QStringLiteral("color: #6b7488; font-size: 10px;"));
    headerRow->addWidget(titleLbl);
    headerRow->addStretch();
    headerRow->addWidget(hintLbl);
    root->addLayout(headerRow);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search commands, tools, dialogs, workspaces, Lua scripts..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->installEventFilter(this);
    root->addWidget(m_searchEdit);

    m_listWidget = new QListWidget(this);
    m_listWidget->setItemDelegate(new CommandPaletteDelegate(m_listWidget));
    m_listWidget->setUniformItemSizes(true);
    m_listWidget->setMouseTracking(true);
    root->addWidget(m_listWidget, 1);

    connect(m_searchEdit, &QLineEdit::textChanged, this, &CommandPaletteDialog::rebuildFilteredList);
    connect(m_listWidget, &QListWidget::itemActivated, this, [this](QListWidgetItem*) {
        executeSelected();
    });
    connect(m_listWidget, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
        executeSelected();
    });

    rebuildFilteredList(QString());
    m_searchEdit->setFocus(Qt::OtherFocusReason);
}

int CommandPaletteDialog::fuzzyScore(const QString& query, const QString& text) {
    const QString q = query.trimmed().toLower();
    if (q.isEmpty()) {
        return 0;
    }
    if (text.isEmpty()) {
        return -1;
    }
    const QString tLower = text.toLower();

    // Fast exact substring bonus
    const qsizetype subIdx = tLower.indexOf(q);
    if (subIdx >= 0) {
        int score = 200;
        if (subIdx == 0) {
            score += 120;
        } else if (isWordStart(text, subIdx)) {
            score += 80;
        }
        score -= static_cast<int>(std::min<qsizetype>(subIdx, 60));
        return score;
    }

    // Sequential fuzzy / initialism matching
    qsizetype ti = 0;
    qsizetype lastMatch = -2;
    int score = 0;
    int consecutive = 0;
    for (qsizetype qi = 0; qi < q.size(); ++qi) {
        const QChar qc = q[qi];
        if (qc.isSpace()) {
            continue;
        }
        qsizetype found = -1;
        // Prefer word-boundary match first for initialisms (e.g. "sm" -> "Style Manager")
        for (qsizetype k = ti; k < tLower.size(); ++k) {
            if (tLower[k] == qc && isWordStart(text, k)) {
                found = k;
                break;
            }
        }
        if (found < 0) {
            found = tLower.indexOf(qc, ti);
        }
        if (found < 0) {
            return -1;
        }

        score += 10;
        if (found == 0) {
            score += 20;
        } else if (isWordStart(text, found)) {
            score += 18;
        }
        if (found == lastMatch + 1) {
            ++consecutive;
            score += 12 * consecutive;
        } else {
            consecutive = 0;
            score -= static_cast<int>(std::min<qsizetype>(found - ti, 15));
        }
        lastMatch = found;
        ti = found + 1;
    }
    return std::max(1, score);
}

int CommandPaletteDialog::matchCount() const noexcept {
    return m_listWidget ? m_listWidget->count() : 0;
}

void CommandPaletteDialog::setFilterText(const QString& text) {
    if (m_searchEdit) {
        m_searchEdit->setText(text);
    }
}

void CommandPaletteDialog::rebuildFilteredList(const QString& query) {
    if (!m_listWidget) {
        return;
    }

    struct ScoredEntry {
        int index{0};
        int score{0};
    };
    std::vector<ScoredEntry> matches;
    matches.reserve(m_items.size());

    const QString trimmed = query.trimmed();
    for (size_t i = 0; i < m_items.size(); ++i) {
        const auto& item = m_items[i];
        int best = -1;
        if (trimmed.isEmpty()) {
            best = 0;
        } else {
            const int titleScore = fuzzyScore(trimmed, item.title);
            if (titleScore >= 0) {
                best = std::max(best, titleScore + 40);
            }
            const QString combined = QStringLiteral("%1 %2 %3 %4")
                                         .arg(item.category, item.title, item.subtitle, item.shortcutHint);
            const int fullScore = fuzzyScore(trimmed, combined);
            if (fullScore >= 0) {
                best = std::max(best, fullScore);
            }
        }
        if (best >= 0) {
            matches.push_back(ScoredEntry{static_cast<int>(i), best});
        }
    }

    if (!trimmed.isEmpty()) {
        std::stable_sort(matches.begin(), matches.end(), [](const ScoredEntry& a, const ScoredEntry& b) {
            return a.score > b.score;
        });
    }

    m_listWidget->clear();
    m_filteredIndices.clear();
    m_filteredIndices.reserve(matches.size());

    for (const auto& entry : matches) {
        const auto& item = m_items[static_cast<size_t>(entry.index)];
        auto* listItem = new QListWidgetItem(item.title);
        listItem->setData(kRoleCategory, item.category);
        listItem->setData(kRoleTitle, item.title);
        listItem->setData(kRoleSubtitle, item.subtitle);
        listItem->setData(kRoleShortcut, item.shortcutHint);
        m_listWidget->addItem(listItem);
        m_filteredIndices.push_back(entry.index);
    }

    if (m_listWidget->count() > 0) {
        m_listWidget->setCurrentRow(0);
    }
}

bool CommandPaletteDialog::executeSelected() {
    if (!m_listWidget) {
        return false;
    }
    const int row = m_listWidget->currentRow();
    if (row < 0 || static_cast<size_t>(row) >= m_filteredIndices.size()) {
        return false;
    }
    const int itemIdx = m_filteredIndices[static_cast<size_t>(row)];
    if (itemIdx < 0 || static_cast<size_t>(itemIdx) >= m_items.size()) {
        return false;
    }
    auto callback = m_items[static_cast<size_t>(itemIdx)].callback;
    accept();
    if (callback) {
        callback();
    }
    return true;
}

bool CommandPaletteDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_searchEdit && event->type() == QEvent::KeyPress) {
        const auto* ke = static_cast<const QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Down) {
            if (m_listWidget && m_listWidget->count() > 0) {
                const int next = std::min(m_listWidget->currentRow() + 1, m_listWidget->count() - 1);
                m_listWidget->setCurrentRow(next);
            }
            return true;
        }
        if (ke->key() == Qt::Key_Up) {
            if (m_listWidget && m_listWidget->count() > 0) {
                const int prev = std::max(m_listWidget->currentRow() - 1, 0);
                m_listWidget->setCurrentRow(prev);
            }
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            executeSelected();
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            reject();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

} // namespace aegicut::ui

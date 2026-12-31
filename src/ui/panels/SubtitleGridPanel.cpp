#include "ui/panels/SubtitleGridPanel.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QAbstractItemView>
#include <QActionGroup>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QMenu>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <set>

namespace aegicut::ui {

// ---------------- SubtitleFilterProxyModel ----------------

SubtitleFilterProxyModel::SubtitleFilterProxyModel(SubtitleTableModel* source, QObject* parent)
    : QSortFilterProxyModel(parent), m_source(source) {
    setSourceModel(source);
    setDynamicSortFilter(false);
}

void SubtitleFilterProxyModel::setSearchText(const QString& text) {
    const QString trimmed = text.trimmed();
    if (m_searchText == trimmed) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_searchText = trimmed;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_searchText = trimmed;
    invalidateFilter();
#endif
}

void SubtitleFilterProxyModel::setStyleFilter(const QString& styleName) {
    if (m_styleFilter == styleName) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_styleFilter = styleName;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_styleFilter = styleName;
    invalidateFilter();
#endif
}

void SubtitleFilterProxyModel::setLayerFilter(int layer) {
    if (m_layerFilter == layer) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_layerFilter = layer;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_layerFilter = layer;
    invalidateFilter();
#endif
}

void SubtitleFilterProxyModel::setActorFilter(const QString& actor) {
    if (m_actorFilter == actor) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_actorFilter = actor;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_actorFilter = actor;
    invalidateFilter();
#endif
}

void SubtitleFilterProxyModel::setFilterKind(GridFilterKind kind) {
    if (m_kind == kind) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    m_kind = kind;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_kind = kind;
    invalidateFilter();
#endif
}

void SubtitleFilterProxyModel::setPinnedSourceRow(int sourceRow) {
    if (m_pinnedSourceRow == sourceRow) {
        return;
    }
    const int prevPinned = m_pinnedSourceRow;
    const bool needShowNew = (sourceRow >= 0 && mapSourceToProxyRow(sourceRow) < 0);
    const bool shouldRefresh = isFilterActive() && (prevPinned >= 0 || needShowNew);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (shouldRefresh) {
        beginFilterChange();
    }
    m_pinnedSourceRow = sourceRow;
    if (shouldRefresh) {
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
    }
#else
    m_pinnedSourceRow = sourceRow;
    if (shouldRefresh) {
        invalidateFilter();
    }
#endif
}

bool SubtitleFilterProxyModel::isFilterActive() const noexcept {
    return !m_searchText.isEmpty() || !m_styleFilter.isEmpty() || !m_actorFilter.isEmpty() ||
           m_layerFilter >= 0 || m_kind != GridFilterKind::All;
}

int SubtitleFilterProxyModel::mapProxyToSourceRow(int proxyRow) const {
    if (proxyRow < 0 || proxyRow >= rowCount()) {
        return -1;
    }
    const QModelIndex srcIdx = mapToSource(index(proxyRow, 0));
    return srcIdx.isValid() ? srcIdx.row() : -1;
}

int SubtitleFilterProxyModel::mapSourceToProxyRow(int sourceRow) const {
    if (!m_source || sourceRow < 0 || sourceRow >= m_source->rowCount()) {
        return -1;
    }
    const QModelIndex proxyIdx = mapFromSource(m_source->index(sourceRow, 0));
    return proxyIdx.isValid() ? proxyIdx.row() : -1;
}

bool SubtitleFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex& /*sourceParent*/) const {
    if (!isFilterActive()) {
        return true;
    }
    if (sourceRow >= 0 && sourceRow == m_pinnedSourceRow) {
        return true;
    }
    const auto* ev = m_source ? m_source->eventAt(sourceRow) : nullptr;
    if (!ev) {
        return false;
    }

    switch (m_kind) {
        case GridFilterKind::DialogueOnly:
            if (ev->type != core::AssEventType::Dialogue) return false;
            break;
        case GridFilterKind::CommentsOnly:
            if (ev->type != core::AssEventType::Comment) return false;
            break;
        case GridFilterKind::HighCps:
            if (ev->charactersPerSecond() <= kCpsErrorThreshold) return false;
            break;
        case GridFilterKind::All:
        default:
            break;
    }

    if (m_layerFilter >= 0 && ev->layer != m_layerFilter) {
        return false;
    }

    if (!m_actorFilter.isEmpty()) {
        if (QString::fromStdString(ev->actor) != m_actorFilter) {
            return false;
        }
    }

    if (!m_styleFilter.isEmpty()) {
        if (QString::fromStdString(ev->style) != m_styleFilter) {
            return false;
        }
    }

    if (!m_searchText.isEmpty()) {
        const QString visible = QString::fromStdString(ev->visibleText());
        const QString raw = QString::fromStdString(ev->text);
        const QString actor = QString::fromStdString(ev->actor);
        const QString style = QString::fromStdString(ev->style);
        const bool match = visible.contains(m_searchText, Qt::CaseInsensitive) ||
                           raw.contains(m_searchText, Qt::CaseInsensitive) ||
                           actor.contains(m_searchText, Qt::CaseInsensitive) ||
                           style.contains(m_searchText, Qt::CaseInsensitive);
        if (!match) {
            return false;
        }
    }

    return true;
}

// ---------------- SubtitleGridPanel ----------------

SubtitleGridPanel::SubtitleGridPanel(SubtitleTableModel* model, QWidget* parent)
    : QWidget(parent), m_model(model) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Compact NLE Bin-style Filter Bar (28px, fits gracefully at 380-420px without crowding search)
    auto* filterBar = new QWidget(this);
    filterBar->setObjectName(QStringLiteral("gridFilterBar"));
    filterBar->setFixedHeight(28);
    auto* barLayout = new QHBoxLayout(filterBar);
    barLayout->setContentsMargins(5, 3, 5, 3);
    barLayout->setSpacing(3);

    m_searchEdit = new QLineEdit(filterBar);
    m_searchEdit->setPlaceholderText(QStringLiteral("Filter... (Ctrl+F)"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedHeight(22);
    m_searchEdit->setMinimumWidth(72);
    m_searchEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    m_styleFilter = new QComboBox(filterBar);
    m_styleFilter->setFixedHeight(22);
    m_styleFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_styleFilter->setMinimumContentsLength(5);
    m_styleFilter->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_styleFilter->setMinimumWidth(64);
    m_styleFilter->setMaximumWidth(120);
    if (auto* view = m_styleFilter->view()) {
        view->setMinimumWidth(140);
    }
    m_styleFilter->setToolTip(QStringLiteral("Filter rows by ASS Style"));
    installWheelScrollGuard(m_styleFilter);

    m_layerFilter = new QComboBox(filterBar);
    m_layerFilter->setFixedHeight(22);
    m_layerFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_layerFilter->setMinimumContentsLength(3);
    m_layerFilter->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_layerFilter->setMinimumWidth(54);
    m_layerFilter->setMaximumWidth(86);
    if (auto* view = m_layerFilter->view()) {
        view->setMinimumWidth(110);
    }
    m_layerFilter->setToolTip(QStringLiteral("Filter rows by ASS Layer"));
    installWheelScrollGuard(m_layerFilter);

    m_actorFilter = new QComboBox(filterBar);
    m_actorFilter->setFixedHeight(22);
    m_actorFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_actorFilter->setMinimumContentsLength(4);
    m_actorFilter->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_actorFilter->setMinimumWidth(62);
    m_actorFilter->setMaximumWidth(112);
    if (auto* view = m_actorFilter->view()) {
        view->setMinimumWidth(140);
    }
    m_actorFilter->setToolTip(QStringLiteral("Filter rows by Actor / Speaker"));
    installWheelScrollGuard(m_actorFilter);

    m_kindFilter = new QComboBox(filterBar);
    m_kindFilter->setFixedHeight(22);
    m_kindFilter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_kindFilter->setMinimumContentsLength(5);
    m_kindFilter->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_kindFilter->setMinimumWidth(72);
    m_kindFilter->setMaximumWidth(112);
    if (auto* view = m_kindFilter->view()) {
        view->setMinimumWidth(140);
    }
    m_kindFilter->addItem(QStringLiteral("All Lines"), static_cast<int>(GridFilterKind::All));
    m_kindFilter->addItem(QStringLiteral("Dialogue"), static_cast<int>(GridFilterKind::DialogueOnly));
    m_kindFilter->addItem(QStringLiteral("Comments"), static_cast<int>(GridFilterKind::CommentsOnly));
    m_kindFilter->addItem(
        QStringLiteral("High CPS (>%1)").arg(static_cast<int>(kCpsErrorThreshold)),
        static_cast<int>(GridFilterKind::HighCps)
    );
    m_kindFilter->setToolTip(QStringLiteral("Filter rows by line type or reading speed"));
    installWheelScrollGuard(m_kindFilter);

    m_tagModeBtn = new QToolButton(filterBar);
    m_tagModeBtn->setProperty("compact", true);
    m_tagModeBtn->setFixedHeight(22);
    m_tagModeBtn->setPopupMode(QToolButton::InstantPopup);
    m_tagModeBtn->setText(QStringLiteral("Clean ▾"));
    m_tagModeBtn->setToolTip(QStringLiteral("Control how {\\override} and {\\k} tags display in the Grid Text column (editing always preserves raw tags)"));

    auto* tagModeMenu = new QMenu(m_tagModeBtn);
    auto* tagModeGroup = new QActionGroup(tagModeMenu);
    tagModeGroup->setExclusive(true);
    auto addTagModeAction = [&](const QString& menuLabel, const QString& btnLabel, GridTagDisplayMode mode, bool checked) {
        QAction* act = tagModeMenu->addAction(menuLabel);
        act->setCheckable(true);
        act->setChecked(checked);
        tagModeGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, btnLabel, mode]() {
            if (m_tagModeBtn) {
                m_tagModeBtn->setText(btnLabel);
            }
            if (m_model) {
                m_model->setTagDisplayMode(mode);
            }
        });
    };
    addTagModeAction(QStringLiteral("Hide Tags (Clean)"), QStringLiteral("Clean ▾"), GridTagDisplayMode::Clean, true);
    addTagModeAction(QStringLiteral("Compact Icon (◆)"), QStringLiteral("◆ ▾"), GridTagDisplayMode::Icon, false);
    addTagModeAction(QStringLiteral("Raw ASS Markup"), QStringLiteral("Raw ▾"), GridTagDisplayMode::Raw, false);
    m_tagModeBtn->setMenu(tagModeMenu);

    m_translatorBtn = new QToolButton(filterBar);
    m_translatorBtn->setProperty("compact", true);
    m_translatorBtn->setCheckable(true);
    m_translatorBtn->setFixedHeight(22);
    m_translatorBtn->setPopupMode(QToolButton::MenuButtonPopup);
    m_translatorBtn->setText(QStringLiteral("TL"));
    m_translatorBtn->setToolTip(QStringLiteral("Toggle Translator Side-by-Side Mode (Original reference column) — click arrow to load reference .ass"));
    auto* tlMenu = new QMenu(m_translatorBtn);
    tlMenu->addAction(QStringLiteral("Load Reference .ass..."), this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Load Reference .ass for Translator Mode"),
            QString(),
            QStringLiteral("ASS Subtitles (*.ass *.ssa);;All Files (*)")
        );
        if (!path.isEmpty()) {
            loadReferenceAssFile(path);
        }
    });
    auto* editOrigAct = tlMenu->addAction(QStringLiteral("Allow Editing Original"));
    editOrigAct->setCheckable(true);
    editOrigAct->setChecked(false);
    connect(editOrigAct, &QAction::toggled, this, [this](bool checked) {
        if (m_model) {
            m_model->setEditOriginalEnabled(checked);
        }
    });
    m_translatorBtn->setMenu(tlMenu);
    connect(m_translatorBtn, &QToolButton::toggled, this, [this](bool checked) {
        if (m_model) {
            m_model->setTranslatorMode(checked);
        }
    });

    m_countLabel = new QLabel(QStringLiteral("0 lines"), filterBar);
    m_countLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_countLabel->setMinimumWidth(38);
    m_countLabel->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    m_countLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    barLayout->addWidget(m_searchEdit, 1);
    barLayout->addWidget(m_styleFilter);
    barLayout->addWidget(m_layerFilter);
    barLayout->addWidget(m_actorFilter);
    barLayout->addWidget(m_kindFilter);
    barLayout->addWidget(m_tagModeBtn);
    barLayout->addWidget(m_translatorBtn);
    barLayout->addWidget(m_countLabel);

    m_proxy = new SubtitleFilterProxyModel(m_model, this);

    m_tableView = new QTableView(this);
    m_tableView->setModel(m_proxy);
    m_tableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tableView->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_tableView->setAlternatingRowColors(true);
    m_tableView->setShowGrid(false);
    m_tableView->setWordWrap(false);
    m_tableView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tableView->verticalHeader()->setVisible(false);
    m_tableView->verticalHeader()->setDefaultSectionSize(22);
    m_tableView->horizontalHeader()->setStretchLastSection(true);
    m_tableView->horizontalHeader()->setHighlightSections(false);
    m_tableView->setColumnWidth(SubtitleTableModel::ColIndex, 40);
    m_tableView->setColumnWidth(SubtitleTableModel::ColLayer, 28);
    m_tableView->setColumnWidth(SubtitleTableModel::ColStart, 86);
    m_tableView->setColumnWidth(SubtitleTableModel::ColEnd, 86);
    m_tableView->setColumnWidth(SubtitleTableModel::ColDuration, 54);
    m_tableView->setColumnWidth(SubtitleTableModel::ColStyle, 88);
    m_tableView->setColumnWidth(SubtitleTableModel::ColActor, 76);
    m_tableView->setColumnWidth(SubtitleTableModel::ColCps, 46);

    root->addWidget(filterBar);
    root->addWidget(m_tableView, 1);

    refreshStyleOptions();
    refreshLayerAndActorOptions();
    updateCountLabel();

    m_searchDebounceTimer = new QTimer(this);
    m_searchDebounceTimer->setSingleShot(true);
    m_searchDebounceTimer->setInterval(100);
    connect(m_searchDebounceTimer, &QTimer::timeout, this, [this]() {
        m_proxy->setSearchText(m_searchEdit->text());
        updateCountLabel();
    });
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (text.isEmpty() || !m_model || m_model->rowCount() < 500) {
            m_searchDebounceTimer->stop();
            m_proxy->setSearchText(text);
            updateCountLabel();
        } else {
            m_searchDebounceTimer->start();
        }
    });
    connect(m_styleFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const QString style = (idx <= 0) ? QString() : m_styleFilter->itemData(idx).toString();
        m_proxy->setStyleFilter(style);
        updateCountLabel();
    });
    connect(m_layerFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const int layer = (idx <= 0) ? -1 : m_layerFilter->itemData(idx).toInt();
        m_proxy->setLayerFilter(layer);
        updateCountLabel();
    });
    connect(m_actorFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const QString actor = (idx <= 0) ? QString() : m_actorFilter->itemData(idx).toString();
        m_proxy->setActorFilter(actor);
        updateCountLabel();
    });
    connect(m_kindFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const auto kind = static_cast<GridFilterKind>(m_kindFilter->itemData(idx).toInt());
        m_proxy->setFilterKind(kind);
        updateCountLabel();
    });

    connect(m_tableView, &QWidget::customContextMenuRequested, this, &SubtitleGridPanel::showContextMenu);
    connect(m_tableView, &QTableView::clicked, this, [this](const QModelIndex& idx) {
        if (!m_syncing && idx.isValid()) {
            const int srcRow = m_proxy->mapProxyToSourceRow(idx.row());
            if (srcRow >= 0) {
                emit userRowClicked(srcRow);
            }
        }
    });

    if (auto* selModel = m_tableView->selectionModel()) {
        connect(selModel, &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex& cur, const QModelIndex&) {
            if (!m_syncing && !m_modelResetting) {
                const int active = cur.isValid() ? m_proxy->mapProxyToSourceRow(cur.row()) : -1;
                if (m_selectionModel) {
                    const auto rowsVec = selectedSourceRows();
                    std::set<int> rowSet(rowsVec.begin(), rowsVec.end());
                    if (active >= 0) {
                        rowSet.insert(active);
                    }
                    m_selectionModel->setSelection(rowSet, active);
                } else {
                    emit activeSourceRowChanged(active);
                }
            }
        });
        connect(selModel, &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection&, const QItemSelection&) {
            if (!m_syncing && !m_modelResetting) {
                if (m_selectionModel) {
                    const auto rowsVec = selectedSourceRows();
                    std::set<int> rowSet(rowsVec.begin(), rowsVec.end());
                    int active = currentSourceRow();
                    if (active < 0 || !rowSet.contains(active)) {
                        active = rowSet.empty() ? -1 : *rowSet.begin();
                    }
                    m_selectionModel->setSelection(rowSet, active);
                } else {
                    emit sourceSelectionChanged();
                }
            }
        });
    }

    connect(m_proxy, &QAbstractItemModel::modelAboutToBeReset, this, [this]() {
        m_modelResetting = true;
    });
    connect(m_proxy, &QAbstractItemModel::modelReset, this, [this]() {
        m_modelResetting = false;
        if (m_selectionModel) {
            m_selectionModel->reconcileAfterModelChange();
            if (m_selectionModel->hasSelection()) {
                selectSourceRows(m_selectionModel->selectedRows(), m_selectionModel->activeRow());
            } else {
                clearSelection();
            }
        }
    });
    connect(m_proxy, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this]() {
        m_modelResetting = true;
    });
    connect(m_proxy, &QAbstractItemModel::rowsRemoved, this, [this]() {
        m_modelResetting = false;
        if (m_selectionModel) {
            m_selectionModel->reconcileAfterModelChange();
            if (m_selectionModel->hasSelection()) {
                selectSourceRows(m_selectionModel->selectedRows(), m_selectionModel->activeRow());
            } else {
                clearSelection();
            }
        }
    });

    if (m_model) {
        connect(m_model, &SubtitleTableModel::translatorModeChanged, this, [this](bool enabled) {
            if (m_translatorBtn) {
                const QSignalBlocker b(m_translatorBtn);
                m_translatorBtn->setChecked(enabled);
            }
        });
        connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
            m_proxy->setPinnedSourceRow(-1);
            refreshStyleOptions();
            refreshLayerAndActorOptions();
            updateCountLabel();
            if (m_selectionModel) {
                if (m_selectionModel->hasSelection()) {
                    selectSourceRows(m_selectionModel->selectedRows(), m_selectionModel->activeRow());
                } else {
                    clearSelection();
                }
            }
        });
        connect(m_model, &QAbstractItemModel::rowsInserted, this, [this]() { updateCountLabel(); });
        connect(m_model, &QAbstractItemModel::rowsRemoved, this, [this]() {
            m_proxy->setPinnedSourceRow(-1);
            updateCountLabel();
        });
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int modifiedRow) {
            if (m_proxy->isFilterActive()) {
                if (modifiedRow >= 0 && modifiedRow == m_proxy->pinnedSourceRow()) {
                    updateCountLabel();
                    return;
                }
                m_proxy->refreshFilter();
            }
            updateCountLabel();
        });
    }
}

int SubtitleGridPanel::currentSourceRow() const {
    if (!m_tableView || !m_proxy) {
        return -1;
    }
    const QModelIndex cur = m_tableView->currentIndex();
    return cur.isValid() ? m_proxy->mapProxyToSourceRow(cur.row()) : -1;
}

void SubtitleGridPanel::setSelectionModel(SubtitleSelectionModel* selectionModel) {
    if (m_selectionModel == selectionModel) {
        return;
    }
    if (m_selectionModel) {
        disconnect(m_selectionModel, nullptr, this, nullptr);
    }
    m_selectionModel = selectionModel;
    if (m_selectionModel) {
        connect(m_selectionModel, &SubtitleSelectionModel::selectionChanged, this,
                [this](const std::set<int>& rows, int activeRow) {
                    if (rows.empty()) {
                        clearSelection();
                    } else {
                        selectSourceRows(rows, activeRow);
                    }
                });
        if (m_selectionModel->hasSelection()) {
            selectSourceRows(m_selectionModel->selectedRows(), m_selectionModel->activeRow());
        } else {
            clearSelection();
        }
    }
}

std::vector<int> SubtitleGridPanel::selectedSourceRows() const {
    std::set<int> rows;
    if (m_tableView && m_tableView->selectionModel() && m_proxy) {
        const auto idxs = m_tableView->selectionModel()->selectedRows();
        for (const auto& idx : idxs) {
            const int src = m_proxy->mapProxyToSourceRow(idx.row());
            if (src >= 0) {
                rows.insert(src);
            }
        }
        if (rows.empty()) {
            const int cur = currentSourceRow();
            if (cur >= 0) {
                rows.insert(cur);
            }
        }
    }
    return std::vector<int>(rows.begin(), rows.end());
}

void SubtitleGridPanel::selectSourceRows(const std::set<int>& sourceRows, int primarySourceRow) {
    if (!m_tableView || !m_tableView->selectionModel() || !m_proxy) {
        return;
    }
    m_syncing = true;
    auto* selModel = m_tableView->selectionModel();
    selModel->clearSelection();

    QItemSelection selection;
    const int lastCol = std::max(0, m_proxy->columnCount() - 1);
    for (const int srcRow : sourceRows) {
        const int proxyRow = m_proxy->mapSourceToProxyRow(srcRow);
        if (proxyRow >= 0) {
            selection.select(m_proxy->index(proxyRow, 0), m_proxy->index(proxyRow, lastCol));
        }
    }
    if (!selection.isEmpty()) {
        selModel->select(selection, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }

    const int primaryProxy = m_proxy->mapSourceToProxyRow(primarySourceRow);
    if (primaryProxy >= 0) {
        const QModelIndex primaryIdx = m_proxy->index(primaryProxy, 0);
        selModel->setCurrentIndex(primaryIdx, QItemSelectionModel::NoUpdate);
        m_tableView->scrollTo(primaryIdx, QAbstractItemView::EnsureVisible);
    } else {
        selModel->setCurrentIndex(QModelIndex(), QItemSelectionModel::NoUpdate);
    }
    m_syncing = false;
}

void SubtitleGridPanel::clearSelection() {
    if (!m_tableView || !m_tableView->selectionModel()) {
        return;
    }
    m_syncing = true;
    m_tableView->selectionModel()->clearSelection();
    m_tableView->selectionModel()->setCurrentIndex(QModelIndex(), QItemSelectionModel::NoUpdate);
    m_syncing = false;
}

void SubtitleGridPanel::focusSearchBox() {
    if (m_searchEdit) {
        m_searchEdit->setFocus(Qt::ShortcutFocusReason);
        m_searchEdit->selectAll();
    }
}

void SubtitleGridPanel::clearFilters() {
    const QSignalBlocker b1(m_searchEdit);
    const QSignalBlocker b2(m_styleFilter);
    const QSignalBlocker b3(m_layerFilter);
    const QSignalBlocker b4(m_actorFilter);
    const QSignalBlocker b5(m_kindFilter);
    m_searchEdit->clear();
    m_styleFilter->setCurrentIndex(0);
    if (m_layerFilter) m_layerFilter->setCurrentIndex(0);
    if (m_actorFilter) m_actorFilter->setCurrentIndex(0);
    m_kindFilter->setCurrentIndex(0);
    m_proxy->setSearchText(QString());
    m_proxy->setStyleFilter(QString());
    m_proxy->setLayerFilter(-1);
    m_proxy->setActorFilter(QString());
    m_proxy->setFilterKind(GridFilterKind::All);
    updateCountLabel();
}

void SubtitleGridPanel::refreshStyleOptions() {
    if (!m_styleFilter || !m_model) {
        return;
    }
    const QString prev = m_styleFilter->currentIndex() > 0 ? m_styleFilter->currentData().toString() : QString();
    const QSignalBlocker b(m_styleFilter);
    m_styleFilter->clear();
    m_styleFilter->addItem(QStringLiteral("All Styles"), QString());

    std::set<QString> names;
    for (const auto& s : m_model->document().styles()) {
        names.insert(QString::fromStdString(s.name));
    }
    for (const auto& ev : m_model->document().events()) {
        if (!ev.style.empty()) {
            names.insert(QString::fromStdString(ev.style));
        }
    }
    int restoreIdx = 0;
    for (const QString& n : names) {
        m_styleFilter->addItem(n, n);
        if (!prev.isEmpty() && n == prev) {
            restoreIdx = m_styleFilter->count() - 1;
        }
    }
    m_styleFilter->setCurrentIndex(restoreIdx);
    if (!prev.isEmpty() && restoreIdx == 0 && m_proxy) {
        m_proxy->setStyleFilter(QString());
    }
}

void SubtitleGridPanel::refreshLayerAndActorOptions() {
    if (!m_model) {
        return;
    }
    if (m_layerFilter) {
        const int prevLayer = m_layerFilter->currentIndex() > 0 ? m_layerFilter->currentData().toInt() : -1;
        const QSignalBlocker b(m_layerFilter);
        m_layerFilter->clear();
        m_layerFilter->addItem(QStringLiteral("All L"), -1);
        std::set<int> layers;
        for (const auto& ev : m_model->document().events()) {
            layers.insert(ev.layer);
        }
        int restoreIdx = 0;
        for (const int l : layers) {
            m_layerFilter->addItem(QStringLiteral("L%1").arg(l), l);
            if (prevLayer >= 0 && l == prevLayer) {
                restoreIdx = m_layerFilter->count() - 1;
            }
        }
        m_layerFilter->setCurrentIndex(restoreIdx);
        if (prevLayer >= 0 && restoreIdx == 0 && m_proxy) {
            m_proxy->setLayerFilter(-1);
        }
    }
    if (m_actorFilter) {
        const QString prevActor = m_actorFilter->currentIndex() > 0 ? m_actorFilter->currentData().toString() : QString();
        const QSignalBlocker b(m_actorFilter);
        m_actorFilter->clear();
        m_actorFilter->addItem(QStringLiteral("All Actors"), QString());
        std::set<QString> actors;
        for (const auto& ev : m_model->document().events()) {
            if (!ev.actor.empty()) {
                actors.insert(QString::fromStdString(ev.actor));
            }
        }
        int restoreIdx = 0;
        for (const QString& a : actors) {
            m_actorFilter->addItem(a, a);
            if (!prevActor.isEmpty() && a == prevActor) {
                restoreIdx = m_actorFilter->count() - 1;
            }
        }
        m_actorFilter->setCurrentIndex(restoreIdx);
        if (!prevActor.isEmpty() && restoreIdx == 0 && m_proxy) {
            m_proxy->setActorFilter(QString());
        }
    }
}

void SubtitleGridPanel::setTranslatorMode(bool enabled) {
    if (m_translatorBtn) {
        const QSignalBlocker b(m_translatorBtn);
        m_translatorBtn->setChecked(enabled);
    }
    if (m_model) {
        m_model->setTranslatorMode(enabled);
    }
}

bool SubtitleGridPanel::isTranslatorMode() const noexcept {
    return m_model && m_model->isTranslatorMode();
}

bool SubtitleGridPanel::loadReferenceAssFile(const QString& filePath) {
    if (!m_model) {
        return false;
    }
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QByteArray bytes = f.readAll();
    auto refDoc = std::make_shared<core::AssDocument>(
        core::AssDocument::parse(std::string_view(bytes.constData(), static_cast<size_t>(bytes.size())))
    );
    m_model->setReferenceDocument(std::move(refDoc));
    setTranslatorMode(true);
    return true;
}

void SubtitleGridPanel::setPinnedSourceRow(int sourceRow) {
    if (!m_proxy) {
        return;
    }
    m_proxy->setPinnedSourceRow(sourceRow);
    updateCountLabel();
}

int SubtitleGridPanel::pinnedSourceRow() const noexcept {
    return m_proxy ? m_proxy->pinnedSourceRow() : -1;
}

void SubtitleGridPanel::updateCountLabel() {
    if (!m_countLabel || !m_model || !m_proxy) {
        return;
    }
    const int total = m_model->rowCount();
    const int shown = m_proxy->rowCount();
    if (m_proxy->isFilterActive()) {
        m_countLabel->setText(QStringLiteral("%1 / %2").arg(shown).arg(total));
    } else {
        m_countLabel->setText(QStringLiteral("%1 %2").arg(total).arg(total == 1 ? QStringLiteral("line") : QStringLiteral("lines")));
    }
}

void SubtitleGridPanel::showContextMenu(const QPoint& pos) {
    const auto selected = selectedSourceRows();
    const bool hasSelection = !selected.empty();
    const bool multiSelected = selected.size() >= 2;
    const bool tlLocked = m_model && m_model->isTranslatorMode();

    QMenu menu(this);
    auto* insPlayheadAct = menu.addAction(QStringLiteral("Insert Subtitle at Playhead"), this, &SubtitleGridPanel::insertAtPlayheadRequested);
    insPlayheadAct->setEnabled(!tlLocked);
    auto* insAfterAct = menu.addAction(QStringLiteral("Insert After Selected"), this, &SubtitleGridPanel::insertAfterSelectedRequested);
    insAfterAct->setEnabled(!tlLocked);
    menu.addSeparator();

    auto* dupAct = menu.addAction(QStringLiteral("Duplicate Selected"), this, &SubtitleGridPanel::duplicateRequested);
    dupAct->setEnabled(hasSelection && !tlLocked);
    auto* splitAct = menu.addAction(QStringLiteral("Split at Playhead (Ctrl+K)"), this, &SubtitleGridPanel::splitAtPlayheadRequested);
    splitAct->setEnabled(hasSelection && !tlLocked);

    auto* joinBreakAct = menu.addAction(QStringLiteral("Join Selected (\\N Line Break)"), this, [this]() {
        emit joinSelectedRequested(QStringLiteral("\\N"));
    });
    joinBreakAct->setEnabled(multiSelected && !tlLocked);
    auto* joinSpaceAct = menu.addAction(QStringLiteral("Join Selected (Space)"), this, [this]() {
        emit joinSelectedRequested(QStringLiteral(" "));
    });
    joinSpaceAct->setEnabled(multiSelected && !tlLocked);

    menu.addSeparator();
    auto* commentAct = menu.addAction(QStringLiteral("Toggle Comment / Dialogue (Shift+E)"), this, &SubtitleGridPanel::toggleCommentRequested);
    commentAct->setEnabled(hasSelection && !tlLocked);

    if (m_model && !m_model->document().styles().empty()) {
        auto* styleMenu = menu.addMenu(QStringLiteral("Assign Style"));
        styleMenu->setEnabled(hasSelection && !tlLocked);
        for (const auto& s : m_model->document().styles()) {
            const QString sName = QString::fromStdString(s.name);
            styleMenu->addAction(sName, this, [this, sName]() {
                emit assignStyleRequested(sName);
            });
        }
    }

    menu.addAction(QStringLiteral("Sort Script by Start Time"), this, &SubtitleGridPanel::sortByStartRequested);
    auto* copyAct = menu.addAction(QStringLiteral("Copy Plain Text"), this, &SubtitleGridPanel::copyPlainTextRequested);
    copyAct->setEnabled(hasSelection);

    menu.addSeparator();
    auto* delAct = menu.addAction(QStringLiteral("Delete Selected"), this, &SubtitleGridPanel::deleteRequested);
    delAct->setEnabled(hasSelection && !tlLocked);
    auto* ripDelAct = menu.addAction(QStringLiteral("Ripple Delete Selected (Shift+Del)"), this, &SubtitleGridPanel::rippleDeleteRequested);
    ripDelAct->setEnabled(hasSelection && !tlLocked);

    menu.exec(m_tableView->viewport()->mapToGlobal(pos));
}

} // namespace aegicut::ui

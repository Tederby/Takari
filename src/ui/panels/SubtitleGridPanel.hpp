#pragma once

#include "ui/models/SubtitleSelectionModel.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

#include <set>
#include <vector>

namespace aegicut::ui {

enum class GridFilterKind {
    All = 0,
    DialogueOnly,
    CommentsOnly,
    HighCps
};

class SubtitleFilterProxyModel : public QSortFilterProxyModel {
    Q_OBJECT

public:
    explicit SubtitleFilterProxyModel(SubtitleTableModel* source, QObject* parent = nullptr);

    void setSearchText(const QString& text);
    void setStyleFilter(const QString& styleName);
    void setLayerFilter(int layer);
    [[nodiscard]] int layerFilter() const noexcept { return m_layerFilter; }
    void setActorFilter(const QString& actor);
    [[nodiscard]] const QString& actorFilter() const noexcept { return m_actorFilter; }
    void setFilterKind(GridFilterKind kind);
    void setPinnedSourceRow(int sourceRow);
    [[nodiscard]] int pinnedSourceRow() const noexcept { return m_pinnedSourceRow; }
    void refreshFilter() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        beginFilterChange();
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateFilter();
#endif
    }

    [[nodiscard]] bool isFilterActive() const noexcept;
    [[nodiscard]] int mapProxyToSourceRow(int proxyRow) const;
    [[nodiscard]] int mapSourceToProxyRow(int sourceRow) const;

protected:
    [[nodiscard]] bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;

private:
    SubtitleTableModel* m_source{nullptr};
    QString m_searchText;
    QString m_styleFilter;
    QString m_actorFilter;
    int m_layerFilter{-1};
    GridFilterKind m_kind{GridFilterKind::All};
    int m_pinnedSourceRow{-1};
};

class SubtitleGridPanel : public QWidget {
    Q_OBJECT

public:
    explicit SubtitleGridPanel(SubtitleTableModel* model, QWidget* parent = nullptr);

    void setSelectionModel(SubtitleSelectionModel* selectionModel);
    [[nodiscard]] SubtitleSelectionModel* selectionModel() const noexcept { return m_selectionModel; }

    [[nodiscard]] QTableView* tableView() const noexcept { return m_tableView; }
    [[nodiscard]] SubtitleFilterProxyModel* proxyModel() const noexcept { return m_proxy; }
    [[nodiscard]] QLineEdit* searchEdit() const noexcept { return m_searchEdit; }
    [[nodiscard]] QComboBox* styleFilterCombo() const noexcept { return m_styleFilter; }
    [[nodiscard]] QComboBox* layerFilterCombo() const noexcept { return m_layerFilter; }
    [[nodiscard]] QComboBox* actorFilterCombo() const noexcept { return m_actorFilter; }
    [[nodiscard]] QComboBox* kindFilterCombo() const noexcept { return m_kindFilter; }
    [[nodiscard]] QToolButton* translatorModeButton() const noexcept { return m_translatorBtn; }

    [[nodiscard]] int currentSourceRow() const;
    [[nodiscard]] std::vector<int> selectedSourceRows() const;
    void selectSourceRows(const std::set<int>& sourceRows, int primarySourceRow);
    void clearSelection();

    void focusSearchBox();
    void clearFilters();
    void refreshStyleOptions();
    void refreshLayerAndActorOptions();
    void setPinnedSourceRow(int sourceRow);
    [[nodiscard]] int pinnedSourceRow() const noexcept;

    void setTranslatorMode(bool enabled);
    [[nodiscard]] bool isTranslatorMode() const noexcept;
    bool loadReferenceAssFile(const QString& filePath);

signals:
    void activeSourceRowChanged(int sourceRow);
    void sourceSelectionChanged();
    void userRowClicked(int sourceRow);

    // Context menu actions routed to MainWindow
    void insertAtPlayheadRequested();
    void insertAfterSelectedRequested();
    void duplicateRequested();
    void splitAtPlayheadRequested();
    void joinSelectedRequested(const QString& separator);
    void toggleCommentRequested();
    void assignStyleRequested(const QString& styleName);
    void sortByStartRequested();
    void copyPlainTextRequested();
    void deleteRequested();
    void rippleDeleteRequested();

private:
    void updateCountLabel();
    void showContextMenu(const QPoint& pos);

    SubtitleTableModel* m_model{nullptr};
    SubtitleSelectionModel* m_selectionModel{nullptr};
    SubtitleFilterProxyModel* m_proxy{nullptr};
    QLineEdit* m_searchEdit{nullptr};
    QTimer* m_searchDebounceTimer{nullptr};
    QComboBox* m_styleFilter{nullptr};
    QComboBox* m_layerFilter{nullptr};
    QComboBox* m_actorFilter{nullptr};
    QComboBox* m_kindFilter{nullptr};
    QToolButton* m_tagModeBtn{nullptr};
    QToolButton* m_translatorBtn{nullptr};
    QLabel* m_countLabel{nullptr};
    QTableView* m_tableView{nullptr};
    bool m_syncing{false};
    bool m_modelResetting{false};
};

} // namespace aegicut::ui

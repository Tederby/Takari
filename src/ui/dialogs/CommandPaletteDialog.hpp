#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QString>

#include <functional>
#include <vector>

namespace aegicut::ui {

struct CommandPaletteItem {
    QString id;
    QString category;
    QString title;
    QString subtitle;
    QString shortcutHint;
    std::function<void()> callback;
};

class CommandPaletteDialog : public QDialog {
    Q_OBJECT

public:
    explicit CommandPaletteDialog(
        std::vector<CommandPaletteItem> items,
        QWidget* parent = nullptr
    );

    // Fuzzy / initialism scorer: returns -1 on no match, >= 0 on match (higher is better).
    [[nodiscard]] static int fuzzyScore(const QString& query, const QString& text);

    // Public accessors & actions for tests and programmatic use
    [[nodiscard]] QLineEdit* searchEdit() const noexcept { return m_searchEdit; }
    [[nodiscard]] QListWidget* listWidget() const noexcept { return m_listWidget; }
    [[nodiscard]] int matchCount() const noexcept;
    void setFilterText(const QString& text);
    bool executeSelected();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuildFilteredList(const QString& query);

    std::vector<CommandPaletteItem> m_items;
    std::vector<int> m_filteredIndices;
    QLineEdit* m_searchEdit{nullptr};
    QListWidget* m_listWidget{nullptr};
};

} // namespace aegicut::ui

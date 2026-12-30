#pragma once

#include "automation/AutomationHost.hpp"

#include <QLabel>
#include <QScrollArea>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

#include <vector>

namespace aegicut::ui {

// Reactive NLE "Effect Controls" panel dynamically generated from `takari.params({ ... })`.
// Any change emits `paramsChanged()` for instant non-destructive Live Preview on libmpv.
class LuaParamsWidget : public QWidget {
    Q_OBJECT

public:
    explicit LuaParamsWidget(QWidget* parent = nullptr);

    void setParameterDefs(
        const std::vector<automation::LuaParamDef>& defs,
        const automation::LuaParamMap& preservedValues = {}
    );
    void setParameterDefs(
        const QString& scriptId,
        const std::vector<automation::LuaParamDef>& defs,
        const automation::LuaParamMap& preservedValues = {},
        bool allowPreservedOnScriptSwitch = false
    );
    void clearParameters();
    void resetToDefaults();

    [[nodiscard]] const QString& activeScriptId() const noexcept { return m_activeScriptId; }
    [[nodiscard]] const automation::LuaParamMap& currentValues() const noexcept { return m_values; }
    [[nodiscard]] size_t paramCount() const noexcept { return m_defs.size(); }

signals:
    void paramsChanged(const aegicut::automation::LuaParamMap& values);
    void insertParamsSnippetRequested();

private:
    void rebuildUi();

    QString m_activeScriptId;
    std::vector<automation::LuaParamDef> m_defs;
    automation::LuaParamMap m_values;
    bool m_uiBuilt{false};

    QScrollArea* m_scroll{nullptr};
    QWidget* m_content{nullptr};
    QVBoxLayout* m_contentLayout{nullptr};
    QLabel* m_emptyLabel{nullptr};
};

} // namespace aegicut::ui

Q_DECLARE_METATYPE(aegicut::automation::LuaParamMap)

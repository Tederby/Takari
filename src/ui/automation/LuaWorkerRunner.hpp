#pragma once

#include "automation/LuaScriptEngine.hpp"
#include "core/AssDocument.hpp"
#include "ui/automation/QtAutomationHost.hpp"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QThread>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aegicut::ui {

struct LuaAsyncRequest {
    uint64_t requestId{0};
    bool isPreview{false};
    core::AssDocument document;
    std::vector<size_t> selectedRows;
    int activeRow{-1};
    std::string scriptSource;
    std::string scriptId;
    std::string chunkName;
    std::string macroName;
    std::vector<std::string> includePaths;
    automation::LuaParamMap paramValues;
    QtAutomationSnapshot hostSnapshot;
    int timeoutMs{15000};
};

// Runs LuaJIT scripts asynchronously on a background QThread so heavy karaoke/particle FX
// and 120ms debounced Live Preview never freeze the NLE UI or libmpv playback.
// Automatically cancels superseded preview runs via an atomic cancel flag.
class LuaWorkerRunner : public QObject {
    Q_OBJECT

public:
    explicit LuaWorkerRunner(QWidget* uiParent, QObject* parent = nullptr);
    ~LuaWorkerRunner() override;

    // Launches an async Lua run; cancels any previous running job first.
    // Returns the unique requestId assigned to this run.
    uint64_t runAsync(LuaAsyncRequest request);

    void cancelActive();
    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] uint64_t latestRequestId() const noexcept { return m_latestRequestId; }

signals:
    void progressUpdated(double percent, const QString& task);
    void statusTextRequested(const QString& text);
    void finished(
        quint64 requestId,
        bool isPreview,
        const aegicut::core::AssDocument& resultDocument,
        const aegicut::automation::LuaExecutionResult& result
    );

private:
    void waitAndCleanupFinishedThread();

    QPointer<QWidget> m_uiParent;
    QThread* m_activeThread{nullptr};
    std::shared_ptr<std::atomic<bool>> m_activeCancel;
    uint64_t m_latestRequestId{0};
};

} // namespace aegicut::ui

Q_DECLARE_METATYPE(aegicut::core::AssDocument)
Q_DECLARE_METATYPE(aegicut::automation::LuaExecutionResult)

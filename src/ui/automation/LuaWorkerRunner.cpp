#include "ui/automation/LuaWorkerRunner.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QMetaObject>

namespace aegicut::ui {

namespace {

class LuaWorkerThread final : public QThread {
public:
    LuaWorkerThread(
        QPointer<QWidget> uiParent,
        LuaAsyncRequest request,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        QPointer<LuaWorkerRunner> owner
    )
        : m_uiParent(uiParent),
          m_request(std::move(request)),
          m_cancel(std::move(cancelFlag)),
          m_owner(owner) {}

protected:
    void run() override {
        QtAutomationHost host(
            m_uiParent.data(),
            m_request.hostSnapshot,
            [owner = m_owner](double pct, QString task) {
                if (!owner) return;
                QMetaObject::invokeMethod(
                    owner.data(),
                    [owner, pct, task]() {
                        if (owner) emit owner->progressUpdated(pct, task);
                    },
                    Qt::QueuedConnection
                );
            },
            [owner = m_owner](QString text) {
                if (!owner) return;
                QMetaObject::invokeMethod(
                    owner.data(),
                    [owner, text]() {
                        if (owner) emit owner->statusTextRequested(text);
                    },
                    Qt::QueuedConnection
                );
            }
        );

        automation::LuaRunOptions opt;
        opt.host = &host;
        opt.paramValues = m_request.paramValues;
        opt.includePaths = m_request.includePaths;
        opt.scriptId = m_request.scriptId;
        opt.chunkName = m_request.chunkName.empty() ? "takari_lua_script" : m_request.chunkName;
        opt.macroName = m_request.macroName;
        opt.cancelFlag = m_cancel.get();
        opt.timeoutMs = m_request.timeoutMs;
        opt.previewMode = m_request.isPreview;

        core::AssDocument workingDoc = m_request.document;
        const auto res = automation::runLuaScript(
            workingDoc,
            m_request.selectedRows,
            m_request.activeRow,
            m_request.scriptSource,
            opt
        );

        if (m_owner) {
            const quint64 reqId = static_cast<quint64>(m_request.requestId);
            const bool isPrev = m_request.isPreview;
            QMetaObject::invokeMethod(
                m_owner.data(),
                [owner = m_owner, reqId, isPrev, doc = std::move(workingDoc), res]() {
                    if (owner && reqId == static_cast<quint64>(owner->latestRequestId())) {
                        emit owner->finished(reqId, isPrev, doc, res);
                    }
                },
                Qt::QueuedConnection
            );
        }
    }

private:
    QPointer<QWidget> m_uiParent;
    LuaAsyncRequest m_request;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    QPointer<LuaWorkerRunner> m_owner;
};

} // namespace

LuaWorkerRunner::LuaWorkerRunner(QWidget* uiParent, QObject* parent)
    : QObject(parent), m_uiParent(uiParent) {
    qRegisterMetaType<aegicut::core::AssDocument>("aegicut::core::AssDocument");
    qRegisterMetaType<aegicut::automation::LuaExecutionResult>("aegicut::automation::LuaExecutionResult");
}

LuaWorkerRunner::~LuaWorkerRunner() {
    cancelActive();
    waitAndCleanupFinishedThread();
}

void LuaWorkerRunner::cancelActive() {
    if (m_activeCancel) {
        m_activeCancel->store(true, std::memory_order_relaxed);
    }
}

bool LuaWorkerRunner::isRunning() const noexcept {
    return m_activeThread != nullptr && m_activeThread->isRunning();
}

void LuaWorkerRunner::waitAndCleanupFinishedThread() {
    if (!m_activeThread) return;
    if (m_activeThread->isRunning()) {
        // Pump non-user-input events while waiting so a worker blocked in Qt::BlockingQueuedConnection
        // (e.g. text_extents or clipboard) cannot deadlock against the GUI thread.
        if (QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread()) {
            while (!m_activeThread->wait(10)) {
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
            }
        } else {
            m_activeThread->wait();
        }
    }
    delete m_activeThread;
    m_activeThread = nullptr;
}

uint64_t LuaWorkerRunner::runAsync(LuaAsyncRequest request) {
    // Cancel any previous running job cleanly so stale preview runs never pile up
    cancelActive();
    waitAndCleanupFinishedThread();

    ++m_latestRequestId;
    request.requestId = m_latestRequestId;

    m_activeCancel = std::make_shared<std::atomic<bool>>(false);
    m_activeThread = new LuaWorkerThread(
        m_uiParent,
        std::move(request),
        m_activeCancel,
        QPointer<LuaWorkerRunner>(this)
    );
    m_activeThread->start();
    return m_latestRequestId;
}

} // namespace aegicut::ui

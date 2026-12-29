#pragma once

#include "automation/AutomationHost.hpp"
#include "core/FrameTimeIndex.hpp"
#include "media/LibassTextMetrics.hpp"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace aegicut::ui {

// Thread-safe immutable snapshot of host media/project context captured on the GUI thread
// before launching a Lua automation worker thread.
struct QtAutomationSnapshot {
    core::FrameTimeIndex frameIndex;
    bool hasMedia{false};
    int videoWidth{1920};
    int videoHeight{1080};
    double fps{23.976};
    std::vector<int64_t> keyframesMs;
    automation::ProjectProperties projectProps;
    std::optional<automation::AudioSelection> audioSelection;
    std::shared_ptr<const automation::AudioFeaturesSnapshot> audioFeatures;
    std::shared_ptr<media::LibassTextMetrics> libassMetrics;
    std::string fileName;
    std::string scriptDirPath;
    std::string userDataDirPath;
};

// Concrete Qt 6 implementation of automation::AutomationHost.
// Safe to invoke from BOTH the GUI thread (executes directly) and background worker threads
// (marshals GUI operations like QDialog / QFontMetricsF / QClipboard via BlockingQueuedConnection).
class QtAutomationHost : public automation::AutomationHost {
public:
    QtAutomationHost(
        QWidget* uiParent,
        QtAutomationSnapshot snapshot,
        std::function<void(double, QString)> progressCallback = {},
        std::function<void(QString)> statusCallback = {}
    );

    [[nodiscard]] automation::TextExtents measureTextExtents(
        const core::AssStyle& style,
        std::string_view text
    ) override;

    [[nodiscard]] automation::DialogResult showDialog(const automation::DialogSpec& spec) override;

    [[nodiscard]] std::optional<int64_t> frameFromMs(int64_t ms) override;
    [[nodiscard]] std::optional<int64_t> msFromFrame(int64_t frame) override;
    [[nodiscard]] std::optional<automation::VideoInfo> videoSize() override;
    [[nodiscard]] std::vector<int64_t> keyframes() override;
    [[nodiscard]] automation::ProjectProperties projectProperties() override;
    [[nodiscard]] std::optional<automation::AudioSelection> audioSelection() override;
    [[nodiscard]] const automation::AudioFeaturesSnapshot* audioFeatures() const override;
    [[nodiscard]] std::string fileName() override;
    [[nodiscard]] std::string decodePath(std::string_view path) override;

    [[nodiscard]] std::string clipboardGet() override;
    bool clipboardSet(std::string_view text) override;

    void progressSet(double percent) override;
    void progressTask(std::string_view task) override;
    void progressTitle(std::string_view title) override;
    void setStatusText(std::string_view text) override;

    [[nodiscard]] std::optional<automation::RegexMatchResult> regexMatch(
        std::string_view pattern,
        std::string_view subject,
        int flags,
        size_t startByteOffset
    ) override;

    [[nodiscard]] std::optional<std::pair<std::string, int>> regexReplace(
        std::string_view pattern,
        std::string_view replacement,
        std::string_view subject,
        int flags,
        int maxCount
    ) override;

    [[nodiscard]] std::optional<std::string> unicodeToUpper(std::string_view text) override;
    [[nodiscard]] std::optional<std::string> unicodeToLower(std::string_view text) override;

private:
    [[nodiscard]] automation::TextExtents measureTextExtentsOnGuiThread(
        const core::AssStyle& style,
        const QString& text
    ) const;
    [[nodiscard]] automation::DialogResult showDialogOnGuiThread(const automation::DialogSpec& spec) const;

    QPointer<QWidget> m_uiParent;
    QtAutomationSnapshot m_snapshot;
    std::function<void(double, QString)> m_progressCb;
    std::function<void(QString)> m_statusCb;
    double m_lastProgressPct{0.0};
    QString m_lastProgressTask;

    std::mutex m_metricsMutex;
    std::unordered_map<std::string, automation::TextExtents> m_metricsCache;
};

} // namespace aegicut::ui

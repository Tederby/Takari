#pragma once

#include "core/CommandRegistry.hpp"
#include "ui/models/SubtitleSelectionModel.hpp"
#include "ui/models/SubtitleTableModel.hpp"

#include <QUndoStack>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace aegicut::ui {

class MainWindow;

struct CommandContext {
    SubtitleTableModel* model{nullptr};
    SubtitleSelectionModel* selection{nullptr};
    QUndoStack* undoStack{nullptr};
    MainWindow* window{nullptr};

    [[nodiscard]] int64_t playheadMs() const noexcept;
    void setPlayheadMs(int64_t ms) const;
};

// Unified command dispatcher executing slash-ID commands over
// (document model, selection model, undo stack, playhead, host window).
class CommandDispatcher {
public:
    using Handler = std::function<void(CommandContext&)>;

    CommandDispatcher() = default;

    bool registerCommand(core::CommandDescriptor descriptor, Handler handler);
    [[nodiscard]] bool hasCommand(std::string_view id) const noexcept;
    bool dispatch(std::string_view id, CommandContext& ctx) const;

    [[nodiscard]] const core::CommandRegistry& registry() const noexcept { return m_registry; }
    [[nodiscard]] core::CommandRegistry& registry() noexcept { return m_registry; }

private:
    core::CommandRegistry m_registry;
    std::unordered_map<std::string, Handler> m_handlers;
};

} // namespace aegicut::ui

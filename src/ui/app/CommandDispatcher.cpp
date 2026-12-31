#include "ui/app/CommandDispatcher.hpp"

#include "ui/app/MainWindow.hpp"

#include <utility>

namespace aegicut::ui {

int64_t CommandContext::playheadMs() const noexcept {
    return window ? window->playheadMs() : 0;
}

void CommandContext::setPlayheadMs(int64_t ms) const {
    if (window) {
        window->setPlayheadMs(ms);
    }
}

bool CommandDispatcher::registerCommand(core::CommandDescriptor descriptor, Handler handler) {
    if (descriptor.id.empty() || !handler) {
        return false;
    }
    const std::string id = descriptor.id;
    if (!m_registry.registerCommand(std::move(descriptor))) {
        return false;
    }
    m_handlers[id] = std::move(handler);
    return true;
}

bool CommandDispatcher::hasCommand(std::string_view id) const noexcept {
    const auto* desc = m_registry.findCommand(id);
    if (!desc) {
        return false;
    }
    return m_handlers.find(std::string(id)) != m_handlers.end();
}

bool CommandDispatcher::dispatch(std::string_view id, CommandContext& ctx) const {
    const auto* desc = m_registry.findCommand(id);
    if (!desc || !desc->enabled) {
        return false;
    }
    const auto it = m_handlers.find(std::string(id));
    if (it == m_handlers.end() || !it->second) {
        return false;
    }
    it->second(ctx);
    return true;
}

} // namespace aegicut::ui

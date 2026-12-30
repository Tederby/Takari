#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

struct CommandDescriptor {
    std::string id;              // e.g. "edit/line/split"
    std::string label;           // e.g. "Split Line at Playhead"
    std::string category;        // e.g. "Edit"
    std::string defaultShortcut; // e.g. "Ctrl+K"
    std::string activeShortcut;  // e.g. "Ctrl+K" (defaults to defaultShortcut if empty on register)
    bool enabled{true};
};

// Pure C++20 decoupled slash-ID command registry with zero external JSON dependencies.
class CommandRegistry {
public:
    bool registerCommand(CommandDescriptor desc);
    bool removeCommand(std::string_view id);
    void clear() noexcept;

    [[nodiscard]] const CommandDescriptor* findCommand(std::string_view id) const noexcept;
    [[nodiscard]] CommandDescriptor* findCommand(std::string_view id) noexcept;
    [[nodiscard]] const std::vector<CommandDescriptor>& commands() const noexcept { return m_commands; }
    [[nodiscard]] size_t size() const noexcept { return m_commands.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_commands.empty(); }

    bool setShortcut(std::string_view id, std::string_view shortcut);
    bool setEnabled(std::string_view id, bool enabled);
    void resetShortcuts();

    [[nodiscard]] std::string exportKeymapJson() const;
    bool importKeymapJson(std::string_view json, std::string* errorOut = nullptr);

private:
    std::vector<CommandDescriptor> m_commands;
};

} // namespace aegicut::core

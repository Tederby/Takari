#pragma once

#include "core/AssTime.hpp"
#include "core/OverrideTag.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

[[nodiscard]] uint64_t allocateAssEventStableId() noexcept;

enum class AssEventType {
    Dialogue,
    Comment,
    Picture,
    Sound,
    Movie,
    Command
};

struct AssEvent {
    AssEventType type{AssEventType::Dialogue};
    int layer{0};
    std::string marked{"Marked=0"}; // SSA v4 compatibility
    AssTime start{0};
    AssTime end{5000};
    std::string style{"Default"};
    std::string actor;
    int marginL{0};
    int marginR{0};
    int marginV{0};
    std::string effect;
    std::string text;

    // Lossless preservation
    std::string rawLine;
    bool dirty{true};
    // Runtime-only stable line identity (never serialized to .ass; survives copy, sort, and undo)
    uint64_t stableId{0};

    [[nodiscard]] static std::vector<std::string> defaultV4PlusFormat();
    [[nodiscard]] static AssEvent parseLine(
        std::string_view fullLine,
        const std::vector<std::string>& formatFields
    );
    [[nodiscard]] std::string serialize(const std::vector<std::string>& formatFields) const;

    [[nodiscard]] int64_t durationMs() const noexcept { return start.durationTo(end); }
    [[nodiscard]] std::string visibleText() const;
    [[nodiscard]] double charactersPerSecond() const;
    [[nodiscard]] AssRichText richText() const { return AssRichText::parse(text); }
};

} // namespace aegicut::core

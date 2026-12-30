#pragma once

#include "core/AssEvent.hpp"
#include "core/AssStyle.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::core {

enum class SectionLineKind {
    Raw,
    KeyValue,
    Format,
    StyleRef,
    EventRef
};

struct SectionLine {
    SectionLineKind kind{SectionLineKind::Raw};
    std::string raw;       // Used for Raw/Comment/Blank/Format lines
    std::string key;       // Used for KeyValue
    std::string value;     // Used for KeyValue
    size_t refIndex{0};    // Index into m_styles or m_events
    bool dirty{false};
};

struct AssSection {
    std::string header; // e.g. "[Script Info]"
    std::vector<std::string> formatFields;
    std::vector<SectionLine> lines;
    // Out-of-band immutable storage for [Fonts] / [Graphics] attachment payloads (O(1) document copy).
    std::shared_ptr<const std::vector<std::string>> attachmentLines;

    [[nodiscard]] bool isAttachmentSection() const noexcept { return attachmentLines != nullptr; }
};

class AssDocument {
public:
    [[nodiscard]] static AssDocument createDefault();
    [[nodiscard]] static AssDocument parse(std::string_view content);
    [[nodiscard]] std::string serialize() const;
    [[nodiscard]] std::string serializeSkippingEvents(
        const std::function<bool(const AssEvent&)>& shouldSkip
    ) const;

    [[nodiscard]] static std::optional<AssDocument> loadFromFile(
        const std::string& path,
        std::string* errorOut = nullptr
    );
    [[nodiscard]] bool saveToFile(
        const std::string& path,
        std::string* errorOut = nullptr
    ) const;

    // Metadata
    [[nodiscard]] bool hasUtf8Bom() const noexcept { return m_hasUtf8Bom; }
    [[nodiscard]] const std::string& lineEnding() const noexcept { return m_lineEnding; }
    [[nodiscard]] bool isV4Plus() const noexcept { return m_isV4Plus; }

    [[nodiscard]] std::optional<std::string> scriptInfo(std::string_view key) const;
    void setScriptInfo(std::string_view key, std::string_view value);

    [[nodiscard]] std::optional<std::string> projectGarbage(std::string_view key) const;
    void setProjectGarbage(std::string_view key, std::string_view value);

    // Styles
    [[nodiscard]] const std::vector<AssStyle>& styles() const noexcept { return m_styles; }
    [[nodiscard]] const AssStyle* findStyle(std::string_view name) const noexcept;
    [[nodiscard]] int findStyleIndex(std::string_view name) const noexcept;
    void addStyle(AssStyle style);
    bool setStyle(size_t index, AssStyle style);
    bool renameStyle(size_t index, std::string_view newName, bool updateEvents = true);
    bool removeStyle(size_t index);
    std::optional<size_t> duplicateStyle(size_t index, std::string_view newName);

    // Events
    [[nodiscard]] size_t eventCount() const noexcept { return m_events.size(); }
    [[nodiscard]] const std::vector<AssEvent>& events() const noexcept { return m_events; }
    [[nodiscard]] const AssEvent& eventAt(size_t index) const { return m_events.at(index); }
    void setEvent(size_t index, AssEvent event);
    void insertEvent(size_t index, AssEvent event);
    void removeEvent(size_t index);
    void removeEvents(std::span<const size_t> sortedIndices);

    // Sections (for inspection/tests)
    [[nodiscard]] const std::vector<AssSection>& sections() const noexcept { return m_sections; }

private:
    AssSection* findSection(std::string_view headerLower) noexcept;
    const AssSection* findSection(std::string_view headerLower) const noexcept;
    AssSection& ensureSection(std::string_view header);

    bool m_hasUtf8Bom{false};
    std::string m_lineEnding{"\n"};
    bool m_trailingNewline{true};
    bool m_isV4Plus{true};

    std::vector<std::string> m_preambleLines;
    std::vector<AssSection> m_sections;
    std::vector<AssStyle> m_styles;
    std::vector<AssEvent> m_events;
};

} // namespace aegicut::core

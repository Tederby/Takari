#pragma once

#include "core/AssStyle.hpp"

#include <atomic>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace aegicut::automation {

struct TextExtents {
    double width{0.0};
    double height{0.0};
    double descent{0.0};
    double extLead{0.0};
};

struct VideoInfo {
    int width{1920};
    int height{1080};
    double aspectRatio{16.0 / 9.0};
    int aspectType{0}; // 0=default, 1=4:3, 2=16:9, 3=2.35, 4=custom
    double fps{23.976};
};

struct ProjectProperties {
    std::string audioFile;
    std::string videoFile;
    std::string timecodesFile;
    std::string keyframesFile;
    int videoPosition{0};
    double videoZoom{1.0};
    double arValue{16.0 / 9.0};
    int arMode{0};
    int scrollPosition{0};
    int activeRow{0};
    std::string automationScripts;
    std::string exportFilters;
    std::string exportEncoding{"UTF-8"};
    std::string styleStorage{"Default"};
};

struct AudioSelection {
    int64_t startMs{0};
    int64_t endMs{0};
};

// Pure C++20 read-only audio analysis snapshot exposed to Lua via `takari.audio.*`.
struct AudioFeaturesSnapshot {
    int64_t durationMs{0};
    int peaksPerSecond{200};
    std::vector<float> peakMax;
    int spectrogramBins{64};
    int spectrogramColsPerSecond{50};
    std::vector<uint8_t> spectrogramData;
    std::vector<int64_t> onsetTimesMs;
    int sampleRateHz{16000};
};

enum class DialogControlClass {
    Label,
    Edit,
    IntEdit,
    FloatEdit,
    TextBox,
    Dropdown,
    Checkbox,
    Color,
    ColorAlpha,
    Alpha
};

struct DialogControlSpec {
    DialogControlClass kind{DialogControlClass::Label};
    std::string name;
    std::string label;
    std::string hint;
    int x{0};
    int y{0};
    int width{1};
    int height{1};

    std::string textValue;
    double numberValue{0.0};
    std::optional<double> minValue;
    std::optional<double> maxValue;
    std::optional<double> stepValue;
    bool boolValue{false};
    std::vector<std::string> items;
};

struct DialogSpec {
    std::string title;
    std::vector<DialogControlSpec> controls;
    std::vector<std::string> buttons; // Empty => default OK / Cancel
    std::map<std::string, std::string> buttonIds; // e.g. ok / cancel
};

using DialogFieldValue = std::variant<std::monostate, std::string, double, int64_t, bool>;

struct DialogResult {
    bool accepted{false};
    bool hasCustomButtons{false};
    std::string clickedButton;
    std::map<std::string, DialogFieldValue> values;
};

struct RegexCapture {
    int64_t first{0}; // 1-based byte index inclusive
    int64_t last{0};  // 1-based byte index inclusive
    std::string text;
};

struct RegexMatchResult {
    bool matched{false};
    std::vector<RegexCapture> groups; // groups[0] = full match, groups[1..] = subcaptures
};

enum class LuaParamType {
    Float,
    Int,
    Bool,
    String,
    Color,   // "#RRGGBB" or "&HBBGGRR&"
    Font,    // Font family name
    Enum,    // Dropdown from `items`
    Easing,  // Takari easing ID ("lin", "ease_in", "ease_out", "ease_in_out", "hold", "overshoot")
    Pos      // {x, y} pair in PlayRes coordinates
};

struct LuaParamValue {
    LuaParamType type{LuaParamType::Float};
    double floatVal{0.0};
    int64_t intVal{0};
    bool boolVal{false};
    std::string stringVal;
    double posX{0.0};
    double posY{0.0};
};

struct LuaParamDef {
    std::string id;
    std::string label;
    std::string hint;
    std::string group;
    LuaParamType type{LuaParamType::Float};
    LuaParamValue defaultValue;
    double minVal{-100000.0};
    double maxVal{100000.0};
    double step{1.0};
    std::vector<std::string> items;
};

using LuaParamMap = std::map<std::string, LuaParamValue>;

struct LuaMacroInfo {
    std::string name;
    std::string description;
    bool hasValidation{false};
    bool hasActiveCheck{false};
};

struct LuaFilterInfo {
    std::string name;
    std::string description;
    int priority{0};
    bool hasConfigPanel{false};
};

struct LuaScriptMetadata {
    std::string filePath;
    std::string scriptName;
    std::string scriptDescription;
    std::string scriptAuthor;
    std::string scriptVersion;
    std::string scriptCategory;
    bool ok{false};
    std::string errorMessage;
    std::vector<LuaMacroInfo> macros;
    std::vector<LuaFilterInfo> filters;
    std::vector<LuaParamDef> params;
};

// Pure C++20 host callback interface injected by UI/Media into aegicut_automation.
// Keeps aegicut_automation 100% free of Qt, FFmpeg, libmpv, and GUI dependencies.
class AutomationHost {
public:
    virtual ~AutomationHost() = default;

    // Font metrics measurement for aegisub.text_extents(style, text).
    // Default headless heuristic uses style fontSize/scaleX/spacing so unit tests work without GUI.
    [[nodiscard]] virtual TextExtents measureTextExtents(
        const core::AssStyle& style,
        std::string_view text
    ) {
        TextExtents out;
        const double fs = style.fontSize > 0.0 ? style.fontSize : 48.0;
        const double sx = style.scaleX > 0.0 ? (style.scaleX / 100.0) : 1.0;
        const double sy = style.scaleY > 0.0 ? (style.scaleY / 100.0) : 1.0;

        size_t chars = 0;
        double units = 0.0;
        for (size_t i = 0; i < text.size();) {
            const unsigned char b = static_cast<unsigned char>(text[i]);
            if (b < 0x80u) {
                units += (b == ' ') ? 0.30 : 0.56;
                ++i;
            } else if (b < 0xE0u) {
                units += 0.62;
                i += 2;
            } else if (b < 0xF0u) {
                units += 1.00; // CJK full-width heuristic
                i += 3;
            } else {
                units += 1.00;
                i += 4;
            }
            ++chars;
        }
        const double spacingW = chars > 1 ? static_cast<double>(chars - 1) * style.spacing : 0.0;
        out.width = (units * fs + spacingW) * sx;
        out.height = fs * 1.15 * sy;
        out.descent = fs * 0.22 * sy;
        out.extLead = fs * 0.05 * sy;
        return out;
    }

    // Dynamic dialog bridge for aegisub.dialog.display(controls, buttons, button_ids).
    [[nodiscard]] virtual DialogResult showDialog(const DialogSpec& spec) {
        DialogResult res;
        res.accepted = false;
        res.hasCustomButtons = !spec.buttons.empty();
        return res;
    }

    // Frame timing & media context
    [[nodiscard]] virtual std::optional<int64_t> frameFromMs(int64_t /*ms*/) { return std::nullopt; }
    [[nodiscard]] virtual std::optional<int64_t> msFromFrame(int64_t /*frame*/) { return std::nullopt; }
    [[nodiscard]] virtual std::optional<VideoInfo> videoSize() { return std::nullopt; }
    [[nodiscard]] virtual std::vector<int64_t> keyframes() { return {}; }
    [[nodiscard]] virtual ProjectProperties projectProperties() { return {}; }
    [[nodiscard]] virtual std::optional<AudioSelection> audioSelection() { return std::nullopt; }
    [[nodiscard]] virtual const AudioFeaturesSnapshot* audioFeatures() const { return nullptr; }
    [[nodiscard]] virtual std::string fileName() { return {}; }
    [[nodiscard]] virtual std::string decodePath(std::string_view path) { return std::string(path); }

    // Clipboard bridge for aegisub.clipboard
    [[nodiscard]] virtual std::string clipboardGet() { return {}; }
    virtual bool clipboardSet(std::string_view /*text*/) { return false; }

    // Progress, status & cancellation
    virtual void progressSet(double /*percent*/) {}
    virtual void progressTask(std::string_view /*task*/) {}
    virtual void progressTitle(std::string_view /*title*/) {}
    virtual void setStatusText(std::string_view /*text*/) {}
    virtual void log(int /*level*/, std::string_view /*message*/) {}
    [[nodiscard]] virtual bool isCancelled() const { return false; }

    // Optional Unicode regex bridge for aegisub.re (if nullopt, engine uses built-in std::regex fallback)
    [[nodiscard]] virtual std::optional<RegexMatchResult> regexMatch(
        std::string_view /*pattern*/,
        std::string_view /*subject*/,
        int /*flags*/,
        size_t /*startByteOffset*/
    ) {
        return std::nullopt;
    }

    [[nodiscard]] virtual std::optional<std::pair<std::string, int>> regexReplace(
        std::string_view /*pattern*/,
        std::string_view /*replacement*/,
        std::string_view /*subject*/,
        int /*flags*/,
        int /*maxCount*/
    ) {
        return std::nullopt;
    }

    // Optional Unicode case conversion for aegisub.unicode
    [[nodiscard]] virtual std::optional<std::string> unicodeToUpper(std::string_view /*text*/) {
        return std::nullopt;
    }
    [[nodiscard]] virtual std::optional<std::string> unicodeToLower(std::string_view /*text*/) {
        return std::nullopt;
    }
};

} // namespace aegicut::automation

#pragma once

#include "automation/AutomationHost.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aegicut::automation {

// Dual-mode property value used throughout the Visual Pipeline Builder:
//   - isExpr == false: literal value (number, color "#RRGGBB", string) edited via native NLE widget
//   - isExpr == true:  raw Lua expression (e.g. "syl_x + math.sin(syl_i) * P.amp")
struct ExprField {
    bool enabled{false};
    bool isExpr{false};
    std::string value;

    [[nodiscard]] static ExprField literal(std::string v) {
        return ExprField{true, false, std::move(v)};
    }
    [[nodiscard]] static ExprField expr(std::string e) {
        return ExprField{true, true, std::move(e)};
    }
};

enum class RecipeTargetScope {
    SelectedLines = 0,
    AllLines,
    ByStyle,
    ByActor,
    ByEffect,
    ByRegex
};

enum class RecipeSourceMode {
    NonDestructiveEmitFx = 0, // Archives source lines as Comment + takari-lua:<id> generated lines
    ModifyInPlace,            // Mutates matched lines directly
    KeepAndAppend             // Leaves source untouched and appends generated layers
};

struct RecipeTargetFilter {
    RecipeTargetScope scope{RecipeTargetScope::SelectedLines};
    std::string matchPattern;
    bool skipComments{true};
    RecipeSourceMode sourceMode{RecipeSourceMode::NonDestructiveEmitFx};
};

enum class LayerActionKind {
    Transform = 0, // \an, \pos, \move, \org, \fscx, \fscy, \frz, \frx, \fry, \fax, \fay
    Appearance,    // \1c-\4c, \1a-\4a, \alpha, \bord, \shad, \blur, \be, \fad
    AnimateT,      // \t(t1, t2, accel, tags)
    ClipVector,    // \clip / \iclip or \p1 vector shape
    TextTransform, // Prefix, suffix, or regex replace on emitted text
    RawTag         // Custom ASS override tag expression
};

struct LayerAction {
    LayerActionKind kind{LayerActionKind::Transform};
    bool enabled{true};
    std::string title;

    // Transform fields
    ExprField alignment;
    ExprField posX;
    ExprField posY;
    bool useMove{false};
    ExprField moveX2;
    ExprField moveY2;
    ExprField moveT1;
    ExprField moveT2;
    ExprField orgX;
    ExprField orgY;
    ExprField scaleX;
    ExprField scaleY;
    ExprField rotZ;
    ExprField rotX;
    ExprField rotY;
    ExprField shearX;
    ExprField shearY;

    // Appearance fields
    ExprField primaryColor;
    ExprField secondaryColor;
    ExprField outlineColor;
    ExprField shadowColor;
    ExprField alpha;
    ExprField border;
    ExprField shadow;
    ExprField blur;
    ExprField fadeIn;
    ExprField fadeOut;

    // AnimateT (\t) fields
    ExprField t1;
    ExprField t2;
    ExprField accel;
    std::string easingId{"lin"};
    ExprField animTagsExpr; // Extra raw tags inside \t(...)

    // Clip / Vector (\clip / \p1) fields
    bool isVectorShape{false};
    bool clipInverse{false};
    std::string vectorShapeKind{"sparkle"}; // circle, star, diamond, petal, heart, sparkle, square, custom
    ExprField vectorRadius;
    ExprField vectorCustomPath;
    ExprField clipX1;
    ExprField clipY1;
    ExprField clipX2;
    ExprField clipY2;
    bool animateClip{false};
    ExprField clipEndX1;
    ExprField clipEndY1;
    ExprField clipEndX2;
    ExprField clipEndY2;
    ExprField clipT1;
    ExprField clipT2;

    // TextTransform / RawTag fields
    std::string textPrefix;
    std::string textSuffix;
    std::string regexPattern;
    std::string regexReplacement;
    ExprField rawTagExpr;
};

enum class PipelineBlockKind {
    ForEachLine = 0,
    ForEachSyllable,
    ForEachWord,
    ForEachChar,
    ForEachFrameStep,
    RepeatN,
    IfCondition,
    SetVariable,
    StyleUpsert,
    EmitLayer,
    CustomLuaCode
};

struct PipelineBlock {
    PipelineBlockKind kind{PipelineBlockKind::EmitLayer};
    bool enabled{true};
    std::string label;

    // Iterator / control flow parameters
    ExprField countExpr;      // RepeatN count
    std::string varName{"j"}; // RepeatN or SetVariable variable name
    ExprField valueExpr;      // SetVariable value
    ExprField stepMsExpr;     // ForEachFrameStep dt (ms)
    std::string conditionExpr;// IfCondition Lua boolean expression

    // StyleUpsert fields
    std::string styleName{"Takari_Style"};
    ExprField styleFontName;
    ExprField styleFontSize;
    ExprField stylePrimaryColor;
    ExprField styleOutlineColor;
    ExprField styleOutline;
    ExprField styleShadow;
    bool styleBold{true};
    int styleAlignment{2};

    // EmitLayer fields
    ExprField layerOffset;    // Offset relative to source line.layer
    ExprField startTimeExpr;  // Absolute ms expression
    ExprField endTimeExpr;    // Absolute ms expression
    ExprField styleExpr;      // Style name expression
    ExprField textExpr;       // Emitted visible text expression
    std::vector<LayerAction> actions;

    // CustomLuaCode escape hatch
    std::string customLuaCode;

    // Nested child blocks (used by Iterators and IfCondition)
    std::vector<PipelineBlock> children;
    std::vector<PipelineBlock> elseChildren;
};

struct VisualLuaRecipe {
    std::string id{"custom_visual_fx"};
    std::string name{"Custom Visual FX"};
    std::string description{"Visual pipeline compiled to Aegisub Automation 4 Lua"};
    std::string author{"Takari"};
    std::string version{"1.0"};
    std::string category{"general"}; // "karaoke", "word-fx", "dialogue", "title", "general"
    bool generateFurigana{false};

    std::vector<LuaParamDef> params;
    RecipeTargetFilter target;
    std::vector<PipelineBlock> blocks;
};

struct ExtractedRecipeResult {
    std::optional<VisualLuaRecipe> recipe;
    bool embeddedMetadataFound{false};
    bool codeModifiedManually{false};
};

// Serializes/deserializes VisualLuaRecipe to/from compact JSON (pure C++20, zero external deps).
[[nodiscard]] std::string serializeVisualRecipeJson(const VisualLuaRecipe& recipe);
[[nodiscard]] std::optional<VisualLuaRecipe> deserializeVisualRecipeJson(std::string_view json);

// Compiles a VisualLuaRecipe deterministically into clean, human-readable, Aegisub-compatible `.lua`
// with reactive `takari.params(...)` + `aegisub.dialog.display` fallback and embedded lossless recipe metadata.
[[nodiscard]] std::string compileVisualRecipeToLua(const VisualLuaRecipe& recipe, bool embedMetadata = true);

// Extracts an embedded VisualLuaRecipe from a `.lua` file and verifies its integrity hash.
[[nodiscard]] ExtractedRecipeResult extractVisualRecipeFromLua(std::string_view luaSource);

// Returns built-in showcase Visual Recipes demonstrating full pipeline power.
[[nodiscard]] std::vector<VisualLuaRecipe> builtinVisualRecipes();

} // namespace aegicut::automation

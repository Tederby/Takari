#include "automation/AutomationHost.hpp"
#include "automation/LuaScriptEngine.hpp"
#include "automation/LuaScriptRegistry.hpp"
#include "automation/LuaStdLib.hpp"
#include "automation/VisualLuaRecipe.hpp"
#include "core/AssDocument.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

using namespace aegicut::automation;
using namespace aegicut::core;

namespace {

class MockAutomationHost : public AutomationHost {
public:
    DialogResult nextDialogResult;
    std::string clipboardText;
    std::vector<int64_t> kfList{0, 1000, 2500, 5000};
    AudioFeaturesSnapshot audioSnap;
    int progressCalls{0};

    const AudioFeaturesSnapshot* audioFeatures() const override {
        return (!audioSnap.peakMax.empty() || !audioSnap.spectrogramData.empty()) ? &audioSnap : nullptr;
    }

    std::optional<int64_t> frameFromMs(int64_t ms) override {
        return static_cast<int64_t>(ms * 24 / 1000);
    }
    std::optional<int64_t> msFromFrame(int64_t frame) override {
        return static_cast<int64_t>(frame * 1000 / 24);
    }
    std::optional<VideoInfo> videoSize() override {
        return VideoInfo{1920, 1080, 16.0 / 9.0, 2, 24.0};
    }
    std::vector<int64_t> keyframes() override { return kfList; }
    std::string fileName() override { return "episode01.ass"; }
    std::string clipboardGet() override { return clipboardText; }
    bool clipboardSet(std::string_view text) override {
        clipboardText = std::string(text);
        return true;
    }
    void progressSet(double /*pct*/) override { ++progressCalls; }
    DialogResult showDialog(const DialogSpec& /*spec*/) override {
        return nextDialogResult;
    }
};

} // namespace

TEST(Automation4Test, SubsProxyCrudAndLosslessRoundTrip) {
    const std::string rawAss =
        "[Script Info]\n"
        "Title: Lossless Test\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 1280\n"
        "PlayResY: 720\n"
        "\n"
        "[Aegisub Project Garbage]\n"
        "Last Style Storage: Default\n"
        "\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n"
        "\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,First line\n"
        "Dialogue: 0,0:00:03.50,0:00:05.00,Default,,0,0,0,,Second line\n";

    AssDocument doc = AssDocument::parse(rawAss);
    ASSERT_EQ(doc.eventCount(), 2u);

    const std::string script = R"lua(
script_name = "Subs Proxy CRUD"
function test_macro(subs, sel, act)
    local rx, ry = subs.script_resolution()
    assert(rx == 1280 and ry == 720, "resolution mismatch")
    assert(#sel == 1, "expected 1 selected line")

    local l1 = subs[sel[1]]
    assert(l1.class == "dialogue")
    assert(l1.text == "First line")
    l1.text = "Edited first"
    subs[sel[1]] = l1

    local extra = {
        class = "dialogue",
        comment = false,
        layer = 1,
        start_time = 6000,
        end_time = 8000,
        style = "Default",
        actor = "Hero",
        margin_l = 0, margin_r = 0, margin_t = 0, margin_b = 0,
        effect = "",
        text = "Appended line"
    }
    subs.append(extra)
    return { #subs }, #subs
end
aegisub.register_macro("Test CRUD", "Desc", test_macro)
)lua";

    const auto res = runLuaScript(doc, {0}, 0, script);
    ASSERT_TRUE(res.ok) << res.errorMessage;
    EXPECT_TRUE(res.changed);
    ASSERT_EQ(doc.eventCount(), 3u);
    EXPECT_EQ(doc.eventAt(0).text, "Edited first");
    EXPECT_EQ(doc.eventAt(2).text, "Appended line");
    EXPECT_EQ(doc.eventAt(2).actor, "Hero");
    ASSERT_TRUE(res.newSelectedRows.has_value());
    ASSERT_EQ(res.newSelectedRows->size(), 1u);
    EXPECT_EQ((*res.newSelectedRows)[0], 2u);
    EXPECT_EQ(res.newActiveRow.value_or(-1), 2);

    // Untouched [Aegisub Project Garbage] section must remain intact
    const std::string serialized = doc.serialize();
    EXPECT_NE(serialized.find("[Aegisub Project Garbage]"), std::string::npos);
    EXPECT_NE(serialized.find("Last Style Storage: Default"), std::string::npos);
}

TEST(Automation4Test, HostApisDialogRegexUnicodeAndCancel) {
    AssDocument doc = AssDocument::createDefault();
    AssEvent ev = doc.eventAt(0);
    ev.text = "Hello   world 123";
    doc.setEvent(0, ev);

    MockAutomationHost host;
    host.nextDialogResult.accepted = true;
    host.nextDialogResult.hasCustomButtons = true;
    host.nextDialogResult.clickedButton = "Run";
    host.nextDialogResult.values["suffix"] = std::string(" [OK]");

    const std::string script = R"lua(
local re = require("aegisub.re")
local unicode = require("aegisub.unicode")
local clip = require("aegisub.clipboard")

function host_macro(subs, sel)
    assert(aegisub.lua_automation_version == 4)
    assert(aegisub.frame_from_ms(1000) == 24)
    assert(aegisub.ms_from_frame(24) == 1000)
    local vw, vh = aegisub.video_size()
    assert(vw == 1920 and vh == 1080)
    assert(#aegisub.keyframes() == 4)
    assert(aegisub.file_name() == "episode01.ass")

    clip.set("takari-clip")
    assert(clip.get() == "takari-clip")

    local btn, vals = aegisub.dialog.display({
        { class = "edit", name = "suffix", text = "!" }
    }, { "Run", "Cancel" })
    assert(btn == "Run")

    local line = subs[sel[1]]
    local cleaned, cnt = re.sub(line.text, "\\s+", " ")
    assert(cnt >= 1)
    assert(unicode.len("日本語") == 3)
    line.text = cleaned .. vals.suffix
    subs[sel[1]] = line
    aegisub.progress.set(100)
end
aegisub.register_macro("Host API Test", "", host_macro)
)lua";

    LuaRunOptions opt;
    opt.host = &host;
    const auto res = runLuaScript(doc, {0}, 0, script, opt);
    ASSERT_TRUE(res.ok) << res.errorMessage;
    EXPECT_FALSE(res.cancelled);
    EXPECT_EQ(doc.eventAt(0).text, "Hello world 123 [OK]");
    EXPECT_GT(host.progressCalls, 0);

    // Test aegisub.cancel()
    const std::string cancelScript = R"lua(
function c_macro(subs, sel)
    aegisub.cancel()
end
aegisub.register_macro("Cancel", "", c_macro)
)lua";
    const auto cRes = runLuaScript(doc, {0}, 0, cancelScript, opt);
    EXPECT_TRUE(cRes.ok);
    EXPECT_TRUE(cRes.cancelled);
    EXPECT_FALSE(cRes.changed);
}

TEST(Automation4Test, KaraskelAndOfficialKaraTemplater) {
    AssDocument doc = AssDocument::createDefault();
    AssEvent tpl = doc.eventAt(0);
    tpl.type = AssEventType::Comment;
    tpl.effect = "template syl noblank";
    tpl.text = "{\\an5\\pos($center,$middle)\\t($start,$end,\\fscx120\\fscy120)}";
    doc.setEvent(0, tpl);

    AssEvent kara = doc.eventAt(0);
    kara.type = AssEventType::Dialogue;
    kara.effect = "karaoke";
    kara.start = AssTime(1000);
    kara.end = AssTime(3000);
    kara.text = "{\\k50}Ta{\\k50}ka{\\k100}ri";
    doc.insertEvent(1, kara);

    const std::string templater = builtinKaraTemplaterSource();
    const auto meta = inspectLuaScript(templater);
    ASSERT_TRUE(meta.ok) << meta.errorMessage;
    ASSERT_FALSE(meta.macros.empty());
    ASSERT_FALSE(meta.filters.empty());

    const auto val = validateLuaMacro(doc, {1}, 1, templater, meta.macros.front().name);
    EXPECT_TRUE(val.enabled) << val.errorMessage;

    const auto res = runLuaScript(doc, {1}, 1, templater);
    ASSERT_TRUE(res.ok) << res.errorMessage;
    EXPECT_TRUE(res.changed);
    // Original template + commented karaoke source + 3 generated fx lines = 5 events
    EXPECT_EQ(doc.eventCount(), 5u);
    EXPECT_EQ(doc.eventAt(1).type, AssEventType::Comment);
    EXPECT_EQ(doc.eventAt(2).effect, "fx");
    EXPECT_NE(doc.eventAt(2).text.find("\\pos("), std::string::npos);
}

TEST(Automation4Test, TakariParamsAndIdempotentEmitFxRevert) {
    AssDocument doc = AssDocument::createDefault();
    AssEvent ev = doc.eventAt(0);
    ev.text = "Glowing Title";
    doc.setEvent(0, ev);

    const auto templates = builtinLuaScriptTemplates();
    ASSERT_GE(templates.size(), 3u);
    const auto& neon = templates[2]; // neon_bloom_dual_layer

    const auto meta = inspectLuaScript(neon.sourceCode);
    ASSERT_TRUE(meta.ok) << meta.errorMessage;
    ASSERT_GE(meta.params.size(), 4u);

    LuaRunOptions opt;
    opt.scriptId = "neon_bloom";
    LuaParamValue blurVal;
    blurVal.type = LuaParamType::Float;
    blurVal.floatVal = 11.5;
    opt.paramValues["blur"] = blurVal;

    const auto res = runLuaScript(doc, {0}, 0, neon.sourceCode, opt);
    ASSERT_TRUE(res.ok) << res.errorMessage;
    EXPECT_TRUE(res.changed);
    ASSERT_EQ(doc.eventCount(), 3u); // archived source + underlay + fg
    EXPECT_EQ(doc.eventAt(0).type, AssEventType::Comment);
    EXPECT_EQ(doc.eventAt(0).effect, "takari-lua-src:neon_bloom");
    EXPECT_EQ(doc.eventAt(1).effect, "takari-lua:neon_bloom");
    EXPECT_NE(doc.eventAt(1).text.find("\\blur11.5"), std::string::npos);

    // Revert must cleanly restore original line and remove all generated FX
    const size_t reverted = revertLuaScriptFx(doc, "neon_bloom");
    EXPECT_EQ(reverted, 3u);
    ASSERT_EQ(doc.eventCount(), 1u);
    EXPECT_EQ(doc.eventAt(0).type, AssEventType::Dialogue);
    EXPECT_EQ(doc.eventAt(0).text, "Glowing Title");
}

TEST(Automation4Test, WatchdogAbortsInfiniteLoopAndRegistryLoadsDiskScript) {
    AssDocument doc = AssDocument::createDefault();
    LuaRunOptions opt;
    opt.timeoutMs = 120;
    const auto res = runLuaScript(doc, {0}, 0, "while true do end", opt);
    EXPECT_FALSE(res.ok);
    EXPECT_NE(res.errorMessage.find("timeout"), std::string::npos);

    // Atomic cancel flag stops execution cleanly
    std::atomic<bool> cancel{true};
    LuaRunOptions optCancel;
    optCancel.cancelFlag = &cancel;
    const auto cRes = runLuaScript(doc, {0}, 0, "local x = 0; for i = 1, 10000000 do x = x + i end", optCancel);
    EXPECT_TRUE(cRes.ok);
    EXPECT_TRUE(cRes.cancelled);

    // Registry discovery test on temporary directory
    const auto tmpDir = std::filesystem::temp_directory_path() / "takari_test_lua_registry";
    std::error_code ec;
    std::filesystem::create_directories(tmpDir, ec);
    const auto scriptFile = tmpDir / "sample_macro.lua";
    {
        std::ofstream ofs(scriptFile);
        ofs << "script_name = 'Sample Disk Macro'\n"
               "aegisub.register_macro('Demo/Say Hi', 'Says hi', function(subs, sel) end)\n";
    }

    LuaScriptRegistry reg;
    reg.setSearchDirectories({tmpDir.string()}, {}, {});
    reg.rescanAll();
    const auto* loaded = reg.findByPath(scriptFile.string());
    ASSERT_NE(loaded, nullptr);
    EXPECT_TRUE(loaded->metadata.ok);
    EXPECT_EQ(loaded->metadata.scriptName, "Sample Disk Macro");
    ASSERT_EQ(loaded->metadata.macros.size(), 1u);
    EXPECT_EQ(loaded->metadata.macros[0].name, "Demo/Say Hi");

    std::filesystem::remove_all(tmpDir, ec);
}

TEST(VisualLuaRecipeTest, CompilesExecutesAndRoundTripsAllBuiltinRecipes) {
    const auto recipes = builtinVisualRecipes();
    ASSERT_GE(recipes.size(), 3u);

    for (const auto& r : recipes) {
        const std::string lua = compileVisualRecipeToLua(r, true);
        EXPECT_NE(lua.find("aegisub.register_macro"), std::string::npos);

        // Lossless metadata extraction + integrity hash check
        const auto ext = extractVisualRecipeFromLua(lua);
        ASSERT_TRUE(ext.embeddedMetadataFound);
        EXPECT_FALSE(ext.codeModifiedManually);
        ASSERT_TRUE(ext.recipe.has_value());
        EXPECT_EQ(ext.recipe->id, r.id);
        EXPECT_EQ(compileVisualRecipeToLua(*ext.recipe, true), lua);

        // Tamper detection after manual Lua edit
        const auto tampered = extractVisualRecipeFromLua("-- manual tweak\n" + lua);
        EXPECT_TRUE(tampered.embeddedMetadataFound);
        EXPECT_TRUE(tampered.codeModifiedManually);

        // Actually execute compiled Visual Recipe Lua on a timed karaoke document!
        AssDocument doc = AssDocument::createDefault();
        AssEvent ev = doc.eventAt(0);
        ev.start = AssTime(1000);
        ev.end = AssTime(3000);
        ev.text = "{\\kf50}Ta{\\kf50}ka{\\kf100}ri";
        doc.setEvent(0, ev);

        LuaRunOptions opt;
        opt.scriptId = r.id;
        const auto res = runLuaScript(doc, {0}, 0, lua, opt);
        ASSERT_TRUE(res.ok) << "Recipe " << r.id << " failed: " << res.errorMessage;
        EXPECT_TRUE(res.changed);
        EXPECT_GT(doc.eventCount(), 1u);

        // Idempotent revert restores single original line cleanly
        const size_t reverted = revertLuaScriptFx(doc, r.id);
        EXPECT_GT(reverted, 0u);
        ASSERT_EQ(doc.eventCount(), 1u);
        EXPECT_EQ(doc.eventAt(0).type, AssEventType::Dialogue);
    }
}

TEST(Automation4Test, CleanupFxRemapsSelectionHandlesKtAndConditionalArchive) {
    // 1. Verify takari.cleanup_fx remaps `sel` when FX rows precede the selected row
    {
        AssDocument doc = AssDocument::createDefault();
        AssEvent fxOld = doc.eventAt(0);
        fxOld.effect = "takari-lua:neon_bloom";
        fxOld.text = "Old FX 1";
        doc.setEvent(0, fxOld);

        AssEvent fxOld2 = fxOld;
        fxOld2.text = "Old FX 2";
        doc.insertEvent(1, fxOld2);

        AssEvent target = doc.eventAt(0);
        target.effect.clear();
        target.text = "Target After FX";
        doc.insertEvent(2, target);

        const auto templates = builtinLuaScriptTemplates();
        const auto& neon = templates[2]; // neon_bloom_dual_layer
        LuaRunOptions opt;
        opt.scriptId = "neon_bloom";

        // Select row 2 (which sits AFTER the two old FX rows at 0 and 1!)
        const auto res = runLuaScript(doc, {2}, 2, neon.sourceCode, opt);
        ASSERT_TRUE(res.ok) << res.errorMessage;
        EXPECT_TRUE(res.changed);
        // Old FX rows removed (2), target archived at row 0 + 2 new FX lines = 3 total events
        ASSERT_EQ(doc.eventCount(), 3u);
        EXPECT_EQ(doc.eventAt(0).type, AssEventType::Comment);
        EXPECT_EQ(doc.eventAt(0).text, "Target After FX");
        EXPECT_EQ(doc.eventAt(1).effect, "takari-lua:neon_bloom");
        EXPECT_NE(doc.eventAt(1).text.find("Target After FX"), std::string::npos);
    }

    // 2. Verify aegisub.parse_karaoke_data supports \kt absolute start offset
    {
        AssDocument doc = AssDocument::createDefault();
        AssEvent ev = doc.eventAt(0);
        ev.text = "{\\kt50\\k40}A{\\k60}B";
        doc.setEvent(0, ev);

        const std::string script = R"lua(
function test_kt(subs, sel)
    local kara = aegisub.parse_karaoke_data(subs[sel[1]])
    assert(#kara == 2, "expected 2 syllables, got " .. tostring(#kara))
    assert(kara[1].start_time == 500 and kara[1].end_time == 900 and kara[1].text_stripped == "A")
    assert(kara[2].start_time == 900 and kara[2].end_time == 1500 and kara[2].text_stripped == "B")
end
aegisub.register_macro("Test KT", "", test_kt)
)lua";
        const auto res = runLuaScript(doc, {0}, 0, script);
        ASSERT_TRUE(res.ok) << res.errorMessage;
    }

    // 3. Verify VisualLuaRecipe does NOT archive source line when 0 lines are emitted, and round-trips generateFurigana
    {
        VisualLuaRecipe r;
        r.id = "cond_archive_test";
        r.name = "Conditional Archive Test";
        r.generateFurigana = true;
        r.target.sourceMode = RecipeSourceMode::NonDestructiveEmitFx;

        PipelineBlock cond;
        cond.kind = PipelineBlockKind::IfCondition;
        cond.conditionExpr = "false";
        PipelineBlock emit;
        emit.kind = PipelineBlockKind::EmitLayer;
        cond.children = {emit};
        r.blocks = {cond};

        const std::string lua = compileVisualRecipeToLua(r, true);
        EXPECT_NE(lua.find("karaskel.collect_head(subs, true)"), std::string::npos);
        const auto ext = extractVisualRecipeFromLua(lua);
        ASSERT_TRUE(ext.recipe.has_value());
        EXPECT_TRUE(ext.recipe->generateFurigana);

        AssDocument doc = AssDocument::createDefault();
        AssEvent ev = doc.eventAt(0);
        ev.text = "Keep Me Active";
        doc.setEvent(0, ev);

        LuaRunOptions opt;
        opt.scriptId = r.id;
        const auto res = runLuaScript(doc, {0}, 0, lua, opt);
        ASSERT_TRUE(res.ok) << res.errorMessage;
        ASSERT_EQ(doc.eventCount(), 1u);
        EXPECT_EQ(doc.eventAt(0).type, AssEventType::Dialogue);
        EXPECT_EQ(doc.eventAt(0).text, "Keep Me Active");
    }
}

TEST(Automation4Test, ScriptCategoryAndTakariAudioReactiveApi) {
    // 1. Inspect script_category and category filtering in LuaScriptRegistry
    const auto recipes = builtinVisualRecipes();
    bool foundKaraoke = false;
    bool foundWordFx = false;
    for (const auto& r : recipes) {
        if (r.category == "karaoke") foundKaraoke = true;
        if (r.category == "word-fx") foundWordFx = true;
    }
    EXPECT_TRUE(foundKaraoke);
    EXPECT_TRUE(foundWordFx);

    LuaScriptRegistry reg;
    reg.rescanAll();
    const auto karaokeScripts = reg.scriptsInCategory("karaoke");
    EXPECT_FALSE(karaokeScripts.empty());

    // 2. Verify full takari.audio.{available, rms, peak, band(name|Hz), onsets, bpm, duration}
    MockAutomationHost host;
    host.audioSnap.durationMs = 4000;
    host.audioSnap.peaksPerSecond = 200;
    host.audioSnap.peakMax.assign(800, 0.25f);
    host.audioSnap.peakMax[200] = 0.95f; // at 1000ms
    host.audioSnap.spectrogramBins = 64;
    host.audioSnap.spectrogramColsPerSecond = 50;
    host.audioSnap.spectrogramData.assign(200 * 64, 20);
    for (int b = 0; b < 8; ++b) {
        host.audioSnap.spectrogramData[50 * 64 + static_cast<size_t>(b)] = 240; // strong bass (0..1000Hz) at 1000ms
    }
    host.audioSnap.onsetTimesMs = {500, 1000, 1500, 2000, 2500, 3000};

    AssDocument doc = AssDocument::createDefault();
    const std::string audioScript = R"lua(
script_name = "Audio Reactive Probe"
script_category = "karaoke"
function probe(subs, sel)
    assert(takari.audio.available() == true)
    assert(takari.audio.duration() == 4000, "expected duration 4000, got " .. tostring(takari.audio.duration()))
    local rms = takari.audio.rms(1000, 20)
    assert(rms > 0.25, "expected rms > 0.25, got " .. tostring(rms))
    local pk = takari.audio.peak(1000, 20)
    assert(pk > 0.90, "expected peak > 0.90, got " .. tostring(pk))
    local bass = takari.audio.band(1000, "bass")
    assert(bass > 0.8, "expected bass > 0.8, got " .. tostring(bass))
    local lowHz = takari.audio.band(1000, 0, 1000)
    assert(lowHz > 0.8, "expected band(0..1000Hz) > 0.8, got " .. tostring(lowHz))
    local highHz = takari.audio.band(1000, 4000, 7500)
    assert(highHz < 0.2, "expected band(4000..7500Hz) < 0.2, got " .. tostring(highHz))
    local onsets = takari.audio.onsets(400, 1600)
    assert(#onsets == 3, "expected 3 onsets in [400..1600], got " .. tostring(#onsets))
    local bpm = takari.audio.bpm()
    assert(bpm > 118 and bpm < 122, "expected bpm ~120, got " .. tostring(bpm))
end
aegisub.register_macro("Audio Probe", "", probe)
)lua";

    const auto meta = inspectLuaScript(audioScript);
    ASSERT_TRUE(meta.ok) << meta.errorMessage;
    EXPECT_EQ(meta.scriptCategory, "karaoke");

    LuaRunOptions opt;
    opt.host = &host;
    const auto res = runLuaScript(doc, {0}, 0, audioScript, opt);
    ASSERT_TRUE(res.ok) << res.errorMessage;
}

TEST(Automation4Test, SandboxRejectsBinaryBytecodeChunks) {
    AssDocument doc = AssDocument::createDefault();

    // 1. Inside Lua VM: load() and loadstring() must accept text chunks and reject binary bytecode
    const std::string sandboxScript = R"lua(
function test_sandbox(subs, sel)
    local fn, err = loadstring("return 2 + 3")
    assert(fn ~= nil and fn() == 5, "text loadstring failed: " .. tostring(err))

    local fn2, err2 = load("return 6 * 7", "calc", "t")
    assert(fn2 ~= nil and fn2() == 42, "text load failed: " .. tostring(err2))

    -- Reader function returning text chunks must still work
    local idx = 0
    local parts = { "return ", "10 + 11" }
    local fn3, err3 = load(function()
        idx = idx + 1
        return parts[idx]
    end, "reader_text")
    assert(fn3 ~= nil and fn3() == 21, "reader text load failed: " .. tostring(err3))

    -- Binary bytecode from string.dump must be rejected by both loadstring and load
    local bc = string.dump(function() return 99 end)
    local bad1, berr1 = loadstring(bc)
    assert(bad1 == nil and tostring(berr1):find("binary chunk") ~= nil, "loadstring allowed bytecode!")

    local bad2, berr2 = load(bc)
    assert(bad2 == nil and tostring(berr2):find("binary chunk") ~= nil, "load allowed bytecode!")

    local bad3, berr3 = load("return 1", "t", "b")
    assert(bad3 == nil and tostring(berr3):find("binary chunk") ~= nil, "load allowed mode 'b'!")

    local bad4, berr4 = load("return 1", "t", "bt")
    assert(bad4 == nil and tostring(berr4):find("binary chunk") ~= nil, "load allowed mode 'bt'!")

    local sent = false
    local bad5, berr5 = load(function()
        if sent then return nil end
        sent = true
        return bc
    end, "reader_bc")
    assert(bad5 == nil and tostring(berr5):find("binary chunk") ~= nil, "reader load allowed bytecode!")
end
aegisub.register_macro("Sandbox Bytecode Test", "", test_sandbox)
)lua";

    const auto res = runLuaScript(doc, {0}, 0, sandboxScript);
    ASSERT_TRUE(res.ok) << res.errorMessage;

    // 2. Top-level entry points must also reject raw bytecode buffers starting with 0x1B
    const std::string fakeBytecode("\x1B" "LJ\x02\x00\x00", 6);
    const auto inspectRes = inspectLuaScript(fakeBytecode);
    EXPECT_FALSE(inspectRes.ok);
    EXPECT_NE(inspectRes.errorMessage.find("binary chunk"), std::string::npos);

    const auto runRes = runLuaScript(doc, {0}, 0, fakeBytecode);
    EXPECT_FALSE(runRes.ok);
    EXPECT_NE(runRes.errorMessage.find("binary chunk"), std::string::npos);
}

TEST(Automation4Test, Cve202692705NullByteSymlinkTrustPolicyAndOomGuard) {
    namespace fs = std::filesystem;
    const fs::path tempRoot = fs::temp_directory_path() / "takari_wo04_sec_test";
    std::error_code ec;
    fs::remove_all(tempRoot, ec);
    const fs::path allowedDir = tempRoot / "autoload";
    const fs::path outsideDir = tempRoot / "outside";
    ASSERT_TRUE(fs::create_directories(allowedDir));
    ASSERT_TRUE(fs::create_directories(outsideDir));

    const fs::path insideScript = allowedDir / "safe.lua";
    const fs::path outsideScript = outsideDir / "secret.lua";
    {
        std::ofstream ofs(insideScript);
        ofs << "script_name = 'Safe Script'\naegisub.register_macro('Safe', '', function(subs) end)\n";
    }
    {
        std::ofstream ofs(outsideScript);
        ofs << "script_name = 'Outside Secret'\naegisub.register_macro('Secret', '', function(subs) end)\n";
    }

    // 1. Null-byte path rejection in LuaScriptRegistry and LuaStdLib include()/require()
    LuaScriptRegistry reg;
    reg.setSearchDirectories({allowedDir.string()}, {}, {allowedDir.string()});
    std::string nullPath = allowedDir.string() + "/safe.lua";
    nullPath.push_back('\0');
    nullPath += ".txt";
    EXPECT_EQ(reg.loadOrReloadFile(nullPath, ScriptOrigin::Autoload), nullptr);

    AssDocument doc = AssDocument::createDefault();
    LuaRunOptions runOpts;
    runOpts.includePaths = {allowedDir.string()};

    const std::string nullIncludeScript =
        "local ok, err = pcall(function() include('safe.lua\\0.txt') end)\n"
        "assert(not ok and tostring(err):find('null byte') ~= nil, 'include allowed NUL: ' .. tostring(err))\n"
        "local ok2, err2 = pcall(function() require('safe\\0evil') end)\n"
        "assert(not ok2 and tostring(err2):find('null byte') ~= nil, 'require allowed NUL: ' .. tostring(err2))\n";
    const auto nullRes = runLuaScript(doc, {0}, 0, nullIncludeScript, runOpts);
    ASSERT_TRUE(nullRes.ok) << nullRes.errorMessage;

    // 2. Symlink and '..' traversal escape rejection in LuaScriptRegistry
    const fs::path escapeLink = allowedDir / "escape_link.lua";
    fs::create_symlink(outsideScript, escapeLink, ec);
    if (!ec) {
        reg.rescanAll();
        EXPECT_EQ(reg.findByPath(escapeLink.string()), nullptr);
        EXPECT_EQ(reg.loadOrReloadFile(escapeLink.string(), ScriptOrigin::Autoload), nullptr);
    }
    const std::string dotDotEscape = allowedDir.string() + "/../outside/secret.lua";
    EXPECT_EQ(reg.loadOrReloadFile(dotDotEscape, ScriptOrigin::Autoload), nullptr);

    const std::string includeEscapeScript =
        "local ok, err = pcall(function() include('../outside/secret.lua') end)\n"
        "assert(not ok, 'include allowed .. traversal')\n";
    const auto escapeRes = runLuaScript(doc, {0}, 0, includeEscapeScript, runOpts);
    ASSERT_TRUE(escapeRes.ok) << escapeRes.errorMessage;

    // Valid autoload script inside allowedDir still loads cleanly
    EXPECT_NE(reg.findByPath(insideScript.string()), nullptr);

    // 3. ScriptTrustPolicy gating DocumentLocal
    reg.setTrustPolicy(ScriptTrustPolicy::DenyDocumentLocal);
    EXPECT_EQ(reg.loadOrReloadFile(outsideScript.string(), ScriptOrigin::DocumentLocal), nullptr);

    reg.setTrustPolicy(ScriptTrustPolicy::PromptOrExplicitAllow);
    EXPECT_EQ(reg.loadOrReloadFile(outsideScript.string(), ScriptOrigin::DocumentLocal), nullptr);
    reg.explicitlyAllowScript(outsideScript.string());
    EXPECT_NE(reg.loadOrReloadFile(outsideScript.string(), ScriptOrigin::DocumentLocal), nullptr);

    reg.unloadScriptByPath(outsideScript.string());
    reg.setTrustPolicy(ScriptTrustPolicy::AllowAll);
    EXPECT_NE(reg.loadOrReloadFile(outsideScript.string(), ScriptOrigin::DocumentLocal), nullptr);

    // 4. Bounded 256 MB lua_Alloc OOM guard (must return catchable Lua error instead of crashing)
    const std::string oomScript = R"lua(
local ok, err = pcall(function()
    local chunks = {}
    local mb = string.rep("A", 1024 * 1024)
    for i = 1, 320 do
        chunks[i] = mb .. tostring(i)
    end
end)
assert(not ok, "allocator failed to enforce 256 MB cap")
assert(tostring(err):find("not enough memory") ~= nil, "unexpected error: " .. tostring(err))
)lua";
    const auto oomRes = runLuaScript(doc, {0}, 0, oomScript);
    ASSERT_TRUE(oomRes.ok) << oomRes.errorMessage;

    fs::remove_all(tempRoot, ec);
}


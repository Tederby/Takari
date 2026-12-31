# Takari Architecture

> Verified against `0efd6d7` (2026-12-31).

Takari is a native C++20 and Qt 6 subtitle and karaoke Non-Linear Editor (NLE) supporting `.ass`/`.ssa` editing with timeline and grid views.

## 1. Layer Architecture & Dependency Rules

Takari is structured into four static libraries and two executables (`Takari` in `src/main.cpp` and headless `takari-cli` in `src/cli/main.cpp`):

```text
Takari (src/main.cpp)
 ├── aegicut_ui          (Qt 6 Widgets, OpenGLWidgets, Svg)
 │    ├── aegicut_core       (Pure C++20 — ZERO Qt / media / GUI dependencies)
 │    ├── aegicut_media      (aegicut_core, Qt 6 Widgets/OpenGLWidgets, libass, libmpv, FFmpeg)
 │    └── aegicut_automation (aegicut_core, LuaJIT — zero Qt dependency)

takari-cli (src/cli/main.cpp)
 ├── aegicut_core
 └── aegicut_automation
```

Configuring CMake with `-DAEGICUT_CORE_ONLY=ON` skips Qt, PkgConfig, `aegicut_media`, `aegicut_automation`, `aegicut_ui`, `Takari`, and `takari-cli`, building only `aegicut_core` (plus pure-core GTest targets if GTest is found).

### Strict Layer Boundaries
| Target | Directory | Allowed Dependencies | Invariants |
| :--- | :--- | :--- | :--- |
| `aegicut_core` | `src/core/` | C++20 standard library only | **Zero Qt, zero FFmpeg/libmpv, zero GUI includes.** Must compile and unit-test standalone on any C++20 toolchain. Lossless `.ass`/`.ssa` round-trip preservation (BOM, CRLF/LF, unknown sections, untouched override tags). |
| `aegicut_media` | `src/media/` | `aegicut_core`, Qt 6 (`Widgets`, `OpenGLWidgets`), `libass`, `libmpv`, FFmpeg (`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`), `winmm` (Windows only) | Video playback & deterministic CFR/VFR stepping (`MpvVideoWidget`), low-latency PCM grain audio scrubbing (`AudioScrubEngine`), background PCM waveform + scrub PCM + 64-bin FFT spectrogram + keyframe extraction (`AudioWaveformExtractor`), and embedded subtitle stream probing/extraction (`MkvSubtitleExtractor`). |
| `aegicut_automation` | `src/automation/` | `aegicut_core`, `LuaJIT` | Sandboxed LuaJIT 5.1 Automation 4 & Takari Style/FX runtime (`LuaScriptEngine`) with instruction-count watchdog, bundled templates, and zero Qt dependencies. |
| `aegicut_ui` | `src/ui/` | `aegicut_core`, `aegicut_media`, `aegicut_automation`, Qt 6 (`Widgets`, `OpenGLWidgets`, `Svg`) | Scoped into `app/`, `models/`, `widgets/`, `panels/`, and `dialogs/`. All document mutations go through `QUndoStack` (`EditEventCommand`, `BatchEditEventsCommand`, `DocumentSnapshotCommand`). |

---

## 2. Module Map

### `src/core/` (Pure C++20 Engine)
- `AssTime.{hpp,cpp}` — Centisecond-accurate ASS timestamp parsing/formatting (`H:MM:SS.cc`).
- `AssColor.{hpp,cpp}` — ASS `&HAABBGGRR` / `&HBBGGRR&` color parsing and serialization.
- `OverrideTag.{hpp,cpp}` — AST parser/serializer for `{...}` override blocks (`\pos`, `\move`, `\org`, `\clip`/`\iclip`, `\fscx`/`\fscy`, `\frz`/`\frx`/`\fry`, `\bord`, `\shad`, `\blur`, `\fad`, `\t(...)`, colors, alignment, default anchor calculation).
- `AssStyle.{hpp,cpp}` & `AssEvent.{hpp,cpp}` — `[V4+ Styles]` and `[Events]` record models, including runtime-only `AssEvent::stableId` (non-serialized, preserved across copy/sort/undo).
- `AssDocument.{hpp,cpp}` — Lossless `.ass`/`.ssa` document DOM preserving script info, project garbage, embedded fonts/graphics, extradata, and line endings.
- `TimelineOps.{hpp,cpp}` — Pure timeline editing primitives (split, trim start/end, ripple edit edge, rolling edit boundary, slide clip, nudge, layer shift, merged-interval ripple delete, clip collision resolution `MoveToOtherTrack`/`OverwriteTrim`, join, sort, overlap sub-lane layout calculation).
- `KaraokeEngine.{hpp,cpp}` — Auto-syllabifier (English/Romaji/CJK/pipe-delimited), `autoWordSplit` (YouTube/Reels word-by-word sync), Furigana/Ruby (`kanji|furi`) helpers & Kanji Timer (`mapKanjiSyllables`), live `KaraokeTapSession` state machine (Tap, Hold-to-Sing auto-blank, Punch-In re-tap, inline split/merge, ripple-shift dividers, centisecond sum rounding invariant), and mid-line override-preserving `\k`/`\kf`/`\ko` builder/stripper.
- `AudioSyncAnalyzer.{hpp,cpp}` — Pure C++20 audio intelligence over waveform peaks & FFT spectrogram: vocal-band (300Hz–3.4kHz) onset detection & smart syllable pre-split, adaptive Voice Activity Detection (VAD) & snap-to-speech, Chorus/Verse rhythm clone with audio envelope cross-correlation matching, and 2-point linear drift sync.
- `KaraokeFxEngine.{hpp,cpp}` — Sign/Title animation presets (`applySignAnimationPreset`) and legacy karaoke helpers (`eventHasKaraokeTags`).
- `KeyframeEngine.{hpp,cpp}` — Pure C++20 keyframe & interpolation compiler (`Linear`, `EaseIn`, `EaseOut`, `EaseInOut`, `Hold`, `Overshoot`, `CustomAccel`) compiling to standard ASS `\t(...)` / `\move(...)` tags with lossless `{takari:kf:...}` comment metadata round-trip and raw `\t(...)` import.
- `TimingProcessor.{hpp,cpp}` — Shift Times (ms/frames) and 3-stage Timing Post-Processor (lead-in/out, close short gaps, keyframe snapping).
- `ResampleEngine.{hpp,cpp}` — Resolution resampling for PlayResX/PlayResY changes.
- `QcAnalyzer.{hpp,cpp}` — Automated script QC auditor (CPS, overlaps, invalid durations, missing styles, whitespace) and safe auto-cleanups.
- `SubtitleFormats.{hpp,cpp}` — Import/export converters for `.srt`, `.vtt`, `.sbv`, `.sub` (MicroDVD), `.lrc` (standard & enhanced karaoke), `.ttml`/`.dfxp`, YouTube `.ytt`/`.srv3`, and plain `.txt`, plus unified extension dispatcher.
- `FrameTimeIndex.{hpp,cpp}` — CFR/VFR frame index and keyframe time lookup.
- `LocaleSafeText.hpp` — Locale-independent ASCII/number parsing, formatting, and UTF-8 BOM helpers.
- `SyncEngine.{hpp,cpp}` — Two-point linear sync, multi-point piecewise sync, gap bridging, duration/min-gap enforcement, frame snapping, and FPS speed scaling.
- `SelectAndSort.{hpp,cpp}` — Multi-key stable event sorting (`sortEvents`) and query-based selection matching (`applySelectionQuery`).
- `CommandRegistry.{hpp,cpp}` — Pure C++20 slash-ID command descriptor registry with JSON keymap import/export (used by `aegicut_ui`'s `CommandDispatcher`).
- `SubtitleDiff.{hpp,cpp}` — Line-level document diffing (`diffDocuments`) reporting unchanged, added, removed, and modified events with timing deltas.
- `BatchReplace.{hpp,cpp}` — Multi-group literal/regex find-and-replace engine with dry-run support.
- `ExportFilterPipeline.{hpp,cpp}` — Configurable export transform pipeline (visible-only filtering, tag cleanup, script-info cleanup, style remapping/pruning, framerate scaling).
- `TakariProject.{hpp,cpp}` — Pure C++20 `.takari` project v1 data model, schema version/value validation, byte-identical ASS embed/extract (`embedAssDocument`/`extractAssDocument`), relative-first media link candidate path resolution, and non-`Text` signature-based `referenceTracks` serialization/reconciliation (`buildReferenceTrackEntries`/`reconcileReferenceTrack`) (see [`docs/PROJECT_FORMAT.md`](PROJECT_FORMAT.md)).

### `src/cli/` (Headless CLI — Zero Qt / Media)
- `main.cpp` (`takari-cli`) — Headless batch executable linking `aegicut_core` and `aegicut_automation` for format conversion, QC, resampling, and Lua script execution.

### `src/automation/` (LuaJIT Automation 4 & Visual Pipeline Engine — Zero Qt)
- `AutomationHost.hpp` — Pure C++20 host callback interface (`measureTextExtents`, `showDialog`, `frameFromMs`/`msFromFrame`, `videoSize`, `keyframes`, `projectProperties`, `audioSelection`, `audioFeatures` snapshot for `takari.audio.*`, `clipboard`, `progress`/`cancel`, Unicode regex/case hooks) keeping `aegicut_automation` free of Qt and media dependencies.
- `AssSubsProxy.{hpp,cpp}` — Full Aegisub Automation 4 `subs` userdata (`#subs`, `subs.n`, `subs[i]`, `subs[0]`, `subs[-i]`, `append`, `insert`, `delete`, `deleterange`, `script_resolution`, `ipairs(subs)`, `aegisub.parse_karaoke_data` including `\kt`) spanning `[Script Info]`, `[V4+ Styles]`, and `[Events]` with O(N) lossless batch commit and selection mapping.
- `LuaBundledAegisub.hpp` & `LuaStdLib.{hpp,cpp}` — Embedded Aegisub Automation 4 standard library (`karaskel.lua`, `karaskel-auto4.lua`, `kara-templater.lua`, `utils.lua`, `unicode.lua`, `cleantags.lua`, `aegisub.util`, `aegisub.unicode`, `aegisub.re`, `aegisub.clipboard`) plus sandboxed `include()` and `require()` searchers.
- `LuaScriptEngine.{hpp,cpp}` — Sandboxed LuaJIT 5.1 Automation 4 runtime (`aegisub.register_macro` multi-macro + validation, `aegisub.register_filter`, `aegisub.text_extents`, `aegisub.dialog.display`, `aegisub.progress.*`, `aegisub.cancel`, `takari.{params,param,emit_fx,archive_source,cleanup_fx,vector_shape,color,style_color,easing,parse_karaoke}` + `takari.audio.{available,rms,band,onsets}`), `script_category` metadata, atomic cancel + time watchdog, and idempotent `revertLuaScriptFx()`.
- `LuaScriptRegistry.{hpp,cpp}` — Filesystem discovery and metadata/macro/filter/param/category cache for built-in, `autoload/`, and user `scripts/` (`scripts/karaoke/`, `scripts/fx/`) folders.
- `VisualLuaRecipe.{hpp,cpp}` — Pure C++20 structured pipeline IR (Parameters, Category, Furigana option, Target Filter, Nested Iterators `ForEachSyllable`/`ForEachChar`/`ForEachWord`/`ForEachFrameStep`/`RepeatN`, `IfCondition`, `SetVariable`, `StyleUpsert`, Multi-Layer `EmitLayer` with Dual `Val | fx` expressions, `\t` keyframes, `\clip`/`\p1` vectors, and `CustomLuaCode` escape hatch) compiling deterministically to clean `.lua` with conditional archiving and embedded lossless round-trip metadata (`-- [[TAKARI_RECIPE_V1:...]]`).
- `AutomationPlaceholder.cpp` — `luajitVersion()` version helper.

### `src/media/` (Playback & Extraction)
- `MpvVideoWidget.{hpp,cpp}` — `QOpenGLWidget` hosting `libmpv` render API (`mpv_render_context`), live memory-loaded ASS subtitle reloading, hardware decode mode switching (`AutoCopy`, `AutoSafe`, `Software`), deterministic CFR/VFR frame stepping, audio track enumeration, and non-Windows fallback audio scrub.
- `AudioScrubEngine.{hpp,cpp}` — Low-latency PCM grain & bounded slice audio engine (zero Qt dependency; native Win32 `waveOut`/`winmm` ring buffer on Windows) playing click-free Hann-windowed mono PCM grains and bounded slices (`playSliceMs`) without conflicting with `libmpv` seeks.
- `AudioWaveformExtractor.{hpp,cpp}` — Threaded FFmpeg decoder producing clamped PCM peaks, compact 16kHz mono `int16_t` scrub PCM buffer, 64-bin FFT spectrogram data, audio stream metadata, MKV embedded font attachments, and video keyframe timestamps.
- `LibassTextMetrics.{hpp,cpp}` — Thread-safe, mutex-guarded `libass` pixel-accurate glyph metrics provider (`aegisub.text_extents` backend with `ass_add_font` MKV embedded font registration, sentinel trailing-space measurement, and automatic `QFontMetricsF` offscreen/CI fallback).
- `MkvSubtitleExtractor.{hpp,cpp}` — FFmpeg stream prober and extractor converting embedded MKV/MP4 ASS/SSA/SRT/WebVTT subtitle tracks directly into `core::AssDocument`.
- `MediaEnginePlaceholder.cpp` — Media engine version/build stub.

### `src/ui/` (Scoped Qt 6 NLE Shell)
- `app/`:
  - `AppTool.hpp` — Unified 14-tool enum (`AppTool`) and metadata registry across Selection, Timeline Edit, Visual Typesetting, and Navigation.
  - `CommandDispatcher.{hpp,cpp}` — Unified slash-ID command dispatcher built over `core::CommandRegistry`, executing core editing, navigation, timing, playback, and undo/redo commands over `(SubtitleTableModel, SubtitleSelectionModel, QUndoStack, playhead, MainWindow)`.
  - `KeymapRegistry.{hpp,cpp}` — Data-driven shortcut resolution supporting **Premiere Pro (Default)** and **Aegisub Classic** profiles with typing-safe global bindings.
  - `MainWindow.hpp` + scoped translation units:
    - `MainWindow.cpp` — QSS/resource initialization, zero-reflow `TakariDockTitleBar`, constructor/destructor, `SubtitleSelectionModel` & `CommandDispatcher` registration, dock workspace wiring, panel focus tracking, window title, close handling.
    - `MainWindowWorkspace.cpp` — 5 workspace presets (`Subtitling` with side-by-side Subtitle Grid and Timeline, `Audio & Sync`, `Typesetting`, `Lua & FX`, `Review & Export`), versioned dock layout/session persistence (`QSettings` `workspaces/v7/`, `timing/defaultDurationMs`, `timing/autoPlayNextOnCommit`, and `translation/skipCommentsAndEmpty`), and hover-maximize (`` ` `` / `~`).
    - `MainWindowShortcuts.cpp` — Application-level `eventFilter` (text-focus, modal/popup, `QDialog`, and floating-dock text-input guards), visual typesetting keyboard nudges, `Alt+Shift+1..5` workspace hotkeys, and `KeymapRegistry` → `CommandDispatcher` action routing.
    - `MainWindowMenus.cpp` — Menu bar (including dynamic `&Automation` menu), main toolbar, workspace switcher wiring, Clip Collision Behavior menu, and Recent Files menu.
    - `MainWindowFileIO.cpp` — Dual Mode (`PROJECT` vs `DIRECT ASS`) session lifecycle, `.takari` project open/save/upgrade, lossless `.ass` export, mode-aware autosave & crash recovery (`recovery.takari` vs `recovery.ass`), media reconnect & relink prompt, drag-and-drop, multi-format subtitle I/O (`.ass`/`.ssa`/`.srt`/`.vtt`/`.sbv`/`.sub`/`.lrc`/`.ttml`/`.dfxp`/`.ytt`/`.txt`), MKV subtitle extraction, and FFmpeg video export dialog launch.
    - `MainWindowPlayback.cpp` — Media loading, coalesced scrub seeking, playhead/loop control, `J`/`K`/`L` shuttle (with timer-driven reverse shuttle), keyframe/edit-point/marker jumping, video/scene/continuous timing snaps (`snapLineBoundaryToPlayhead`, `snapSelectedToScene`, `makeTimingContinuous`), debounced live ASS sync (with non-destructive Lua Live Preview override) to `libmpv`, and PlayRes overlay sync.
    - `MainWindowSelection.cpp` — Selection facade delegating to `SubtitleSelectionModel`, transcribe/timing/translation advance (`selectNextOrCreateSubtitle`, `commitTimingAndAdvance`, `commitTranslationAndAdvance`), Translation Mode lifecycle & lock guards, active-row preview/audio-sync hooks, and track-targeted Selection Follows Playhead.
    - `MainWindowEditing.cpp` — Track-targeted `Ctrl+K` live-cut split/trim, razor splits, frame nudging, layer moves, insert/delete/ripple-delete/duplicate/join/sort/style assignment.
    - `MainWindowKaraoke.cpp` — Karaoke Tap Mode session lifecycle, custom pipe splits, syllable chip seeking, live boundary drag, undo/finalize tap, and non-destructive Karaoke FX apply/revert.
    - `MainWindowDialogs.cpp` — Style Manager, Timing Tools, Find/Replace, Script Properties/Resample, Lua Workspace launch, Command Palette, and QC cleanups.
    - `MainWindowAutomation.cpp` — Automation 4 script registry, `QFileSystemWatcher` hot-reload, dynamic `&Automation` menu, async `LuaWorkerRunner` live preview & atomic `QUndoStack` commit, and per-script FX revert.
- `automation/`:
  - `QtAutomationHost.{hpp,cpp}` — Thread-safe Qt 6 `AutomationHost` implementation (`LibassTextMetrics` / `QFontMetricsF` PlayRes-scaled `text_extents` with cache, dynamic `aegisub.dialog.display` `QDialog` builder, `FrameTimeIndex`/keyframes/clipboard/`QRegularExpression` bridges).
  - `LuaWorkerRunner.{hpp,cpp}` — Background `QThread` Lua runner with atomic cancellation for non-blocking live preview and FX scripts.
- `models/`:
  - `SubtitleSelectionModel.{hpp,cpp}` — Single source of truth owning `{selected source rows, active row}` with automatic model-reset/removal reconciliation; read and written directly by `SubtitleGridPanel`, `TimelineCanvasWidget`, `RawAssEditorPanel`, `EffectControlsPanel`, and `VideoOverlayWidget`.
  - `SubtitleTableModel.{hpp,cpp}` — `QAbstractTableModel` wrapping `core::AssDocument` with row-level `eventModified`/`documentReset` notifications, `stableId`-keyed reference track storage with identity-warning flags, and non-`Text` column edit locking in Translation Mode.
  - `TakariProjectIO.{hpp,cpp}` — Qt 6 `QJsonDocument` + atomic `QSaveFile` serializer/parser for `.takari` schema v1 with unknown-key preservation, future-version rejection, corruption handling, and relative/absolute media link helpers (see [`docs/PROJECT_FORMAT.md`](PROJECT_FORMAT.md)).
  - `UndoCommands.{hpp,cpp}` — `QUndoCommand` implementations (`EditEventCommand`, selection-preserving `BatchEditEventsCommand`, `InsertEventCommand`, `RemoveEventCommand`, `DocumentSnapshotCommand`).
- `widgets/`:
  - `NleWidgets.{hpp,cpp}` — `WorkspaceSwitcherBar`, `CollapsibleSection`, Enter-to-apply `ScrubDoubleSpinBox` / `ScrubSpinBox`, and `installWheelScrollGuard`.
  - `SpectrogramCache.hpp` — Pre-rendered `QImage::Format_Indexed8` tile cache for FFT spectrogram rendering with palette-only colormap/gain/floor updates.
  - `VideoOverlayWidget.{hpp,cpp}` — Transparent on-video multi-clip Visual Typesetting gizmo layer (`\pos`/`\move`, `\fscx`/`\fscy`, `\frz`/`\org`, `\frx`/`\fry` 3D rotation, rectangular and vector `\clip`/`\iclip`, cached-frame RGB Eyedropper, Action/Title safe margins, handle hit-miss rejection, and Escape rollback).
  - `LuaCodeEditor.{hpp,cpp}` — Native Qt Lua code editor with line-number gutter, error markers, multi-line syntax highlighting, auto-indent, `Ctrl+/` comments, and API/ASS-tag `QCompleter`.
  - `LuaParamsWidget.{hpp,cpp}` — Reactive parameter panel dynamically built from `takari.params({ ... })`.
  - `ExprFieldWidget.{hpp,cpp}` — Dual-mode `Val | fx` input widget for the Visual Pipeline Builder.
- `panels/`:
  - `ProgramMonitorPanel.{hpp,cpp}` — Central video viewport (`QStackedWidget` + `MpvVideoWidget` + `VideoOverlayWidget`), loaded media filename badge, independent `MonitorScrubBar`, transport controls, `AudioScrubEngine` PCM grain playback, and visual typesetting rail.
  - `TimelineCanvas.{hpp,cpp}` — `TimelineZoomScrollBar` and `TimelineCanvasWidget` (ruler, overlap sub-lanes, clip boxes, integrated karaoke A1 syllable dividers, floating drag HUD, playhead, markers, PCM waveform / FFT spectrogram rendering).
  - `TimelineInteraction.cpp` — 2D `HoverZone` wheel/mouse routing, magnetic snapping, drag/multi-trim/ripple-edit/rolling-edit/slide/razor/zoom-marquee/pan, clip/empty-lane/A1 context menus, and `cancelActiveDrag()`.
  - `TimelinePanel.{hpp,cpp}` — Timeline header controls (surface-local 9-tool strip `V/A/Shift+A/B/N/C/U/H/Z` with collapsible secondary trim menu, Snap, `QuantizationMode`, track-targeted Follow, Spectrum, Audio Scrub), full-span dynamic zoom scrollbar sync, collision mode control, and Karaoke Workbench coordination.
  - `ToolsPanel.{hpp,cpp}` — Standalone dockable 14-tool palette displaying all `AppTool` buttons across Selection, Timeline Edit, Visual Typesetting, and Navigation (hidden by default in workspace presets; toggleable via `Window` menu).
  - `SubtitleGridPanel.{hpp,cpp}` — Filterable/sortable subtitle table panel (`SubtitleFilterProxyModel` with search/style/layer/actor/kind filters, row pinning, and translator mode flag).
  - `EffectControlsPanel.{hpp,cpp}` + `EffectControlsSections.cpp` — Collapsible multi-clip inspector (`Typography`, `Appearance`, `Transform & Anchor`, `Animation, Fade & 3D`, `Keyframes & Interpolation` with `KeyframeTrackStrip` & `KeyframeCurvePreview`) with mixed-value handling and persistent multi-selection.
  - `AudioSyncWorkbenchPanel.{hpp,cpp}` — Audio & Sync Workbench combining `PrecisionAudioZoomWidget` (Waveform / Vocal Spectrogram / Hybrid Overlay, draggable Green Start / Red End handles, keyframe snapping, VAD shading, onset ticks, Amber sub-line dividers) and 2 tabs: `Dialogue Sync` and `Timed Unit Sync` (`[Words | Syllables]` toggle, `AudioUnitStripWidget`, Tap / Hold-to-Sing / Punch-In, Onset Pre-Split, Chorus Clone, Kanji Timer, and jump to `Lua & FX` workspace).
  - `LuaLibraryPanel.{hpp,cpp}`, `LuaStudioPanel.{hpp,cpp}`, `VisualLuaBuilderWidget.{hpp,cpp}` — Dual-Mode Lua Workspace panels (Library + Reactive Parameters left; Code Mode editor + Visual Pipeline Builder + Diagnostics Console right).
  - `RawAssEditorPanel.{hpp,cpp}` — Dual-view Clean Text / Raw ASS editor with mid-line override preservation, karaoke Raw ASS/metadata editing, live override syntax validation, quick tag insertion, and Translation Mode read-only Original reference box (with identity-loss warnings and metadata lock).
  - `QcReviewPanel.{hpp,cpp}` — Live `QcAuditorPanel` with `ok`/`warn`/`error` badge, severity filter, jump-to-issue list, and finishing tool shortcuts.
  - `ExportHubPanel.{hpp,cpp}` — Script health summary and multi-format import/export deliverable hub.
- `dialogs/`:
  - `StyleManagerDialog.{hpp,cpp}`, `TimingToolsDialog.{hpp,cpp}`, `FindReplaceDialog.{hpp,cpp}`, `ScriptPropertiesDialog.{hpp,cpp}`, `VideoExportDialog.{hpp,cpp}`, `LuaScriptsDialog.{hpp,cpp}`, `AutomationManagerDialog.{hpp,cpp}`, `CommandPaletteDialog.{hpp,cpp}`, `EcosystemDialogs.{hpp,cpp}` (`SelectLinesDialog`, `PasteOverDialog`, `FontsCollectorDialog`, `AttachmentsDialog`, `SourceViewDialog`, `StatisticsDialog`).

---

## 3. Signal & Data Flow

```text
Shortcut / Menu / Panel Action / Command Palette
   │
   ▼
CommandDispatcher::dispatch(id, {SubtitleTableModel, SubtitleSelectionModel, QUndoStack, MainWindow})
   │
   ├── Selection updates ──► SubtitleSelectionModel ({selectedRows, activeRow})
   │       ├──► SubtitleGridPanel    (syncs QTableView proxy selection)
   │       ├──► TimelineCanvasWidget (repaints clip selection & primary focus)
   │       ├──► RawAssEditorPanel    (loads active row into Clean Text / Raw ASS)
   │       ├──► EffectControlsPanel  (refreshes bound controls / mixed state)
   │       ├──► VideoOverlayWidget   (repaints active gizmos)
   │       └──► MainWindow           (updates monitor preview, audio sync & Lua target summary)
   │
   └── Document mutations ──► QUndoStack::push(EditEvent / BatchEdit / Insert / Remove / DocumentSnapshot)
           │  (adjacent edits in the same EditMergeGroup coalesce automatically)
           ▼
        SubtitleTableModel  ──mutates──►  core::AssDocument
           │
           ├── emits eventModified(row) / documentReset() / rowsRemoved()
           │       ├──► SubtitleSelectionModel (reconciles valid rows on reset/removal)
           │       ├──► TimelineCanvasWidget   (marks overlap lane layout dirty & repaints)
           │       ├──► EffectControlsPanel    (refreshes bound controls / mixed state)
           │       ├──► RawAssEditorPanel      (syncs Clean Text + Raw ASS + tag validator)
           │       ├──► VideoOverlayWidget     (repaints active gizmos)
           │       ├──► QcAuditorPanel / ExportHubPanel (refreshes when visible)
           │       └──► MainWindow::scheduleLiveAssSync() (debounced QTimer)
           │                   │
           │                   ▼
           │            MainWindow::syncLiveAssToPlayer()
           │                   │  serializes AssDocument -> UTF-8 QByteArray
           │                   ▼
           │            ProgramMonitorPanel::updateAssSubtitleContent()
           │                   │
           │                   ▼
           │            MpvVideoWidget (reloads live ASS track into libmpv/libass)
           │
           └── autosave timer -> MainWindow::performAutosave() (crash recovery snapshot)
```

---

## 4. Build, Runtime & CI Gotchas (Verified)

1. **Qt 6.4 MOC Landmines**:
   - **Never `#include <compare>`** inside any `Q_OBJECT` header (Qt 6.4's `moc` parser fails on C++20 three-way comparison headers).
   - **Always reopen `public:` / `protected:` / `private:` after a `signals:` block** before declaring any non-signal member functions (Qt `signals:` expands to `public:` on some versions and trips MOC metadata generation if non-signal methods sit inside it).
2. **`QT_QPA_PLATFORM=offscreen` & `QOpenGLWidget` (`ProgramMonitorPanel`)**:
   - Under headless Qt 6.4 offscreen QPA (used in CTest / CI), parenting a `QOpenGLWidget` (`MpvVideoWidget`) inside the widget tree taints the top-level `QWidgetRepaintManager` with RHI compositing and segfaults in `rhiFlush()` on expose.
   - `ProgramMonitorPanel` keeps `MpvVideoWidget` unparented in offscreen mode (still alive for state/API testing) and explicitly deletes it in `~ProgramMonitorPanel()`.
   - `VideoOverlayWidget` sits in cell `(0, 0)` of `m_viewportFrame`'s `QGridLayout` above `m_viewportStack` (`raise()`).
3. **`src/main.cpp` OpenGL & Locale Setup (Before `QApplication`)**:
   - Sets `Qt::AA_UseDesktopOpenGL` and an explicit OpenGL 3.3 Compatibility `QSurfaceFormat` before constructing `QApplication` so Windows WGL + `QOpenGLWidget` FBO sharing works reliably with `libmpv_render`.
   - Sets `std::setlocale(LC_NUMERIC, "C")` after `QApplication` construction so `libmpv` does not abort on locales that use decimal commas.
4. **MSYS2 UCRT64 `mpv.pc` vs `lua5.1.pc` Conflict (`CMakeLists.txt`)**:
   - MSYS2 UCRT64 ships LuaJIT with `lua5.1.pc` version `2.1.x`, causing `pkg-config` to reject `mpv.pc`'s `Requires.private: lua5.1 >= 5.1.0`.
   - `CMakeLists.txt` preserves the `aegicut_libmpv` interface target fallback using `find_path(mpv/client.h)` + `find_library(mpv libmpv-2 mpv-2)` whenever `pkg_check_modules(LIBMPV mpv)` fails.

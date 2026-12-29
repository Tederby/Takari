# Takari — Full Codebase Feature Inventory & Conflict/Gap Audit

> **Baseline:** `HEAD e101859` (`main`) — **Updated through `bbf86c1` (Overhaul Milestones 1–7 + Issues/Ergonomics Pass + Cloud CI Audits `4190df6`, `bbf86c1`)**  
> **Resolved in Overhaul (Milestones 1–7, verified in CI `4190df6`):**
> - **All P0 items resolved:** P0-1 (`eventFilter` dialog/popup/floating-dock isolation), P0-2 (`RawAssEditorPanel` karaoke Raw ASS & metadata edits unblocked), P0-3 (mid-line override tag preservation in Clean Text), P0-4 (`ScriptPropertiesDialog` headerless 5× resample guard), P0-5 (`EffectControlsPanel` mixed `-4096.0` position & `+Style` fixes), P0-6 (`VideoOverlayWidget` mid-drag commit/revert, hit-miss rejection, Escape rollback, cached Eyedropper frame & invalid `QColor` fallback).
> - **Major P1/P2 & Feature Gaps resolved:** `TakariDockTitleBar` `sizeHint()` overlap fix across all workspaces; `BatchEditEventsCommand` + persistent multi-selection; Enter-to-apply `ScrubDoubleSpinBox`/`ScrubSpinBox`; `OverrideTag` prefix guard + last-wins deduplication + alias precedence; `KaraokeFxEngine` per-line scoping, timing drift fix, override preservation, and neighbor overlap clamping; `TimelineOps` merged-interval `rippleDeleteEvents`, `rippleEditEdge` (`B`), `slideEvent` (`U`); `TrackSelectBackward` (`Shift+A`); `Zoom` marquee (`Z`); 2D `HoverZone` wheel routing & clip/empty-lane/`A1` context menus; `M` Marker vs `T` Karaoke Tap / `Shift+T` Finalize decoupling + `ShortcutOverride` for `Ctrl+Z` + integrated Sequence Timeline `A1` karaoke dividers; `KeyframeEngine` + Effect Controls Keyframe/Interpolation UI; sandboxed LuaJIT `LuaScriptEngine` + `LuaScriptsDialog` (`Ctrl+Shift+L`); `CMakeLists.txt` target link fixes.
>
> **Resolved in Issues & Ergonomics Pass (Commits `3003090`–`93d9d33`, verified in CI `bbf86c1`):**
> - **Visual & Layout Polish:** Fixed `QMenu` icon/text padding, `QToolButton[splitMenu]` / `compact` alignment for `New Subtitle (+)`, `Cut`, and `Marker`; removed `Karaoke` toggle button from Timeline header; fixed subtitle clip viewport clipping (`Qt::IntersectClip`) and waveform amplitude clamping (`[-1, 1]`) + `setClipRect` + crisp subtitle/`V1`/`A1` divider; tabified `Timeline` + `Subtitle Grid` in `Subtitling` workspace (`workspaces/v2/`); improved dock moving/floating configuration; permanently displayed loaded video filename in `ProgramMonitorPanel` header & window title.
> - **Timeline Ergonomics:** Dynamic `minPixelsPerSecond()` full-duration zoom-out across all zoom controls + adaptive ruler ticks up to 600 s; zero-jitter zoomed-in playhead scrubbing (25 ms coalesced mpv seek + release flush + stale `time-pos` guard + no mid-scrub `ensureTimeVisible()` jump); track-targeted `Follow` (click track header to pin/unpin); Premiere-style `Ctrl+K` targeting (`[T]` unlocked tracks when Follow is off); persisted `ClipCollisionMode` (`MoveToOtherTrack` vs `OverwriteTrim` via `core::resolveClipCollisions()`).
> - **Zero-Latency Audio Scrubbing:** Retained 16 kHz mono `int16_t` PCM (`scrubPcm16`) in `AudioWaveformExtractor`, added native Win32 `waveOut`/`winmm` Hann-windowed PCM grain playback (`AudioScrubEngine`), and fixed `MpvVideoWidget::stepFrames(+1/-1)` so both drag and Left/Right arrow stepping advance and sound cleanly.
> - **Broad Subtitle Compatibility:** Added pure C++20 import/export & direct Open/Drag-and-Drop for `.vtt`, `.sbv`, `.sub` (MicroDVD), `.lrc` (standard & enhanced karaoke), and `.ttml`/`.dfxp` (safe unsaved-ASS conversion for non-ASS imports).
>
> **Planned Next Major Waves (Agreed Priority Order):**
> 1. **Wave A — Full `.lua` Automation 4 + Declarative UI System & Dedicated `.lua` Workspace:** `aegisub.text_extents` / `karaskel` metrics, declarative parameter UI (`aegisub.dialog.display` / live inspector controls), persistent script library/autoload, and integrated `.lua` code + UI workspace with live Program Monitor preview.
> 2. **Wave B — Professional Karaoke Studio Overhaul:** Rebuild Karaoke Studio around a clean, universal Waveform Syllable Boundary Editor powered by Wave A's `.lua` templater/FX engine.
> 3. **Other Backlog Items:** `AudioWaveformExtractor` streaming beyond 30 min / `start_time` offset, background `MkvSubtitleExtractor` worker, `VideoExportDialog` auto-AAC fallback + `fontsdir`, vector `\clip(m ...)` Bezier gizmo, and full dialog unit test expansion (`StyleManager`, `TimingTools`, `FindReplace`, `ScriptProperties`).  
> **Scope:** All 80+ files across `src/core/`, `src/media/`, `src/automation/`, `src/main.cpp`, `src/ui/{app,models,widgets,panels,dialogs}/`, `resources/`, `CMakeLists.txt`, and `tests/` (4 test targets).  
> **Purpose:** Document **every currently implemented feature in detail** while exposing **collisions (shortcut/UX/logic conflicts)**, **silent bugs**, **incomplete/dead code**, **cross-layer mismatches**, and **automated test blind spots**.

---

## Executive Summary

| Area | Implementation Status | Most Critical Findings |
| :--- | :--- | :--- |
| **`src/core/`** (14 modules, pure C++20) | Mature (lossless ASS/SSA, TimelineOps, Karaoke + FX, TimingProcessor, Resample, QC, SRT/VTT/YTT/TXT, FrameTimeIndex) | Single-letter tag prefix collision (`\unknown42` → `\u`); `setTag` vs `findTagValue` mismatch; `rippleDeleteEvents` & `splitAllEventsAtTime` bugs; `QcAnalyzer` misses nested overlaps & `start == end`; SRT `sscanf` ms bug (`00:00:01,5` → 5 ms). |
| **`src/media/`** (4 files) | Functional (`MpvVideoWidget`, `AudioWaveformExtractor`, `MkvSubtitleExtractor`), 1 placeholder | Waveform/spectrogram hard-truncated at **30 minutes** (~115 MB RAM) & ignores audio `start_time`; `MkvSubtitleExtractor` blocks GUI thread; `MpvVideoWidget` sync-write vs async `sub-reload` race; `CMakeLists.txt` omits `aegicut_core` link on `aegicut_media`. |
| **`src/automation/`** (1 file) | **Complete placeholder** (`luajitVersion()` only) | `PkgConfig::LUAJIT` is linked as `REQUIRED` despite zero Automation 4 runtime code. |
| **`src/ui/app/` & `models/`** | Comprehensive (10 `MainWindow*` TUs, `KeymapRegistry`, 4 Workspaces, autosave/recovery, `QUndoStack`) | **`eventFilter` hijacks keystrokes inside ALL `QDialog`s, popups, and floating docks**; `Ctrl+Z` karaoke undo is **shadowed** by `undoAct`; `K+J`/`K+L` broken by key auto-repeat; `AegisubClassic` passes proxy row instead of source row; `QAction` shortcuts bypass text input guard. |
| **`src/ui/panels/`** (11 modules) | Feature-rich (Monitor, Timeline, EffectControls, Karaoke Studio, Raw ASS, Grid, QC, Export Hub) | **`RawAssEditorPanel` silently discards ALL edits on `\k` karaoke lines (even in Raw ASS mode!)**; Clean Text wipes mid-line tags; EffectControls overwrites `posX` with **`-4096.0`** on mixed multi-select; phantom invisible karaoke dividers remain interactive on Timeline A1 lane; vertical layer drag breaks when overlap sub-lanes exist. |
| **`src/ui/widgets/` & `dialogs/`** | Complete (`NleWidgets`, `VideoOverlayWidget`, 5 production dialogs) | **`ScriptPropertiesDialog` silently resamples 5× / 3.75×** on headerless scripts; `VideoOverlayWidget` corrupts Undo stack if row/tool changes mid-drag + Eyedropper calls `grabFramebuffer()` on every mousemove; `FindReplaceDialog` ignores `Selected Lines Only` for Find/Replace; `VideoExportDialog` default `_hardsub.mp4` + `copy` fails on FLAC/Opus MKVs. |
| **Tests (`tests/`)** | 28 GTest (`core`) + 19 QtTest (`ui_shell`) | **0% test coverage** for `src/media/`, **0% test coverage** for 4 of 5 dialogs (`StyleManager`, `TimingTools`, `FindReplace`, `ScriptProperties`), **0% test coverage** for `VideoOverlayWidget` mouse interactions & `NleWidgets`. |

---

# PART 1 — DETAILED FEATURE INVENTORY

## 1. Pure Core Engine (`src/core/` — Zero Qt/Media Dependencies)

1. **`AssColor` (`AssColor.{hpp,cpp}`):**
   - Struct `{r, g, b, a}` following ASS alpha convention (`0x00` = opaque, `0xFF` = transparent).
   - `parse()`: handles `&HAABBGGRR`, `&HBBGGRR&`, `H...`, and signed decimal integers (SSA v4).
   - Serializers: `toAssStyleString()` (`&HAABBGGRR`), `toAssOverrideColor()` (`&HBBGGRR&`), `toAssOverrideAlpha()` (`&HAA&`), `toCssHexRgb()` (`#RRGGBB`).
2. **`AssTime` (`AssTime.{hpp,cpp}`):**
   - Stores `int64_t` milliseconds (clamped `>= 0`).
   - `parse()` (`H:MM:SS.frac`), `parseFlexible()` (`H:MM:SS.frac`, `MM:SS.frac`, `SS.frac`, `.` or `,` decimal separator), `toString()` (rounds to centiseconds `H:MM:SS.cc`), `+`/`-` arithmetic & `durationTo()`.
3. **`AssStyle` (`AssStyle.{hpp,cpp}`):**
   - 23 standard V4+ fields (`Name`, `Fontname`, `Fontsize`, 4 colors, `Bold`/`Italic`/`Underline`/`StrikeOut`, `ScaleX`/`Y`, `Spacing`, `Angle`, `BorderStyle`, `Outline`, `Shadow`, `Alignment`, `MarginL/R/V`, `AlphaLevel`, `Encoding`).
   - Lossless `rawLine` return when `!dirty`; `TertiaryColour` alias → `OutlineColour`; comma/newline sanitization on `Name`/`Fontname` when dirty.
4. **`AssEvent` (`AssEvent.{hpp,cpp}`):**
   - 6 event types (`Dialogue`, `Comment`, `Picture`, `Sound`, `Movie`, `Command`); fields `layer`, `marked`, `start`, `end`, `style`, `actor`, `marginL/R/V`, `effect`, `text`.
   - Lossless `rawLine` return when `!dirty`; `visibleText()`, `charactersPerSecond()` (counts UTF-8 codepoints, excludes `\N/\n/\h`/spaces/tabs), `richText()`.
5. **`AssDocument` (`AssDocument.{hpp,cpp}`):**
   - Lossless DOM for `[Script Info]`, `[Aegisub Project Garbage]`, `[V4+ Styles]` / `[V4 Styles]`, `[Events]`, plus raw passthrough for `[Fonts]`, `[Graphics]`, `[Aegisub Extradata]`, and arbitrary unknown sections.
   - Preserves UTF-8 BOM, `\r\n`/`\n`, trailing newline, `;`/`!:` comments, and preamble lines.
   - Windows-safe UTF-8 file I/O via `std::filesystem::path(std::u8string(...))`.
   - Full CRUD for metadata (`scriptInfo`, `projectGarbage`), styles (`add/set/rename/remove/duplicate/find`), and events (`set/insert/remove`).
6. **`FrameTimeIndex` (`FrameTimeIndex.{hpp,cpp}`):**
   - Sorted, deduplicated display-order frame and keyframe timestamps.
   - Automatic VFR detection (requires `>= 4` frames; flags VFR when `>= 2` deltas deviate by `> 2 ms` from median).
   - Interval lookup `[t_i, t_{i+1})`, frame stepping (`stepFrameTimeMs()`), and keyframe jumping (`nearestKeyframeMs()`).
7. **`OverrideTag` (`OverrideTag.{hpp,cpp}`):**
   - AST parser/serializer for `{...}` override blocks recognizing 57 ASS tag names (including nested parentheses for `\t(...)`).
   - `plainText()` excludes vector drawing payloads `{\p1..N}` until `{\p0}`; `hasUnclosedBraces()`; `clearLeadingStyleOverrides()` (preserves comments and `\k/\kf/\K/\ko/\kt`).
   - Typed helpers (operating on the **leading override block only**): `\pos`, `\move` (4/6-arg), `\org`, `\clip`/`\iclip` (4-arg rect), `\fscx`/`\fscy`, `\frz`/`\fr`, `\frx`/`\fry`, `\an`, `\fn`, `\fs`, `\b`, `\i`, `\u`, `\s`, `\fsp`, `\bord`, `\shad`, `\blur`, `\fad`, `\1c`/`\c`, `\2c`, `\3c`, `\4c`, `\alpha`, and `defaultAnchorPosition()`.
8. **`KaraokeEngine` (`KaraokeEngine.{hpp,cpp}`):**
   - `autoSyllabify()`: Latin/Romaji/Indonesian syllabifier (nasal codas & digraphs `ng/ny/sy/kh`), Hiragana/Katakana (attaching yōon/sokuon/chōonpu), Kanji, preserving `\N/\n/\h` and punctuation.
   - Pipe delimiters (`parsePipeSyllables` / `formatPipeSyllables`), `parseKaraokeSyllables`, `stripKaraokeTags`, `buildKaraokeAssText`.
   - `KaraokeTapSession` state machine: standard and Anchor-Start modes, `tap()` (with backward-scrub rewind & 10 ms guard), `undoTap`, `clearTaps`, `rewindToSyllable`, `finalize` (evenly distributes untapped syllables), `shiftBoundariesMs`, `setBoundaryTime`.
9. **`KaraokeFxEngine` (`KaraokeFxEngine.{hpp,cpp}`):**
   - 6 non-destructive Karaoke FX presets (`SmoothGlowSweep`, `FansubPopBounce`, `FloatDriftOpEd`, `NeonBloomDualLayer`, `SlideCascade`, `CleanLightSweep`) × 3 position slots (`BottomDefault`, `TopOp`, `CenterHero`).
   - Archives source lines as `Comment` (`Effect="karaoke"`) and emits `Dialogue` FX lines (`Effect="takari-fx"`); `revertKaraokeFx()` restores original state.
   - 6 Sign/Title Animation presets (`SmoothFade`, `PopIn`, `SlideUpFade`, `BlurReveal`, `GlowPulse`, `ZoomBreath`).
10. **`QcAnalyzer` (`QcAnalyzer.{hpp,cpp}`):**
    - 10 QC categories (`UnclosedBrace`, `InvalidTiming`, `UndefinedStyle`, `EmptyDialogue`, `HighCps` >20, `TooShort` <700 ms, `TooLong` >7000 ms, `SameLayerOverlap`, `TooManyLines` >2, `OuterWhitespace`) across 3 severities (`Error`/`Warning`/`Info`), plus average/peak CPS.
    - `applySafeQcCleanups()`: fixes negative durations (+1000 ms), trims outer whitespace, optionally removes empty dialogue.
11. **`ResampleEngine` (`ResampleEngine.{hpp,cpp}`):**
    - Resolution resampling for `PlayResX`/`PlayResY` across styles (`fontSize`, `outline`, `shadow`, `spacing`, `marginL/R/V`) and events (`marginL/R/V`, `\pos`, `\org`, `\move`, 4-arg `\clip`/`\iclip`, `\fs`, `\bord`, `\shad`, `\fsp`, `\blur`).
12. **`SubtitleFormats` (`SubtitleFormats.{hpp,cpp}`):**
    - Import: `.srt` (converts `<i>/<b>/<u>`), `.txt` (line-by-line with default 3000 ms duration).
    - Export: `.srt`, `.vtt`, YouTube `.ytt`/`.srv3` (`<timedtext format="3">`, per-style `<pen>`, `<ws>/<wp>` alignment `\an1..9`, progressive `<s t="...">` karaoke spans), `.txt` (optional timestamps).
13. **`TimelineOps` (`TimelineOps.{hpp,cpp}`):**
    - 12 pure operations: `splitEventAtTime`, `trimStartToTime` (overlap cut on predecessor), `trimEndToTime`, `splitEventAtMarkers`, `splitAllEventsAtTime`, `nudgeEventByMs`, `changeEventLayer`, `rollingEditBoundary`, `rippleDeleteEvents`, `joinEvents`, `sortEventsByStart`, `computeOverlapSubLanes` (greedy interval partitioning).
14. **`TimingProcessor` (`TimingProcessor.{hpp,cpp}`):**
    - `applyShiftTimes()`: shift by ms or frames (CFR/VFR via `FrameTimeIndex`, 23.976 fps fallback), scope `AllRows`/`SelectedRows`/`SelectionOnward`, target `Both`/`StartOnly`/`EndOnly`.
    - `applyTimingPostProcess()`: 3-stage per-layer pipeline (1: Lead-in/out, 2: Close short gaps with bias, 3: 4-threshold Keyframe snap).

---

## 2. Media, Automation, Entry Point & Build (`src/media/`, `src/automation/`, `src/main.cpp`, `resources/`, `CMakeLists.txt`)

- **`MpvVideoWidget` (`src/media/MpvVideoWidget.{hpp,cpp}`):**
  - `QOpenGLWidget` + `mpv_render_context` (OpenGL FBO rendering, `vo=libmpv`, `hr-seek=yes`, `embeddedfonts=yes`, `sub-ass=yes`, `sub-ass-override=no`, `keep-open=yes`).
  - 3 hwdec modes (`AutoCopy` default, `AutoSafe`, `Software`).
  - Observes 7 mpv properties (`time-pos`, `duration`, `pause`, `width`, `height`, `container-fps`, `aid`) + enumerates audio tracks.
  - Live ASS reload via `QTemporaryFile` (`takari_live_XXXXXX.ass`) + `sub-add`/`sub-reload`.
  - Transport: `seekMs` (exact), `stepFrames` (`frame-step` / `FrameTimeIndex` / `frame-back-step`), `setPlaybackSpeed` (0.25×–4.0×), `setVideoZoom` (-2.0..3.0 log2), `precisePositionMs()`.
  - Degrades safely under `QT_QPA_PLATFORM=offscreen`.
- **`AudioWaveformExtractor` (`src/media/AudioWaveformExtractor.{hpp,cpp}`):**
  - Background FFmpeg worker (`std::thread` + `std::atomic<bool>`): decodes & resamples audio to mono 16 kHz float, produces 5 ms waveform peaks (200 peaks/sec), 64-bin radix-2 FFT spectrogram (50 cols/sec, 512-sample Hann window), video display-frame & keyframe timestamps, audio stream list, and MKV embedded font metadata.
- **`MkvSubtitleExtractor` (`src/media/MkvSubtitleExtractor.{hpp,cpp}`):**
  - Probes MKV/MP4 subtitle streams (`ASS`, `SSA`, `SubRip`, `SRT`, `Text`, `WebVTT`, `MOV_TEXT`; rejects bitmap PGS/VobSub) and extracts directly to `core::AssDocument` (reordered by `ReadOrder`).
- **`MediaEnginePlaceholder.cpp` & `AutomationPlaceholder.cpp`:**
  - Unheadered, uncalled version-query stubs (`libassVersion`, `libmpvClientApiVersion`, `avcodecVersion`, `luajitVersion`).
- **`src/main.cpp`:**
  - Sets `Qt::AA_UseDesktopOpenGL` + OpenGL 3.3 Compatibility `QSurfaceFormat` before `QApplication`; disables 5 Qt popup animations; sets `std::setlocale(LC_NUMERIC, "C")`; opens CLI `argv[1]`; runs `checkCrashRecovery()` when not launched with a CLI file.
- **Resources (`resources/`):**
  - 27 monochrome SVG icons (all actively used), 1 Win32 `.ico`, and 2 QSS files (`takari_dark.qss` active; `premiere_dark.qss` unreachable fallback).
- **Build (`CMakeLists.txt`):**
  - 4 static libraries (`aegicut_core`, `aegicut_media`, `aegicut_ui`, `aegicut_automation`), `Takari` executable, 4 test binaries, strict warnings (`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wnon-virtual-dtor`), and MSYS2 UCRT64 `aegicut_libmpv` pkg-config fallback.

---

## 3. App Shell, Models & Undo (`src/ui/app/`, `src/ui/models/`)

- **MainWindow (10 Translation Units):**
  - **7 Dock Widgets** with zero-reflow `TakariDockTitleBar`: `Properties` (`EffectControlsPanel`), `Subtitle Grid` (`SubtitleGridPanel`), `Subtitle Editor` (`RawAssEditorPanel`), `Karaoke Studio` (`KaraokeWorkbenchPanel`), `QC Auditor` (`QcAuditorPanel`), `Export & Deliver` (`ExportHubPanel`), `Timeline` (`TimelinePanel`), plus central `ProgramMonitorPanel`.
  - **4 Workspace Presets** with per-preset `QSettings` persistence: `Subtitling` (default), `Typesetting`, `Karaoke`, `Review`.
  - **7 Top-Level Menus** (`File`, `Edit`, `Subtitle`, `Sequence`, `Markers`, `Playback`, `Window`) + **MainToolBar** (left file/edit tools, centered `WorkspaceSwitcherBar`).
  - **Autosave & Crash Recovery:** every 60 s via atomic `QSaveFile` (`recovery.ass` + `recovery.meta`).
  - **Drag-and-Drop:** accepts `.ass`/`.ssa` and 17 video/audio extensions.
  - **Playback & Shuttle:** `J/K/L` (forward `1.0x/1.5x/2.0x`, slow `0.5x`, reverse 40 ms timer `-1x/-2x/-4x`), Loop In/Out, 60 ms debounced live ASS sync (non-destructively converts hidden layers to `Comment` before sending to mpv).
  - **Selection & Playhead Follow:** bidirectional sync across Grid, Timeline, EffectControls, RawAssEditor, ProgramMonitor/Overlay, and Karaoke Studio; boundary-crossing guard prevents Follow from fighting manual clicks.
  - **KeymapRegistry:** 2 profiles (`PremiereDefault`, `AegisubClassic`) + typing-safe global shortcuts (`Ctrl+Space`, `Ctrl+Enter`, `Ctrl+1..4`).
- **Models & Undo (`SubtitleTableModel`, `UndoCommands`):**
  - 9 columns (`#`, `L`, `Start`, `End`, `Dur`, `Style`, `Actor`, `CPS`, `Text`), 3 tag display modes (`Clean`, `Icon ◆`, `Raw`), undo-wrapped inline editing.
  - 4 `QUndoCommand` types: `EditEventCommand` (with 20 `EditMergeGroup` values for coalescing), `InsertEventCommand`, `RemoveEventCommand`, `DocumentSnapshotCommand`.

---

## 4. UI Panels, Custom Widgets & Dialogs (`src/ui/{panels,widgets,dialogs}/`)

- **Panels (`src/ui/panels/`):**
  1. **`ProgramMonitorPanel` + `MonitorScrubBar`:** Viewport stack (placeholder / live mpv) + `VideoOverlayWidget` layered on top, Visual toolbar (`Off`, `Pos/Move`, `Scale`, `Rot/Org`, `Clip`, `Pick Color`, `Safe`), HUD badges (`speed`, `frame`, `fonts`, `loop`, `resolution`), mini scrub bar, editable timecode, transport `-5f/-1f/Play/+1f/+5f`, audio track selector, zoom combo (`Fit/50%/125%/150%/200%`).
  2. **`TimelinePanel` + `TimelineCanvas` + `TimelineInteraction` + `TimelineZoomScrollBar`:** Header (`Snap`, `Follow`, `Cut` menu, `Marker` menu, `Spectrum`, Zoom `-/+/Fit`), vertical 6-tool palette (`V/A/N/C/H/Z`), multi-layer overlap sub-lanes, header toggles `[T]/[L]/[V]`, pinned `V1` (keyframes) & `A1` (resizable waveform/FFT), interactive markers, drag/trim/Alt-duplicate/Rolling Edit/Razor/Marquee/2D Pan, custom horizontal & vertical scrollbars, header & ruler context menus.
  3. **`EffectControlsPanel` + `EffectControlsSections` + `ColorSwatchButton`:** Multi-clip banner, style selector + `Edit...`/`+Style`/`Reset`, 4 `CollapsibleSection`s (`Typography`, `Appearance`, `Transform & Anchor` + `\an1..9` numpad grid, `Animation, Fade & 3D` + 6 FX presets).
  4. **`KaraokeWorkbenchPanel` (`KaraokeSyllableStripWidget` + `KaraokeZoomedAudioWidget`):** Tab 1 `Timing` (Tap Mode, `\kf/\k/\ko`, Anchor, latency offset `-250..100 ms`, auto-zoomed waveform with draggable dividers, scrollable syllable chip strip, custom pipe split, `Tap/Undo/-20/+20/Clear/Strip/Finish`); Tab 2 `Fansub FX` (6 presets, 3 position slots, 3 color pickers, blur/pop/fade, `Apply to Line`/`Apply to All`/`Revert FX`).
  5. **`RawAssEditorPanel` (`AssSyntaxHighlighter`, `FixedBadgeLabel`):** `Text` (Clean) & `Raw ASS` modes, Comment, Ref line toggle, `\N`, brace validator & CPS badge, metadata (`Layer`, `Start`, `End`, `Dur`, `Style`, `Actor`), karaoke protection banner.
  6. **`SubtitleGridPanel` (`SubtitleFilterProxyModel`):** Text/style/actor search, style filter, category filter (`All/Dialogue/Comments/High CPS >18`), tag display mode, 11-action context menu.
  7. **`QcReviewPanel` (`QcAuditorPanel`):** Summary badge, severity filter, click-to-jump issue list, `Auto-Clean`, `Timing Polish...`, `Shift Times...`.
  8. **`ExportHubPanel`:** Script health summary + 1-click export (`.ass`, `.ytt/.srv3`, `.srt`, `.vtt`, `.txt`, FFmpeg Video) & import (`.srt`, `.txt`, MKV/MP4 extraction).
- **Custom Widgets (`src/ui/widgets/`):**
  - `NleWidgets`: `WorkspaceSwitcherBar`, `CollapsibleSection`, `ScrubDoubleSpinBox`, `ScrubSpinBox` (horizontal drag-to-scrub + Shift fine + Ctrl coarse + click-to-type), `installWheelScrollGuard`.
  - `VideoOverlayWidget`: 6 on-video gizmo modes (`Off`, `PositionMove`, `Scale`, `RotateOrigin`, `RectClip`, `Eyedropper`), 90%/80% Safe Margins, `PlayRes <-> videoRect` coordinate mapping with zoom.
- **5 Production Dialogs (`src/ui/dialogs/`):**
  - `StyleManagerDialog`: style list (`New/Duplicate/Delete`), checkerboard `StylePreviewCanvas`, full style property editor.
  - `TimingToolsDialog`: Tab 1 `Shift Times` (ms/frames), Tab 2 `Timing Post-Processor` (3 presets + 3 stages).
  - `FindReplaceDialog`: modeless, target field (`Text/Actor/Style/Effect`), `Match Case`, `Regex`, `Selected Lines Only`.
  - `ScriptPropertiesDialog`: `Title`, `PlayResX/Y` + `From Video`, `Resample` checkbox, `WrapStyle`, `ScaledBorderAndShadow`, `YCbCr Matrix`.
  - `VideoExportDialog`: Hardsub Burn-In (`libx264`/`libx265`, CRF, preset, audio `copy`/`aac`) & Softsub MKV Mux (`language`, `title`, `default`, `keep existing`), real-time FFmpeg `pipe:1` progress, stderr log, cancel & temp ASS cleanup.

---

# PART 2 — AUDIT OF COLLISIONS, CONFLICTS & BUGS (BY SEVERITY)

## 🔴 P0 — Critical (Data Corruption, Input Hijacking, or Broken Core Feature)

### P0-1. `MainWindow::eventFilter` Hijacks Keystrokes Inside ALL `QDialog`s, `QComboBox` Popups, and Floating Docks
- **Location:** [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L20-L35), [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L86-L102)
- **Root Cause:** `eventFilter` is installed globally on `qApp` and filters using `isAncestorOf(targetWidget)`. In Qt, `isAncestorOf()` walks across `Qt::Dialog` / `Qt::Popup` / floating `QDockWidget` boundaries whenever the window is parented to `MainWindow`. Worse, `isTextInputFocused()` checks `this->focusWidget()` instead of `QApplication::focusWidget()`; when a dialog is open, `this->focusWidget()` still points to `MainWindow`'s prior widget (e.g., `TimelineCanvasWidget`), returning **`false`**.
- **Impact:** Typing `J/K/L/V/A/N/C/H/Z/S/Q/W/D/M/I/O/Space/Backspace/Del/Arrows/Tab/Enter` inside `FindReplaceDialog`, `StyleManagerDialog`, `VideoExportDialog`, `ScriptPropertiesDialog`, or a floated `Subtitle Editor` hijacks the keypress and triggers NLE actions (deleting lines, scrubbing playback, switching tools). Pressing `Esc` in a dialog text box steals focus back to Timeline instead of closing the dialog. `Up`/`Down`/`Enter` inside `QComboBox` popups are also hijacked.

### P0-2. `RawAssEditorPanel` Silently Discards ALL Edits on Karaoke (`\k`) Lines — Even in Raw ASS Mode!
- **Location:** [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L543), [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L602) vs warning banner [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L271)
- **Root Cause:** Both `commitTextChange()` (**Raw ASS** mode) and `commitMetadataChange()` (`Comment`, `Layer`, `Start`, `End`, `Style`, `Actor`) return early on `if (!current || core::eventHasKaraokeTags(current->text)) return;`.
- **Impact:** The Clean Text warning banner explicitly tells users to *"switch to Raw ASS to edit syllables without losing timing"*, yet edits typed in Raw ASS mode (and all metadata changes on karaoke lines) are **silently dropped** and never pushed to the model or `QUndoStack`.

### P0-3. `RawAssEditorPanel` Clean Text Mode Silently Destroys All Mid-Line Override Tags
- **Location:** [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L518-L524)
- **Root Cause:** `commitCleanTextChange()` only preserves `rt.segments().front()` when it is a leading override block.
- **Impact:** Any line with mid-line formatting (e.g., `Hello {\i1}world{\i0}`, mid-line colors/fonts) **loses every mid-line override block** on the first keystroke in Clean Text mode (the default editor mode).

### P0-4. `ScriptPropertiesDialog` Silently Resamples Scripts by 5× / 3.75× When `PlayRes` Is Omitted
- **Location:** [ScriptPropertiesDialog.cpp](../src/ui/dialogs/ScriptPropertiesDialog.cpp#L37-L46), [ScriptPropertiesDialog.cpp](../src/ui/dialogs/ScriptPropertiesDialog.cpp#L120-L124) vs [ResampleEngine.cpp](../src/core/ResampleEngine.cpp#L113-L122)
- **Root Cause:** When `PlayResX`/`PlayResY` are absent from `[Script Info]`, the dialog defaults its spinboxes to **`1920×1080`**, whereas `resampleDocumentResolution()` defaults missing source dimensions to ASS's **`384×288`**. Because `Resample` is checked by default, opening Script Properties on a headerless script, changing only `Title`, and clicking OK scales all fonts, borders, margins, and `\pos` coordinates by **5× (X) and 3.75× (Y)**.

### P0-5. `EffectControlsPanel` Overwrites `posX` with `-4096.0` & Corrupts `+Style` on Mixed Multi-Selection
- **Location:** [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L365-L372), [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L910-L918), [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L693-L717)
- **Root Cause:** When selected clips have different `posX` values, `m_posX` is set to `minimum()` (`-4096.0`) with `specialValueText("—")`. `applyPositionChange()` never checks for mixed state (unlike `applyFadeChange()`), so editing `posY` writes `\pos(-4096, newY)` across every selected clip. Similarly, `saveCurrentLookAsStyle()` reads `.value()` directly from mixed spinboxes (`4.0`, `-20.0`, `1.0`, `-360.0`) and hardcodes `alpha = 0`.

### P0-6. `VideoOverlayWidget` Corrupts Undo Stack on Mid-Drag Interruption + Eyedropper Calls `glReadPixels` Every Mousemove
- **Location:** [VideoOverlayWidget.cpp](../src/ui/widgets/VideoOverlayWidget.cpp#L62-L79), [VideoOverlayWidget.cpp](../src/ui/widgets/VideoOverlayWidget.cpp#L171-L192), [VideoOverlayWidget.cpp](../src/ui/widgets/VideoOverlayWidget.cpp#L422-L432), [ProgramMonitorPanel.cpp](../src/ui/panels/ProgramMonitorPanel.cpp#L370-L380)
- **Root Cause:**
  1. During drag, `applyLiveMutation()` writes directly to `m_model->replaceEvent()` outside `QUndoStack`. If `setActiveRow()` or `setToolMode()` runs before `mouseReleaseEvent`, drag state resets **without committing or reverting**, leaving an un-undoable mutation and desynchronizing earlier undo commands.
  2. Hovering in `Eyedropper` mode calls `m_videoWidget->grabFramebuffer()` on **every `mouseMoveEvent`** (expensive GPU→CPU readback). When no video is loaded, the lambda returns a valid `QColor(255, 255, 255)` instead of an invalid `QColor()`, so clicking silently overwrites subtitle color with `#FFFFFF`.
  3. Zero drag threshold (0 px): a 1 px accidental click in `RectClip` writes a 1×1 `\clip(x,y,x,y)` hiding the entire subtitle; clicking in `RectClip` also silently destroys any existing vector `\clip(m ...)`.

---

## 🟠 P1 — High (Shortcut Collisions, Wrong Target Row, & Core Algorithm Bugs)

### P1-1. Shortcut Collisions & Shadowed Bindings
1. **`Ctrl+Z` Karaoke Tap Undo Is 100% Shadowed by `undoAct`:** `MainWindowMenus.cpp:130` binds `QKeySequence::Undo` (`Ctrl+Z`) as a `Qt::WindowShortcut`, so Qt fires `QEvent::Shortcut` before `KeyPress` reaches `MainWindowShortcuts.cpp:154-161`. After tap #1, `undoKaraokeTap()` is unreachable via `Ctrl+Z`; `QUndoStack::undo()` fires instead, and because `syncKaraokeSessionToModel()` uses `EditMergeGroup::RawText`, it wipes all taps on the line at once and desyncs `m_karaokeSession`.
2. **`K+L` / `K+J` Slow Shuttle Broken by OS Key Auto-Repeat:** Holding `K` emits auto-repeated `Key_K` events that reach `KeymapRegistry.cpp:217-218` (`ShuttleStop`), continuously pausing the `0.5x` playback started by `K+L`.
3. **`Ctrl+Click` Multi-Select vs Rolling Edit Collision on Timeline:** [TimelineInteraction.cpp](../src/ui/panels/TimelineInteraction.cpp#L494-L507) intercepts `Ctrl+Click` near adjacent clip boundaries (`<= 40 ms` gap) into `DragMode::RollingEdit` before multi-select toggle runs.
4. **Menu `QAction` Shortcuts Bypass Text-Focus Guard:** `Ctrl+D`, `Ctrl+I`, `Ctrl+Shift+I`, `Ctrl+K`, `Ctrl+Shift+K`, `Ctrl+J`, `Ctrl+Shift+A`, `Ctrl+Shift+T`, `Ctrl+Shift+M`, `Ctrl+Alt+M` fire even while typing inside text boxes.
5. **No 1 px Horizontal Nudge in Visual Typesetting:** `Ctrl+Left`/`Right` are claimed by Keyframe Jump `QAction`s ([MainWindowMenus.cpp](../src/ui/app/MainWindowMenus.cpp#L283-L285)), leaving only 1 px vertical (`Ctrl+Up`/`Down`) and 5 px 4-way (`Ctrl+Shift+Arrows`) in [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L186-L205).
6. **`AltGr` (Non-US Windows Keyboards) Blocked:** [KeymapRegistry.cpp](../src/ui/app/KeymapRegistry.cpp#L143-L145) drops any keypress with `hasCtrl`, breaking `[`, `]`, `\`, `` ` `` on layouts using `AltGr` (`Ctrl+Alt`).
7. **`AegisubClassic` Profile Inconsistencies & Proxy-Index Bug:**
   - [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L405), `:419`, `:428` pass `m_subtitleGrid->currentIndex().row()` (a **proxy row**) directly to `m_model->eventAt(row)`, reading the wrong event whenever Grid filtering is active.
   - `ToggleSnap` has no shortcut in `AegisubClassic` (`S` is reassigned to `AegisubPlaySelection`).
   - Menu shortcut labels (`\tQ / [`, `\tW / ]`, `\tS`) are hardcoded and never refreshed on profile switch (`KeymapRegistry::shortcutHint()` is dead code).

### P1-2. `src/core/` Algorithm & Data Bugs
1. **Single-Letter Tag Prefix Collision in `OverrideTag`:** [OverrideTag.cpp](../src/core/OverrideTag.cpp#L13-L21), `:120-137` only guards trailing letters for `\c`, not for `a, b, i, k, K, p, q, s, t, u`. Unknown tags like `\unknown42` parse as `name="u", value="nknown42"`, so `setUnderline(true)` overwrites `\unknown42`.
2. **`findTagValue` (Last) vs `setTag` (First) Mismatch + Alias Precedence:** On `{\bord2\bord5}`, `setBorder(3)` edits the first tag (`{\bord3\bord5}`) while `border()` still returns `5.0` ([OverrideTag.cpp](../src/core/OverrideTag.cpp#L242-L282)). `primaryColor()` always prefers `\1c` over `\c` (without removing stale `\c` on write); same for `\frz`/`\fr` and `\clip`/`\iclip`.
3. **`rippleDeleteEvents` & `splitAllEventsAtTime` Bugs in `TimelineOps`:**
   - `rippleDeleteEvents()` ([TimelineOps.cpp](../src/core/TimelineOps.cpp#L344-L380)) sums deleted clip durations per layer and shifts all remaining events `>= earliestStartMs` by `-totalRemovedMs` — double-counting overlapping deletions and over-shifting intermediate clips between non-contiguous deletions.
   - `splitAllEventsAtTime()` ([TimelineOps.cpp](../src/core/TimelineOps.cpp#L194-L213)) records row indices before later splits at smaller indices shift them by `+1`.
4. **`generateKaraokeFx` Bugs in `KaraokeFxEngine`:**
   - Deletes all `takari-fx` rows globally *before* indexing `sourceRows` ([KaraokeFxEngine.cpp](../src/core/KaraokeFxEngine.cpp#L133-L155)), shifting caller indices and wiping unrelated rows' FX while leaving their sources archived as `Comment`.
   - Clamping `sylDurMs = max(80, durationCs * 10)` ([KaraokeFxEngine.cpp](../src/core/KaraokeFxEngine.cpp#L259-L262)) accumulates timing drift across all subsequent syllables whenever any syllable is `< 80 ms`.
5. **`QcAnalyzer` Bugs:**
   - Overlap check ([QcAnalyzer.cpp](../src/core/QcAnalyzer.cpp#L163-L179)) only compares `k` vs `k - 1`, missing nested overlaps inside a longer spanning clip.
   - `applySafeQcCleanups()` ([QcAnalyzer.cpp](../src/core/QcAnalyzer.cpp#L204-L231)) only fixes `end < start` (ignoring zero-duration `start == end`), only exempts `\p1` (can delete `\p2`/`\p4`), and skips outer-space trimming when text starts with `{` or ends with `}`.
6. **`SubtitleFormats` (SRT) Bugs:** `sscanf("%d:%d:%d.%d")` parses `00:00:01,5` as `5 ms` instead of `500 ms` ([SubtitleFormats.cpp](../src/core/SubtitleFormats.cpp#L44-L57)); the HTML stripper eats plain text inside `<...>` such as `"1 < 2 and 3 > 1"` ([SubtitleFormats.cpp](../src/core/SubtitleFormats.cpp#L135-L162)).
7. **`AssDocument` / `AssStyle` / `AssEvent` Bugs:**
   - `[Fonts]`/`[Graphics]` uuencoded payloads contain `[` and `]`; a line starting with `[` and ending with `]` is misparsed as a new section header ([AssDocument.cpp](../src/core/AssDocument.cpp#L150-L154)).
   - `AssEvent::serialize()` does not sanitize raw `\r`/`\n` in `text` ([AssEvent.cpp](../src/core/AssEvent.cpp#L187)).
   - `AssStyle::serialize()` ignores `isV4Plus`, writing V4+ hex colors instead of SSA v4 decimal integers on dirty SSA styles ([AssStyle.cpp](../src/core/AssStyle.cpp#L85), `:144`).
8. **`TimingProcessor` Edge Cases:** Stage 1 runs lead-in and lead-out in one forward pass (row `k` lead-out can starve row `k+1` lead-in); Stages 1–2 ignore unselected/filtered styles on the same layer; Stage 3 keyframe snap omits neighbor bounds (can introduce overlaps or shrink clips to 1 ms → 0 cs).

### P1-3. User-Facing Timeline, Panel, Dialog & Media Bugs
1. **Phantom Invisible Karaoke Dividers on Timeline A1 Lane:** Divider painting was removed (`TimelineCanvas.cpp:999-1000`), yet `TimelinePanel::updateKaraokeHud()` still populates them and `TimelineInteraction.cpp:150-168` still hit-tests and drags invisible dividers on the A1 audio lane.
2. **Vertical Layer Drag Breaks When Overlap Sub-Lanes Exist:** `TimelineInteraction.cpp:718-719, 876` computes delta in *visual sub-lanes*, previews on visual sub-lanes, then adds that delta directly to `orig.layer` (ASS Layer) without checking `isLayerLocked()`.
3. **`toggleMaximizePanelUnderCursor()` Omits `QC Auditor` & `Export Hub`:** [MainWindowWorkspace.cpp](../src/ui/app/MainWindowWorkspace.cpp#L284-L301) saves/hides `m_qcDock`/`m_exportDock` but omits both from cursor/focus detection, maximizing `ProgramMonitor` instead.
4. **`FindReplaceDialog` Ignores `Selected Lines Only` on `Find Next` & `Replace`:** Only `handleReplaceAll()` checks `req.selectedOnly` ([MainWindowDialogs.cpp](../src/ui/app/MainWindowDialogs.cpp#L95-L188)); `Replace` also replaces every match in the row at once.
5. **Editable Font Combos (`StyleManagerDialog` & `EffectControlsPanel`) Never Commit Typed Fonts:** Both only connect `QFontComboBox::currentFontChanged`, ignoring `editTextChanged`/`editingFinished` ([StyleManagerDialog.cpp](../src/ui/dialogs/StyleManagerDialog.cpp#L154), [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L173)).
6. **`VideoExportDialog` Hardsub Default Fails on Anime MKVs + Cancel/Font Gaps:**
   - Default `_hardsub.mp4` + Audio `copy` fails immediately on MKVs containing FLAC/Opus/Vorbis/PCM/DTS audio.
   - Hardsub omits `fontsdir` for MKV-embedded fonts (unlike `ProgramMonitor` playback).
   - `Browse`/`Save As`/`Locate` buttons remain enabled while FFmpeg runs; changing Source Video leaves stale `m_mediaDurationMs`; Windows Cancel freezes UI 1.5–3 s (`waitForFinished`).
7. **Media Engine & Threading Risks:**
   - `AudioWaveformExtractor`: hard 30-minute cap (`115.2 MB` float PCM) truncates waveform/spectrogram on long videos; `cancel()` calls blocking `m_worker.join()` on the GUI thread while `computeSpectrogram()` & FFmpeg I/O do not check `cancelFlag`; no generation token (stale `analysisFinished` race); ignores non-zero `aStream->start_time` (waveform offset drift).
   - `MkvSubtitleExtractor`: runs synchronously on the GUI thread (freezes UI on large MKVs), omits EOF decoder flush, and does not escape literal `{`/`}` in `SUBTITLE_TEXT` tracks.
   - `MpvVideoWidget`: sync overwrite of `takari_live_XXXXXX.ass` vs async `sub-reload` race; raw `this` in background callbacks during teardown; `MPV_EVENT_END_FILE` error leaves `m_mediaLoaded == true`; `loadMedia()` does not reset `m_fps`/`m_durationMs`/`m_positionMs`; missing `std::isfinite` on `time-pos`/`duration`.
8. **Missing CMake Link Dependency (`CMakeLists.txt:103-112`):** `aegicut_media` uses `core::FrameTimeIndex`, `core::AssTime`, and `core::AssDocument` without linking `aegicut_core` (succeeds only transitively via `aegicut_ui`).

---

## 🟡 P2 — Medium (UX Inconsistencies, Incomplete Sync, & Edge Cases)

1. **`Track Lock` Ignored by Most Edit Actions:** Only `liveSplitAllTracksAtTime` and `insertLineAtPlayhead` check `isLayerLocked()`; single split, trim, nudge, layer shift, comment toggle, delete, ripple delete, `insertLineForLoopRange`, `insertLineAfterSelected`, and vertical Timeline drags ignore locked tracks ([MainWindowEditing.cpp](../src/ui/app/MainWindowEditing.cpp)).
2. **Track `[T]` Target Toggle Mostly Dead:** `isLayerTargeted()` is only consulted in one fallback path inside `insertLineAtPlayhead` when the current layer is locked; ignored by unlocked inserts, Razor, Split, etc.
3. **Menu vs Keyboard Behavioral Divergences:**
   - Playback menu items (`Play/Pause`, `Step Frame`, `Go to Start/End`) omit `stopReverseShuttle()`, unlike keyboard handlers ([MainWindowMenus.cpp](../src/ui/app/MainWindowMenus.cpp#L275-L292)).
   - Menu `Edit -> Delete Selected` always deletes lines whereas `Del` deletes selected markers first; menu `Sequence -> Trim End` always trims whereas `W`/`]` finalizes Karaoke Tap Mode.
   - `Subtitle -> Edit Subtitle Text` (`Enter`/`F2`) does not show/raise `m_rawEditorDock` (broken in `Review` workspace).
   - Unescaped `&` in `"Trim &Start & Cut Previous Overlap"` renders missing `&`.
4. **Stale State After Open/Import/Undo/Tap-Exit:**
   - `openFile()`, `importSrtFileDialog()`, `importPlainTextDialog()`, `extractSubtitleFromMedia()`, and `restoreRecoveryFile()` do not clear timeline markers or reset `m_karaokeSession` (only `newDocument()` does).
   - `setKaraokeTapMode(false)` resets session without calling `updateKaraokeHud()` (stale waveform/chips remain visible); `setKaraokeTapMode(true)` invokes `startKaraokeAutoSyllabify(false)` twice.
   - `reconcileSelectionAfterModelChange()` does not refresh `ProgramMonitor` visual active row / preview text / karaoke session after `DocumentSnapshotCommand` undo/redo; `assignStyleToSelected()` drops multi-selection on `documentReset`; undoing/redoing `StyleManagerDialog` does not call `refreshStyleOptions()`.
   - `rowsInserted`/`rowsRemoved` do not update `m_programMonitor->setTimelineDurationMs()`.
5. **`EffectControlsPanel` Mixed-State & UI-vs-Core Mismatches:**
   - `Bold`/`Italic`/`Underline`/`Strikeout` do not check mixed state across rows; `m_opacitySlider` ignores `opacityMixed`.
   - `m_posEnabled` uses `setTristate(true)` while connected to `QCheckBox::toggled(bool)` (`PartiallyChecked → Checked` does not emit `toggled`).
   - Hardcoded `960×540` default position ([EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L458-L459)) ignores `PlayResX`/`PlayResY`.
   - `m_motionFadeSection` active indicator dot checks only `fade || rotX || rotY`, missing `\move` and `\t(...)` applied by its own `FX Preset` combo.
   - `ScaleX`/`ScaleY` drag in `VideoOverlayWidget` always writes both `\fscx` and `\fscy`.
6. **`ScrubDoubleSpinBox` & `ScrubSpinBox` (`NleWidgets.cpp`):**
   - Pressing `Escape` calls `exitTextEditMode()` → `interpretText()` (**committing** the edit instead of reverting).
   - Toggling `Shift`/`Ctrl` mid-drag multiplies total accumulated `dx`, causing abrupt value jumps.
   - `grabMouse()` can leak on external focus loss; click-to-type does not clear `specialValueText("—")`; scrub completion never emits `editingFinished()`.
7. **`StyleManagerDialog` & `TimingToolsDialog` Validation Gaps:**
   - `StyleManagerDialog`: failed rename does not revert `m_nameEdit` and still sets `m_changed = true`; no comma `,` validator on style/font name; deleting an in-use style gives no warning/remapping; `BorderStyle == 3` preview fills with `backColor` instead of `outlineColor`; swatch buttons drop alpha.
   - `TimingToolsDialog`: `"Selected Lines (0)"` / `"Selection Onward"` stay enabled with 0 selection (`SelectionOnward` silently shifts **all lines**); child spinboxes stay enabled when parent stage checkbox is unchecked; switching `ms ↔ Frames` retains stale magnitude and `±3,600,000` range.
8. **Panel Polish & Guard Gaps:**
   - `SubtitleGridPanel`: `eventModified` immediately runs `invalidateFilter()`, potentially evicting the line being edited under active filters (e.g., `High CPS > 18`).
   - `QcAuditorPanel` & `ExportHubPanel`: status badges remain permanently `"ok"` (never switch to `"warn"`/`"error"`); neither hooks `rowsInserted`/`rowsRemoved` or `showEvent()`.
   - `RawAssEditorPanel`: editable `m_styleCombo` pushes `EditEventCommand` per keystroke; `m_karaokeGuardLabel` stays visible when selection is cleared.
   - `TimelineInteraction`: clicking empty canvas under `Razor`/`TrackSelectForward` falls through to `MarqueeSelect` and clears selection; hovering trim edge on multi-selection displays `SizeHorCursor` while drag forces `MoveClips`; `setViewStartSeconds()` omits `viewRangeChanged()`.
   - Missing `installWheelScrollGuard()` on combos/spinboxes in `KaraokeWorkbenchPanel`, `SubtitleGridPanel`, `RawAssEditorPanel`, `ProgramMonitorPanel`, and `QcAuditorPanel`.
9. **Windows CLI Unicode & Drag-Drop Gaps (`src/main.cpp`, `MainWindowFileIO.cpp`):**
   - `src/main.cpp` uses `QString::fromLocal8Bit(argv[1])` instead of `QCoreApplication::arguments()` (risking corruption on non-ASCII Windows paths); CLI launch skips `checkCrashRecovery()`.
   - Drag-and-drop rejects `.srt` and `.txt` even though importers exist.

---

## ⚪ P3 — Minor, Dead Code & Unused Resources/Signals

| Category | Location | Details |
| :--- | :--- | :--- |
| **Hidden/orphaned widget** | `TimelinePanel.cpp:118-123, 152` | `m_karaokeModeBtn` is created and wired, but never added to any layout and forced hidden. |
| **Never-emitted signal** | `TimelineCanvas.hpp:186`, `TimelinePanel.hpp:84`, `MainWindow.cpp:483` | `rowSelected(int)` is declared, forwarded, and connected, but **never emitted**. |
| **Unconnected signals** | `ProgramMonitorPanel.hpp:112-114`, `VideoOverlayWidget.hpp:65` | `durationChanged`, `pausedChanged`, `mediaLoaded`, `colorSampled` are emitted with no listeners. |
| **Dead methods / API** | `MainWindowWorkspace.cpp:11`, `KeymapRegistry.cpp:64`, `AssDocument.hpp:60,80`, `OverrideTag.hpp:84,107,135` | `resetPremiereLayout()`, `shortcutHint()`, `setProjectGarbage()`, `sections()`, `clearOrigin()`, `clearFontName()`, `clearFade()` have zero production callers. |
| **Unused REQUIRED libs** | `MediaEnginePlaceholder.cpp`, `AutomationPlaceholder.cpp`, `CMakeLists.txt:24,46,49` | `libass`, `libswscale`, and `luajit` are linked as `REQUIRED` with zero functional usage. |
| **Dead QSS theme** | `resources/themes/premiere_dark.qss`, `resources.qrc:4` | Compiled into resources as an unreachable fallback because `takari_dark.qss` always loads first. |
| **Legacy naming** | `AssDocument.cpp:85`, `MainWindow.cpp:38` | `createDefault()` writes `; Script generated by AegiCut 0.1.0`; theme loader still named `loadPremiereDarkStyleSheet()`. |
| **`QSettings` mismatch** | `KeymapRegistry.cpp:25,34` | Uses default `QSettings` with no `offscreen` guard (writes to host config during `test_ui_shell`). |
| **Workspace label drift** | `NleWidgets.cpp:53` vs `:88` vs `MainWindowMenus.cpp:349` | `"Review"` vs `"Review & Export"` vs `"Review && Translation"`. |

---

# PART 3 — MISSING OR INCOMPLETE FEATURES

1. **Automation 4 LuaJIT Runtime (`src/automation/`):** Completely unimplemented (`register_macro`, `register_filter`, `text_extents`, `dialog.display`, `progress`, `karaskel`, Kara-Templater).
2. **Advanced Visual Typesetting:** No vector `\clip(m ...)` / Bezier editor, no `\p1` vector drawing gizmo, no 3D `\frx`/`\fry` or shear `\fax`/`\fay` gizmos, and no `\move(t1, t2)` timing handles.
3. **Effect Controls & Raw Editor Field Gaps:**
   - No inspector UI for `\1a`–`\4a`, `\xbord`/`\ybord`, `\xshad`/`\yshad`, `\fax`/`\fay`, `\be`, 7-arg `\fade`, `\t(...)` keyframe/accel curve editor, `\q`, `\r`, `\p`.
   - `RawAssEditorPanel` does not expose `Effect` or `MarginL/R/V`.
4. **Timeline Tools & Context Menu:**
   - No Ripple Edit Tool (`B`) in the tool palette.
   - Zoom Tool (`Z`) lacks click-and-drag marquee region zoom (click-only 1.4×).
   - No right-click context menu on **subtitle clips** in the Timeline canvas (header and ruler only).
5. **Media & Playback Controls:** No volume/mute control, no `aid=no` audio disable, no subtitle visibility toggle on Program Monitor, no MKV embedded font extraction for release bundles or Hardsub `fontsdir`.
6. **Formats & Editorial Assistants:**
   - No `.vtt`, `.ytt`/`.srv3`, or `.ttml` import (and no `.ttml` export).
   - No Global Style Storage or `Encoding` field in `StyleManagerDialog`, no Furigana/Kanji Timer, Select Lines dialog, Styling/Translation Assistants, Spell Checker, or Font Collector.
   - `ResampleEngine` omits `\p1` drawings, vector `\clip`, `\xbord/\ybord/\xshad/\yshad`, `\t(...)` inner tags, and aspect-ratio compensation.

---

# PART 4 — TEST COVERAGE & BLIND SPOTS

| Test Target | Test Count | Covered | Uncovered (Blind Spots) |
| :--- | :---: | :--- | :--- |
| `test_ass_core` | 12 | `AssTime`, `AssColor`, basic `OverrideTag` & leading-block isolation, `AssDocument` BOM/CRLF/SSA round-trip, 12k stress, Unicode path | Dirty SSA v4 `AssStyle`, tag prefix collisions, duplicate tags, `\1c`/`\c` precedence, `setProjectGarbage`, `Picture/Sound/Movie/Command` events, `clearOrigin/FontName/Fade`. |
| `test_karaoke_timeline` | 9 | `autoSyllabify`, `KaraokeTapSession`, basic `TimelineOps`, CFR/VFR `FrameTimeIndex` | Multi-row/overlap `rippleDeleteEvents`, `splitAllEventsAtTime` `affectedRows`, `\k0`/`\kt` load, Katakana/Kanji/`\N` syllabify. |
| `test_phase_b_core` | 7 | Style CRUD, Shift/PostProcess (1 scenario), Resample 720→1080, basic QC, SRT/VTT/YTT plain, 1 FX preset, visual `OverrideTag` | 5 of 6 `KaraokeFxPreset`s, 6 of 7 `SignAnimationPreset`s, **karaoke YTT `<s t>` export**, `byFrames` shift, `applySafeQcCleanups` `start == end` & `\p2`/`\p4`, `Resample` default `384×288`. |
| `test_ui_shell` | 19 | Boot, 2-way Inspector↔Raw, Undo/Redo, 10.5k grid, Live-Cut, Karaoke Tap, VFR/Recovery, Multi-select/Follow, Workspaces, Grid filter, Visual Overlay API + Hardsub arg string | **0% tests** for `StyleManagerDialog`, `TimingToolsDialog`, `FindReplaceDialog`, `ScriptPropertiesDialog`; **0% tests** for Softsub MKV & `VideoExportDialog` validations; **0% tests** for `VideoOverlayWidget` mouse drags & `NleWidgets` (`ScrubSpinBox`); **0% tests** for `QcReviewPanel`, `ExportHubPanel`, `KaraokeZoomedAudioWidget`, Timeline clip drag/trim/razor/marquee, and `KeymapRegistry` inside dialogs. |
| `aegicut_media` & `aegicut_automation` | **0** | — | **100% untested automatically** (`AudioWaveformExtractor`, `MkvSubtitleExtractor`, live `MpvVideoWidget`). |

---

# PART 5 — RECOMMENDED FIX ORDER

1. **Wave 1 — Stop Data Loss & Input Hijacking (P0):**
   - Fix `MainWindow::eventFilter` (`QApplication::focusWidget()`, `targetWidget->window() != this`, `activePopupWidget()` check) so dialogs, popups, and floating docks are never hijacked.
   - Remove the `\k` edit block in **Raw ASS** mode & metadata inside `RawAssEditorPanel`, and protect mid-line override blocks in Clean Text mode.
   - Align missing `PlayRes` defaults between `ScriptPropertiesDialog` and `ResampleEngine` (never auto-resample when source lacks `PlayRes` and resolution wasn't changed).
   - Guard mixed state in `EffectControlsPanel::applyPositionChange()` and `saveCurrentLookAsStyle()`.
   - Commit/revert active drags on row/tool change in `VideoOverlayWidget`, add a drag threshold, stop calling `grabFramebuffer()` on every `mouseMoveEvent`, and return an invalid `QColor()` when no video is loaded.
2. **Wave 2 — Resolve Shortcut Collisions & Core Bugs (P1):**
   - Intercept `QEvent::ShortcutOverride` for `Ctrl+Z` in Karaoke Tap Mode & add a dedicated `EditMergeGroup::KaraokeTap`; ignore `ke->isAutoRepeat()` on `K`/`J`/`L`/`Space`; replace `currentIndex().row()` with `currentGridSourceRow()` in `AegisubClassic`; add `m_qcDock`/`m_exportDock` to hover-maximize.
   - Fix `OverrideTag` (single-letter tag guard + `setTag`/`findTagValue` consistency), `TimelineOps` (`rippleDeleteEvents`, `splitAllEventsAtTime`), `KaraokeFxEngine` (`sourceRows` indexing + 80 ms drift), `QcAnalyzer` (`runningMaxEnd` + `dur <= 0`), `SubtitleFormats` (SRT ms parser & HTML stripper).
   - Remove phantom karaoke dividers in `TimelineInteraction`, fix vertical drag layer mapping with overlap sub-lanes, enforce `isLayerLocked`, honor `Selected Lines Only` in `FindReplaceDialog`, and commit typed fonts in editable `QFontComboBox`es.
3. **Wave 3 — Harden Media, Export & CMake (P1–P2):**
   - Link `aegicut_core` into `aegicut_media` in `CMakeLists.txt`; move `MkvSubtitleExtractor` off the GUI thread; stream waveform/FFT buckets in `AudioWaveformExtractor` (remove 30-min cap, check `cancelFlag`, honor audio `start_time`); fix `VideoExportDialog` `.mp4` audio default (`aac` for incompatible MKV codecs) and pass extracted MKV fonts via `fontsdir`.
4. **Wave 4 — Close Test Blind Spots & Clean Up Dead Code (P2–P3):**
   - Add automated tests covering all 5 dialogs, `VideoOverlayWidget` mouse interactions, `ScrubSpinBox` Escape revert, `KeymapRegistry` dialog isolation, and `MkvSubtitleExtractor`/`AudioWaveformExtractor`.
   - Remove dead code (`m_karaokeModeBtn`, `rowSelected`, `premiere_dark.qss`, `resetPremiereLayout`, legacy `AegiCut 0.1.0` header).

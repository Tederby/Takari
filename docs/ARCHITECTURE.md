# Takari Architecture

Takari is a native C++20 and Qt 6 subtitle and karaoke Non-Linear Editor (NLE) targeting Aegisub `.ass`/`.ssa` feature parity with Premiere Pro-style timeline ergonomics.

## 1. Layer Architecture & Dependency Rules

Takari is structured into four static libraries plus the thin `Takari` executable (`src/main.cpp`):

```text
Takari (src/main.cpp)
 ├── aegicut_ui          (Qt 6 Widgets, OpenGLWidgets, Svg)
 │    ├── aegicut_core   (Pure C++20 — ZERO Qt / media / GUI dependencies)
 │    └── aegicut_media  (Qt 6 Widgets/OpenGLWidgets, libmpv, libass, FFmpeg)
 └── aegicut_automation  (LuaJIT — placeholder runtime hook)
```

### Strict Layer Boundaries
| Target | Directory | Allowed Dependencies | Invariants |
| :--- | :--- | :--- | :--- |
| `aegicut_core` | `src/core/` | C++20 standard library only | **Zero Qt, zero FFmpeg/libmpv, zero GUI includes.** Must compile and unit-test standalone on any C++20 toolchain. Lossless `.ass`/`.ssa` round-trip preservation (BOM, CRLF/LF, unknown sections, untouched override tags). |
| `aegicut_media` | `src/media/` | `aegicut_core`, Qt 6 (`Widgets`, `OpenGLWidgets`), `libass`, `libmpv`, FFmpeg (`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`) | Video playback (`MpvVideoWidget`), background PCM waveform + 64-bin FFT spectrogram + keyframe extraction (`AudioWaveformExtractor`), and embedded subtitle stream probing/extraction (`MkvSubtitleExtractor`). |
| `aegicut_automation` | `src/automation/` | `LuaJIT` | Currently houses `AutomationPlaceholder.cpp` (`luajitVersion()`). |
| `aegicut_ui` | `src/ui/` | `aegicut_core`, `aegicut_media`, Qt 6 (`Widgets`, `OpenGLWidgets`, `Svg`) | Scoped into `app/`, `models/`, `widgets/`, `panels/`, and `dialogs/`. All document mutations go through `QUndoStack` commands. |

---

## 2. Module Map

### `src/core/` (Pure C++20 Engine)
- `AssTime.{hpp,cpp}` — Centisecond-accurate ASS timestamp parsing/formatting (`H:MM:SS.cc`).
- `AssColor.{hpp,cpp}` — ASS `&HAABBGGRR` / `&HBBGGRR&` color parsing and serialization.
- `OverrideTag.{hpp,cpp}` — AST parser/serializer for `{...}` override blocks (`\pos`, `\move`, `\org`, `\clip`/`\iclip`, `\fscx`/`\fscy`, `\frz`/`\frx`/`\fry`, `\bord`, `\shad`, `\blur`, `\fad`, `\t(...)`, colors, alignment, default anchor calculation).
- `AssStyle.{hpp,cpp}` & `AssEvent.{hpp,cpp}` — `[V4+ Styles]` and `[Events]` record models.
- `AssDocument.{hpp,cpp}` — Lossless `.ass`/`.ssa` document DOM preserving script info, project garbage, embedded fonts/graphics, extradata, and line endings.
- `TimelineOps.{hpp,cpp}` — Pure timeline editing primitives (split, trim start/end, rolling edit boundary, nudge, layer shift, ripple delete, join, sort, overlap sub-lane layout calculation).
- `KaraokeEngine.{hpp,cpp}` — Auto-syllabifier (English/Romaji/CJK/pipe-delimited), live `KaraokeTapSession` state machine, `\k`/`\kf`/`\ko` generation and stripping.
- `KaraokeFxEngine.{hpp,cpp}` — Non-destructive multi-layer Fansub Karaoke FX generator (`Effect="takari-fx"` / preserved Comment `Effect="karaoke"` sources) and Sign/Title animation presets.
- `TimingProcessor.{hpp,cpp}` — Shift Times (ms/frames) and 3-stage Timing Post-Processor (lead-in/out, close short gaps, keyframe snapping).
- `ResampleEngine.{hpp,cpp}` — Resolution resampling for PlayResX/PlayResY changes.
- `QcAnalyzer.{hpp,cpp}` — Automated script QC auditor (CPS, overlaps, invalid durations, missing styles, whitespace) and safe auto-cleanups.
- `SubtitleFormats.{hpp,cpp}` — Import/export converters for `.srt`, `.vtt`, YouTube `.ytt`/`.srv3`, and plain `.txt`.
- `FrameTimeIndex.{hpp,cpp}` — CFR/VFR frame index and keyframe time lookup.

### `src/media/` (Playback & Extraction)
- `MpvVideoWidget.{hpp,cpp}` — `QOpenGLWidget` hosting `libmpv` render API (`mpv_render_context`), live memory-loaded ASS subtitle reloading, hardware decode mode switching (`AutoCopy`, `AutoSafe`, `Software`), and audio track enumeration.
- `AudioWaveformExtractor.{hpp,cpp}` — Threaded FFmpeg decoder producing PCM peaks, 64-bin FFT spectrogram data, audio stream metadata, and video keyframe timestamps.
- `MkvSubtitleExtractor.{hpp,cpp}` — FFmpeg stream prober and extractor converting embedded MKV/MP4 ASS/SSA/SRT/WebVTT subtitle tracks directly into `core::AssDocument`.

### `src/ui/` (Scoped Qt 6 NLE Shell)
- `app/`:
  - `MainWindow.hpp` + scoped translation units:
    - `MainWindow.cpp` — QSS/resource initialization, zero-reflow `TakariDockTitleBar`, constructor/destructor, dock workspace wiring, panel focus tracking, window title, close handling.
    - `MainWindowWorkspace.cpp` — 4 workspace presets (`Subtitling`, `Typesetting`, `Karaoke`, `Review`), dock layout/session persistence (`QSettings`), and hover-maximize (`` ` `` / `~`).
    - `MainWindowShortcuts.cpp` — Application-level `eventFilter`, strict text-focus guard, visual typesetting keyboard nudges, and `KeymapRegistry` action dispatch.
    - `MainWindowMenus.cpp` — Menu bar, main toolbar, workspace switcher wiring, and Recent Files menu.
    - `MainWindowFileIO.cpp` — New/open/save, autosave & crash recovery, drag-and-drop, SRT/VTT/YTT/TXT I/O, MKV subtitle extraction, and FFmpeg video export dialog launch.
    - `MainWindowPlayback.cpp` — Media loading, playhead/loop control, `J`/`K`/`L` shuttle (with timer-driven reverse shuttle), keyframe/edit-point/marker jumping, debounced live ASS sync to `libmpv`, and PlayRes overlay sync.
    - `MainWindowSelection.cpp` — Single/multi-row selection synchronization across Grid, Timeline, Effect Controls, Raw Editor, and Overlay; Selection Follows Playhead.
    - `MainWindowEditing.cpp` — Live-cut split/trim, razor splits, frame nudging, layer moves, insert/delete/ripple-delete/duplicate/join/sort/style assignment.
    - `MainWindowKaraoke.cpp` — Karaoke Tap Mode session lifecycle, custom pipe splits, syllable chip seeking, live boundary drag, undo/finalize tap, and non-destructive Karaoke FX apply/revert.
    - `MainWindowDialogs.cpp` — Style Manager, Timing Tools, Find/Replace, Script Properties/Resample, and QC safe cleanups.
  - `KeymapRegistry.{hpp,cpp}` — Data-driven shortcut resolution supporting **Premiere Pro (Default)** and **Aegisub Classic** profiles with typing-safe global bindings.
- `models/`:
  - `SubtitleTableModel.{hpp,cpp}` — `QAbstractTableModel` wrapping `core::AssDocument` with row-level `eventModified` and `documentReset` notifications.
  - `UndoCommands.{hpp,cpp}` — `QUndoCommand` implementations (`EditEventCommand` with `EditMergeGroup` coalescing, `InsertEventCommand`, `RemoveEventCommand`, `DocumentSnapshotCommand`).
- `widgets/`:
  - `NleWidgets.{hpp,cpp}` — `WorkspaceSwitcherBar`, `CollapsibleSection`, `ScrubDoubleSpinBox`, `ScrubSpinBox`, and `installWheelScrollGuard`.
  - `VideoOverlayWidget.{hpp,cpp}` — Transparent on-video Visual Typesetting gizmo layer (`\pos`/`\move`, `\fscx`/`\fscy`, `\frz`/`\org`, `\clip`/`\iclip`, RGB Eyedropper, Action/Title safe margins).
- `panels/`:
  - `ProgramMonitorPanel.{hpp,cpp}` — Central video viewport (`QStackedWidget` + `MpvVideoWidget` + `VideoOverlayWidget`), independent `MonitorScrubBar`, transport controls, and visual typesetting toolbar.
  - `TimelineCanvas.{hpp,cpp}` — `TimelineZoomScrollBar` and `TimelineCanvasWidget` (ruler, overlap sub-lanes, clip boxes, playhead, markers, PCM waveform / FFT spectrogram rendering).
  - `TimelineInteraction.cpp` — `TimelineCanvasWidget` hit-testing, magnetic snapping, drag/trim/rolling-edit/razor/marquee/pan/wheel-zoom, context menus, and `cancelActiveDrag()`.
  - `TimelinePanel.{hpp,cpp}` — Timeline header controls, vertical Premiere tool palette (`V/A/N/C/H/Z`), zoom scrollbar sync, and Karaoke Workbench coordination.
  - `SubtitleGridPanel.{hpp,cpp}` — Filterable/sortable subtitle table panel with quick-filter bar and context actions.
  - `EffectControlsPanel.{hpp,cpp}` + `EffectControlsSections.cpp` — Collapsible multi-clip inspector (`Typography`, `Appearance`, `Transform & Anchor`, `Animation, Fade & 3D`) with mixed-value handling and undo coalescing.
  - `KaraokeWorkbenchPanel.{hpp,cpp}` — Dockable Karaoke Studio (`Timing` tab with `KaraokeSyllableStripWidget` + `KaraokeZoomedAudioWidget`, and `Fansub FX` tab).
  - `RawAssEditorPanel.{hpp,cpp}` — Dual-view Clean Text / Raw ASS editor with live override syntax validation and quick tag insertion.
  - `QcReviewPanel.{hpp,cpp}` — Live `QcAuditorPanel` with severity filter, jump-to-issue list, and finishing tool shortcuts.
  - `ExportHubPanel.{hpp,cpp}` — Script health summary and 1-click multi-format import/export deliverable hub.
- `dialogs/`:
  - `StyleManagerDialog.{hpp,cpp}`, `TimingToolsDialog.{hpp,cpp}`, `FindReplaceDialog.{hpp,cpp}`, `ScriptPropertiesDialog.{hpp,cpp}`, `VideoExportDialog.{hpp,cpp}`.

---

## 3. Signal & Data Flow

```text
User Edit (Timeline / Inspector / Raw Editor / Overlay / Dialog)
   │
   ▼
QUndoStack::push(EditEventCommand / InsertEventCommand / RemoveEventCommand / DocumentSnapshotCommand)
   │  (adjacent edits in the same EditMergeGroup coalesce automatically)
   ▼
SubtitleTableModel  ──mutates──►  core::AssDocument
   │
   ├── emits eventModified(row) / documentReset()
   │       ├──► TimelineCanvasWidget (marks overlap lane layout dirty & repaints)
   │       ├──► EffectControlsPanel  (refreshes bound controls / mixed state)
   │       ├──► RawAssEditorPanel    (syncs Clean Text + Raw ASS + tag validator)
   │       ├──► VideoOverlayWidget   (repaints active gizmos)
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

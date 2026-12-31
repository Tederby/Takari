# Takari Roadmap

> **This is the only forward-looking document in the repository.**
> `docs/` describes what is **already implemented and verified** (see [`docs/DOCS_GUIDELINE.md`](docs/DOCS_GUIDELINE.md)).
> This file describes **what must be built next, in which order, and how "done" is proven.**

- **Baseline:** `ae8d41e` (2026-12-30).
- **Format:** Ordered **gates**, no dates. A gate is closed only when its exit criteria are proven by executed tests. The next gate does not start before that.
- **Executor:** an AI agent (or human) working autonomously. Read §1 before touching code.

---

## 0. Status Board

This is the only section the executor updates routinely. Change a row only when its exit criteria are met, and record the closing commit SHA.

| Gate | Name | Status | Closing commit |
|---|---|---|---|
| G0 | Verification Floor | DONE | `133c9a0` |
| G1 | Single Source of Truth (selection + commands) | DONE | `f82525d` |
| G2 | Transcribe Loop | DONE | `a83853d` |
| G3 | Timing Loop | DONE | `b6f00b4` |
| G4 | `.takari` Project v1 | DONE | `a3d129f` |
| G5 | Translate Loop | DONE | `0efd6d7` |
| G6 | Golden Workflow E2E | NOT STARTED | — |
| **Phase 2 — Look** | | | |
| G7 | Target Model & Capability Guard | BLOCKED by G6 | — |
| G8 | Look System (presets + FX stack) | BLOCKED by G7 | — |
| G9 | Karaoke Rebuild | BLOCKED by G8 | — |
| G10 | Typesetting Rebuild | BLOCKED by G9 | — |
| G11 | Lua as Effect Engine | BLOCKED by G10 | — |
| G12 | Look Golden E2E (MV `.ytt` + fansub `.ass`) | BLOCKED by G11 | — |

---

## 1. Rules for the Executor (Read First)

### 1.1 Why this roadmap exists
Between 2026-12-28 and 2026-12-30 the codebase grew to about 64k LOC over 89 commits. 48 of those commits were tagged `[needs-spark-audit]` because nothing could be built on the development machine. Work ran as cycles of "feature wave → audit finds P0 → fix wave → next feature wave". Meanwhile the most basic Aegisub loop was still missing: pressing Enter on the last line does not create a new line (`MainWindow::selectNextSubtitle()` in `src/ui/app/MainWindowSelection.cpp` only shows a status message). **This roadmap exists to stop that cycle.**

### 1.2 Hard rules
1. **One gate at a time.** Only work on the first gate whose status is not `DONE`. Do not pre-build anything for later gates.
2. **No work on Frozen features** (§3.2) except:
   - (a) crash or data-loss fixes;
   - (b) minimal adaptation forced by G1 (for example, switching a panel to the shared selection model).
3. **No new features outside the current gate's "Tasks" list.** If you find a gap, add it to §5 *Parking Lot* and move on.
4. **Verify locally before committing.** Once G0 is closed, `[needs-spark-audit]` is no longer acceptable for gate work. Every gate commit must have passed a local build and tests.
5. **Tests are the definition of done.** Every acceptance criterion maps to an automated test, except items explicitly marked *Manual*.
6. **Docs follow code.** When a gate closes, update `docs/` to describe what now exists, following [`docs/DOCS_GUIDELINE.md`](docs/DOCS_GUIDELINE.md). Never document a gate before it is closed.
7. **Respect the workspace rules** in `.agents/rules/` (pure core, lossless `.ass` round-trip, English-only repo content, atomic milestone commits with honest tags).

### 1.3 Stop and ask the user before
- adding any dependency (library, FetchContent, vendored code);
- adding or removing a CMake target, or changing the layer map in `docs/ARCHITECTURE.md`;
- deleting, hiding, or disabling any existing user-facing feature;
- changing a default shortcut in the **Premiere Default** keymap;
- changing the `.takari` schema after G4 is closed;
- any situation where this roadmap contradicts the code or itself.

### 1.4 Grounding
- Never assume a function or file exists. Read it first. File and symbol references in this roadmap were verified at the baseline commit; re-verify them, because they may have moved.
- Aegisub behavior references point to `refs/Aegisub-master/` (local-only, gitignored). When "Aegisub parity" is required, read the referenced source and match its behavior, not your memory of it.

---

## 2. Product Direction (Locked Decisions)

| ID | Decision |
|---|---|
| D1 | **Primary user:** fansub/film subtitler who **transcribes and times from scratch against audio, then translates**. Every gate serves this user first. |
| D2 | **Timeline and Subtitle Grid are co-equal navigation surfaces.** A user must be able to complete every golden workflow using only the Timeline, only the Grid, or both. The text editor and the audio/video preview are shared by both surfaces. |
| D3 | **One selection, one command layer.** Both surfaces are views over a single selection/active-line model and run the same command implementations (enforced by G1). |
| D4 | **Native project format `.takari`.** New work is saved as a `.takari` project. Opening an `.ass`/`.ssa` directly stays supported as *Direct ASS Mode*, with lossless round-trip (G4). |
| D5 | **The gated keymap is Premiere Default.** Aegisub Classic remains available and must not crash, but it is not required to meet the gate budgets. |
| D6 | **Features outside the golden workflow are Frozen, not deleted** (§3.2). |
| D7 | **Verification first.** Nothing moves until the code builds and tests run on the development machine (G0). |
| D8 | **Two primary users, served in two phases.** Phase 1 (G0–G6) builds the editing foundation for the fansub/film subtitler (D1). Phase 2 (G7–G12) adds the **look**: karaoke, effects, typesetting, and `.ytt`. It serves the **MV lyric creator** (for example Vocaloid/J-pop MVs on YouTube) and the general fansubber equally. Phase 2 does not start before G6 closes. |
| D9 | **Author once, compile to targets.** Looks (styles, effects, karaoke, positioning) are stored target-neutrally in `.takari` and compiled to each output: `.ass` with full fidelity through libass, and `.ytt`/srv3 as a declared approximation. Every effect declares a per-target capability: *Supported*, *Approximated*, or *Unsupported*. ASS and YTT support are built **together, feature by feature**. |
| D10 | **One Look system replaces four tangled ones.** The current Effect Controls/keyframes, visual typesetting gizmos, Karaoke Studio/FX, and Lua Studio/Visual Lua Builder are **rebuilt** as one system in G8–G11, not repaired. |
| D11 | **Aegisub Automation 4 compatibility is kept.** The existing LuaJIT runtime (`src/automation/`, covered by tests) stays and becomes the engine under the Look system (G11). Lua Studio and the Visual Lua Builder are rebuilt or removed. |
| D12 | **Replace, then remove.** A legacy panel stays Frozen until its replacement passes its gate. It is then removed, with the user confirming **each panel individually**. |

### 2.1 Keystroke budget (the QoL contract)
An **overhead action** is any key press or mouse click that is not typing subtitle text characters. Budgets are per subtitle line, measured in automated tests that count injected input events. Reference targets come from Aegisub's default hotkeys (`refs/Aegisub-master/src/libresrc/default_hotkey.json`) and commands.

| Loop | Aegisub reference | Takari budget (both surfaces) |
|---|---|---|
| Transcribe | Type text → `Enter` = `grid/line/next/create` (commit, next line, create one if at the end) | **≤ 1** overhead action per line |
| Timing (from playhead/keys) | Set start, set end, `G`/`Enter` = `audio/commit` with `Audio/Next Line on Commit = true` | **≤ 3** per line; **≤ 2** when the line starts where the previous one ended |
| Translate | Translation Assistant: type → `Enter` = `tool/translation_assistant/commit` | **≤ 1** per line |
| Re-listen | `R` = `audio/play/line`, `Q`/`W` = play before/after | **1** action, at any time, without losing text focus |

Text focus must never trigger single-letter shortcuts. Typing `q` in the editor inserts `q`.

---

## 3. Feature Tiers

### 3.1 Core (inside the gates)
Lossless ASS/SSA I/O, the subtitle grid, the timeline (as a navigation and editing surface), the text editor, video preview with live subtitles, the audio waveform, the undo stack, timing commands, the `.takari` project, translation mode, `.ass` export, and softsub MKV mux (needed by G6).

### 3.2 Frozen (exists, reachable, not developed)
Allowed changes are limited to rule 1.2.2. Features listed below as *Replaced in* are rebuilt by that Phase 2 gate, and their legacy code is removed afterwards (D12). All other Frozen features thaw one at a time **after G6**, through the Promotion Checklist (§6).

| Area | Main locations (baseline) | Replaced in |
|---|---|---|
| Karaoke Studio, Tap-to-Syllable, Fansub Karaoke FX | `src/core/KaraokeEngine.*`, `src/core/KaraokeFxEngine.*`, `src/ui/app/MainWindowKaraoke.cpp`, Karaoke workbench panels | G9 |
| Audio & Sync Workbench extras (word-sync, furigana, vocal EQ, analyzers) | `src/ui/panels/AudioSyncWorkbenchPanel.*`, `src/core/AudioSyncAnalyzer.*` | G9 (karaoke-related parts); the rest stays Frozen |
| Lua Studio, Visual Lua Builder, Lua Library | `src/ui/panels/LuaStudioPanel.*`, `src/ui/panels/VisualLuaBuilderWidget.*`, `src/ui/widgets/LuaCodeEditor.*`, `src/automation/VisualLuaRecipe.*` | G11 |
| Automation 4 runtime | `src/automation/*` (except `VisualLuaRecipe.*`) | Kept (D11); integrated in G11 |
| Visual typesetting gizmos, vector clip, 3D rotation | `src/ui/widgets/VideoOverlayWidget.*` | G10 |
| Effect Controls, keyframes, sign/title presets | `src/ui/panels/EffectControls*`, `src/core/KeyframeEngine.*`, sign presets in `src/core/KaraokeFxEngine.*` | G8 |
| `.ytt`/srv3 exporter | `src/core/SubtitleFormats.*` | G7 |
| QC Auditor, Export Hub, hardsub/GPU encoders, other format exporters | `src/core/QcAnalyzer.*`, `src/ui/panels/ExportHubPanel.*`, `src/ui/dialogs/VideoExportDialog.*`, `src/core/SubtitleFormats.*` | — |
| Command Palette, SubtitleDiff, BatchReplace, ExportFilterPipeline, scene detect, `takari-cli` | various (see `git show 3bb542c 9a02517 --stat`) | — |
| Aegisub Classic keymap profile | `src/ui/app/KeymapRegistry.*` | — |

> [!NOTE]
> Softsub MKV mux in `VideoExportDialog` is **Core**, because G6 uses it. All other options in that dialog remain Frozen.

---

## 4. Gates

Every gate uses the same structure: **Goal**, **Current state**, **Tasks**, **Acceptance tests**, **Exit criteria**, **Out of scope**.

---

### G0 — Verification Floor

**Goal:** Every change can be built and tested on the development machine (Windows) before it is committed, and the docs no longer contain unverified claims.

**Current state (verified at baseline):**
- `CMakeLists.txt:21` requires Qt6, and `:22` requires PkgConfig. The dev machine has neither, and MSYS2 is not installed, so the full project cannot be configured locally.
- The scoop toolchain (`g++ 15.2.0`, `cmake`, `ninja`, `ctest`) exists. The documented *Pure Core Check* (`g++ -std=c++20 ... -Werror -fsyntax-only -Isrc src/core/*.cpp`, see `docs/CONTRIBUTING.md`) **passes** with zero warnings.
- `CMakeLists.txt:245` calls `find_package(GTest REQUIRED)`. GTest is not available in the scoop toolchain.
- A local verification script exists at `.agents/skills/spark-audit-and-tracking/scripts/local_verify.ps1` (read it before writing a new one).

**Tasks:**
1. **(User action, prerequisite)** The user installs MSYS2 UCRT64 with the package list in `docs/CONTRIBUTING.md` (gcc, cmake, ninja, pkgconf, qt6-base, qt6-svg, libass, mpv, ffmpeg, luajit, gtest). The executor does not install system software.
2. Run `cmake --preset windows-ucrt64`, build it, and run `ctest`. Record every failure. Fix **build breaks and failing tests only**, in small commits. No feature work.
3. Add a CMake option `AEGICUT_CORE_ONLY` (default `OFF`). When `ON`, it skips Qt/PkgConfig/media/automation/UI targets and builds `aegicut_core` plus the pure-core GTest targets. If GTest is not found in this mode, build the library only and print a clear status message. **Do not add FetchContent or vendored GTest without asking (rule 1.3).**
4. Triage the backlog of 48 `[needs-spark-audit]` commits: after task 2 passes, write a single short triage note (in the commit body of the G0 closing commit) listing which areas are now verified locally and which still depend on Linux/ASan CI.
5. **Docs verification pass:** check every claim in `docs/ARCHITECTURE.md`, `docs/USER_GUIDE.md`, and `docs/CONTRIBUTING.md` against the code, as required by `docs/DOCS_GUIDELINE.md`. Delete or correct anything unverified. Shortcut tables must be generated from, or checked against, `KeymapRegistry`.
6. Make sure `local_verify.ps1` (or its documented replacement) runs: configure, build, ctest, and the pure-core syntax check, in one command.

**Acceptance tests:**
- `cmake --preset windows-ucrt64 && cmake --build --preset windows-ucrt64 && ctest --preset windows-ucrt64` exits 0 locally, with zero compiler warnings.
- A core-only configure (`-DAEGICUT_CORE_ONLY=ON`) builds in a shell without Qt on `PATH`.
- CI (`.github/workflows/windows-build.yml`) is green on the closing commit.

**Exit criteria:** All acceptance tests pass. The docs pass the guideline checklist. The Status Board is updated.

**Out of scope:** Fixing bugs that do not break the build or tests. Refactors. Any feature.

---

### G1 — Single Source of Truth (Selection + Commands)

**Goal:** Timeline and Grid become two views over **one** selection/active-line state, and every editing action used by G2–G5 runs through **one** command dispatcher, no matter which surface has focus. This is what makes D2 (co-equal surfaces) possible without the focus and shortcut conflicts seen so far.

**Current state (verified at baseline):**
- Selection is stored in at least four places and synchronized by hand through `MainWindow`:
  - the Grid selection model (`SubtitleGridPanel::selectedSourceRows()`);
  - `TimelineCanvas::m_selectedRows`;
  - `EffectControlsPanel::m_selectedRows`;
  - `VideoOverlayWidget::m_selectedRows`.

  The sync code lives in `src/ui/app/MainWindowSelection.cpp` (`selectRow`, `selectRows`, `onGridSelectionChanged`, `onActiveRowChanged`, `syncSelectionToPlayhead`, `reconcileSelectionAfterModelChange`).
- `aegicut::core::CommandRegistry` (`src/core/CommandRegistry.hpp`) only stores command **descriptors** (id, label, shortcut). It does not execute anything and is not referenced from `src/ui/`. Shortcut dispatch is a `switch` over `ShortcutAction` in `src/ui/app/MainWindowShortcuts.cpp`, with bindings in `src/ui/app/KeymapRegistry.cpp`.

**Tasks:**
0. **Prerequisites (do these first, as separate commits):**
   - **Linux CI:** add a GitHub Actions workflow that runs the `linux-debug` and `linux-asan` presets (configure, build, `QT_QPA_PLATFORM=offscreen ctest`) and `clang-tidy` (per `docs/CONTRIBUTING.md`) on push. G0 found that no Linux/ASan workflow exists, so sanitizers have never run. This gate rewires selection ownership across several panels, which is the kind of change that produces use-after-free and dangling-pointer bugs. Fix only what the new workflow reports as build, test, or sanitizer failures. Update `docs/CONTRIBUTING.md` in the same commit.
   - **G1 plan for user review:** before refactoring, write a short plan in the PR/commit description or a local note for the user covering: where the selection model lives, the exact list of commands to migrate, and the order in which panels are switched over. Wait for the user's approval.
   - **Tests first:** write the selection-consistency, same-result, and focus tests listed below (they may be marked expected-fail) **before** changing panel code.
1. Introduce a single **selection model** that owns `{selected source rows, active row}` and emits change signals. Design and placement are up to the executor within the rules: Qt-side in `src/ui/models/`, or a pure-core state class in `src/core/` wrapped by Qt. A new CMake target needs approval (rule 1.3).
2. Make Grid, Timeline, Effect Controls, and Video Overlay **read from and write to** that model. Panels may cache derived data, but they must not own selection state. Frozen panels get only the minimal adaptation needed.
3. Introduce one **command dispatcher**. A command is an id plus a function over `(document, selection model, undo stack, playhead)`. Shortcut, menu, button, and palette triggers all call the dispatcher. Command ids should mirror Aegisub-style slash ids where an equivalent exists (for example `grid/line/next/create`, `time/snap/start_video`, `audio/commit`) so parity can be traced.
4. Migrate **only** the commands needed by G2–G5 (listed in those gates, plus selection navigation, undo/redo, play/pause, and split at playhead). Leave all other actions on the old path. Do not migrate everything.
5. Fix the input-focus rule: while a text input has focus, single-key shortcuts must not fire, and dialogs, popups, and floating docks must never be hijacked by `MainWindow::eventFilter`.

**Acceptance tests (automated, headless, `QT_QPA_PLATFORM=offscreen`):**
- **Selection consistency:**
  - selecting in the Timeline updates the Grid, the active row, and Effect Controls, and the reverse also holds;
  - after insert, delete, sort, and undo/redo, all views show the same selection.
- **Same-result test:** a fixed sequence of command ids is run twice, once with focus on the Grid and once with focus on the Timeline. The serialized `.ass` output is **byte-identical**.
- **Focus test:** with the text editor focused, typing `q w s g r m i o k j l` inserts those characters and changes neither playback nor timing. An open `QDialog` receives its own key events.

**Exit criteria:** All tests pass locally and in CI, **including `linux-asan` with zero sanitizer reports**. The existing test suite stays green, and docs describe the new selection/command architecture.

**Out of scope:** New commands, keymap redesign, migrating actions not needed by G2–G5.

---

### G2 — Transcribe Loop

**Goal:** A subtitler can type a whole script from nothing without touching the mouse, at **≤ 1 overhead action per line**, from either surface.

**Aegisub reference:** `grid/line/next/create` in `refs/Aegisub-master/src/command/grid.cpp`:
- commit the pending timing;
- move to the next line;
- if the active line is the last one, insert a new line with `Start = previous End`, `End = previous End + Timing/Default Duration` (default **3000 ms**, from `default_config.json`), and the **same Style**, then select it.

`Shift+Enter` in the edit box inserts `\N` (`subs_edit_ctrl.cpp`).

**Current state:** `selectNextSubtitle()` stops at the last line with *"At last subtitle line (Ctrl+I to insert new)"*. `CommitAndNextWhileTyping` is bound to `Ctrl+Enter` (`KeymapRegistry.cpp`).

**Tasks:**
1. Implement the `grid/line/next/create` command with exact Aegisub semantics (above) through the G1 dispatcher. Make the default duration a persisted setting, defaulting to 3000 ms.
2. In the text editor:
   - `Enter` runs `grid/line/next/create`, and focus stays in the editor;
   - `Shift+Enter` inserts `\N`.

   Decide whether `Ctrl+Enter` remains as an alias. Changing a Premiere Default binding requires asking (rule 1.3).
3. The new or next line becomes the active line in **both** surfaces. The Timeline scrolls to keep it visible, and the Grid scrolls to it.
4. Undo granularity: one undo step for the line insertion, separate from text edits (mirrors Aegisub's `"line insertion"` commit).
5. **Timeline-only path:** from an empty document, the user can create the first line at the playhead and continue the loop without the Grid being visible. Verify the existing "insert at playhead" behavior (commit `417603b`) and reuse it.
6. **Grid-only path:** the same loop works with the Timeline panel closed.
7. **Side-by-side default layout:** the default `Subtitling` workspace shows the Subtitle Grid and the Timeline **at the same time, not as tabs** (the G0-verified `docs/USER_GUIDE.md` describes them as tabbed today). This is required by D2. Existing saved layouts migrate or reset predictably, and the user can still tab them manually. Changing the default layout is approved by the user, so no separate approval is needed for this task.

**Acceptance tests:**
- Unit/command test: `grid/line/next/create` on the last line creates a line with the exact Start, End, and Style values. On a middle line it only advances.
- Budget test: type 50 lines via injected key events, with Grid-only and Timeline-only layouts. Overhead actions are ≤ 50 in both, and the resulting `.ass` files are byte-identical.
- `Shift+Enter` produces `\N` and does not advance.
- On a fresh settings profile, the `Subtitling` workspace has the Grid and Timeline docks both visible and not tabified together.

**Exit criteria:** All tests pass. The USER_GUIDE documents the loop. The Status Board is updated.

**Out of scope:** Timing against audio (G3), spell check, auto-capitalization.

---

### G3 — Timing Loop

**Goal:** A subtitler can time every line against audio at **≤ 3 overhead actions per line** (**≤ 2** for continuous dialogue) on either surface, and can re-listen at any moment with one key.

**Aegisub reference commands** (`refs/Aegisub-master/src/command/audio.cpp`, `time.cpp`, and `default_hotkey.json`):

| Command | Behavior |
|---|---|
| `audio/commit` (`Enter`/`G`) | With `Audio/Next Line on Commit = true`, moves on via `grid/line/next/create`. `AudioTimingControllerDialogue::Next()` gives a new line `start = previous right marker`. |
| `audio/play/line` (`R`) | Play the line. |
| `audio/play/selection` (`S`/`Space`) | Play the selection. |
| `audio/play/selection/before` / `after` (`Q`/`W`) | Play just before / after. |
| `audio/play/selection/begin` / `end` (`E`/`D`) | Play the start / end of the selection. |
| `time/snap/start_video` / `end_video` (`Ctrl+3`/`Ctrl+4`) | Snap start/end to the video frame. |
| `time/snap/scene` (`Ctrl+5`) | Snap to scene. |
| `time/next` / `time/prev` | Next / previous line. |
| `time/continuous/start` / `end` | Make timing continuous. |

**Current state (partial, verify each item):**
- `AudioSyncWorkbenchPanel` has a commit-next button wired to `selectNextSubtitle(false)` (`MainWindow.cpp`).
- `auditionActiveLineSlice()` backs the Aegisub play-before/after actions.
- Premiere Default binds `Q`/`W` to non-ripple trim start/end at the playhead (see `docs/USER_GUIDE.md` §Live-Cut). Aegisub Classic binds `Q`/`W`/`S`/`G` to the Aegisub actions (`KeymapRegistry.cpp`).

**Tasks:**
1. Through the dispatcher, implement a full **commit timing → next line** command. If the next line does not exist, create it (G2 semantics). If it exists but has no timing (`End == 0`, Aegisub's condition), give it `start = previous end` and the default duration.
2. Set start/end from playhead or audio cursor, snap to video frame, keyframe, and scene, and nudge ±1 frame. All of these must be reachable by key in Premiere Default without collisions. Document the collision check against `refs/premiere-to-aegisub-ux-bridge.md`.
3. Re-listen commands (line, before, after, begin, end) work while the text editor has focus and do not move text focus.
4. Optional, off by default: auto-play the next line after commit (Aegisub `Audio/Auto/...` style).
5. **Timeline path:** the existing Live-Cut workflow (stretch a clip, then `Ctrl+K` split and `Q`/`W` trims at the playhead during playback) must meet the same per-line budget. Verify it, and fix only what blocks the budget.
6. **Grid path:** the Aegisub-style mark/commit flow, using the shared waveform.
7. Reuse existing panels. **Do not create a new timing panel.**

**Acceptance tests:**
- Command tests for commit-next on the last line, on an untimed line, and on a timed line (which must be left unchanged).
- Budget tests for 30 lines: Grid path ≤ 90 overhead actions (≤ 60 continuous); Timeline Live-Cut path within the same bounds.
- Focus test: re-listen while the editor is focused leaves editor text and cursor unchanged.

**Exit criteria:** All tests pass. Docs are updated. The Status Board is updated.

**Out of scope:** Karaoke syllable timing (Frozen), spectrogram improvements, automatic speech alignment.

---

### G4 — `.takari` Project v1

**Goal:** Work is saved as a `.takari` project that persists studio state (media links, markers, reference track for G5, view state) without losing a single byte of the subtitle script. Direct ASS Mode keeps working unchanged.

**Background:** The design exploration is in `refs/audits/2026-12-29/10-rfc-takari-project-format.md` (local-only). **It is input, not specification.** This gate overrides it where they differ:
- The RFC puts `QJsonDocument` inside `src/core/`, which violates the pure-core rule. **Overridden.**
- The RFC v1 includes Bezier curves, the FX stack, and packaging. **Deferred** to the Parking Lot.

**Architecture decisions for v1:**
1. **`AssDocument` stays the in-memory editing model.** The project wraps it. No new editing model.
2. **Pure model in core, I/O in Qt:**
   - `src/core/` holds the project data structures, validation, and the ASS embed/extract logic, with no JSON library;
   - JSON read/write uses `QJsonDocument` plus `QSaveFile` (atomic) in the Qt layer (`src/ui/models/` or `src/ui/app/`).
   - No new dependency. A new CMake target requires asking.
3. **Lossless embedding:** the script is stored as the exact serialized ASS, as `{ "bom": bool, "eol": "\r\n"|"\n", "lines": [...], "trailingNewline": bool }` for diffability. If the serializer can produce mixed line endings, store per-line EOLs or fall back to a single string. The invariant is `extract(project) == AssDocument serialization`, **byte for byte**.
4. **Dual mode:**

   | Mode | Entered via | `Ctrl+S` writes | Status bar |
   |---|---|---|---|
   | Project Mode | New, or opening a `.takari` | `.takari` | `PROJECT` |
   | Direct ASS Mode | Opening an `.ass`/`.ssa` | `.ass` | `DIRECT ASS` |

   *Save As Project* upgrades a Direct ASS session. *Export → .ass* from a project writes the embedded script unchanged.
5. **Schema v1 fields (minimum):**
   - `schemaVersion: 1` and the app version;
   - the embedded script;
   - media links (video/audio, relative + absolute path);
   - timeline markers;
   - reference tracks (an array, empty until G5);
   - view state (active row, timeline zoom/scroll);
   - unknown keys preserved on save.

**Tasks:**
1. Core model, embed/extract, and validation, with GTest.
2. Qt JSON I/O with atomic save, schema version check (refuse newer versions with a clear message), and corruption handling (error dialog, no crash, no partial write).
3. File menu, recent files, drag-and-drop, and window title support for `.takari`. Track mode and show it in the status bar.
4. Autosave/recovery writes `recovery.takari` in Project Mode and keeps the current behavior in Direct ASS Mode (`MainWindowFileIO::performAutosave()`).
5. Persist markers and media links. Reconnect media on open with a relink prompt if the path is missing.

**Acceptance tests:**
- `.ass → .takari → .ass` is byte-identical for **every** existing round-trip fixture in `tests/` (BOM, CRLF/LF, SSA, Unicode, 12k-line stress).
- Unknown keys survive load/save.
- A newer `schemaVersion` is refused gracefully. A truncated file is refused gracefully, and the original file on disk is untouched.
- Markers and media links survive save/close/open.
- A Direct ASS session is byte-identical to the current behavior.

**Exit criteria:** All tests pass. The schema is documented in `docs/` as implemented (field by field). Schema changes now require asking (rule 1.3).

**Out of scope:** Bezier/multi-point curves, non-destructive FX stack, `.takaripkg` bundling, migration of `{takari:kf:...}` metadata.

---

### G5 — Translate Loop

**Goal:** A translator works through an existing timed script at **≤ 1 overhead action per line**, always seeing the original, and **cannot** alter timing or styling by accident.

**Aegisub reference:** Translation Assistant (`refs/Aegisub-master/src/dialog_translation.cpp`; `tool/translation_assistant/commit` is bound to `Enter`).

**Current state:** `SubtitleTableModel` has a `translatorMode` flag (`src/ui/models/SubtitleTableModel.cpp`, from commit `3bb542c`). Inspect what it does before designing anything, and reuse it if it fits.

**Tasks:**
1. Reference track:
   - **Project Mode:** the original-language text is stored in `referenceTracks` (G4 schema), keyed by stable line identity.
   - **Direct ASS Mode:** use the Aegisub approach. Snapshot the originals when the session starts and show them read-only. Nothing extra is written into the `.ass`.
2. Translation editing:
   - `Enter` commits the text and moves to the next line;
   - only the `Text` field of the active event can change;
   - an option skips comment lines and empty lines.
3. The original line is visible next to the editor in both surface layouts. The re-listen command (G3) works here too.
4. Line identity survives insert, delete, sort, and undo. If identity is lost, warn the user. Never show the wrong original.

**Acceptance tests:**
- Translate 50 lines via injected keys: ≤ 50 overhead actions, and every field except `Text` is byte-identical to the input.
- Reference originals survive save/reopen in Project Mode.
- After sort and undo, the displayed original still matches its line.

**Exit criteria:** All tests pass. Docs are updated. The Status Board is updated.

**Out of scope:** Machine translation, glossary/termbase, spell checking.

---

### G6 — Golden Workflow E2E

**Goal:** Prove the whole primary-user workflow end to end, automatically and manually. This gate is the release bar that precedes any thawing of Frozen features.

**Tasks:**
1. A headless E2E test, using synthetic media generated at test time (no large binaries committed). It runs on a blank project:
   - transcribe 300 lines (G2);
   - time them (G3);
   - translate them (G5);
   - save the `.takari` file (G4);
   - export `.ass`;
   - softsub-mux an MKV, if the FFmpeg CLI is available (otherwise mark the step skipped, not passed).
2. Run the E2E twice, Grid-only and Timeline-only. Assert identical `.ass` output where the command sequences are identical, and assert every budget from §2.1.
3. **Manual:** the user subtitles a real 5-minute clip with Takari and with Aegisub and writes down every friction point. Each friction point becomes either a fix inside G2–G5 scope or a Parking Lot entry.

**Exit criteria:** E2E is green locally and in CI (`windows-ucrt64`, plus Linux and ASan where available). The user signs off on the manual friction list.

**After G6:** Phase 2 (G7–G12) starts. Frozen features that are not replaced by Phase 2 may be promoted one at a time through §6.

---

## Phase 2 — Look (G7–G12)

> [!IMPORTANT]
> The Phase 2 gates are written at **direction level**. Before a Phase 2 gate starts, the executor expands it to the full Phase 1 structure (adding "Current state" grounded in code at that time, detailed tasks, and budgets), and **the user approves the expansion**. Do not start coding a Phase 2 gate from this summary alone.

### Phase 2 architecture (applies to G7–G12)
- **Look model:** target-neutral data stored in `.takari` (schema v2, introduced in G8). It holds style presets, a per-line non-destructive effect stack, karaoke syllable timing, and position/transform data. `AssDocument` remains the compiled ASS representation.
- **Compilers:** `Look → .ass` (full fidelity) and `Look → .ytt` (approximation). Both live in pure `src/core/` (no Qt) and are deterministic, so the same input always produces the same bytes.
- **Capability declarations:** every effect, style property, and transform declares `{ass: Supported|Approximated|Unsupported, ytt: …}`. The UI shows the active target's capability on each control. Export runs a **pre-flight report** that lists every Approximated or Unsupported use, with line numbers.
- **Preview modes:** *ASS* (libass, exact) and *YouTube approximation* (the `.ytt` compiler output rendered back through the same pipeline). The YouTube approximation is labeled as an approximation: YouTube's own web and mobile players differ, and srv3/`.ytt` is undocumented and can change.
- **Direct ASS Mode:** Look features need Project Mode. Using one in Direct ASS Mode prompts the user to save as `.takari`; there is no silent comment-metadata smuggling.

### G7 — Target Model & Capability Guard
- **Goal:** the target concept and the capability guard exist end to end, and the `.ytt` exporter becomes a real compiler for basic looks.
- **Scope:**
  - an active-target switch (ASS / YTT) per project;
  - the capability registry;
  - a pre-flight report on export;
  - a `.ytt` compiler covering style pens (font from YouTube's safe list, colors, opacity, edge type), per-line position (`\pos` → `<wp ap/ah/av>`), inline pen changes, and ruby/furigana;
  - a mapping table from fonts to YouTube's safe list.
- **Current state to verify:** the `.ytt` export in `src/core/SubtitleFormats.cpp` emits style-level pens and `\an`-based window positions only.
- **Exit:** golden-file tests for `.ytt` output; pre-flight report tests; ASS output unchanged for existing fixtures.

### G8 — Look System (Presets + Effect Stack)
- **Goal:** one panel replaces Effect Controls and its keyframe UI. A user applies and tweaks looks with presets and sliders, non-destructively, per line or selection, while seeing per-target capability.
- **Scope:**
  - `.takari` schema v2 (migration from v1 tested);
  - a style/preset library;
  - a per-line effect stack (fade, color, border/shadow/glow, motion/position keyframes, sign presets);
  - compilation to both targets;
  - a library of built-in looks.
- **Replaces:** Effect Controls panels, the keyframe UI, and the sign/title presets (§3.2). Legacy removal follows D12.
- **Exit:** byte-identical compile tests per target; schema v1→v2 migration tests; G1 same-result rule holds (the panel uses the shared selection and dispatcher); G6 E2E still green.

### G9 — Karaoke Rebuild
- **Goal:** syllable timing is part of the G3 timing loop (same keys, same waveform), and karaoke *appearance* is a set of Look effects that compile to `\k`/`\kf`/`\ko` plus effect layers in `.ass`, and to slice-based karaoke in `.ytt`.
- **Scope:**
  - split a line into syllables (reuse the tested logic in `KaraokeEngine` where it fits);
  - tap or mark syllable boundaries within the timing loop;
  - karaoke looks (wipe, color sweep, pop, glow) with capability declarations;
  - `.ytt` slice compilation with a configurable slice granularity.
- **Replaces:** Karaoke Studio, the Tap UI, Fansub Karaoke FX, and the karaoke parts of the Audio & Sync Workbench.
- **Budget:** syllable timing for a line of N syllables needs ≤ N + 1 overhead actions (one per boundary plus commit). Verified by an injected-input test.
- **Exit:** compile tests for both targets; budget test; G6 E2E still green.

### G10 — Typesetting Rebuild
- **Goal:** on-video tools (move, rotate/origin, scale, clip) write into the Look model, show per-target capability, and use the shared selection.
- **Scope:**
  - the gizmo set needed for signs (position, move path, rotation + origin, scale, rectangular clip);
  - keyboard nudge;
  - snapping;
  - robust drag commit/cancel (one undo step per drag).
- **Replaces:** the legacy `VideoOverlayWidget` gizmos. Vector clip and 3D rotation stay Parked unless the expanded gate includes them.
- **Exit:** headless interaction tests (drag, nudge, cancel, undo); compile tests for both targets.

### G11 — Lua as Effect Engine
- **Goal:** the existing Automation 4 runtime keeps running Aegisub scripts (macros, `kara-templater`, `karaskel`) and also powers **custom effects** that plug into the G8 effect stack, with parameters exposed as sliders.
- **Scope:**
  - an effect-plugin contract (parameters, capability declaration, deterministic output);
  - running community Aegisub scripts from a minimal script manager;
  - a minimal script editor for authors (open, edit, run, see errors with tracebacks).
- **Replaces:** Lua Studio, the Visual Lua Builder (`VisualLuaRecipe`), and the Lua Library UI.
- **Exit:** all existing `test_automation` tests stay green; `kara-templater` runs on a reference karaoke script; effect-plugin compile tests for both targets.

### G12 — Look Golden E2E
- **Goal:** prove both Phase 2 users' workflows end to end.
- **MV `.ytt` workflow:**
  1. import lyrics from `.txt`;
  2. time the lines (G3);
  3. time the syllables (G9);
  4. apply a karaoke look and positions;
  5. pass pre-flight;
  6. export `.ytt` and compare it against golden files.
- **Fansub `.ass` workflow:**
  1. take a timed and translated script (G6);
  2. add an OP karaoke look and two typeset signs;
  3. export `.ass` and softsub-mux.
- **Manual:** the user builds one real MV `.ytt` and uploads it to YouTube. They check web and mobile playback and record the differences. Each difference becomes a fix inside G7–G11 scope or a known-limitation entry in the docs.
- **Exit:** both E2E tests are green in CI, and the user signs off.

---

## 5. Parking Lot (Ideas, Not Commitments)

Add entries freely. Do **not** implement them. The source documents for the existing entries are in `refs/audits/2026-12-29/` (local-only).

| Idea | Source |
|---|---|
| Persona profiles (Broadcast/Film, Fansub/Karaoke, Creator/YouTube) as defaults over one engine | `06-ux-subtitling-film-anime-youtube.md` |
| Target Compatibility Mode + capability guard for `.ytt` vs full ASS, pre-flight loss report | **Scheduled in G7** (`07-ux-typesetting-ass-vs-ytt.md`) |
| Split "Effects & FX" (non-coder) from "Lua Studio" (author IDE) | **Scheduled in G8/G11** (`08-ux-lua-author-vs-applier.md`) |
| Pre-flight degradation matrix, multi-target delivery packages | `09-ux-export-delivery.md` |
| `.takari` v2 extras: multi-point Bezier curves, `.takaripkg` bundle, `{takari:kf:...}` migration (the non-destructive FX stack itself is **scheduled in G8**) | `10-rfc-takari-project-format.md` |
| Vector clip / `\p1` drawing editor, 3D rotation gizmos | legacy `VideoOverlayWidget` (see G10) |
| Spell checker (ID/EN), Styling Assistant | previous roadmap |
| Preview playback resolution downscale (`Full / 1/2 / 1/4`) for 4K media on lower-spec hardware | G6 manual friction #1 |
| YouTube-style quick-add subtitle up to playhead (snap start to previous line end when gap `<= 2 × defaultDurationMs` / ~6 s, else default duration) | G6 manual friction #3 |
| High-zoom on-demand viewport STFT spectrogram rendering from `scrubPcm16` (replacing stretched 100 col/s bitmap tiles) | G6 manual friction #10b (see G3 out-of-scope) |
| Formatted typography icons/glyphs for `Bold` / `Italic` / `Underline` / `Strikethrough` toggles | G6 manual friction (input for **G8** Look System rebuild) |

---

## 6. Promotion Checklist (Frozen → Core, after G6 only)

A Frozen feature may be promoted when **all** of the following are true:
1. The user explicitly picks it as the next focus.
2. A short gate section (same structure as §4) is added to this file **before** coding starts, with the user's approval.
3. It uses the G1 selection model and command dispatcher, with no private selection state and no private shortcut handling.
4. It does not raise the overhead budget of any golden loop. The G6 E2E must stay green.
5. Its docs are rewritten from scratch to the guideline after it passes its gate.

---

## 7. Changing This Roadmap

- Only the user approves changes to §2 (decisions), §3 (tiers), and the gate order.
- The executor may fix factual errors in "Current state" (stale paths or symbols) and update §0. Every such edit goes in a `docs(roadmap): ...` commit that explains the change.
- Never delete a gate's history. When a gate closes, keep its section and mark it `DONE` in §0.

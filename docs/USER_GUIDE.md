# Takari User Guide

> Verified against `0efd6d7` (2026-12-31).

Takari is a native subtitle and karaoke editor supporting `.ass`/`.ssa` editing across timeline and subtitle grid views.

---

## 1. Quick Start & Workspaces

### Opening Files & Dual Mode (`PROJECT` vs. `DIRECT ASS`)
- **Drag & Drop** any Takari project (`.takari`), supported subtitle file (`.ass`, `.ssa`, `.srt`, `.vtt`, `.sbv`, `.sub`, `.lrc`, `.ttml`, `.dfxp`), or video/audio file (`.mkv`, `.mp4`, `.webm`, `.mov`, `.avi`, `.ts`, `.m2ts`, `.flv`, `.wmv`, `.mp3`, `.flac`, `.wav`, `.ogg`, `.opus`, `.m4a`, `.aac`, `.ac3`) directly onto the main window.
- Or use **File → Open Project / Subtitle...** (`Ctrl+O`) and **File → Open Video / Audio...** (`Ctrl+Shift+O`). The loaded video filename appears in both the Program Monitor header and window title.
- **Project Mode (`PROJECT` badge in status bar):** Entered on startup, **File → New Project** (`Ctrl+N`), opening a `.takari` file, **File → Save As Project (.takari)...**, or importing non-ASS subtitles. `Ctrl+S` writes a `.takari` project containing the lossless embedded ASS script, media links (reconnecting automatically on open, with a relink prompt if moved/missing), timeline markers, and view state (active row, playhead, timeline zoom/scroll). Use **File → Export → ASS Subtitle (.ass)...** to write the embedded script unchanged without leaving Project Mode. See [`docs/PROJECT_FORMAT.md`](PROJECT_FORMAT.md).
- **Direct ASS Mode (`DIRECT ASS` badge in status bar):** Entered when opening an `.ass` or `.ssa` file directly. `Ctrl+S` writes directly back to `.ass`/`.ssa` with byte-identical round-trip preservation. Use **File → Save As Project (.takari)...** to upgrade the session into a `.takari` project.
- Unsaved edits are automatically backed up for crash recovery (`recovery.takari` in Project Mode, `recovery.ass` in Direct ASS Mode) and offered for restore on next launch.

### Workspace Presets
Switch workspaces from the centered **Workspace Switcher** bar in the top toolbar, via **Window → Workspaces**, or with `Alt+Shift+1` through `Alt+Shift+5`:
1. **Subtitling** *(Default, `Alt+Shift+1`)* — Properties (left), Program Monitor (center), Subtitle Editor (right), and full-width side-by-side **Subtitle Grid** and **Timeline** across the bottom (both visible at once; you can still drag one dock onto the other to tab them manually).
2. **Typesetting** *(`Alt+Shift+2`)* — Enlarged Program Monitor with the **Visual Typesetting** tool rail expanded, stacked Properties and Subtitle Editor on the right, and tabbed **Timeline / Subtitle Grid** below.
3. **Audio & Sync** *(`Alt+Shift+3`)* — Program Monitor paired with the **Audio & Sync** dock (Waveform / Vocal Spectrogram / Hybrid Overlay stage plus `Dialogue Sync` and `Timed Unit Sync` tabs) tabbed alongside Subtitle Editor, and **Timeline / Subtitle Grid** below.
4. **Lua & FX** *(`Alt+Shift+4`)* — **Lua Library & Reactive Parameters** (left), **Program Monitor** with live non-destructive preview (center), **Lua Studio** (`Code Mode` editor + `Visual Builder` + Console on the right), and tabbed **Timeline / Subtitle Grid** below.
5. **Review & Export** *(`Alt+Shift+5`)* — **QC Auditor** dock (left), Program Monitor (center), **Export Hub** dock (right), and tabbed **Subtitle Grid / Timeline** below.

Each workspace remembers its custom dock sizes and visibility across sessions. A standalone dockable **Tools** panel (all 14 tools) is hidden by default and can be toggled from the **Window** menu. Use **Window → Reset Current Workspace Layout** to restore defaults, or press **`` ` `` / `~`** to maximize/restore the panel under the mouse cursor.

---

## 2. Keyboard Shortcuts

Takari enforces a **Strict Text Focus Guard**: while your cursor is inside a text box (Subtitle Editor, Grid Filter, SpinBox), single-letter shortcuts never hijack typing. Press **`Esc`** at any time to exit text input and return immediately to Timeline shortcut mode.

### Transcribe Loop (Keyboard-Only)
1. Start in either the **Subtitle Grid**, the **Timeline**, or both side-by-side. From an empty script, press **`Ctrl+I`** to insert the first line at the playhead and focus the Subtitle Editor.
2. Type dialogue text and press **`Enter`** (`grid/line/next/create`). On a middle line, Takari moves to the next line; on the last line, it appends a new line with `Start = previous End`, `End = previous End + default duration` (default 3000 ms, persisted in `timing/defaultDurationMs`), and the same Style.
3. Both the Subtitle Grid and the Timeline select and scroll to the new active line while focus stays in the Subtitle Editor. Press **`Shift+Enter`** to insert a hard line break (`\N`) without advancing. Undoing once (`Ctrl+Z`) reverts the line insertion separately from text edits.

### Timing Loop (Grid & Timeline)
- **Grid / Playhead Path:** Set Start with **`Ctrl+3`** (`time/snap/start_video`) and End with **`Ctrl+4`** (`time/snap/end_video`), then press **`G`** (or **`Ctrl+G`** while typing) to run `audio/commit`. On the last line, `audio/commit` creates the next line; when the next line exists with `End == 0` (untimed), it initializes `Start = previous End` and `End = previous End + default duration`; when the next line is already timed, its timing stays unchanged. Enable **Subtitle → Auto-Play Next Line on Commit** (`timing/autoPlayNextOnCommit`, off by default) to audition each newly active line automatically.
- **Timeline Live-Cut Path:** Stretch a clip across the speech segment, then use **`Q`** (`time/trim/start`), **`Ctrl+K`** (`edit/line/split/playhead`), and **`W`** (`time/trim/end`) at the playhead during playback.
- **Scene, Keyframe & Continuous Snapping:** Press **`Ctrl+5`** (`time/snap/scene`) to snap selected line(s) to surrounding video keyframes, **`Ctrl+6`** / **`Ctrl+7`** to snap Start/End to the nearest keyframe, and **`Ctrl+8`** / **`Ctrl+9`** (`time/continuous/start`, `time/continuous/end`) to adjoin adjacent lines.
- **Focus-Safe Re-Listen:** Press **`F3`** (Before Start), **`F4`** (Begin/Head), **`F5`** (Active Line), **`F6`** (End/Tail), **`F7`** (After End), or **`F8`** (Active Selection) at any time—including while typing in the Subtitle Editor—without losing text focus or cursor position.

### Translate Loop (Translation Mode)
1. Enable **Subtitle → Translation Mode (Lock Timing & Style)** or toggle **TL** in the Subtitle Grid header (`tool/translation_assistant/toggle`).
2. Takari displays the read-only **Original** reference box directly above the Subtitle Editor (visible in both Grid-only and Timeline-only layouts) and shows the `Original` column in the Subtitle Grid.
   - **Project Mode (`.takari`):** Original lines are snapshotted into `referenceTracks` (keyed by stable line identity) and persist across save/reopen.
   - **Direct ASS Mode (`.ass`/`.ssa`):** Original lines are snapshotted read-only in memory for the session; saving `.ass` writes no extra metadata.
3. Type the translation and press **`Enter`** (`tool/translation_assistant/commit`, ≤ 1 overhead action per line) to advance to the next translatable line while keeping editor focus (`Shift+Enter` still inserts `\N`). Use **Copy Original** (`tool/translation_assistant/insert_original`) to copy the active original line into the editor, and toggle **Skip comments/empty** (`translation/skipCommentsAndEmpty`, enabled by default) to skip comment and blank lines.
4. While Translation Mode is active, only the `Text` field can change: Grid non-`Text` columns, Editor timing/style/layer/actor/tag controls, Timeline clip drags/trims, and timing/structural commands are locked. Focus-safe re-listen (`F3`–`F8`) remains active without moving text focus.
5. Line-to-original mapping survives `insert`, `delete`, `sort`, and `undo`. If a line has no matched original (newly inserted or unresolved reference identity on reopen), Takari shows an inline warning and leaves the original blank rather than displaying another line's text.

### Typing-Safe Global Shortcuts (Work Even While Typing)
*(Applies to both profiles; sourced from `src/ui/app/KeymapRegistry.cpp` and `src/ui/app/MainWindowShortcuts.cpp`.)*

| Shortcut | Action |
| :--- | :--- |
| `Enter` *(in Subtitle Editor)* | Commit current subtitle and advance (`grid/line/next/create` in normal editing; `tool/translation_assistant/commit` in Translation Mode, keeps text focus) |
| `Shift+Enter` *(in Subtitle Editor)* | Insert ASS hard line break (`\N`) without advancing |
| `Ctrl+Enter` | Alias for `Enter` in the Subtitle Editor (`grid/line/next/create`, or `tool/translation_assistant/commit` in Translation Mode) |
| `Ctrl+G` | Commit timing and advance to next line (`audio/commit`, initializes untimed next line or creates at end) |
| `Ctrl+Space` | Play / Pause video without leaving the text box |
| `F3` / `F4` / `F5` / `F6` / `F7` | Re-listen: Play Before Start / Begin / Active Line / End / After End (1 key, preserves text focus) |
| `F8` | Re-listen: Play Active Selection (`audio/play/selection`, preserves text focus) |
| `Tab` / `Shift+Tab` | Jump to Next / Previous subtitle |
| `Ctrl+1` / `Ctrl+2` | Jump video playhead to active line Start / End |
| `Ctrl+3` / `Ctrl+4` | Snap active/selected line Start / End to current video frame (`time/snap/start_video`, `time/snap/end_video`) |
| `Ctrl+5` | Snap selected line(s) to surrounding video keyframes (`time/snap/scene`) |
| `Ctrl+6` / `Ctrl+7` | Snap active line Start / End to nearest keyframe (`time/snap/start_keyframe`, `time/snap/end_keyframe`) |
| `Ctrl+8` / `Ctrl+9` | Make times continuous: Change Start to previous End / Change End to next Start (`time/continuous/start`, `time/continuous/end`) |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save As |
| `Ctrl+Z` / `Ctrl+Shift+Z` (`Ctrl+Y`) | Undo / Redo (routed to global document undo stack) |
| `Ctrl+Shift+P` / `F1` | Open Command Palette |
| `Esc` | Exit text input (or cancel active timeline drag / exit Karaoke Tap Mode) |

### Keymap Profiles (**Edit → Keymap Profile**)
Choose between **Premiere Pro (Default)** and **Aegisub Classic** (`src/ui/app/KeymapRegistry.cpp`):

| Key | Premiere Pro (Default) | Aegisub Classic |
| :--- | :--- | :--- |
| `S` | Toggle Magnetic Snapping | Play active selection (`F8` also works in both profiles) |
| `Alt+S` / `Shift+N` | *(unbound)* | Toggle Magnetic Snapping |
| `Q` | Live Trim Start & Cut Previous Overlap | Play audio before start (`F3` also works in both profiles) |
| `W` | Live Trim End (discard right tail) | Play audio after end (`F7` also works in both profiles) |
| `G` | Commit timing & advance to next line (`audio/commit`, `Ctrl+G` while typing) | Commit timing & advance to next line (`audio/commit`, `Ctrl+G` while typing) |
| `[` / `]` | Live Trim Start / Live Trim End | Live Trim Start / Live Trim End |

### Playback, Shuttle & Navigation (Outside Text Input)
| Shortcut | Action |
| :--- | :--- |
| `Space` | Play / Pause (resets shuttle speed to 1.0x) |
| `J` / `K` / `L` | Reverse shuttle / Stop / Forward shuttle (repeated taps step speed) |
| `K+J` / `K+L` or `Shift+J` / `Shift+L` | Slow reverse / slow forward shuttle |
| `Left` / `Right` | Step Back / Forward 1 video frame |
| `Shift+Left` / `Shift+Right` | Step Back / Forward 5 video frames |
| `Ctrl+Left` / `Ctrl+Right` | Jump to Previous / Next video keyframe |
| `Up` / `Down` | Jump to Previous / Next edit point *(when Grid is not focused)* |
| `Home` / `End` | Go to Start / End of sequence |
| `I` / `O` / `Alt+X` | Set Loop In / Set Loop Out / Clear Loop range |
| `Shift+I` / `Shift+O` | Jump to Loop In / Loop Out |
| `Shift+S` | Toggle Audio Scrubbing (hear audio grains while dragging playhead or stepping frames) |

### Live-Cut, Editing & Markers
| Shortcut | Action |
| :--- | :--- |
| `Ctrl+K` / `Ctrl+Shift+K` | Split pinned track (if a track header is pinned) or targeted (`[T]`) unlocked tracks at playhead / Split all unlocked tracks at playhead |
| `Q` or `[` | Trim Start to playhead (and trim overlapping predecessor) |
| `W` or `]` | Trim End to playhead (discard tail) |
| `Ctrl+I` / `Ctrl+Shift+I` | Insert Subtitle at Playhead / Insert After Selected |
| `Ctrl+D` | Duplicate selected line(s) |
| `Del` / `;` / `Backspace` | Delete selected line(s) *(Backspace also undoes tap in Karaoke Mode or deletes selected marker)* |
| `Shift+Del` / `'` | Ripple Delete selected line(s) |
| `Shift+E` | Toggle Comment / Dialogue (Enable/Disable clip) |
| `Alt+Left` / `Alt+Right` | Nudge selected line(s) left/right by 1 frame |
| `Shift+Alt+Left` / `Shift+Alt+Right` | Nudge selected line(s) left/right by 5 frames |
| `Alt+Up` / `Alt+Down` | Move selected line(s) to Layer Up / Layer Down |
| `Ctrl+J` | Join selected lines (`\N`) |
| `D` | Select clip under playhead |
| `Enter` / `F2` | Focus Subtitle Editor for active line |
| `Ctrl+A` / `Ctrl+Shift+A` | Select All / Deselect All lines |
| `Ctrl+F` / `Ctrl+H` | Focus Subtitle Grid Filter / Open Find & Replace |
| `Ctrl+Shift+T` | Open Shift Times dialog |
| `Ctrl+Shift+P` / `F1` | Open Command Palette |
| `Alt+Shift+1`..`5` | Switch Workspace Preset (`Subtitling`, `Typesetting`, `Audio & Sync`, `Lua & FX`, `Review & Export`) |
| `` ` `` / `~` | Maximize / Restore panel under mouse cursor |
| `M` | Add Timeline Marker *(dedicated to markers — never collides with Karaoke Tap)* |
| `T` / `Shift+T` | Tap Next Karaoke Syllable / Finalize Karaoke Line |
| `Shift+M` / `Ctrl+Shift+M` | Jump to Next / Previous Marker |
| `Ctrl+Alt+M` / `Ctrl+Alt+Shift+M` | Delete Marker at Playhead / Clear All Markers |

### Timeline, Visual Tools & Zoom
*(Applies to both profiles; sourced from `src/ui/app/KeymapRegistry.cpp` and `src/ui/app/AppTool.hpp`.)*

| Shortcut | Action |
| :--- | :--- |
| `V` / `A` / `Shift+A` / `B` / `N` / `C` / `U` / `H` / `Z` | Select / Track Select Forward / Track Select Backward / Ripple Edit / Rolling Edit / Razor / Slide / Hand / Zoom |
| `P` / `Y` / `R` / `Shift+C` / `E` | Visual Position & Move / Visual Scale / Visual Rotate & Origin / Visual Rect Clip / Visual Eyedropper |
| `=` (`+`) / `-` / `\` | Zoom In / Zoom Out / Zoom to Fit |
| `Alt+Wheel` | Horizontal zoom anchored under mouse cursor *(over Track Header: resize track height)* |
| `Wheel` / `Shift+Wheel` | Horizontal pan / 3x fast pan *(over A1 or Track Header: resize audio lane height)* |
| `Ctrl+Wheel` | Vertical track scroll |

### Visual Typesetting Keyboard Nudge
When any Visual Typesetting tool is active in the Program Monitor (and not typing):
- `Ctrl+Up` / `Ctrl+Down`: Nudge `\pos` vertically by **1 px** (script PlayRes units).
- `Ctrl+Shift+Arrows`: Nudge `\pos` in any direction by **5 px**.

---

## 3. Timeline & Audio Waveform Editing

- **Multi-Layer & Overlap Sub-Lanes**: Subtitles are organized by ASS `Layer`. Overlapping clips on the same ASS layer automatically expand into clean non-overlapping visual sub-lanes without altering their ASS layer numbers.
- **Track Headers**: Click a track label (`S1 L0`, `S2 L1`, …) to pin **Follow** and `Ctrl+K` exclusively to that track (click again to clear the pin), toggle `[S]` Solo, `[M]` Mute, `[L]` Lock/Sync-Lock, `[T]` Target (for `Ctrl+K`), `[V]` Visibility (hover any toggle for its tooltip), add empty tracks, or right-click to select all clips on a layer or delete empty tracks.
- **Snapping & Playhead Scrubbing**: Dragging the playhead on the ruler, `V1`, or `A1` scrubs smoothly without snapping by default; hold `Shift` while scrubbing to snap the playhead to clip edges, markers, and keyframes. While dragging clips or markers, hold `Shift` to temporarily invert the **Snap** (`S`) toggle.
- **Timeline Tool Strip & Tools Panel**: The Timeline header includes a 9-tool strip (secondary trim tools collapse into a menu at narrow widths), and **Window → Tools** opens a dockable 14-tool palette covering both timeline and visual tools:
  - **Select (`V`)**: Move clips across time and ASS layers, trim single or multi-selected clip edges, `Alt+Drag` to duplicate (leaves a dashed ghost outline at the source position with a `+` badge on the copy), or drag empty subtitle space for marquee multi-selection.
  - **Track Select Forward (`A`) & Track Select Backward (`Shift+A`)**: Click a clip to select it and all downstream (`A`) or upstream (`Shift+A`) clips across unlocked tracks (`Shift+Click` restricts to a single layer; `Alt+Click` temporarily flips direction).
  - **Ripple Edit (`B`)**: Drag a clip edge to trim it while automatically shifting downstream unlocked clips without gaps or overlaps (yellow preview + live delta HUD).
  - **Rolling Edit (`N`)**: Drag the shared boundary between two adjacent subtitles simultaneously without introducing gaps.
  - **Razor (`C`)**: Click any clip to split it (`Shift+Click` slices all unlocked tracks at the clicked time).
  - **Slide (`U`)**: Move a clip left/right while automatically trimming the preceding clip's end and following clip's start to compensate.
  - **Hand (`H`)** & **Zoom (`Z`)**: Pan (`Middle-Click` also pans anytime) or cursor-anchored click-zoom (`Alt+Click` zooms out, click-and-drag zooms marquee region to fit).
- **Audio Track (`A1`) & Audio Scrubbing**: Click **Spectrum** to toggle PCM Waveform vs. 64-bin FFT Spectrogram. Click **Audio Scrub** (or press `Shift+S` / **Playback → Audio Scrubbing While Dragging**) to hear short audio grains while dragging the playhead or stepping frames. Clicking/dragging empty `V1` or `A1` space scrubs the playhead directly.
- **Context Menus**: Right-click subtitle clips (Split, Duplicate, Comment, Assign Style, Delete, Ripple Delete), empty subtitle lanes (Insert Subtitle Here, Add Track), track headers, ruler/markers, or `A1`/`V1` lanes.
- **Zoom Scroll Bar**: Drag the bottom center bar to pan, drag the left/right circular handles to zoom anchored to the opposite edge (all the way out to 100% of total video/audio duration), or double-click to Zoom to Fit.
- **Follow Mode**: Enable **Follow** in the Timeline header (or **Sequence → Selection Follows Playhead**) to auto-select clips under the playhead during playback or scrubbing. Click any subtitle track header to follow only that layer (`Follow L0`), or click it again to return to consistent default Follow.
- **Clip Collision Mode**: Use **Sequence → Clip Collision Behavior** to toggle whether dragging a subtitle onto another subtitle moves the colliding clip to a free track (**Non-Destructive**) or trims/splits/overwrites the colliding clip (**Premiere Style**).
- **Markers**: Drop markers with `M`, drag markers on the ruler, right-click to rename/delete, or use **Markers → Split Selected Clip at Markers** to slice a long dialogue block in one shot.

---

## 4. On-Video Visual Typesetting Gizmos

Click **Visual** in the Program Monitor header (or switch to the **Typesetting** workspace) to reveal the interactive overlay toolbar directly over the video frame:

- **Pos / Move**: Drag the anchor crosshair to set `\pos(x,y)` (hold `Shift` to lock horizontal/vertical axis). Click **`\pos ↔ \move`** to convert between static position and a two-point `\move(x1,y1,x2,y2)` motion path with draggable Start/End handles.
- **Scale**: Drag horizontal, vertical, or corner handles to adjust `\fscx` and `\fscy` live.
- **Rot / Org**: Drag the circular rotation ring for `\frz` and drag the triangular pivot handle to move the rotation origin `\org(x,y)`.
- **Clip**: Drag a 4-corner rectangular `\clip` mask directly on the video. Use **Invert** to toggle `\clip` ↔ `\iclip` and **Clear Clip** to remove it.
- **Pick Color (Eyedropper)**: Select target channel (`→ Fill (\1c)`, `→ Outline (\3c)`, or `→ Shadow (\4c)`) and click anywhere on the video frame to sample RGB pixels directly into the active subtitle.
- **Safe**: Toggles broadcast **Action Safe (90%)** and **Title Safe (80%)** guide frames.

All visual gizmo drags preview live in `libmpv`/`libass`, support **persistent multi-clip selection** (relative `\pos`, `\fscx`/`\fscy`, `\frz`, and Eyedropper color sampling across all selected lines), reject off-handle clicks, cancel cleanly on `Esc`, and commit as a single undoable step on release.

### Effect Controls, Enter-to-Apply & Keyframe Interpolation
- **Persistent Multi-Clip Typesetting**: Selecting multiple subtitles stays persistent across style, typography, color, position, scale, rotation, animation, and keyframe edits. Mixed values display `"—"` or an amber mixed indicator without clobbering untouched axes.
- **Enter-to-Apply Direct Typing**: Drag any numeric field horizontally to scrub live, or click to type an exact value — typed edits apply **only when you press `Enter`** (`Esc` or clicking away cancels without mutating the script).
- **Keyframes & Interpolation**: Expand **Keyframes & Interpolation** in Effect Controls to animate Scale, Rotation, 3D Tilt, Opacity, Font Size, Border, Shadow, Blur, or Position across a clip's duration. Drag diamond keyframes on the track strip, choose an interpolation curve (`Linear`, `Ease In`, `Ease Out`, `Ease In-Out`, `Hold`, `Overshoot`, or `Custom Accel`) with a live curve preview, and Takari compiles directly to standard ASS `\t(...)` / `\move(...)` tags with lossless round-trip metadata.

---

## 5. Audio & Sync Workbench & Lua Automation

Switch to the **Audio & Sync** workspace to access audio-first timing across dialogue, word-level captions, and karaoke:

### Shared Audio Focus Stage
- Switch visual modes between **Hybrid Overlay** (waveform over 64-bin vocal-band FFT spectrogram), **Waveform**, and **Vocal Spectrogram**; adjust vertical gain, spectrogram colormap, dB gain/floor, or zoom (`Alt+Wheel`).
- Drag **Green (Start)** and **Red (End)** line handles with video keyframe snapping (magenta ticks), adjacent-line ghosts, VAD speech shading, and vocal onset guides.
- Use RAM PCM bounded audition buttons (**Pre**, **Head**, **Play / Loop**, **Tail**, **Post**), playback speed (`1.0x` / `0.75x` / `0.5x`), and monitoring-only **Vocal EQ** (band-pass filter).

### Workbench Tabs
1. **Dialogue Sync**: Snap Start/End to Keyframe, Lead-In / Lead-Out, Close Gap, **Snap to Speech (VAD)**, **2-Point Linear Drift Sync**, and **Commit & Next**.
2. **Timed Unit Sync (`Words | Syllables`)**:
   - Switch between **Words** (auto word split) and **Syllables** (auto syllabify), and select **Tap** (`T`), **Hold-to-Sing** (releasing `T` inserts a silent `{\k}` blank), or **Punch-In** (re-tap a single unit without erasing later timing).
   - Direct manipulation on dividers and chips: `Shift+Drag` ripples downstream dividers, `Alt+Click` splits inline, `Ctrl+Click` merges, and Middle-click auditions a single unit.
   - Includes **Onset Pre-Split**, **Clone Chorus...**, **Kanji Timer...**, **Kara-Templater**, and a button to open the **Lua & FX** workspace.

### Lua & FX Workspace (**Window → Workspaces → Lua & FX** or **Subtitle → Lua Studio & Automation...**)
- Hosts **Lua Library & Reactive Parameters** (`takari.params()` controls, **Live Preview**, **Apply**, **Revert FX** via `takari-lua:<id>`) alongside **Lua Studio** (`Code Mode` editor, `Visual Builder`, and diagnostics console).
- **Audio-Reactive Lua API**: Scripts can query `takari.audio.rms(ms)`, `takari.audio.band(ms, "bass"|"mid"|"high"|"vocal")`, and `takari.audio.onsets(start_ms, end_ms)`.
- **Aegisub Automation 4 API**: Supports `subs` userdata (`append`, `insert`, `delete`, `deleterange`, `script_resolution`), `aegisub.register_macro`, `aegisub.register_filter`, `aegisub.text_extents`, `aegisub.dialog.display`, `aegisub.frame_from_ms`/`ms_from_frame`, `aegisub.keyframes`, `aegisub.parse_karaoke_data` (including `\kt`), `aegisub.re`, `unicode`, `utils`, `karaskel.lua`, and bundled `kara-templater.lua`.

---

## 6. Importing, QC, Tools & Exporting

### Importing & Opening Subtitles
- **Direct Open (`Ctrl+O`) & Drag-and-Drop**: Open `.takari` projects, native `.ass`/`.ssa` files (Direct ASS Mode, lossless round-trip), or `.srt`, `.vtt` (WebVTT), `.sbv` (YouTube SubViewer), `.sub` (MicroDVD), `.lrc` (Standard & Enhanced Karaoke Lyrics), and `.ttml`/`.dfxp` directly. Non-ASS formats import safely into an unsaved Project Mode session so the original source file is never overwritten.
- **Extract from MKV / MP4**: **File → Import → Extract Subtitle from Video (.mkv / .mp4)...** (or via Export Hub) probes embedded ASS, SSA, SRT, and WebVTT tracks via FFmpeg and loads the chosen track directly into the editor.
- **Plain Text**: Import line-by-line `.txt` lyrics/transcripts via **File → Import**.

### Script Maintenance & QC
- **Style Manager** (**Subtitle → Style Manager...**): Create, duplicate, edit, and delete `[V4+ Styles]` definitions.
- **Script Properties & Resample** (**File → Script Properties & Resample...**): Edit `PlayResX`/`PlayResY` and resample coordinates, fonts, and borders proportionally.
- **Timing Tools** (**Subtitle → Shift Times...** / **Timing Post-Processor...**): Shift all or selected lines by milliseconds or video frames, or run the 3-stage Timing Post-Processor (Lead-in/out, Close Gaps, Keyframe Snapping).
- **Selection, Clipboard & Inspection** (**Subtitle** menu): **Select Lines...**, **Paste Lines Over...**, **Fonts Collector...**, **Attachments...**, **View Raw ASS Source...**, and **Script Statistics...**.
- **QC Auditor** (**Review & Export** workspace): Scans for errors and warnings (CPS, overlaps, invalid durations, missing styles) with click-to-jump navigation and **Auto-Clean**.

### Exporting
Available from **File → Export** or the **Export Hub** panel in the **Review & Export** workspace:
- **Native `.ass`** (lossless)
- **YouTube Stylish (`.ytt` / `.srv3`)** — TimedText v3 XML preserving style colors, outlines, alignment, and karaoke timing.
- **SubRip (`.srt`)**, **WebVTT (`.vtt`)**, **YouTube SubViewer (`.sbv`)**, **Synchronized/Enhanced Lyrics (`.lrc`)**, **TTML / DFXP (`.ttml`)**, and **Plain Text (`.txt`)**.
- **Render Hardsub / Mux MKV Video (FFmpeg)**: Opens the built-in Video Export dialog supporting:
  - **Hardsub Burn-In**: Burns styled ASS/karaoke into MP4/MKV via FFmpeg `ass` filter with configurable video codec, CRF quality, encoder preset, and audio mode.
  - **Lossless Softsub MKV Mux**: Muxes your `.ass` script into a `.mkv` container without re-encoding video/audio, with track language, title, default flag, and option to preserve existing subtitle tracks.

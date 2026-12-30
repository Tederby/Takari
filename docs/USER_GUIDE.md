# Takari User Guide

> **Verification pending:** this document predates [DOCS_GUIDELINE.md](DOCS_GUIDELINE.md) and has not had a full verification pass against the code yet (tracked as ROADMAP G0, task 5). Treat its claims as unverified until a grounding stamp replaces this note.

Takari is a native subtitle and karaoke editor that combines full Aegisub `.ass`/`.ssa` fidelity with an Adobe Premiere Pro-inspired Non-Linear Editor (NLE) workflow.

---

## 1. Quick Start & Workspaces

### Opening Files
- **Drag & Drop** any supported subtitle file (`.ass`, `.ssa`, `.srt`, `.vtt`, `.sbv`, `.sub`, `.lrc`, `.ttml`, `.dfxp`) or video/audio file (`.mkv`, `.mp4`, `.webm`, `.mov`, `.avi`, `.ts`, `.m2ts`, `.flv`, `.wmv`, `.mp3`, `.flac`, `.wav`, `.ogg`, `.opus`, `.m4a`, `.aac`, `.ac3`) directly onto the main window.
- Or use **File → Open Subtitle...** (`Ctrl+O`) and **File → Open Video / Audio...** (`Ctrl+Shift+O`). The loaded video filename appears in both the Program Monitor header and window title.
- Unsaved edits are automatically backed up for crash recovery and offered for restore on next launch.

### Workspace Presets
Switch workspaces from the centered **Workspace Switcher** bar in the top toolbar or via **Window → Workspaces**:
1. **Subtitling** *(Default)* — Balanced layout for film, anime, and YouTube dialogue timing: Properties (left), Program Monitor (center), Subtitle Editor (right), and full-height tabbed **Timeline / Subtitle Grid** across the bottom.
2. **Audio & Sync** — Universal precision audio-first workspace combining a high-resolution **Waveform / Vocal Spectrogram / Hybrid Overlay** stage with 4 modes: **Dialogue Sync** (Aegisub Audio Box++, keyframe snapping, VAD snap-to-speech, 2-point linear drift), **Word Sync** (YouTube/Reels/Podcast word-by-word captions), **Syllable / Karaoke** (MV/OP-ED Tap / Hold-to-Sing / Punch-In, Onset Pre-Split, Chorus Rhythm Clone, Kanji/Furigana Timer), and **Quick FX (Lua)** with live non-destructive preview.
3. **Typesetting** — Enlarged Program Monitor with the **Visual Typesetting** toolbar automatically shown, paired with Properties + Subtitle Editor on the right and tabbed **Timeline / Subtitle Grid** below.
4. **Lua & FX** — Dedicated Dual-Mode Lua Automation & FX Studio workspace: **Lua Library & Reactive Parameters** (left), **Program Monitor** with live non-destructive preview (center), **Lua Studio** (`Code Mode` IDE + `Visual Builder` pipeline + Console on the right), and tabbed **Timeline / Subtitle Grid** below.
5. **Review & Export** — Dedicated finishing workspace combining the **QC Auditor** dock (left), **Export Hub** dock (right), and tabbed **Subtitle Grid / Timeline** below.

Each workspace remembers its custom dock sizes and visibility across sessions. Use **Window → Reset Current Workspace Layout** to restore defaults, or press **`` ` `` / `~`** to maximize/restore the panel currently under your mouse cursor.

---

## 2. Keyboard Shortcuts

Takari enforces a **Strict Text Focus Guard**: while your cursor is inside a text box (Subtitle Editor, Grid Filter, SpinBox), single-letter shortcuts never hijack typing. Press **`Esc`** at any time to exit text input and return immediately to Timeline shortcut mode.

### Typing-Safe Global Shortcuts (Work Even While Typing)
| Shortcut | Action |
| :--- | :--- |
| `Ctrl+Space` | Play / Pause video without leaving the text box |
| `Ctrl+Enter` | Commit current subtitle and jump to next line (keeps text focus) |
| `Tab` / `Shift+Tab` | Jump to Next / Previous subtitle |
| `Ctrl+1` / `Ctrl+2` | Jump video playhead to active line Start / End |
| `Ctrl+3` / `Ctrl+4` | Snap active line Start / End to current video frame |
| `Ctrl+Z` / `Ctrl+Shift+Z` (`Ctrl+Y`) | Undo / Redo (routed to global document undo stack) |
| `Esc` | Exit text input (or cancel active timeline drag / exit Karaoke Tap Mode) |

### Keymap Profiles (**Edit → Keymap Profile**)
Choose between **Premiere Pro (Default)** and **Aegisub Classic** depending on your muscle memory:

| Key | Premiere Pro (Default) | Aegisub Classic |
| :--- | :--- | :--- |
| `S` | Toggle Magnetic Snapping | Play active selection |
| `Q` | Live Trim Start & Cut Previous Overlap | Play audio before start |
| `W` | Live Trim End (discard right tail) | Play audio after end |
| `G` | *(unbound)* | Commit & advance to next line |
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
| `Ctrl+K` / `Ctrl+Shift+K` | Split targeted (`[T]`) unlocked tracks at playhead (or followed/active clip) / Split all unlocked tracks at playhead |
| `Q` or `[` | Trim Start to playhead (and trim overlapping predecessor) |
| `W` or `]` | Trim End to playhead (discard tail) |
| `Ctrl+I` / `Ctrl+Shift+I` | Insert Subtitle at Playhead / Insert After Selected |
| `Ctrl+D` | Duplicate selected line(s) |
| `Del` / `Backspace` | Delete selected line(s) *(Backspace also undoes tap in Karaoke Mode or deletes selected marker)* |
| `Shift+Del` | Ripple Delete selected line(s) |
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
| `Ctrl+Shift+L` | Open LuaJIT Style & FX Scripts Studio |
| `M` | Add Timeline Marker *(always dedicated to markers — never collides with Karaoke Tap)* |
| `T` / `Shift+T` | Tap Next Karaoke Syllable / Finalize Karaoke Line |
| `Shift+M` / `Ctrl+Shift+M` | Jump to Next / Previous Marker |
| `Ctrl+Alt+M` / `Ctrl+Alt+Shift+M` | Delete Marker at Playhead / Clear All Markers |

### Timeline Tools & Zoom
| Shortcut | Action |
| :--- | :--- |
| `V` / `A` / `Shift+A` / `B` / `N` / `C` / `U` / `H` / `Z` | Select / Track Select Forward / Track Select Backward / Ripple Edit / Rolling Edit / Razor / Slide / Hand / Zoom |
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
- **Track Headers**: Click a track label (`S1 L0`, `S2 L1`, …) to pin **Follow** to that track (click again to reset to default), toggle `[T]` Target (for `Ctrl+K`), `[L]` Lock, `[V]` Visibility, add empty tracks, or right-click to select all clips on a layer or delete empty tracks.
- **Premiere Tool Palette**:
  - **Select (`V`)**: Move clips across time and ASS layers, trim single or multi-selected clip edges, `Alt+Drag` to duplicate, or drag empty subtitle space for marquee multi-selection.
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

## 5. Audio & Sync Workbench & Unified Lua FX

Switch to the **Audio & Sync** workspace to access precision audio-first timing across Film/Anime dialogue, YouTube/Reels word captions, and MV/OP-ED karaoke — with all procedural FX unified on top of Takari's LuaJIT Automation 4 engine:

### Shared Precision Audio Focus Stage
- Cycle visual modes between **Hybrid Overlay** (waveform over 64-bin vocal-band FFT spectrogram), **Waveform**, and **Vocal Spectrogram**; adjust vertical gain or zoom independently (`Alt+Wheel`).
- Drag **Green (Start)** and **Red (End)** line handles with magnetic video keyframe snapping (magenta ticks), adjacent-line ghosts, VAD speech shading, and vocal onset guides.
- Use instant RAM PCM bounded audition buttons (**Pre -500ms**, **Head +500ms**, **Play / Loop**, **Tail -500ms**, **Post +500ms**), playback speed (`1.0x` / `0.75x` / `0.5x`), and monitoring-only **Vocal EQ** (280Hz–3.6kHz band-pass) to hear consonants clearly over loud BGM.

### Timing Modes
1. **Dialogue Sync**: 1-click Snap Start/End to Keyframe, quick Lead-In (`-80ms`) / Lead-Out (`+120ms`), Close Gap, **Snap to Speech (VAD)**, **2-Point Linear Drift Sync** (constant offset + framerate/CD-vs-MV drift in 1 atomic undo), and **Commit & Next**.
2. **Word Sync (YouTube / Reels / Podcast)**: Single or batch **Auto-Word Split** (skipping already-timed lines), tap/hold/punch-in word timing, and 1-click jump to **Word Highlight FX**.
3. **Syllable / Karaoke (MV / OP-ED / Furigana)**:
   - Choose **Tap** (`T`), **Hold-to-Sing** (releasing `T` before a rest automatically inserts a silent `{\k}` blank), or **Punch-In** (re-tap a single syllable locally without erasing later timing).
   - Direct manipulation on dividers & chips: `Shift+Drag` ripples downstream dividers, `Alt+Click` splits inline, `Ctrl+Click` merges, and Middle-click auditions a single syllable.
   - **Onset Pre-Split** places initial dividers on detected vocal onsets; **Clone Chorus...** matches repeating chorus/verse lines (with audio cross-correlation shift & preview checklist); **Kanji Timer...** maps timed Kana/Romaji onto `kanji|furi` groups.

### Unified Quick FX (Lua) & Lua & FX Studio (`Ctrl+Shift+L`)
- **Quick FX (Lua)** tab inside **Audio & Sync** runs the exact same Lua Automation 4 recipes and user `.lua` scripts (`scripts/karaoke/`, `scripts/fx/`), complete with embedded reactive `takari.params()` sliders, **Live Preview** while dragging `\k` dividers, **Before/After** toggle, **Apply Selected / Style / All**, **Revert FX** (`takari-lua:<id>`), **Kara-Templater**, and **Customize in Lua & FX →**.
- **Audio-Reactive Lua API**: Scripts can query `takari.audio.rms(ms)`, `takari.audio.band(ms, "bass"|"mid"|"high"|"vocal")`, and `takari.audio.onsets(start_ms, end_ms)` to drive beat-reactive glow, scale, and particles automatically.
- **Full Aegisub Automation 4 Parity**: Supports `subs` userdata (`append`, `insert`, `delete`, `deleterange`, `script_resolution`), `aegisub.register_macro`, `aegisub.register_filter`, `aegisub.text_extents`, `aegisub.dialog.display`, `aegisub.frame_from_ms`/`ms_from_frame`, `aegisub.keyframes`, `aegisub.parse_karaoke_data` (including `\kt`), `aegisub.re`, `unicode`, `utils`, `karaskel.lua`, and official `kara-templater.lua`.

---

## 6. Importing, QC, Tools & Exporting

### Importing & Opening Subtitles
- **Direct Open (`Ctrl+O`) & Drag-and-Drop**: Open `.ass`, `.ssa`, `.srt`, `.vtt` (WebVTT), `.sbv` (YouTube SubViewer), `.sub` (MicroDVD), `.lrc` (Standard & Enhanced Karaoke Lyrics), and `.ttml`/`.dfxp` directly. Native `.ass`/`.ssa` files preserve lossless round-trip serialization; non-ASS formats auto-import safely as unsaved ASS documents so the original source file is never overwritten.
- **Extract from MKV / MP4**: **File → Import → Extract Subtitle from Video (.mkv / .mp4)...** (or via Export Hub) probes embedded ASS, SSA, SRT, and WebVTT tracks via FFmpeg and loads the chosen track directly into the editor.
- **Plain Text**: Import line-by-line `.txt` lyrics/transcripts via **File → Import**.

### Sequence Track Targeting, Collision Modes & Audio Scrubbing
- **Track-Targeted Follow**: Click any subtitle track header label (`S1 L0`, `S2 L1`, …) to pin **Follow** exclusively to that track (`Follow L0`). Click the same track header again to return to consistent default Follow (lowest non-hidden active track).
- **Premiere-Style `Ctrl+K` Track Targeting**: When **Follow** is off, `Ctrl+K` slices clips spanning the playhead across all Targeted (`[T]`) unlocked tracks.
- **Clip Collision Behavior** (**Sequence → Clip Collision Behavior**): Choose between **Move Colliding Clip to Another Track (Non-Destructive)** or **Overwrite & Trim Colliding Subtitles (Premiere Style)** when dragging clips into other clips.
- **Full-Duration Zoom & Smooth Audio Scrub (`Shift+S`)**: Zoom out (`Alt+Scroll`, `-`, `\`, or dragging the zoom scrollbar handles) smoothly all the way to 100% of total video/audio duration. Enable **Audio Scrub** for low-latency PCM grain playback while dragging the playhead or stepping frames (`Left`/`Right`).

### Script Maintenance & QC
- **Style Manager** (**Subtitle → Style Manager...**): Create, duplicate, edit, and delete `[V4+ Styles]` definitions.
- **Script Properties & Resample** (**File → Script Properties & Resample...**): Edit `PlayResX`/`PlayResY` and resample coordinates/fonts/borders proportionally.
- **Timing Tools** (**Subtitle → Shift Times...** / **Timing Post-Processor...**): Shift all or selected lines by milliseconds or video frames, or run the 3-stage Timing Post-Processor (Lead-in/out, Close Gaps, Keyframe Snapping).
- **QC Auditor** (**Review** workspace): Live scan for errors/warnings (CPS, overlaps, invalid durations, missing styles) with click-to-jump navigation and 1-click **Auto-Clean**.

### Exporting
Available from **File → Export** or the **Export Hub** panel in the **Review** workspace:
- **Native `.ass`** (lossless)
- **YouTube Stylish (`.ytt` / `.srv3`)** — TimedText v3 XML preserving style colors, outlines, alignment, and karaoke timing.
- **SubRip (`.srt`)**, **WebVTT (`.vtt`)**, **YouTube SubViewer (`.sbv`)**, **Synchronized/Enhanced Lyrics (`.lrc`)**, **TTML / DFXP (`.ttml`)**, and **Plain Text (`.txt`)**.
- **Render Hardsub / Mux MKV Video (FFmpeg)**: Opens the built-in Video Export dialog supporting:
  - **Hardsub Burn-In**: Burns styled ASS/karaoke into MP4/MKV via FFmpeg `ass` filter with configurable video codec, CRF quality, encoder preset, and audio mode.
  - **Lossless Softsub MKV Mux**: Muxes your `.ass` script into a `.mkv` container without re-encoding video/audio, with track language, title, default flag, and option to preserve existing subtitle tracks.

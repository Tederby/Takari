# Takari User Guide

Takari is a native subtitle and karaoke editor that combines full Aegisub `.ass`/`.ssa` fidelity with an Adobe Premiere Pro-inspired Non-Linear Editor (NLE) workflow.

---

## 1. Quick Start & Workspaces

### Opening Files
- **Drag & Drop** any `.ass`/`.ssa` script or video/audio file (`.mkv`, `.mp4`, `.webm`, `.mov`, `.avi`, `.ts`, `.m2ts`, `.flv`, `.wmv`, `.mp3`, `.flac`, `.wav`, `.ogg`, `.opus`, `.m4a`, `.aac`, `.ac3`) directly onto the main window.
- Or use **File → Open .ass/.ssa...** (`Ctrl+O`) and **File → Open Video / Audio...** (`Ctrl+Shift+O`).
- Unsaved edits are automatically backed up for crash recovery and offered for restore on next launch.

### Workspace Presets
Switch workspaces from the centered **Workspace Switcher** bar in the top toolbar or via **Window → Workspaces**:
1. **Subtitling** *(Default)* — Balanced layout for film, anime, and YouTube dialogue timing: Program Monitor, Effect Controls, Subtitle Editor (Clean Text + Raw ASS), Subtitle Grid, and Timeline.
2. **Typesetting** — Enlarged Program Monitor with the **Visual Typesetting** toolbar automatically shown, paired with Effect Controls and Raw ASS Editor for styling and sign positioning.
3. **Karaoke** — Activates the dockable **Karaoke Workbench** (Timing + Fansub FX tabs) alongside a tall Timeline audio lane for syllable tapping and OP/ED FX.
4. **Review** *(Review & Export)* — Dedicated finishing workspace combining the **QC Auditor** dock (left), **Export Hub** dock (right), and full-width Subtitle Grid.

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

### Live-Cut, Editing & Markers
| Shortcut | Action |
| :--- | :--- |
| `Ctrl+K` / `Ctrl+Shift+K` | Split active clip at playhead / Split all unlocked tracks at playhead |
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
| `M` | Add Timeline Marker *(or tap next syllable when Karaoke Tap Mode is active)* |
| `Shift+M` / `Ctrl+Shift+M` | Jump to Next / Previous Marker |
| `Ctrl+Alt+M` / `Ctrl+Alt+Shift+M` | Delete Marker at Playhead / Clear All Markers |

### Timeline Tools & Zoom
| Shortcut | Action |
| :--- | :--- |
| `V` / `A` / `N` / `C` / `H` / `Z` | Select / Track Select Forward / Rolling Edit / Razor / Hand / Zoom tool |
| `=` (`+`) / `-` / `\` | Zoom In / Zoom Out / Zoom to Fit |
| `Alt+Wheel` | Horizontal zoom anchored under mouse cursor |
| `Wheel` / `Shift+Wheel` | Horizontal scroll / 3x fast horizontal scroll |
| `Ctrl+Wheel` | Vertical track scroll (or resize track height when all tracks fit) |

### Visual Typesetting Keyboard Nudge
When any Visual Typesetting tool is active in the Program Monitor (and not typing):
- `Ctrl+Up` / `Ctrl+Down`: Nudge `\pos` vertically by **1 px** (script PlayRes units).
- `Ctrl+Shift+Arrows`: Nudge `\pos` in any direction by **5 px**.

---

## 3. Timeline & Audio Waveform Editing

- **Multi-Layer & Overlap Sub-Lanes**: Subtitles are organized by ASS `Layer`. Overlapping clips on the same ASS layer automatically expand into clean non-overlapping visual sub-lanes without altering their ASS layer numbers.
- **Track Headers**: Toggle track visibility, lock tracks against edits, target tracks, add empty tracks, or right-click to select all clips on a layer or delete empty tracks.
- **Premiere Tool Palette**:
  - **Select (`V`)**: Move clips, trim left/right edges, `Alt+Drag` to duplicate, or drag empty canvas for marquee multi-selection.
  - **Track Select Forward (`A`)**: Click a clip to select it and all downstream clips (`Shift` for single layer, `Alt` for backward).
  - **Rolling Edit (`N`)**: Drag the shared boundary between two adjacent subtitles simultaneously without introducing gaps.
  - **Razor (`C`)**: Click any clip to split it (`Shift+Click` slices all unlocked tracks at the clicked time).
  - **Hand (`H`)** & **Zoom (`Z`)**: Pan (`Middle-Click` also pans anytime) or cursor-anchored click-zoom (`Alt+Click` zooms out).
- **Audio Track (`A1`)**: Click **Spectrum** in the Timeline header to toggle between PCM Waveform and a 64-bin FFT Spectrogram. Drag the top edge of the audio lane to resize its height.
- **Zoom Scroll Bar**: Drag the bottom center bar to pan, drag the left/right circular handles to zoom anchored to the opposite edge, or double-click to Zoom to Fit.
- **Follow Mode**: Enable **Follow** in the Timeline header (or **Sequence → Selection Follows Playhead**) to auto-select clips under the playhead during playback or scrubbing.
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

All visual gizmo drags preview live in `libmpv`/`libass` and commit cleanly as a single undoable step on mouse release. For numeric fine-tuning, use **Effect Controls** (Typography, Appearance/Colors/Opacity/Edge/Blur, Transform & Anchor 3x3 numpad grid, and Animation/Fade/3D Tilt with drag-to-scrub spinboxes).

---

## 5. Karaoke Workbench & Non-Destructive FX Engine

Switch to the **Karaoke** workspace to open the **Karaoke Workbench** dock:

### Tab 1: Timing (1-Button Tap-to-Syllable)
1. Select a lyric line and click **Auto-Syllabify** (or edit custom `|` delimiters in the split box and apply).
2. Choose your tag type (`\kf` smooth sweep, `\k` instant fill, or `\ko` outline fill), optional latency offset (ms), and Start Anchor mode.
3. Start playback (`Space`) and tap **`M`** on each syllable beat. The **Syllable Strip** highlights progress and the **Zoomed Audio Waveform** frames only the active line so you can drag individual syllable dividers accurately.
4. Press **`Backspace`** (or `Ctrl+Z`) to undo the last tap, click any syllable chip to seek to it, and **Finalize** when done to commit and advance to the next lyric line.

### Tab 2: Fansub FX (Non-Destructive)
Generate multi-layer anime OP/ED effects from timed karaoke lines without losing your original timing:
- **Presets**: `Smooth Glow Sweep`, `Fansub Pop Bounce`, `Float Drift OP/ED`, `Neon Bloom Dual-Layer`, `Slide Cascade`, and `Clean Light Sweep` (YouTube/mobile friendly).
- **Customization**: Position slot (`Bottom Default`, `Top OP`, `Center Hero`), Base/Highlight/Glow colors, glow blur, pop scale %, fade in/out, and lead-in/out.
- **Safe Revert**: Generated lines are tagged with `Effect="takari-fx"` while your original timed lines are preserved as `Comment` lines with `Effect="karaoke"`. Click **Revert FX** at any time to strip generated FX and restore your original Dialogue lines verbatim.

---

## 6. Importing, QC, Tools & Exporting

### Importing
- **Native ASS/SSA**: Lossless open/save preserving `[Script Info]`, `[V4+ Styles]`, `[Aegisub Project Garbage]`, `[Fonts]`, `[Graphics]`, `[Aegisub Extradata]`, comments, and untouched tags.
- **Extract from MKV / MP4**: **File → Import → Extract Subtitle from Video (.mkv / .mp4)...** (or via Export Hub) probes embedded ASS, SSA, SRT, and WebVTT tracks via FFmpeg and loads the chosen track directly into the editor.
- **SRT & Plain Text**: Import `.srt` or line-by-line `.txt` lyrics/transcripts via **File → Import**.

### Script Maintenance & QC
- **Style Manager** (**Subtitle → Style Manager...**): Create, duplicate, edit, and delete `[V4+ Styles]` definitions.
- **Script Properties & Resample** (**File → Script Properties & Resample...**): Edit `PlayResX`/`PlayResY` and resample coordinates/fonts/borders proportionally.
- **Timing Tools** (**Subtitle → Shift Times...** / **Timing Post-Processor...**): Shift all or selected lines by milliseconds or video frames, or run the 3-stage Timing Post-Processor (Lead-in/out, Close Gaps, Keyframe Snapping).
- **QC Auditor** (**Review** workspace): Live scan for errors/warnings (CPS, overlaps, invalid durations, missing styles) with click-to-jump navigation and 1-click **Auto-Clean**.

### Exporting
Available from **File → Export** or the **Export Hub** panel in the **Review** workspace:
- **Native `.ass`** (lossless)
- **YouTube Stylish (`.ytt` / `.srv3`)** — TimedText v3 XML preserving style colors, outlines, alignment, and karaoke timing.
- **SubRip (`.srt`)**, **WebVTT (`.vtt`)**, and **Plain Text (`.txt`)**.
- **Render Hardsub / Mux MKV Video (FFmpeg)**: Opens the built-in Video Export dialog supporting:
  - **Hardsub Burn-In**: Burns styled ASS/karaoke into MP4/MKV via FFmpeg `ass` filter with configurable video codec, CRF quality, encoder preset, and audio mode.
  - **Lossless Softsub MKV Mux**: Muxes your `.ass` script into a `.mkv` container without re-encoding video/audio, with track language, title, default flag, and option to preserve existing subtitle tracks.

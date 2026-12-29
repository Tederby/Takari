# Takari — Audit Menyeluruh & Inventaris Lengkap Fitur Codebase

> **Baseline:** `HEAD e101859` (`main`)  
> **Cakupan:** Seluruh 80+ file di `src/core/`, `src/media/`, `src/automation/`, `src/main.cpp`, `src/ui/{app,models,widgets,panels,dialogs}/`, `resources/`, `CMakeLists.txt`, dan `tests/` (4 target test).  
> **Tujuan:** Memetakan **semua fitur yang ada saat ini secara rinci**, sekaligus membongkar seluruh **tabrakan (konflik shortcut/UX/logika)**, **bug diam-diam**, **fitur setengah jadi/dead code**, **ketidakkonsistenan antar-layer**, serta **celah pengujian (test blind spots)**.

---

## Ringkasan Eksekutif

| Area | Status Implementasi | Temuan Paling Kritis |
| :--- | :--- | :--- |
| **`src/core/`** (14 modul, murni C++20) | Matang (ASS/SSA lossless, TimelineOps, Karaoke + FX, TimingProcessor, Resample, QC, SRT/VTT/YTT/TXT, FrameTimeIndex) | Prefix collision tag 1-huruf (`\unknown42` → `\u`); `setTag` vs `findTagValue` mismatch; bug `rippleDeleteEvents` & `splitAllEventsAtTime`; `QcAnalyzer` miss overlap bersarang & `start==end`; SRT `sscanf` ms bug (`00:00:01,5` → 5ms). |
| **`src/media/`** (4 file) | Fungsional (`MpvVideoWidget`, `AudioWaveformExtractor`, `MkvSubtitleExtractor`), 1 placeholder | Waveform/spectrogram terpotong di **30 menit** (~115 MB RAM) & mengabaikan audio `start_time`; `MkvSubtitleExtractor` blokir GUI thread; `MpvVideoWidget` race tulis-sinkron vs `sub-reload` asinkron; `CMakeLists.txt` lupa link `aegicut_core` ke `aegicut_media`. |
| **`src/automation/`** (1 file) | **Placeholder total** (`luajitVersion()` saja) | `PkgConfig::LUAJIT` wajib di-link padahal belum ada runtime Automation 4 sama sekali. |
| **`src/ui/app/` & `models/`** | Lengkap (10 unit `MainWindow*`, `KeymapRegistry`, 4 Workspace, autosave/recovery, `QUndoStack`) | **`eventFilter` membajak ketikan di SEMUA `QDialog`/popup/floating dock**; `Ctrl+Z` undo karaoke **terbayangi** `undoAct`; `K+J/K+L` rusak oleh key auto-repeat; `AegisubClassic` pakai proxy row bukan source row; `QAction` shortcut menembus text input. |
| **`src/ui/panels/`** (11 modul) | Kaya fitur (Monitor, Timeline, EffectControls, Karaoke Studio, Raw ASS, Grid, QC, Export Hub) | **`RawAssEditorPanel` diam-diam membuang SEMUA edit pada baris `\k` (bahkan di mode Raw ASS!)**; Clean Text hapus tag tengah baris; EffectControls timpa `posX` dengan **`-4096.0`** saat multi-select mixed; phantom divider karaoke masih bisa di-drag di lane A1 Timeline; drag layer vertikal kacau jika ada overlap sub-lane. |
| **`src/ui/widgets/` & `dialogs/`** | Lengkap (`NleWidgets`, `VideoOverlayWidget`, 5 dialog produksi) | **`ScriptPropertiesDialog` rescaling diam-diam 5× / 3.75×** pada script tanpa `PlayRes`; `VideoOverlayWidget` merusak Undo stack jika ganti baris/tool saat drag + Eyedropper `grabFramebuffer()` tiap mousemove; `FindReplaceDialog` abaikan `Selected Lines Only` pada Find/Replace; `VideoExportDialog` default `_hardsub.mp4` + `copy` gagal untuk MKV FLAC/Opus. |
| **Tests (`tests/`)** | 28 GTest (`core`) + 19 QtTest (`ui_shell`) | **0% test** untuk `src/media/`, **0% test** untuk 4 dari 5 dialog (`StyleManager`, `TimingTools`, `FindReplace`, `ScriptProperties`), **0% test** untuk interaksi mouse `VideoOverlayWidget` & `NleWidgets`. |

---

# BAGIAN 1 — INVENTARIS RINCI SEMUA FITUR

## 1. Pure Core Engine (`src/core/` — Zero Qt/Media Dependencies)

1. **`AssColor` (`AssColor.{hpp,cpp}`):**
   - Struktur `{r, g, b, a}` dengan konvensi alpha ASS (`0x00` = opaque, `0xFF` = transparan).
   - `parse()`: format `&HAABBGGRR`, `&HBBGGRR&`, `H...`, dan desimal bertanda SSA v4.
   - Serializer: `toAssStyleString()` (`&HAABBGGRR`), `toAssOverrideColor()` (`&HBBGGRR&`), `toAssOverrideAlpha()` (`&HAA&`), `toCssHexRgb()` (`#RRGGBB`).
2. **`AssTime` (`AssTime.{hpp,cpp}`):**
   - Penyimpanan milidetik `int64_t` (di-clamp `>= 0`).
   - `parse()` (`H:MM:SS.frac`), `parseFlexible()` (`H:MM:SS.frac`, `MM:SS.frac`, `SS.frac`, pemisah `.` atau `,`), `toString()` (pembulatan ke centisecond `H:MM:SS.cc`), aritmetika `+`/`-` & `durationTo()`.
3. **`AssStyle` (`AssStyle.{hpp,cpp}`):**
   - 23 field standar V4+ (`Name`, `Fontname`, `Fontsize`, 4 warna, `Bold`/`Italic`/`Underline`/`StrikeOut`, `ScaleX`/`Y`, `Spacing`, `Angle`, `BorderStyle`, `Outline`, `Shadow`, `Alignment`, `MarginL/R/V`, `AlphaLevel`, `Encoding`).
   - Lossless `rawLine` saat `!dirty`; alias `TertiaryColour` → `OutlineColour`; sanitasi koma/newline pada `Name`/`Fontname` saat dirty.
4. **`AssEvent` (`AssEvent.{hpp,cpp}`):**
   - 6 tipe event (`Dialogue`, `Comment`, `Picture`, `Sound`, `Movie`, `Command`); field `layer`, `marked`, `start`, `end`, `style`, `actor`, `marginL/R/V`, `effect`, `text`.
   - Lossless `rawLine` saat `!dirty`; `visibleText()`, `charactersPerSecond()` (menghitung codepoint UTF-8, mengabaikan `\N/\n/\h`/spasi/tab), `richText()`.
5. **`AssDocument` (`AssDocument.{hpp,cpp}`):**
   - DOM lossless untuk `[Script Info]`, `[Aegisub Project Garbage]`, `[V4+ Styles]` / `[V4 Styles]`, `[Events]`, serta raw passthrough untuk `[Fonts]`, `[Graphics]`, `[Aegisub Extradata]`, dan section tak dikenal.
   - Mempertahankan UTF-8 BOM, `\r\n`/`\n`, trailing newline, komentar `;`/`!:`, preamble.
   - File I/O Windows-safe via `std::filesystem::path(std::u8string(...))`.
   - CRUD lengkap untuk metadata (`scriptInfo`, `projectGarbage`), styles (`add/set/rename/remove/duplicate/find`), dan events (`set/insert/remove`).
6. **`FrameTimeIndex` (`FrameTimeIndex.{hpp,cpp}`):**
   - Indeks timestamp frame display-order & keyframe (disortir & deduplikasi).
   - Deteksi VFR otomatis (minimal 4 frame; flagging VFR bila `>= 2` delta menyimpang `> 2 ms` dari median).
   - Lookup interval `[t_i, t_{i+1})`, stepping frame `stepFrameTimeMs()`, dan lompat keyframe `nearestKeyframeMs()`.
7. **`OverrideTag` (`OverrideTag.{hpp,cpp}`):**
   - Parser/serializer AST `{...}` yang mengenali 57 nama tag ASS (termasuk nested parenthesis `\t(...)`).
   - `plainText()` mengecualikan payload vector drawing `{\p1..N}` hingga `{\p0}`; `hasUnclosedBraces()`; `clearLeadingStyleOverrides()` (menjaga komentar dan `\k/\kf/\K/\ko/\kt`).
   - Helper bertipe (beroperasi pada **leading override block saja**): `\pos`, `\move` (4/6 arg), `\org`, `\clip`/`\iclip` (4-arg persegi), `\fscx`/`\fscy`, `\frz`/`\fr`, `\frx`/`\fry`, `\an`, `\fn`, `\fs`, `\b`, `\i`, `\u`, `\s`, `\fsp`, `\bord`, `\shad`, `\blur`, `\fad`, `\1c`/`\c`, `\2c`, `\3c`, `\4c`, `\alpha`, dan `defaultAnchorPosition()`.
8. **`KaraokeEngine` (`KaraokeEngine.{hpp,cpp}`):**
   - `autoSyllabify()`: pemecah suku kata Latin/Romaji/Indonesia (digraf & koda nasal `ng/ny/sy/kh`), Hiragana/Katakana (attaching yōon/sokuon/chōonpu), Kanji, mempertahankan `\N/\n/\h` dan tanda baca.
   - Pipe delimiter (`parsePipeSyllables` / `formatPipeSyllables`), `parseKaraokeSyllables`, `stripKaraokeTags`, `buildKaraokeAssText`.
   - State machine `KaraokeTapSession`: mode standar & Anchor-Start, `tap()` (dengan rewind saat tap mundur & guard 10ms), `undoTap`, `clearTaps`, `rewindToSyllable`, `finalize` (distribusi rata sisa suku kata), `shiftBoundariesMs`, `setBoundaryTime`.
9. **`KaraokeFxEngine` (`KaraokeFxEngine.{hpp,cpp}`):**
   - 6 preset Karaoke FX non-destruktif (`SmoothGlowSweep`, `FansubPopBounce`, `FloatDriftOpEd`, `NeonBloomDualLayer`, `SlideCascade`, `CleanLightSweep`) × 3 posisi (`BottomDefault`, `TopOp`, `CenterHero`).
   - Mengarsipkan baris sumber sebagai `Comment` (`Effect="karaoke"`) dan membuat baris `Dialogue` (`Effect="takari-fx"`); `revertKaraokeFx()` mengembalikan kondisi awal.
   - 6 preset Sign/Title Animation (`SmoothFade`, `PopIn`, `SlideUpFade`, `BlurReveal`, `GlowPulse`, `ZoomBreath`).
10. **`QcAnalyzer` (`QcAnalyzer.{hpp,cpp}`):**
    - 10 kategori QC (`UnclosedBrace`, `InvalidTiming`, `UndefinedStyle`, `EmptyDialogue`, `HighCps` >20, `TooShort` <700ms, `TooLong` >7000ms, `SameLayerOverlap`, `TooManyLines` >2, `OuterWhitespace`) dengan 3 severity (`Error`/`Warning`/`Info`), rata-rata & puncak CPS.
    - `applySafeQcCleanups()`: perbaikan durasi negatif (+1000ms), trim spasi luar, opsi hapus dialogue kosong.
11. **`ResampleEngine` (`ResampleEngine.{hpp,cpp}`):**
    - Resampling `PlayResX`/`PlayResY` untuk style (`fontSize`, `outline`, `shadow`, `spacing`, `marginL/R/V`) dan event (`marginL/R/V`, `\pos`, `\org`, `\move`, 4-arg `\clip`/`\iclip`, `\fs`, `\bord`, `\shad`, `\fsp`, `\blur`).
12. **`SubtitleFormats` (`SubtitleFormats.{hpp,cpp}`):**
    - Import: `.srt` (konversi `<i>/<b>/<u>`), `.txt` (baris per baris dengan durasi default 3000ms).
    - Export: `.srt`, `.vtt`, YouTube `.ytt`/`.srv3` (`<timedtext format="3">`, `<pen>` per style, `<ws>/<wp>` alignment `\an1..9`, `<s t="...">` progresif untuk karaoke), `.txt` (opsional timestamp).
13. **`TimelineOps` (`TimelineOps.{hpp,cpp}`):**
    - 12 operasi murni: `splitEventAtTime`, `trimStartToTime` (potong overlap pendahulu), `trimEndToTime`, `splitEventAtMarkers`, `splitAllEventsAtTime`, `nudgeEventByMs`, `changeEventLayer`, `rollingEditBoundary`, `rippleDeleteEvents`, `joinEvents`, `sortEventsByStart`, `computeOverlapSubLanes` (greedy interval partitioning).
14. **`TimingProcessor` (`TimingProcessor.{hpp,cpp}`):**
    - `applyShiftTimes()`: geser waktu per ms atau per frame (CFR/VFR via `FrameTimeIndex`, fallback 23.976 fps), cakupan `AllRows`/`SelectedRows`/`SelectionOnward`, target `Both`/`StartOnly`/`EndOnly`.
    - `applyTimingPostProcess()`: pipeline 3 tahap per layer ASS (1: Lead-in/out, 2: Close gaps dengan bias, 3: 4-threshold Keyframe snap).

---

## 2. Media, Automation, Entry Point & Build (`src/media/`, `src/automation/`, `src/main.cpp`, `resources/`, `CMakeLists.txt`)

- **`MpvVideoWidget` (`src/media/MpvVideoWidget.{hpp,cpp}`):**
  - `QOpenGLWidget` + `mpv_render_context` (OpenGL FBO rendering, `vo=libmpv`, `hr-seek=yes`, `embeddedfonts=yes`, `sub-ass=yes`, `sub-ass-override=no`, `keep-open=yes`).
  - 3 mode hwdec (`AutoCopy` default, `AutoSafe`, `Software`).
  - Observasi 7 properti mpv (`time-pos`, `duration`, `pause`, `width`, `height`, `container-fps`, `aid`) + enumerasi track audio.
  - Reload ASS live via `QTemporaryFile` (`takari_live_XXXXXX.ass`) + `sub-add`/`sub-reload`.
  - Transport: `seekMs` (exact), `stepFrames` (`frame-step` / `FrameTimeIndex` / `frame-back-step`), `setPlaybackSpeed` (0.25×–4.0×), `setVideoZoom` (-2.0..3.0 log2), `precisePositionMs()`.
  - Degradasi aman pada `QT_QPA_PLATFORM=offscreen`.
- **`AudioWaveformExtractor` (`src/media/AudioWaveformExtractor.{hpp,cpp}`):**
  - Thread latar FFmpeg (`std::thread` + `std::atomic<bool>`): decode & resample ke mono 16 kHz float, menghasilkan peak waveform 5ms (200 peaks/detik), spektrogram FFT radix-2 64-bin (50 kolom/detik, jendela Hann 512), indeks timestamp semua frame video & keyframe, daftar track audio, dan metadata font lampiran MKV.
- **`MkvSubtitleExtractor` (`src/media/MkvSubtitleExtractor.{hpp,cpp}`):**
  - Probe stream subtitle container MKV/MP4 (`ASS`, `SSA`, `SubRip`, `SRT`, `Text`, `WebVTT`, `MOV_TEXT`; menolak bitmap PGS/VobSub) dan ekstraksi ke `core::AssDocument` (urut ulang berdasarkan `ReadOrder`).
- **`MediaEnginePlaceholder.cpp` & `AutomationPlaceholder.cpp`:**
  - Stub fungsi versi (`libassVersion`, `libmpvClientApiVersion`, `avcodecVersion`, `luajitVersion`) tanpa header dan tidak pernah dipanggil.
- **`src/main.cpp`:**
  - `Qt::AA_UseDesktopOpenGL` + OpenGL 3.3 Compatibility `QSurfaceFormat` sebelum `QApplication`; matikan 5 animasi popup Qt; `std::setlocale(LC_NUMERIC, "C")`; buka argumen CLI `argv[1]`; jalankan `checkCrashRecovery()` bila tidak dibuka via CLI.
- **Resources (`resources/`):**
  - 27 ikon SVG monokrom (semua aktif terpakai), 1 ikon Win32 `.ico`, dan 2 file QSS (`takari_dark.qss` aktif; `premiere_dark.qss` fallback mati).
- **Build (`CMakeLists.txt`):**
  - 4 static lib (`aegicut_core`, `aegicut_media`, `aegicut_ui`, `aegicut_automation`), executable `Takari`, 4 test binary, warning ketat (`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wnon-virtual-dtor`), fallback `aegicut_libmpv` untuk MSYS2 UCRT64.

---

## 3. App Shell, Model & Undo (`src/ui/app/`, `src/ui/models/`)

- **MainWindow (10 Translation Units):**
  - **7 Dock Widgets** dengan `TakariDockTitleBar` zero-reflow: `Properties` (`EffectControlsPanel`), `Subtitle Grid` (`SubtitleGridPanel`), `Subtitle Editor` (`RawAssEditorPanel`), `Karaoke Studio` (`KaraokeWorkbenchPanel`), `QC Auditor` (`QcAuditorPanel`), `Export & Deliver` (`ExportHubPanel`), `Timeline` (`TimelinePanel`), ditambah central widget `ProgramMonitorPanel`.
  - **4 Workspace Preset** dengan persistensi `QSettings` per preset: `Subtitling` (default), `Typesetting`, `Karaoke`, `Review`.
  - **7 Menu Top-Level** (`File`, `Edit`, `Subtitle`, `Sequence`, `Markers`, `Playback`, `Window`) + **MainToolBar** (aksi dasar kiri, `WorkspaceSwitcherBar` tengah).
  - **Autosave & Crash Recovery:** setiap 60 detik via atomic `QSaveFile` (`recovery.ass` + `recovery.meta`).
  - **Drag-and-Drop:** menerima `.ass`/`.ssa` dan 17 ekstensi video/audio.
  - **Playback & Shuttle:** `J/K/L` (maju `1.0x/1.5x/2.0x`, lambat `0.5x`, mundur timer 40ms `-1x/-2x/-4x`), Loop In/Out, live ASS sync terdebounce 60ms (menyembunyikan layer yang di-hide dengan mengubahnya jadi `Comment` sementara sebelum kirim ke mpv).
  - **Selection & Follow Playhead:** sinkronisasi dua arah antar Grid, Timeline, EffectControls, RawAssEditor, ProgramMonitor/Overlay, dan Karaoke Studio; logika boundary-crossing agar Follow tidak melawan klik manual.
  - **KeymapRegistry:** 2 profil (`PremiereDefault`, `AegisubClassic`) + shortcut global aman-ketik (`Ctrl+Space`, `Ctrl+Enter`, `Ctrl+1..4`).
- **Models & Undo (`SubtitleTableModel`, `UndoCommands`):**
  - 9 kolom (`#`, `L`, `Start`, `End`, `Dur`, `Style`, `Actor`, `CPS`, `Text`), 3 mode tampilan tag (`Clean`, `Icon ◆`, `Raw`), edit inline dengan undo.
  - 4 tipe `QUndoCommand`: `EditEventCommand` (dengan 20 `EditMergeGroup` untuk coalescing), `InsertEventCommand`, `RemoveEventCommand`, `DocumentSnapshotCommand`.

---

## 4. Semua UI Panels, Custom Widgets & Dialogs (`src/ui/{panels,widgets,dialogs}/`)

- **Panels (`src/ui/panels/`):**
  1. **`ProgramMonitorPanel` + `MonitorScrubBar`:** Viewport stack (placeholder / live mpv) + `VideoOverlayWidget` di atasnya, Visual toolbar (`Off`, `Pos/Move`, `Scale`, `Rot/Org`, `Clip`, `Pick Color`, `Safe`), HUD badges (`speed`, `frame`, `fonts`, `loop`, `resolution`), mini scrub bar, editable timecode, transport `-5f/-1f/Play/+1f/+5f`, track audio combo, zoom combo (`Fit/50%/125%/150%/200%`).
  2. **`TimelinePanel` + `TimelineCanvas` + `TimelineInteraction` + `TimelineZoomScrollBar`:** Header (`Snap`, `Follow`, `Cut` menu, `Marker` menu, `Spectrum`, Zoom `-/+/Fit`), palet 6 tool vertikal (`V/A/N/C/H/Z`), multi-layer dengan overlap sub-lane otomatis, toggle header `[T]/[L]/[V]`, lane `V1` (keyframe) & `A1` (waveform/FFT resizable), marker interaktif, drag/trim/Alt-duplicate/Rolling Edit/Razor/Marquee/2D Pan, custom scrollbar horizontal & vertikal, context menu header & ruler.
  3. **`EffectControlsPanel` + `EffectControlsSections` + `ColorSwatchButton`:** Multi-clip banner, style dropdown + `Edit...`/`+Style`/`Reset`, 4 `CollapsibleSection` (`Typography`, `Appearance`, `Transform & Anchor` + grid `\an1..9`, `Animation, Fade & 3D` + 6 FX preset).
  4. **`KaraokeWorkbenchPanel` (`KaraokeSyllableStripWidget` + `KaraokeZoomedAudioWidget`):** Tab 1 `Timing` (Tap Mode, `\kf/\k/\ko`, Anchor, latency offset `-250..100ms`, zoomed audio waveform dengan divider draggable, strip suku kata scrollable, custom pipe split, `Tap/Undo/-20/+20/Clear/Strip/Finish`); Tab 2 `Fansub FX` (6 preset, 3 posisi, 3 warna, blur/pop/fade, `Apply to Line`/`Apply to All`/`Revert FX`).
  5. **`RawAssEditorPanel` (`AssSyntaxHighlighter`, `FixedBadgeLabel`):** Mode `Text` (Clean) & `Raw ASS`, Comment, Ref line toggle, `\N`, validator brace & CPS badge, metadata (`Layer`, `Start`, `End`, `Dur`, `Style`, `Actor`), banner proteksi karaoke.
  6. **`SubtitleGridPanel` (`SubtitleFilterProxyModel`):** Search teks/style/actor, filter style, filter kategori (`All/Dialogue/Comments/High CPS >18`), mode tag, context menu 11 aksi.
  7. **`QcReviewPanel` (`QcAuditorPanel`):** Summary badge, filter severity, daftar isu klik-lompat, tombol `Auto-Clean`, `Timing Polish...`, `Shift Times...`.
  8. **`ExportHubPanel`:** Ringkasan kesehatan script + tombol 1-klik export (`.ass`, `.ytt/.srv3`, `.srt`, `.vtt`, `.txt`, FFmpeg Video) & import (`.srt`, `.txt`, ekstrak MKV/MP4).
- **Custom Widgets (`src/ui/widgets/`):**
  - `NleWidgets`: `WorkspaceSwitcherBar`, `CollapsibleSection`, `ScrubDoubleSpinBox`, `ScrubSpinBox` (drag horizontal scrub + Shift halus + Ctrl kasar + klik ketik), `installWheelScrollGuard`.
  - `VideoOverlayWidget`: 6 mode gizmo on-video (`Off`, `PositionMove`, `Scale`, `RotateOrigin`, `RectClip`, `Eyedropper`), Safe Margins 90%/80%, pemetaan koordinat `PlayRes <-> videoRect` dengan zoom.
- **5 Dialog (`src/ui/dialogs/`):**
  - `StyleManagerDialog`: daftar style (`New/Duplicate/Delete`), `StylePreviewCanvas` checkerboard, editor properti lengkap.
  - `TimingToolsDialog`: Tab 1 `Shift Times` (ms/frame), Tab 2 `Timing Post-Processor` (3 preset + 3 tahap).
  - `FindReplaceDialog`: modeless, pilih field (`Text/Actor/Style/Effect`), `Match Case`, `Regex`, `Selected Lines Only`.
  - `ScriptPropertiesDialog`: `Title`, `PlayResX/Y` + `From Video`, checkbox `Resample`, `WrapStyle`, `ScaledBorderAndShadow`, `YCbCr Matrix`.
  - `VideoExportDialog`: Hardsub Burn-In (`libx264`/`libx265`, CRF, preset, audio `copy`/`aac`) & Softsub MKV Mux (`language`, `title`, `default`, `keep existing`), progress real-time dari FFmpeg `pipe:1`, log stderr, cancel & cleanup file ASS sementara.

---

# BAGIAN 2 — AUDIT TABRAKAN, KONFLIK & BUG (DIURUTKAN PER PRIORITAS)

## 🔴 P0 — Kritis (Data Corruption, Input Hijacking, atau Fitur Utama Rusak)

### P0-1. `MainWindow::eventFilter` Membajak Ketikan di SEMUA `QDialog`, Popup `QComboBox`, dan Floating Dock
- **Lokasi:** [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L20-L35), [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L86-L102)
- **Akar Masalah:** `eventFilter` terpasang global di `qApp` dan memfilter memakai `isAncestorOf(targetWidget)`. Di Qt, `isAncestorOf()` menembus batas `Qt::Dialog` / `Qt::Popup` / floating `QDockWidget` selama parent-nya `MainWindow`. Parahnya lagi, `isTextInputFocused()` memanggil `this->focusWidget()` (bukan `QApplication::focusWidget()`), yang saat dialog terbuka tetap menunjuk widget lama di `MainWindow` (mis. `TimelineCanvasWidget`) sehingga mengembalikan **`false`**.
- **Dampak:** Mengetik huruf `J/K/L/V/A/N/C/H/Z/S/Q/W/D/M/I/O/Space/Backspace/Del/Arrows/Tab/Enter` di dalam `FindReplaceDialog`, `StyleManagerDialog`, `VideoExportDialog`, `ScriptPropertiesDialog`, atau floating `Subtitle Editor` akan dibajak menjadi shortcut NLE (menghapus baris, menggeser playhead, mengganti tool)! Menekan `Esc` di kolom teks dialog juga mencuri fokus kembali ke Timeline bukannya menutup dialog. `Up/Down/Enter` di popup `QComboBox` ikut dibajak.

### P0-2. `RawAssEditorPanel` Membuang Diam-Diam SEMUA Edit pada Baris Karaoke (`\k`) — Bahkan di Mode Raw ASS!
- **Lokasi:** [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L543), [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L602) vs pesan banner di [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L271)
- **Akar Masalah:** Baik `commitTextChange()` (mode **Raw ASS**) maupun `commitMetadataChange()` (`Comment`, `Layer`, `Start`, `End`, `Style`, `Actor`) memiliki early-return `if (!current || core::eventHasKaraokeTags(current->text)) return;`.
- **Dampak:** Banner proteksi di mode Clean Text secara eksplisit menyuruh user *"switch to Raw ASS to edit syllables without losing timing"*, tetapi saat user pindah ke Raw ASS dan mengetik perubahan (atau mengubah Start/End/Style/Actor baris karaoke), **semua perubahan diam-diam dibuang** dan tidak pernah masuk ke model maupun `QUndoStack`.

### P0-3. Mode Clean Text di `RawAssEditorPanel` Diam-Diam Menghapus Semua Override Tag Tengah Baris
- **Lokasi:** [RawAssEditorPanel.cpp](../src/ui/panels/RawAssEditorPanel.cpp#L518-L524)
- **Akar Masalah:** `commitCleanTextChange()` hanya menyimpan `rt.segments().front()` jika itu blok override di awal baris.
- **Dampak:** Baris seperti `Halo {\i1}dunia{\i0}` atau baris dengan perubahan warna/font di tengah kalimat akan **kehilangan seluruh tag tengah baris** seketika saat user mengetik 1 karakter di mode Clean Text (yang merupakan mode default!).

### P0-4. `ScriptPropertiesDialog` Melakukan Resampling Diam-Diam 5× / 3.75× pada Script Tanpa `PlayRes`
- **Lokasi:** [ScriptPropertiesDialog.cpp](../src/ui/dialogs/ScriptPropertiesDialog.cpp#L37-L46), [ScriptPropertiesDialog.cpp](../src/ui/dialogs/ScriptPropertiesDialog.cpp#L120-L124) vs [ResampleEngine.cpp](../src/core/ResampleEngine.cpp#L113-L122)
- **Akar Masalah:** Saat `PlayResX`/`PlayResY` tidak ada di `[Script Info]`, dialog mengisi spinbox dengan **`1920×1080`**, sedangkan `resampleDocumentResolution()` mengasumsikan sumber ASS default **`384×288`**. Karena checkbox `Resample` tercentang secara default, membuka Script Properties pada script tanpa `PlayRes` lalu mengubah `Title` saja dan menekan OK akan menskalakan semua font, outline, margin, dan `\pos` sebesar **5× (X) dan 3.75× (Y)**!

### P0-5. `EffectControlsPanel` Menimpa `posX` dengan `-4096.0` & Merusak `+Style` pada Multi-Selection Mixed
- **Lokasi:** [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L365-L372), [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L910-L918), [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L693-L717)
- **Akar Masalah:** Saat multi-clip memiliki `posX` berbeda, spinbox di-set ke `minimum()` (`-4096.0`) dengan `specialValueText("—")`. `applyPositionChange()` tidak mengecek status mixed (berbeda dengan `applyFadeChange()`), sehingga mengubah `posY` langsung menulis `\pos(-4096, newY)` ke semua klip terpilih! Demikian pula `saveCurrentLookAsStyle()` membaca `.value()` langsung dari spinbox yang mixed (`4.0`, `-20.0`, `1.0`, `-360.0`) dan membuang alpha (`out.a = 0`).

### P0-6. `VideoOverlayWidget` Merusak Undo Stack Saat Drag Terputus + Eyedropper Memanggil `glReadPixels` Setiap Gerakan Mouse
- **Lokasi:** [VideoOverlayWidget.cpp](../src/ui/widgets/VideoOverlayWidget.cpp#L62-L79), [VideoOverlayWidget.cpp](../src/ui/widgets/VideoOverlayWidget.cpp#L171-L192), [VideoOverlayWidget.cpp](../src/ui/widgets/VideoOverlayWidget.cpp#L422-L432), [ProgramMonitorPanel.cpp](../src/ui/panels/ProgramMonitorPanel.cpp#L370-L380)
- **Akar Masalah:**
  1. Selama drag gizmo, `applyLiveMutation()` langsung memodifikasi `m_model->replaceEvent()` di luar `QUndoStack`. Jika `setActiveRow()` atau `setToolMode()` terpanggil sebelum `mouseReleaseEvent`, state drag di-reset **tanpa commit maupun revert**, meninggalkan mutasi yang tidak bisa di-Undo dan merusak riwayat Undo sebelumnya.
  2. Hover di mode `Eyedropper` memanggil `m_videoWidget->grabFramebuffer()` pada **setiap event `mouseMoveEvent`** (sinkronisasi GPU→CPU berat). Dan saat tidak ada video ter-load, lambda mengembalikan `QColor(255, 255, 255)` valid (bukan invalid `QColor()`), sehingga klik menimpa warna subtitle menjadi putih `#FFFFFF`.
  3. Tidak ada drag threshold (0px): klik 1px di `RectClip` langsung menuliskan `\clip(x,y,x,y)` berukuran 1×1 yang menyembunyikan seluruh subtitle; klik di mana saja pada mode `RectClip` juga langsung menghancurkan vector `\clip(m ...)` yang sudah ada.

---

## 🟠 P1 — Tinggi (Tabrakan Shortcut, Salah Target Data, & Bug Algoritma Core)

### P1-1. Tabrakan & Bayangan Shortcut (Shortcut Collisions)
1. **`Ctrl+Z` Karaoke Tap Undo 100% Terbayangi `undoAct`:** `MainWindowMenus.cpp:130` mendaftarkan `QKeySequence::Undo` (`Ctrl+Z`) sebagai `Qt::WindowShortcut`, sehingga Qt memicu `QEvent::Shortcut` sebelum `KeyPress` sampai ke `MainWindowShortcuts.cpp:154-161`. Akibatnya `undoKaraokeTap()` via `Ctrl+Z` **tidak pernah jalan** setelah tap pertama; malah `QUndoStack::undo()` jalan dan karena `syncKaraokeSessionToModel()` memakai `EditMergeGroup::RawText`, seluruh tap pada baris itu terhapus sekaligus dan `m_karaokeSession` desinkron.
2. **`K+L` / `K+J` Slow Shuttle Patah oleh OS Key Auto-Repeat:** Menahan `K` mengirim event auto-repeat `Key_K` yang lolos ke `KeymapRegistry.cpp:217-218` (`ShuttleStop`), terus-menerus mem-pause pemutaran `0.5x` saat `K+L` ditahan.
3. **`Ctrl+Click` Multi-Select vs Rolling Edit di Timeline:** [TimelineInteraction.cpp](../src/ui/panels/TimelineInteraction.cpp#L494-L507) menangkap `Ctrl+Click` di dekat batas dua klip berdekatan (`<=40ms`) menjadi `DragMode::RollingEdit` sebelum handler `toggleMod` multi-select sempat berjalan.
4. **Menu `QAction` Shortcut Menembus Text Input:** `Ctrl+D`, `Ctrl+I`, `Ctrl+Shift+I`, `Ctrl+K`, `Ctrl+Shift+K`, `Ctrl+J`, `Ctrl+Shift+A`, `Ctrl+Shift+T`, `Ctrl+Shift+M`, `Ctrl+Alt+M` tidak memiliki text-focus guard sehingga tetap tereksekusi saat mengetik di text box.
5. **Tidak Ada Nudge Horizontal 1px di Visual Typesetting:** `Ctrl+Left/Right` diklaim `QAction` Keyframe Jump ([MainWindowMenus.cpp](../src/ui/app/MainWindowMenus.cpp#L283-L285)), sedangkan [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L186-L205) hanya punya 1px vertikal (`Ctrl+Up/Down`) dan 5px 4-arah (`Ctrl+Shift+Arrows`).
6. **`AltGr` (Layout Non-US Windows) Diblokir:** [KeymapRegistry.cpp](../src/ui/app/KeymapRegistry.cpp#L143-L145) membuang semua tombol dengan `hasCtrl` sehingga `[`, `]`, `\`, `` ` `` mati pada keyboard yang memerlukan `AltGr` (`Ctrl+Alt`).
7. **Profil `AegisubClassic` Tidak Konsisten & Salah Indeks Proxy:**
   - [MainWindowShortcuts.cpp](../src/ui/app/MainWindowShortcuts.cpp#L405), `:419`, `:428` memakai `m_subtitleGrid->currentIndex().row()` (proxy row!) langsung ke `m_model->eventAt(row)` — salah baca baris saat filter Grid aktif!
   - `ToggleSnap` kehilangan shortcut total di `AegisubClassic` (`S` pindah ke `AegisubPlaySelection`).
   - Label shortcut di menu (`\tQ / [`, `\tW / ]`, `\tS`) hardcoded dan tidak pernah diperbarui saat pindah profil (`KeymapRegistry::shortcutHint()` dibuat tapi tidak pernah dipanggil di mana pun).

### P1-2. Bug Algoritma & Data pada `src/core/`
1. **Tabrakan Prefix Tag 1-Huruf di `OverrideTag`:** [OverrideTag.cpp](../src/core/OverrideTag.cpp#L13-L21), `:120-137` hanya memberi guard huruf lanjutan untuk `\c`, bukan untuk `a, b, i, k, K, p, q, s, t, u`. Tag tak dikenal seperti `\unknown42` terurai sebagai `name="u", value="nknown42"`, sehingga `setUnderline(true)` menimpa `\unknown42`!
2. **Mismatch `findTagValue` (Terakhir) vs `setTag` (Pertama) + Prioritas Alias:** Pada `{\bord2\bord5}`, `setBorder(3)` mengubah tag pertama jadi `{\bord3\bord5}` sementara `border()` tetap membaca `5.0` ([OverrideTag.cpp](../src/core/OverrideTag.cpp#L242-L282)). `primaryColor()` selalu memprioritaskan `\1c` di atas `\c` (tanpa menghapus `\c` lama saat menulis `\1c`), begitu pula `\frz`/`\fr` dan `\clip`/`\iclip`.
3. **Bug `rippleDeleteEvents` & `splitAllEventsAtTime` di `TimelineOps`:**
   - `rippleDeleteEvents()` ([TimelineOps.cpp](../src/core/TimelineOps.cpp#L344-L380)) menjumlahkan durasi semua baris yang dihapus per layer lalu menggeser semua klip `>= earliestStartMs` sebesar total itu — menghapus 2 klip overlap menggandakan pengurangan durasi, dan menghapus klip A & C menggeser klip B di tengahnya sebesar `dur(A)+dur(C)`.
   - `splitAllEventsAtTime()` ([TimelineOps.cpp](../src/core/TimelineOps.cpp#L194-L213)) menyimpan indeks baris sebelum split-split selanjutnya di indeks lebih kecil menggeser semua indeks tersebut (+1).
4. **Bug `generateKaraokeFx` di `KaraokeFxEngine`:**
   - Menghapus semua baris `takari-fx` secara global *sebelum* membaca `sourceRows` ([KaraokeFxEngine.cpp](../src/core/KaraokeFxEngine.cpp#L133-L155)) — menggeser indeks `sourceRows` caller dan menghapus FX milik baris lain sambil membiarkan sumbernya tetap terarsip sebagai `Comment`.
   - Clamp `sylDurMs = max(80, durationCs*10)` ([KaraokeFxEngine.cpp](../src/core/KaraokeFxEngine.cpp#L259-L262)) mengakumulasi drift waktu untuk semua suku kata setelah suku kata `<80ms`.
5. **Bug `QcAnalyzer`:**
   - Cek overlap ([QcAnalyzer.cpp](../src/core/QcAnalyzer.cpp#L163-L179)) hanya membandingkan `k` vs `k-1`, melewatkan overlap jika ada klip panjang membungkus 2 klip pendek.
   - `applySafeQcCleanups()` ([QcAnalyzer.cpp](../src/core/QcAnalyzer.cpp#L204-L231)) hanya memperbaiki `end < start` (mengabaikan durasi 0 `start == end`), hanya mengecualikan `\p1` (bisa menghapus `\p2`/`\p4`), dan melewati trim spasi luar jika teks diawali `{` atau diakhiri `}`.
6. **Bug `SubtitleFormats` (SRT):** `sscanf("%d:%d:%d.%d")` mem-parse `00:00:01,5` sebagai `5ms` (harusnya `500ms`) ([SubtitleFormats.cpp](../src/core/SubtitleFormats.cpp#L44-L57)); stripper HTML memakan teks biasa dengan `<...>` seperti `"1 < 2 and 3 > 1"` ([SubtitleFormats.cpp](../src/core/SubtitleFormats.cpp#L135-L162)).
7. **Bug `AssDocument` / `AssStyle` / `AssEvent`:**
   - `[Fonts]` / `[Graphics]` uuencode mengandung karakter `[` dan `]`; baris yang kebetulan berawal `[` dan berakhir `]` salah terdeteksi sebagai header section baru ([AssDocument.cpp](../src/core/AssDocument.cpp#L150-L154)).
   - `AssEvent::serialize()` tidak menyaring raw `\r`/`\n` di `text` ([AssEvent.cpp](../src/core/AssEvent.cpp#L187)).
   - `AssStyle::serialize()` mengabaikan `isV4Plus`, sehingga mengedit style SSA v4 menghasilkan warna hex V4+ alih-alih desimal SSA v4 ([AssStyle.cpp](../src/core/AssStyle.cpp#L85), `:144`).
8. **Bug `TimingProcessor`:** Stage 1 menjalankan lead-in dan lead-out dalam 1 pass maju (lead-out baris `k` bisa memakan ruang lead-in baris `k+1`); Stage 1/2 mengabaikan baris tidak terpilih/style terfilter di layer sama; Stage 3 keyframe snap tidak mengecek batas tetangga (bisa menciptakan overlap baru atau menyusutkan durasi jadi 1ms → 0cs).

### P1-3. Bug Timeline, Panel, Dialog & Media yang Berdampak Langsung ke User
1. **Phantom Karaoke Dividers di Lane A1 Timeline:** Rendering divider karaoke sudah dihapus dari `TimelineCanvas.cpp:999-1000`, tetapi `TimelinePanel::updateKaraokeHud()` masih mengisi datanya dan `TimelineInteraction.cpp:150-168` masih melakukan hit-test + drag divider tak terlihat di lane audio A1!
2. **Drag Vertikal Antar-Layer Kacau Saat Ada Overlap Sub-Lane:** `TimelineInteraction.cpp:718-719, 876` menghitung delta dalam satuan *visual sub-lane*, preview di sub-lane, tetapi saat dilepas menambahkan delta itu ke `orig.layer` (ASS Layer) tanpa mengecek apakah layer tujuan terkunci (`isLayerLocked`).
3. **`toggleMaximizePanelUnderCursor()` Melupakan `QC Auditor` & `Export Hub`:** [MainWindowWorkspace.cpp](../src/ui/app/MainWindowWorkspace.cpp#L284-L301) menyimpan visibilitas `m_qcDock`/`m_exportDock` tapi lupa mengecek keduanya pada deteksi kursor/fokus — menekan `` ` `` di atas kedua panel itu malah memaksimalkan `ProgramMonitor`.
4. **`FindReplaceDialog` Mengabaikan `Selected Lines Only` pada `Find Next` & `Replace`:** Hanya `handleReplaceAll()` yang mengecek `req.selectedOnly` ([MainWindowDialogs.cpp](../src/ui/app/MainWindowDialogs.cpp#L95-L188)). Selain itu `Replace` mengganti *semua* kecocokan dalam 1 baris sekaligus.
5. **Combo Font Editable (`StyleManagerDialog` & `EffectControlsPanel`) Tidak Menyimpan Font Ketikan:** Keduanya hanya menghubungkan `QFontComboBox::currentFontChanged`, tidak pernah `editTextChanged`/`editingFinished`, sehingga mengetik nama font kustom/font MKV lalu OK diam-diam dibuang ([StyleManagerDialog.cpp](../src/ui/dialogs/StyleManagerDialog.cpp#L154), [EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L173)).
6. **`VideoExportDialog` Gagal Default untuk MKV Anime & Masalah Cancel/Font:**
   - Output default `_hardsub.mp4` + Audio `copy` langsung gagal di FFmpeg untuk MKV dengan audio FLAC/Opus/Vorbis/PCM/DTS.
   - Mode Hardsub tidak meneruskan font tertanam MKV (`fontsdir`), sehingga font yang tampil di `ProgramMonitor` tidak muncul di hasil render!
   - Tombol `Browse`/`Save As`/`Locate` tetap aktif saat FFmpeg berjalan; mengubah Source Video tidak memperbarui `m_mediaDurationMs` (progress bar salah); tombol Cancel di Windows membekukan UI 1.5–3 detik (`waitForFinished` sinkron).
7. **Media Engine & Threading Risks:**
   - `AudioWaveformExtractor`: batas keras 30 menit (`115.2 MB` PCM float) memotong waveform/spectrogram film panjang; `cancel()` memanggil `m_worker.join()` sinkron di GUI thread sementara `computeSpectrogram()` & I/O FFmpeg tidak mengecek `cancelFlag`; tidak ada token generasi (risiko `analysisFinished` basi); mengabaikan `aStream->start_time` (waveform bergeser jika audio container punya delay non-nol).
   - `MkvSubtitleExtractor`: berjalan sinkron di GUI thread (membekukan aplikasi saat mengekstrak MKV besar), tidak flush decoder di EOF, dan tidak meng-escape `{`/`}` literal pada track `SUBTITLE_TEXT`.
   - `MpvVideoWidget`: race tulis sinkron `takari_live_XXXXXX.ass` vs `sub-reload` asinkron; callback mpv membawa raw `this` saat shutdown; `MPV_EVENT_END_FILE` error menyisakan `m_mediaLoaded == true`; `loadMedia()` tidak mereset `m_fps`/`m_durationMs`/`m_positionMs`; missing `std::isfinite` di `time-pos`/`duration`.
8. **Build Link Bug (`CMakeLists.txt:103-112`):** `aegicut_media` memakai `core::FrameTimeIndex`, `core::AssTime`, dan `core::AssDocument`, tetapi tidak menautkan `aegicut_core` (hanya kebetulan lolos karena `aegicut_ui` menautkan keduanya).

---

## 🟡 P2 — Menengah (Inkonsistensi UX, Sync Tidak Lengkap, & Edge Cases)

1. **`Track Lock` Diabaikan oleh Mayoritas Aksi Edit:** Hanya `liveSplitAllTracksAtTime` dan `insertLineAtPlayhead` yang mengecek `isLayerLocked()`; single split, trim, nudge, layer change, comment toggle, delete, ripple delete, `insertLineForLoopRange`, `insertLineAfterSelected`, dan drag vertikal Timeline mengabaikan kunci track ([MainWindowEditing.cpp](../src/ui/app/MainWindowEditing.cpp)).
2. **Track `[T]` Target Toggle Hampir Mati:** `isLayerTargeted()` hanya dipakai pada 1 fallback sempit di `insertLineAtPlayhead` ketika layer saat ini terkunci; diabaikan oleh insert biasa, Razor, Split, dll.
3. **Divergensi Perilaku Menu vs Keyboard:**
   - Menu Playback (`Play/Pause`, `Step Frame`, `Go to Start/End`) tidak memanggil `stopReverseShuttle()`, sedangkan shortcut keyboard memanggilnya ([MainWindowMenus.cpp](../src/ui/app/MainWindowMenus.cpp#L275-L292)).
   - Menu `Edit -> Delete Selected` selalu hapus baris, sedangkan tombol `Del` hapus marker terpilih dulu. Menu `Sequence -> Trim End` selalu trim, sedangkan `W`/`]` memfinalisasi Karaoke Tap saat aktif.
   - `Subtitle -> Edit Subtitle Text` (`Enter`/`F2`) tidak memunculkan/raise `m_rawEditorDock` (gagal di workspace `Review`).
   - Menu `"Trim &Start & Cut Previous Overlap"` kurang `&&` (tampil tanpa `&`).
4. **State Basi Setelah Open/Import/Undo/Tap-Exit:**
   - `openFile()`, `importSrtFileDialog()`, `importPlainTextDialog()`, `extractSubtitleFromMedia()`, dan `restoreRecoveryFile()` tidak menghapus marker timeline atau mereset `m_karaokeSession` (hanya `newDocument()` yang melakukannya).
   - `setKaraokeTapMode(false)` mereset sesi tanpa memanggil `updateKaraokeHud()`, meninggalkan waveform/chip karaoke lama di layar; `setKaraokeTapMode(true)` memanggil `startKaraokeAutoSyllabify(false)` dua kali (double init).
   - `reconcileSelectionAfterModelChange()` tidak menyegarkan `ProgramMonitor` visual active row / preview text / karaoke session setelah `DocumentSnapshotCommand` undo/redo; `assignStyleToSelected()` menghilangkan multi-selection setelah `documentReset`; undo/redo `StyleManagerDialog` tidak memanggil ulang `refreshStyleOptions()`.
   - `rowsInserted`/`rowsRemoved` tidak memperbarui `m_programMonitor->setTimelineDurationMs()`.
5. **`EffectControlsPanel` Mixed-State & UI-vs-Core Mismatches:**
   - `Bold`/`Italic`/`Underline`/`Strikeout` tidak membandingkan nilai antar-baris pada multi-select; `m_opacitySlider` mengabaikan `opacityMixed`.
   - `m_posEnabled` memakai `setTristate(true)` tapi terhubung ke `QCheckBox::toggled(bool)` (tidak terpanggil saat `PartiallyChecked → Checked`).
   - Default posisi `960×540` hardcoded ([EffectControlsPanel.cpp](../src/ui/panels/EffectControlsPanel.cpp#L458-L459)), mengabaikan `PlayResX`/`PlayResY`.
   - Titik indikator aktif `m_motionFadeSection` hanya mengecek `fade || rotX || rotY`, melewatkan `\move` dan `\t(...)` yang diterapkan oleh tombol `FX Preset` di section itu sendiri.
   - `ScaleX`/`ScaleY` drag di `VideoOverlayWidget` selalu menulis KEDUA tag `\fscx` dan `\fscy` (melanggar aturan granularitas tag).
6. **`ScrubDoubleSpinBox` & `ScrubSpinBox` (`NleWidgets.cpp`):**
   - Menekan `Escape` memanggil `exitTextEditMode()` → `interpretText()` (**menyimpan** ketikan alih-alih membatalkan!).
   - Menahan/melepas `Shift`/`Ctrl` di tengah scrub drag menyebabkan nilai melompat drastis karena mengalikan seluruh `dx` akumulatif.
   - `grabMouse()` bisa bocor jika fokus hilang di tengah drag; klik-untuk-ketik tidak menghapus `specialValueText("—")`; scrub selesai tidak memancarkan `editingFinished()`.
7. **`StyleManagerDialog` & `TimingToolsDialog` Validation Gaps:**
   - `StyleManagerDialog`: rename gagal tidak mengembalikan teks & tetap set `m_changed = true`; tidak melarang koma `,` di nama style/font; hapus style yang sedang dipakai tidak memberi peringatan/remapping; preview `BorderStyle == 3` salah warna (pakai `backColor`, seharusnya `outlineColor`); swatch button membuang alpha.
   - `TimingToolsDialog`: opsi `"Selected Lines (0)"` / `"Selection Onward"` tetap aktif saat seleksi kosong (`SelectionOnward` diam-diam menggeser **semua baris**!); spinbox anak tetap aktif saat checkbox tahap induk tidak dicentang; ganti unit `ms ↔ Frames` tidak mereset nilai/rentang.
8. **`SubtitleGridPanel`, `QcAuditorPanel`, `ExportHubPanel`, `RawAssEditorPanel` Polish Bugs:**
   - `SubtitleGridPanel`: filter aktif langsung mengeksekusi `invalidateFilter()` pada `eventModified`, bisa mengusir baris yang sedang diedit (mis. saat filter `High CPS > 18`).
   - `QcAuditorPanel` & `ExportHubPanel`: badge `m_summaryLabel`/`m_readinessLabel` selalu tetap `"ok"` (tidak pernah berubah warna ke `"warn"`/`"error"`); tidak terhubung ke `rowsInserted`/`rowsRemoved` atau `showEvent()`.
   - `RawAssEditorPanel`: `m_styleCombo` menembakkan `EditEventCommand` per ketikan karakter; `m_karaokeGuardLabel` tidak disembunyikan saat seleksi kosong.
   - `TimelineInteraction`: klik area kosong saat `Razor`/`TrackSelectForward` aktif jatuh ke `MarqueeSelect` dan menghapus seleksi; hover ujung klip saat multi-select menampilkan kursor `SizeHorCursor` padahal drag memaksa `MoveClips`; `setViewStartSeconds()` tidak memancarkan `viewRangeChanged()`.
   - Missing `installWheelScrollGuard()` pada combo/spinbox di `KaraokeWorkbenchPanel`, `SubtitleGridPanel`, `RawAssEditorPanel`, `ProgramMonitorPanel`, dan `QcAuditorPanel`.
9. **Windows CLI Unicode & Crash Recovery (`src/main.cpp`):**
   - Memakai `QString::fromLocal8Bit(argv[1])` alih-alih `QCoreApplication::arguments()` (berisiko merusak path non-ASCII di Windows); membuka file lewat CLI melewati `checkCrashRecovery()`.
   - Drag-and-drop di `MainWindowFileIO` menolak `.srt` dan `.txt` meski importer-nya sudah ada.

---

## ⚪ P3 — Minor, Dead Code & Resource/Signal Tidak Terpakai

| Jenis | Lokasi | Detail |
| :--- | :--- | :--- |
| **Widget tersembunyi/yatim** | `TimelinePanel.cpp:118-123, 152` | `m_karaokeModeBtn` dibuat & dihubungkan tapi tidak pernah dimasukkan layout dan selalu hidden. |
| **Signal tak pernah dipancarkan** | `TimelineCanvas.hpp:186`, `TimelinePanel.hpp:84`, `MainWindow.cpp:483` | `rowSelected(int)` dideklarasikan, diteruskan, dan di-connect tapi **tidak pernah di-`emit`**. |
| **Signal tak pernah di-connect** | `ProgramMonitorPanel.hpp:112-114`, `VideoOverlayWidget.hpp:65` | `durationChanged`, `pausedChanged`, `mediaLoaded`, `colorSampled` di-emit tapi tidak ada listener. |
| **Dead methods / API** | `MainWindowWorkspace.cpp:11`, `KeymapRegistry.cpp:64`, `AssDocument.hpp:60,80`, `OverrideTag.hpp:84,107,135` | `resetPremiereLayout()`, `shortcutHint()`, `setProjectGarbage()`, `sections()`, `clearOrigin()`, `clearFontName()`, `clearFade()` tidak pernah dipanggil di produksi. |
| **Placeholder & Lib tak terpakai** | `MediaEnginePlaceholder.cpp`, `AutomationPlaceholder.cpp`, `CMakeLists.txt:24,46,49` | `libass`, `libswscale`, `luajit` di-link `REQUIRED` tapi belum dipakai oleh kode fungsional apa pun. |
| **Theme QSS mati** | `resources/themes/premiere_dark.qss`, `resources.qrc:4` | Masih terkompilasi sebagai fallback mati yang tak pernah terjangkau karena `takari_dark.qss` selalu ada. |
| **Nama/Versi lama** | `AssDocument.cpp:85`, `MainWindow.cpp:38` | `createDefault()` menulis `; Script generated by AegiCut 0.1.0`; fungsi masih bernama `loadPremiereDarkStyleSheet()`. |
| **`QSettings` tidak konsisten** | `KeymapRegistry.cpp:25,34` | Memakai default `QSettings` tanpa guard `offscreen` (mengotori registry/config saat `test_ui_shell` berjalan). |
| **Label workspace tidak seragam** | `NleWidgets.cpp:53` vs `:88` vs `MainWindowMenus.cpp:349` | `"Review"` vs `"Review & Export"` vs `"Review && Translation"`. |

---

# BAGIAN 3 — DAFTAR FITUR YANG KURANG / BELUM LENGKAP

1. **Automation 4 LuaJIT Runtime (`src/automation/`):** Belum diimplementasikan sama sekali (`register_macro`, `register_filter`, `text_extents`, `dialog.display`, `progress`, `karaskel`, Kara-Templater).
2. **Visual Typesetting Lanjutan:** Belum ada editor vector `\clip(m ...)` / Bezier, editor vector drawing `\p1`, gizmo 3D `\frx`/`\fry`, gizmo shear `\fax`/`\fay`, maupun handle timing `(t1, t2)` pada `\move`.
3. **Effect Controls & Raw Editor Field Gaps:**
   - Belum ada UI untuk `\1a`–`\4a`, `\xbord`/`\ybord`, `\xshad`/`\yshad`, `\fax`/`\fay`, `\be`, `\fade` 7-arg, editor kurva/keyframe `\t(...)`, `\q`, `\r`, `\p`.
   - `RawAssEditorPanel` belum menampilkan `Effect` dan `MarginL/R/V`.
4. **Timeline Tools & Context Menu:**
   - Belum ada Ripple Edit Tool (`B`) di palet Timeline (meski tertulis di beberapa aturan lama).
   - Zoom Tool (`Z`) belum mendukung drag marquee zoom (hanya klik 1.4×).
   - Tidak ada context menu klik-kanan pada **klip subtitle** di Timeline (hanya header & ruler).
5. **Media & Playback Controls:** Tidak ada kontrol Volume / Mute, tidak bisa mematikan audio (`aid=no`), tidak ada toggle sembunyikan subtitle di Program Monitor, tidak ada ekstraksi font tertanam MKV ke folder/ZIP atau untuk Hardsub `fontsdir`.
6. **Format & Editorial Tools:**
   - Tidak ada import `.vtt`, `.ytt`/`.srv3`, atau `.ttml` (export `.ttml` juga belum ada).
   - Tidak ada Global Style Storage di `StyleManagerDialog`, `Encoding` field, Furigana/Kanji Timer, Select Lines dialog, Styling/Translation Assistant, Spell Checker, atau Font Collector.
   - `ResampleEngine` belum meng-handle `\p1`, vector `\clip`, `\xbord/\ybord/\xshad/\yshad`, argumen dalam `\t(...)`, atau kompensasi rasio aspek.

---

# BAGIAN 4 — CAKUPAN TEST & BLIND SPOTS

| Target Test | Jumlah Test | Tercakup | Belum Tercakup (Blind Spots) |
| :--- | :---: | :--- | :--- |
| `test_ass_core` | 12 | `AssTime`, `AssColor`, `OverrideTag` dasar & leading isolation, `AssDocument` BOM/CRLF/SSA round-trip, 12k stress, Unicode path | Dirty SSA v4 `AssStyle`, tag prefix collision, duplicate tags, `\1c`/`\c` order, `setProjectGarbage`, `Picture/Sound/Movie/Command` events, `clearOrigin/FontName/Fade`. |
| `test_karaoke_timeline` | 9 | `autoSyllabify`, `KaraokeTapSession`, `TimelineOps` dasar, `FrameTimeIndex` CFR/VFR | Multi-row/overlap `rippleDeleteEvents`, `splitAllEventsAtTime` `affectedRows`, `\k0`/`\kt` load, `Katakana`/`Kanji`/`\N` syllabify. |
| `test_phase_b_core` | 7 | Style CRUD, Shift/PostProcess 1 skenario, Resample 720→1080, QC dasar, SRT/VTT/YTT plain, 1 preset FX, visual `OverrideTag` | 5 dari 6 `KaraokeFxPreset`, 6 dari 7 `SignAnimationPreset`, **karaoke YTT `<s t>` export**, `byFrames` shift, `applySafeQcCleanups` `start==end` & `\p2/\p4`, `Resample` default `384×288`. |
| `test_ui_shell` | 19 | Boot, 2-way Inspector↔Raw, Undo/Redo, 10.5k grid, Live-Cut, Karaoke Tap, VFR/Recovery, Multi-select/Follow, Workspaces, Grid filter, Visual Overlay API + Hardsub arg string | **0% test** untuk `StyleManagerDialog`, `TimingToolsDialog`, `FindReplaceDialog`, `ScriptPropertiesDialog`; **0% test** Softsub MKV & validasi `VideoExportDialog`; **0% test** mouse drag `VideoOverlayWidget` & `NleWidgets` (`ScrubSpinBox`); **0% test** `QcReviewPanel`, `ExportHubPanel`, `KaraokeZoomedAudioWidget`, drag klip/trim/razor/marquee Timeline, `KeymapRegistry` di dalam dialog. |
| `aegicut_media` & `aegicut_automation` | **0** | — | **100% tidak teruji otomatis** (`AudioWaveformExtractor`, `MkvSubtitleExtractor`, live `MpvVideoWidget`). |

---

# BAGIAN 5 — REKOMENDASI URUTAN PERBAIKAN

1. **Wave 1 — Hentikan Data Loss & Input Hijacking (P0):**
   - Perbaiki `MainWindow::eventFilter` (`QApplication::focusWidget()`, `targetWidget->window() != this`, cek `activePopupWidget()`) agar dialog/popup/floating dock tidak dibajak.
   - Hapus blokir edit pada baris `\k` di mode **Raw ASS** & metadata `RawAssEditorPanel`, dan lindungi mid-line override tag di mode Clean Text.
   - Samakan fallback `PlayRes` di `ScriptPropertiesDialog` & `ResampleEngine` (jangan auto-resample jika sumber tidak punya `PlayRes` dan user tidak mengubah resolusi).
   - Guard mixed state di `EffectControlsPanel::applyPositionChange()` & `saveCurrentLookAsStyle()`.
   - Commit/revert drag saat row/tool berubah di `VideoOverlayWidget`, beri drag threshold, dan hentikan `grabFramebuffer()` di `mouseMoveEvent` (ambil sekali saat masuk Eyedropper / saat klik, dan kembalikan `QColor()` invalid bila tanpa video).
2. **Wave 2 — Bereskan Tabrakan Shortcut & Core Bugs (P1):**
   - Intercept `QEvent::ShortcutOverride` untuk `Ctrl+Z` saat Karaoke Tap Mode & pisahkan `EditMergeGroup::KaraokeTap`; abaikan `ke->isAutoRepeat()` pada `K`/`J`/`L`/`Space`; ganti `currentIndex().row()` dengan `currentGridSourceRow()` di `AegisubClassic`; tambah `m_qcDock`/`m_exportDock` ke hover-maximize.
   - Perbaiki `OverrideTag` (guard tag 1-huruf + konsistensi `setTag`/`findTagValue`), `TimelineOps` (`rippleDeleteEvents`, `splitAllEventsAtTime`), `KaraokeFxEngine` (indeks `sourceRows` + drift 80ms), `QcAnalyzer` (`runningMaxEnd` + `dur <= 0`), `SubtitleFormats` (SRT ms parser & HTML tag).
   - Hapus phantom karaoke divider di `TimelineInteraction`, perbaiki pemetaan layer vertikal overlap sub-lane, hormati `isLayerLocked`, dan perbaiki `Selected Lines Only` pada `FindReplaceDialog` serta commit font ketikan di `QFontComboBox`.
3. **Wave 3 — Hardening Media, Export & CMake (P1–P2):**
   - Tambahkan `aegicut_core` ke `target_link_libraries(aegicut_media PUBLIC ...)`; jadikan `MkvSubtitleExtractor` asinkron; ubah `AudioWaveformExtractor` ke streaming peak/FFT (hilangkan batas 30 menit + cek `cancelFlag` + kompensasi `start_time`); perbaiki default audio `VideoExportDialog` untuk `.mp4` (`aac` untuk codec audio tak kompatibel) + ekstrak font MKV ke `fontsdir` untuk Hardsub.
4. **Wave 4 — Tutup Test Blind Spots & Cleanup (P2–P3):**
   - Tambah test untuk semua 5 dialog, `VideoOverlayWidget` mouse drags, `ScrubSpinBox` Escape revert, `KeymapRegistry` di dalam dialog, dan unit test `MkvSubtitleExtractor` / `AudioWaveformExtractor`.
   - Bersihkan dead code (`m_karaokeModeBtn`, `rowSelected`, `premiere_dark.qss`, `resetPremiereLayout`, stale `AegiCut 0.1.0` header).

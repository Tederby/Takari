# Takari Project Format (`.takari`)

> Verified against `0efd6d7` (2026-12-31).

A `.takari` file is a UTF-8 JSON document (`schemaVersion: 1`) that wraps a lossless embedded `.ass`/`.ssa` script alongside studio state (media links, timeline markers, reference tracks, and view state).

Core data structures, validation, and byte-identical ASS embed/extract logic live in `src/core/TakariProject.{hpp,cpp}` (pure C++20, no Qt or JSON dependency). JSON serialization, parsing, unknown-key preservation, and atomic file writes live in `src/ui/models/TakariProjectIO.{hpp,cpp}` using `QJsonDocument` and `QSaveFile`.

---

## 1. Container, Atomicity & Compatibility Rules

- **Encoding & layout:** Indented UTF-8 JSON object written atomically via `QSaveFile::commit()`. A failed validation or write cancels without modifying any existing file on disk.
- **Version checking:**
  - Supported version: `schemaVersion == 1` (`aegicut::core::kTakariProjectSchemaVersion`).
  - `schemaVersion > 1` is rejected with an explicit upgrade error before mutating the active session.
  - Missing, non-integer, or `< 1` `schemaVersion`, non-object roots, and truncated/malformed JSON are rejected without crashing or altering the active document.
- **Unknown-key preservation:** Loaded JSON objects (`preservedRoot` and each element in `referenceTracks`, plus matching `markers` entries) are retained in memory and merged when saving so unknown keys at top-level and nested objects survive load, edit, and save.

---

## 2. Schema v1 Reference

### Top-Level Fields

| Field | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `format` | `string` | Optional on read, always written | Format identifier; must equal `"takari-project"` when present. |
| `schemaVersion` | `integer` | Yes | Schema version integer. Must equal `1`. |
| `appVersion` | `string` | Optional on read, always written | Takari version string that wrote the file (for example `"0.3.0"`). |
| `script` | `object` | Yes | Lossless embedded ASS/SSA script (see §2.1). |
| `media` | `object` | Optional on read, always written | Linked video and audio paths (see §2.2). |
| `markers` | `array<object>` | Optional on read, always written | Timeline markers (see §2.3). |
| `referenceTracks` | `array<object>` | Optional on read, always written | Reference subtitle tracks (empty array until used; see §2.4). |
| `viewState` | `object` | Optional on read, always written | Saved selection and timeline viewport state (see §2.5). |

### 2.1 `script` (Lossless Embedded ASS/SSA)

`embedAssDocument()` serializes `AssDocument` and splits it into diff-friendly lines while preserving exact bytes. `extractAssBytes()` reconstructs the serialized ASS string byte-for-byte.

| Field | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `bom` | `boolean` | Optional (default `false`) | Whether a UTF-8 BOM (`EF BB BF`) precedes the script. |
| `eol` | `string` | Optional (default `"\n"`) | Uniform line ending: `"\n"` or `"\r\n"`. |
| `lines` | `array<string>` | Yes (unless `raw` is set) | Script lines without line-ending characters. |
| `trailingNewline` | `boolean` | Optional (default `true`) | Whether a final `eol` follows the last element of `lines` (when `lines` is non-empty). |
| `raw` | `string` | Optional fallback | Written only when the input bytes contain mixed line endings or bare `\r` that cannot be represented losslessly via uniform `eol` line splitting. When present on read, `extractAssBytes()` returns `raw` verbatim. |

### 2.2 `media`

Contains `video` and `audio` objects, each with:

| Field | Type | Description |
| :--- | :--- | :--- |
| `relativePath` | `string` | Path relative to the `.takari` file's parent directory (empty when on a different drive/root or unlinked). |
| `absolutePath` | `string` | Normalized absolute path to the media file (empty when unlinked). |

**Media resolution order on open** (`candidateMediaPaths()` in `src/core/TakariProject.cpp`, `resolveExistingMediaPath()` in `src/ui/models/TakariProjectIO.cpp`):
1. `relativePath` resolved against the `.takari` file's directory (if non-empty and exists on disk).
2. `absolutePath` (if non-empty and exists on disk).
3. If neither exists, Takari keeps the project open without crashing, preserves the stored media link on subsequent saves, and prompts the user to relink (outside `offscreen` QPA mode).

### 2.3 `markers`

Array of timeline marker objects (mapped 1:1 to `aegicut::ui::TimelineMarker` in `src/ui/panels/TimelineCanvas.hpp`):

| Field | Type | Description |
| :--- | :--- | :--- |
| `timeMs` | `integer` | Non-negative marker position in milliseconds. |
| `label` | `string` | Marker label text. |
| `comment` | `string` | Marker comment text. |
| `color` | `string` | CSS hex RGB color (for example `"#58ce8a"`). |

### 2.4 `referenceTracks`

Array of reference track objects (empty until Translation Mode or a reference track is used):

| Field | Type | Description |
| :--- | :--- | :--- |
| `id` | `string` | Stable track identifier (`"original"` for the primary Translation Mode snapshot track). |
| `label` | `string` | Human-readable track label (for example `"Original"`). |
| `language` | `string` | Language code/tag. |
| `relativePath` | `string` | Optional relative path to an external reference script. |
| `absolutePath` | `string` | Optional absolute path to an external reference script. |
| `entries` | `array<object>` | Optional inline reference entries `{ "lineId": string, "text": string }`. |

**`lineId` encoding & reconciliation (`src/core/TakariProject.cpp`):**
- Built-in `"original"` entries encode `lineId` as `"row:<index>:sig:<16-hex>"`, where `<16-hex>` is the 64-bit FNV-1a hash of all non-`Text` event fields (`type`, `layer`, `marked`, `start`, `end`, `style`, `actor`, `marginL`, `marginR`, `marginV`, `effect`).
- On open, `reconcileReferenceTrack()` matches entries by exact `(row, sig)` first, then falls back only to a unique unmatched `sig` if lines were reordered. Unmatched or ambiguous entries are never guessed onto another line and trigger an identity warning in the UI.
- In Direct ASS Mode, original lines are snapshotted read-only in memory and nothing is written into `.ass`.

### 2.5 `viewState`

| Field | Type | Description |
| :--- | :--- | :--- |
| `activeRow` | `integer` | Active subtitle row index (clamped to `[0, eventCount - 1]` on open). |
| `playheadMs` | `integer` | Non-negative playhead time in milliseconds. |
| `timelineViewStartSec` | `number` | Non-negative finite timeline horizontal scroll start in seconds. |
| `timelineVisibleSec` | `number` | Positive finite timeline visible span in seconds. |

---

## 3. Dual Mode & Crash Recovery

Handled in `src/ui/app/MainWindowFileIO.cpp`:

| Aspect | Project Mode (`PROJECT`) | Direct ASS Mode (`DIRECT ASS`) |
| :--- | :--- | :--- |
| **Entered via** | Startup, **File → New Project**, opening `.takari`, **File → Save As Project (.takari)...**, or importing non-ASS subtitles | Opening `.ass` or `.ssa` directly |
| **Status bar badge** | `PROJECT` | `DIRECT ASS` |
| **`Ctrl+S` writes** | `.takari` | `.ass` / `.ssa` directly (lossless round-trip) |
| **Export `.ass`** | **File → Export → ASS Subtitle (.ass)...** writes the embedded script unchanged without leaving Project Mode | `Ctrl+S` writes `.ass` directly |
| **Autosave backup** | `recovery.takari` + `recovery.meta` (`mode=project`) | `recovery.ass` + `recovery.meta` |

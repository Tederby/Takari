# Takari

Native C++20 & Qt 6 subtitle and karaoke editor targeting full Aegisub `.ass`/`.ssa` feature parity with an Adobe Premiere Pro-inspired Non-Linear Editor (NLE) interface.

## Roadmap
- **[ROADMAP.md](ROADMAP.md)** — The single forward-looking document: locked product decisions, ordered gates, and the current status board.

## Documentation
`docs/` describes only what is implemented today (see the [Documentation Guideline](docs/DOCS_GUIDELINE.md)).
- **[User Guide](docs/USER_GUIDE.md)** — Workspaces, Premiere Pro vs. Aegisub shortcuts, timeline editing, visual typesetting gizmos, karaoke studio, and export workflows.
- **[Architecture](docs/ARCHITECTURE.md)** — Module map, layer dependency rules (`core` / `media` / `automation` / `ui`), signal/data flow, and Qt/CI gotchas.
- **[Project Format](docs/PROJECT_FORMAT.md)** — `.takari` schema v1 reference, lossless ASS embedding, media link resolution, and Dual Mode behavior.
- **[Documentation Guideline](docs/DOCS_GUIDELINE.md)** — Rules for writing and updating docs.
- **[Contributing](docs/CONTRIBUTING.md)** — Linux & Windows MSYS2 setup, CMake presets, zero-warning C++20/Qt conventions, and testing guide.

## Tech Stack
- **Language & Build:** C++20, CMake (Presets), Ninja, pkg-config
- **UI:** Qt 6 (`Widgets`, `OpenGLWidgets`, `Svg`, `Test`)
- **Media & Subtitle Core:** `libass`, `libmpv`, `FFmpeg` (`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`), `LuaJIT`
- **Quality & Testing:** GoogleTest, QtTest (`QT_QPA_PLATFORM=offscreen`), ASan + UBSan, `clang-tidy`

## Building (Linux)
```bash
cmake --preset linux-debug
cmake --build --preset linux-debug
QT_QPA_PLATFORM=offscreen ctest --preset linux-debug --output-on-failure
```

### ASan + UBSan
```bash
cmake --preset linux-asan
cmake --build --preset linux-asan
QT_QPA_PLATFORM=offscreen ctest --preset linux-asan --output-on-failure
```

## Building (Windows MSYS2 UCRT64)
```bash
cmake --preset windows-ucrt64
cmake --build --preset windows-ucrt64
ctest --preset windows-ucrt64 --output-on-failure
```

To run the full local verification pipeline (static checks, pure-core syntax check, configure, build, and `ctest`) on Windows in one command, or to build only `aegicut_core` via `-DAEGICUT_CORE_ONLY=ON`, see [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md).

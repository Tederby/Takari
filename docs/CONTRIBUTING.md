# Contributing to Takari

> **Verification pending:** this document predates [DOCS_GUIDELINE.md](DOCS_GUIDELINE.md) and has not had a full verification pass against the code yet (tracked as ROADMAP G0, task 5). Treat its claims as unverified until a grounding stamp replaces this note.

## 1. Prerequisites & Dev Setup

### Linux (Ubuntu / Debian)
Install C++20 compiler, CMake, Ninja, pkg-config, Qt 6, media libraries, and GoogleTest:
```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake ninja-build pkg-config \
  qt6-base-dev qt6-svg-dev libgl1-mesa-dev \
  libass-dev libmpv-dev \
  libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev \
  libluajit-5.1-dev libgtest-dev
```

### Windows (MSYS2 UCRT64)
Open an **MSYS2 UCRT64** terminal and install the toolchain and dependencies (matching `.github/workflows/windows-build.yml`):
```bash
pacman -S --needed \
  mingw-w64-ucrt-x86_64-gcc \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-qt6-base \
  mingw-w64-ucrt-x86_64-qt6-svg \
  mingw-w64-ucrt-x86_64-libass \
  mingw-w64-ucrt-x86_64-mpv \
  mingw-w64-ucrt-x86_64-ffmpeg \
  mingw-w64-ucrt-x86_64-luajit \
  mingw-w64-ucrt-x86_64-gtest
```

---

## 2. Building & Testing (CMake Presets)

All presets are defined in `CMakePresets.json`:

### Linux Debug
```bash
cmake --preset linux-debug
cmake --build --preset linux-debug
QT_QPA_PLATFORM=offscreen ctest --preset linux-debug --output-on-failure
```

### Linux ASan + UBSan
```bash
cmake --preset linux-asan
cmake --build --preset linux-asan
QT_QPA_PLATFORM=offscreen ctest --preset linux-asan --output-on-failure
```

### Windows MSYS2 UCRT64 Release
```bash
cmake --preset windows-ucrt64
cmake --build --preset windows-ucrt64
QT_QPA_PLATFORM=offscreen ctest --preset windows-ucrt64 --output-on-failure
```

### Static Analysis (`clang-tidy`)
```bash
clang-tidy -p build/linux-debug src/core/*.cpp src/media/*.cpp src/ui/*/*.cpp
```

### Pure Core Check (Without Qt/Media SDK)
Because `aegicut_core` has zero external dependencies, you can syntax-check or build it standalone with any C++20 compiler:
```bash
g++ -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wnon-virtual-dtor -Werror \
  -fsyntax-only -Isrc src/core/*.cpp
```

---

## 3. Coding Conventions & Strict Warning Policy

Every target links `aegicut_warnings`, which enforces:
```text
-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wnon-virtual-dtor
```

Follow these rules to keep builds at **zero warnings** across GCC, Clang, and CI:
1. **Use `qsizetype` for Qt container/string indices**: Never assign `QString::indexOf`, `QStringList::indexOf`, `QList::size()`, or `QByteArray::size()` directly into `int` without an explicit range-safe cast.
2. **Explicit narrowing conversions**: Avoid implicit `double -> int`, `size_t -> int`, or `int -> size_t` conversions. Use `static_cast<...>` after clamping/bounds checking, and use `std::llround` / `std::lround` for rounded float-to-integer math.
3. **Validate floating-point inputs**: Check `std::isfinite(...)` before applying parsed/computed coordinates, scales, or durations.
4. **Qt 6.4 MOC hygiene**:
   - Never `#include <compare>` in any `Q_OBJECT` header.
   - Always reopen `public:`, `protected:`, or `private:` after a `signals:` block before declaring non-signal methods.
5. **Strict `src/core/` purity**: Never include Qt (`<Q...>`) or media headers in `src/core/`.
6. **Lossless `.ass` round-trip**: Any mutation to `AssDocument` must preserve unmodified sections, UTF-8 BOM, CRLF/LF line endings, comments, extradata, and untouched override tags.
7. **Zero-reflow focus indicators**: Paint focus strips/title bars via `QPainter` (`update()`), never via dynamic QSS `unpolish()`/`polish()` on focus change.

---

## 4. Adding New Components & Unit Tests

### Adding a Pure Core Engine (`src/core/`)
1. Create `src/core/MyEngine.hpp` and `src/core/MyEngine.cpp` in `namespace aegicut::core`.
2. Add `src/core/MyEngine.cpp` to `aegicut_core` in `CMakeLists.txt`.
3. Add GoogleTest unit tests in `tests/test_ass_core.cpp`, `tests/test_karaoke_timeline.cpp`, `tests/test_phase_b_core.cpp`, or a new test target registered via `gtest_discover_tests(...)`.

### Adding a UI Panel or Dialog (`src/ui/`)
1. Place panels in `src/ui/panels/`, dialogs in `src/ui/dialogs/`, reusable controls in `src/ui/widgets/`, and data/undo models in `src/ui/models/`.
2. Ensure every `.hpp` with `Q_OBJECT` has a matching `.cpp` in the same directory so CMake `AUTOMOC` processes it cleanly.
3. Add the `.cpp` file(s) to `aegicut_ui` in `CMakeLists.txt`.
4. Route all document edits through `QUndoStack` (`EditEventCommand`, selection-preserving `BatchEditEventsCommand` for multi-clip mutations, `InsertEventCommand`, `RemoveEventCommand`, or `DocumentSnapshotCommand`) rather than mutating `AssDocument` directly.
5. Keep `src/automation/` (`LuaScriptEngine`) and `src/media/AudioScrubEngine.{hpp,cpp}` free of Qt dependencies so LuaJIT scripting and PCM grain windowing remain cleanly testable with standard C++20 toolchains.
6. Add headless QtTest coverage in `tests/test_ui_shell.cpp` and verify under `QT_QPA_PLATFORM=offscreen` (both `linux-debug` and `linux-asan`).

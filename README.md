# Takari

Native C++20 & Qt 6 subtitle and karaoke editor targeting full Aegisub `.ass`/`.ssa` feature parity with an Adobe Premiere Pro-inspired Non-Linear Editor (NLE) interface.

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

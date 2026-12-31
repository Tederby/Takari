cmake_minimum_required(VERSION 3.22)

project(Takari
    VERSION 0.3.0
    DESCRIPTION "Takari — Native C++20 & Qt 6 Subtitle & Karaoke NLE (Aegisub Parity + Premiere Pro Ergonomics)"
    LANGUAGES CXX
)

option(AEGICUT_BUILD_TESTS "Build AegiCut unit and widget tests" ON)
option(AEGICUT_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(AEGICUT_CORE_ONLY "Build only pure C++20 aegicut_core library and pure-core tests" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT AEGICUT_CORE_ONLY)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    set(CMAKE_AUTOUIC ON)

    # Dependencies
    find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets Svg)
    find_package(PkgConfig REQUIRED)

pkg_check_modules(LIBASS REQUIRED IMPORTED_TARGET libass)

# MSYS2 UCRT64's luajit ships lua5.1.pc with version 2.1.x, which trips mpv.pc's
# "Requires.private: lua5.1 >= 5.1.0" check even though libmpv itself is installed.
# Fall back to direct header + library lookup when pkg-config rejects mpv.pc.
pkg_check_modules(LIBMPV IMPORTED_TARGET mpv)
if(LIBMPV_FOUND)
    add_library(aegicut_libmpv INTERFACE)
    target_link_libraries(aegicut_libmpv INTERFACE PkgConfig::LIBMPV)
else()
    find_path(AEGICUT_MPV_INCLUDE_DIR NAMES mpv/client.h REQUIRED)
    find_library(AEGICUT_MPV_LIBRARY NAMES mpv libmpv-2 mpv-2 REQUIRED)
    message(STATUS "Using direct libmpv fallback: ${AEGICUT_MPV_LIBRARY} (${AEGICUT_MPV_INCLUDE_DIR})")
    add_library(aegicut_libmpv INTERFACE)
    target_include_directories(aegicut_libmpv INTERFACE ${AEGICUT_MPV_INCLUDE_DIR})
    target_link_libraries(aegicut_libmpv INTERFACE ${AEGICUT_MPV_LIBRARY})
endif()

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat
    libavcodec
    libavutil
    libswscale
    libswresample
)
    pkg_check_modules(LUAJIT REQUIRED IMPORTED_TARGET luajit)
endif()

# Common compiler warnings & sanitizers interface target
add_library(aegicut_warnings INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(aegicut_warnings INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
        -Wnon-virtual-dtor
    )
    if(AEGICUT_ENABLE_SANITIZERS)
        target_compile_options(aegicut_warnings INTERFACE
            -fsanitize=address,undefined
            -fno-omit-frame-pointer
        )
        target_link_options(aegicut_warnings INTERFACE
            -fsanitize=address,undefined
        )
    endif()
endif()

# Core ASS/SSA engine (pure C++20, zero UI dependency)
add_library(aegicut_core STATIC
    src/core/AssTime.cpp
    src/core/AssColor.cpp
    src/core/OverrideTag.cpp
    src/core/AssStyle.cpp
    src/core/AssEvent.cpp
    src/core/AssDocument.cpp
    src/core/TimelineOps.cpp
    src/core/KaraokeEngine.cpp
    src/core/KaraokeFxEngine.cpp
    src/core/AudioSyncAnalyzer.cpp
    src/core/KeyframeEngine.cpp
    src/core/TimingProcessor.cpp
    src/core/ResampleEngine.cpp
    src/core/QcAnalyzer.cpp
    src/core/SubtitleFormats.cpp
    src/core/FrameTimeIndex.cpp
    src/core/SyncEngine.cpp
    src/core/SelectAndSort.cpp
    src/core/CommandRegistry.cpp
    src/core/SubtitleDiff.cpp
    src/core/BatchReplace.cpp
    src/core/ExportFilterPipeline.cpp
    src/core/TakariProject.cpp
)
target_include_directories(aegicut_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_core PRIVATE aegicut_warnings)

if(NOT AEGICUT_CORE_ONLY)
# Media engine (libmpv OpenGL video + FFmpeg audio waveform/FFT/keyframes + libass)
add_library(aegicut_media STATIC
    src/media/MediaEnginePlaceholder.cpp
    src/media/AudioScrubEngine.cpp
    src/media/AudioWaveformExtractor.cpp
    src/media/LibassTextMetrics.cpp
    src/media/MkvSubtitleExtractor.cpp
    src/media/MpvVideoWidget.cpp
)
target_include_directories(aegicut_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_media
    PUBLIC
        aegicut_core
        Qt6::Widgets
        Qt6::OpenGLWidgets
        PkgConfig::LIBASS
        aegicut_libmpv
        PkgConfig::FFMPEG
    PRIVATE
        aegicut_warnings
)
if(WIN32)
    target_link_libraries(aegicut_media PRIVATE winmm)
endif()

# Automation 4 / LuaJIT Style & FX scripting engine (zero Qt dependency)
add_library(aegicut_automation STATIC
    src/automation/AutomationPlaceholder.cpp
    src/automation/AssSubsProxy.cpp
    src/automation/LuaStdLib.cpp
    src/automation/LuaScriptEngine.cpp
    src/automation/LuaScriptRegistry.cpp
    src/automation/VisualLuaRecipe.cpp
)
target_include_directories(aegicut_automation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_automation
    PUBLIC
        aegicut_core
        PkgConfig::LUAJIT
    PRIVATE
        aegicut_warnings
)

# UI library (Qt 6 Widgets + QSS resources)
add_library(aegicut_ui STATIC
    src/ui/app/CommandDispatcher.cpp
    src/ui/app/KeymapRegistry.cpp
    src/ui/app/MainWindow.cpp
    src/ui/app/MainWindowWorkspace.cpp
    src/ui/app/MainWindowMenus.cpp
    src/ui/app/MainWindowFileIO.cpp
    src/ui/app/MainWindowShortcuts.cpp
    src/ui/app/MainWindowPlayback.cpp
    src/ui/app/MainWindowSelection.cpp
    src/ui/app/MainWindowEditing.cpp
    src/ui/app/MainWindowKaraoke.cpp
    src/ui/app/MainWindowDialogs.cpp
    src/ui/app/MainWindowAutomation.cpp
    src/ui/automation/QtAutomationHost.cpp
    src/ui/automation/LuaWorkerRunner.cpp
    src/ui/models/SubtitleSelectionModel.cpp
    src/ui/models/SubtitleTableModel.cpp
    src/ui/models/TakariProjectIO.cpp
    src/ui/models/UndoCommands.cpp
    src/ui/widgets/NleWidgets.cpp
    src/ui/widgets/VideoOverlayWidget.cpp
    src/ui/widgets/LuaCodeEditor.cpp
    src/ui/widgets/LuaParamsWidget.cpp
    src/ui/widgets/ExprFieldWidget.cpp
    src/ui/panels/ProgramMonitorPanel.cpp
    src/ui/panels/TimelineCanvas.cpp
    src/ui/panels/TimelineInteraction.cpp
    src/ui/panels/TimelinePanel.cpp
    src/ui/panels/ToolsPanel.cpp
    src/ui/panels/SubtitleGridPanel.cpp
    src/ui/panels/EffectControlsPanel.cpp
    src/ui/panels/EffectControlsSections.cpp
    src/ui/panels/AudioSyncWorkbenchPanel.cpp
    src/ui/panels/LuaLibraryPanel.cpp
    src/ui/panels/LuaStudioPanel.cpp
    src/ui/panels/VisualLuaBuilderWidget.cpp
    src/ui/panels/RawAssEditorPanel.cpp
    src/ui/panels/QcReviewPanel.cpp
    src/ui/panels/ExportHubPanel.cpp
    src/ui/dialogs/StyleManagerDialog.cpp
    src/ui/dialogs/TimingToolsDialog.cpp
    src/ui/dialogs/FindReplaceDialog.cpp
    src/ui/dialogs/ScriptPropertiesDialog.cpp
    src/ui/dialogs/VideoExportDialog.cpp
    src/ui/dialogs/LuaScriptsDialog.cpp
    src/ui/dialogs/AutomationManagerDialog.cpp
    src/ui/dialogs/CommandPaletteDialog.cpp
    src/ui/dialogs/EcosystemDialogs.cpp
    resources/resources.qrc
)
target_include_directories(aegicut_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_ui
    PUBLIC
        Qt6::Widgets
        Qt6::OpenGLWidgets
        Qt6::Svg
        aegicut_core
        aegicut_media
        aegicut_automation
    PRIVATE
        aegicut_warnings
)

# Application executable
set(TAKARI_APP_SOURCES
    src/main.cpp
)
if(WIN32)
    list(APPEND TAKARI_APP_SOURCES resources/takari.rc)
endif()

add_executable(Takari
    ${TAKARI_APP_SOURCES}
)
target_include_directories(Takari PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(Takari
    PRIVATE
        aegicut_ui
        aegicut_media
        aegicut_automation
        aegicut_warnings
)

if(WIN32)
    set_target_properties(Takari PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# Headless CLI executable (zero Qt, libass, or libmpv dependency)
add_executable(takari-cli
    src/cli/main.cpp
)
target_include_directories(takari-cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(takari-cli
    PRIVATE
        aegicut_core
        aegicut_automation
        aegicut_warnings
)
endif()

if(AEGICUT_BUILD_TESTS)
    enable_testing()

    if(AEGICUT_CORE_ONLY)
        find_package(GTest QUIET)
        if(GTest_FOUND)
            include(GoogleTest)
        else()
            message(STATUS "AEGICUT_CORE_ONLY: GTest not found; building aegicut_core library only (pure-core tests skipped).")
        endif()
    else()
        find_package(Qt6 REQUIRED COMPONENTS Test)
        find_package(GTest REQUIRED)
        include(GoogleTest)
    endif()

    if(NOT AEGICUT_CORE_ONLY OR GTest_FOUND)
        add_executable(test_ass_core tests/test_ass_core.cpp)
        target_link_libraries(test_ass_core
            PRIVATE
                aegicut_core
                GTest::gtest_main
                aegicut_warnings
        )
        gtest_discover_tests(test_ass_core)

        add_executable(test_karaoke_timeline tests/test_karaoke_timeline.cpp)
        target_link_libraries(test_karaoke_timeline
            PRIVATE
                aegicut_core
                GTest::gtest_main
                aegicut_warnings
        )
        gtest_discover_tests(test_karaoke_timeline)

        add_executable(test_phase_b_core tests/test_phase_b_core.cpp)
        target_link_libraries(test_phase_b_core
            PRIVATE
                aegicut_core
                GTest::gtest_main
                aegicut_warnings
        )
        gtest_discover_tests(test_phase_b_core)
    endif()

    if(NOT AEGICUT_CORE_ONLY)
        add_executable(test_automation tests/test_automation.cpp)
        target_link_libraries(test_automation
            PRIVATE
                aegicut_automation
                GTest::gtest_main
                aegicut_warnings
        )
        gtest_discover_tests(test_automation)

        add_executable(test_ui_shell tests/test_ui_shell.cpp)
        target_link_libraries(test_ui_shell
            PRIVATE
                aegicut_ui
                Qt6::Test
                aegicut_warnings
        )
        add_test(NAME TestUiShell COMMAND test_ui_shell)
        set_tests_properties(TestUiShell PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()

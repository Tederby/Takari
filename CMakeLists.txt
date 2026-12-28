cmake_minimum_required(VERSION 3.22)

project(AegiCut
    VERSION 0.1.0
    DESCRIPTION "Native C++20 & Qt 6 Subtitle Editor with Premiere Pro NLE Interface"
    LANGUAGES CXX
)

option(AEGICUT_BUILD_TESTS "Build AegiCut unit and widget tests" ON)
option(AEGICUT_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Dependencies
find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets Svg)
find_package(PkgConfig REQUIRED)

pkg_check_modules(LIBASS REQUIRED IMPORTED_TARGET libass)
pkg_check_modules(LIBMPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat
    libavcodec
    libavutil
    libswscale
    libswresample
)
pkg_check_modules(LUAJIT REQUIRED IMPORTED_TARGET luajit)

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
)
target_include_directories(aegicut_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_core PRIVATE aegicut_warnings)

# UI library (Qt 6 Widgets + QSS resources)
add_library(aegicut_ui STATIC
    src/ui/SubtitleTableModel.cpp
    src/ui/UndoCommands.cpp
    src/ui/ProgramMonitorPanel.cpp
    src/ui/TimelinePanel.cpp
    src/ui/EffectControlsPanel.cpp
    src/ui/RawAssEditorPanel.cpp
    src/ui/MainWindow.cpp
    resources/resources.qrc
)
target_include_directories(aegicut_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_ui
    PUBLIC
        Qt6::Widgets
        Qt6::OpenGLWidgets
        Qt6::Svg
        aegicut_core
    PRIVATE
        aegicut_warnings
)

# Placeholder media & automation libraries (wired for upcoming phases)
add_library(aegicut_media STATIC
    src/media/MediaEnginePlaceholder.cpp
)
target_include_directories(aegicut_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_media
    PUBLIC PkgConfig::LIBASS PkgConfig::LIBMPV PkgConfig::FFMPEG
    PRIVATE aegicut_warnings
)

add_library(aegicut_automation STATIC
    src/automation/AutomationPlaceholder.cpp
)
target_include_directories(aegicut_automation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aegicut_automation
    PUBLIC PkgConfig::LUAJIT
    PRIVATE aegicut_warnings
)

# Application executable
add_executable(AegiCut
    src/main.cpp
)
target_include_directories(AegiCut PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(AegiCut
    PRIVATE
        aegicut_ui
        aegicut_media
        aegicut_automation
        aegicut_warnings
)

if(WIN32)
    set_target_properties(AegiCut PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

if(AEGICUT_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    find_package(GTest REQUIRED)
    include(GoogleTest)

    add_executable(test_ass_core tests/test_ass_core.cpp)
    target_link_libraries(test_ass_core
        PRIVATE
            aegicut_core
            GTest::gtest_main
            aegicut_warnings
    )
    gtest_discover_tests(test_ass_core)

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

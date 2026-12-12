cmake_minimum_required(VERSION 3.22.1)

project(campello_widgets VERSION 0.41.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(BUILD_TESTS            "Build universal tests (no GPU required)"       OFF)
option(BUILD_INTEGRATION_TESTS "Build platform-specific integration tests"   OFF)
option(BUILD_EXAMPLES         "Build example applications"                    OFF)
option(CAMPELLO_WIDGETS_TESTER "Build WidgetTester (headless widget tests, inc/campello_widgets/testing/) into the library; on with BUILD_TESTS" OFF)
option(ENABLE_UNITY_BUILD     "Enable Unity Build for faster compilation"     ON)
option(CAMPELLO_GPU_VALIDATION "Enable Vulkan validation layers (debug only)" OFF)

# WebAssembly SIMD (-msimd128), on by default: every browser with WebGPU has
# it. Compiles this directory with it (the library and the third-party code it
# builds); the target passes it on to its consumers below.
option(CAMPELLO_WIDGETS_WASM_SIMD "WebAssembly builds: use SIMD (-msimd128)" ON)
if(EMSCRIPTEN AND CAMPELLO_WIDGETS_WASM_SIMD)
    add_compile_options(-msimd128)
    add_link_options(-msimd128)
endif()
option(BUILD_MATERIAL  "Build the campello_material design system library"  ON)
option(BUILD_CUPERTINO "Build the campello_cupertino design system library" ON)
option(BUILD_UI        "Build the campello_ui design system library"       ON)
option(BUILD_FLUENT    "Build the campello_fluent design system library"   ON)

# Standalone-build equivalent of campello_editor's CAMPELLO_GDK_GAMING_DESKTOP
# (see its TODO.md Phase 4.5): when this repo is built as a FetchContent
# subdirectory of campello_editor's superproject, that project's own
# cmake/platforms/GDK.cmake sets the directory-scoped PLATFORM_GDK variable
# before this file ever runs, which the WIN32 branch below already checks.
# This option exists so campello_widgets is *also* independently GDK-buildable
# on its own (this repo's own CI, or any other consumer) without needing to be
# a subdirectory of that superproject.
option(CAMPELLO_GDK_GAMING_DESKTOP "Build for Microsoft GDK Gaming.Desktop.x64 (see campello_editor's TODO.md Phase 4.5)" OFF)
if(CAMPELLO_GDK_GAMING_DESKTOP)
    set(PLATFORM_GDK TRUE)
endif()

if(BUILD_INTEGRATION_TESTS)
    set(BUILD_TESTS ON)
endif()

# ---------------------------------------------------------------------------
# Unity Build configuration
# ---------------------------------------------------------------------------
if(ENABLE_UNITY_BUILD)
    set(CMAKE_UNITY_BUILD ON)
    set(CMAKE_UNITY_BUILD_BATCH_SIZE 16)
    message(STATUS "Unity Build enabled (batch size: ${CMAKE_UNITY_BUILD_BATCH_SIZE})")
endif()

# ---------------------------------------------------------------------------
# Configuration header
# ---------------------------------------------------------------------------
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/src/campello_widgets_config.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/campello_widgets_config.h
)

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/campello_gpu.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/campello_input.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/vector_math.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/campello_image.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/clipper2.cmake)

# ---------------------------------------------------------------------------
# Platform-specific build
# ---------------------------------------------------------------------------
if(ANDROID)
    include(android.cmake)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    include(macos.cmake)
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    include(ios.cmake)
elseif(WIN32)
    # PLATFORM_GDK is set by campello_editor's cmake/platforms/GDK.cmake
    # (see TODO.md Phase 4.5) before this subdirectory configures.
    if(PLATFORM_GDK)
        include(gdk.cmake)
    else()
        include(windows.cmake)
    endif()
elseif(EMSCRIPTEN)
    include(web.cmake)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(linux.cmake)
else()
    message(FATAL_ERROR "Unsupported platform: ${CMAKE_SYSTEM_NAME}")
endif()

# Built-in fragment programs (ImageFilter::bloom), compiled like an app's
# (cmake/CampelloWidgetsShaders.cmake). The generated headers are committed:
# a consumer builds without slangc; this repo's own build regenerates them.
option(CAMPELLO_WIDGETS_REGENERATE_SHADERS
       "Recompile the built-in fragment programs with slangc" ${PROJECT_IS_TOP_LEVEL})
set(CAMPELLO_WIDGETS_BUILTIN_PROGRAMS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/bloom)
if(CAMPELLO_WIDGETS_REGENERATE_SHADERS)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/CampelloWidgetsShaders.cmake)
    foreach(program bloom_down bloom_combine color_matrix)
        campello_widgets_add_fragment_program(
            TARGET     campello_widgets
            NAME       ${program}
            SLANG      ${CAMPELLO_WIDGETS_BUILTIN_PROGRAMS_DIR}/${program}.slang
            OUTPUT_DIR ${CAMPELLO_WIDGETS_BUILTIN_PROGRAMS_DIR}/generated)
    endforeach()
else()
    target_include_directories(campello_widgets PRIVATE ${CAMPELLO_WIDGETS_BUILTIN_PROGRAMS_DIR}/generated)
endif()

# WidgetTester: for apps' test builds. Kept out of release builds of the
# library (src/testing/ is excluded by every platform's source list).
if(CAMPELLO_WIDGETS_TESTER OR BUILD_TESTS)
    target_sources(campello_widgets PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/testing/widget_tester.cpp)
    target_compile_definitions(campello_widgets PUBLIC CAMPELLO_WIDGETS_HAS_TESTER=1)
endif()

# Consumers compile and link with SIMD too (the link tells wasm-opt to accept it).
if(EMSCRIPTEN AND CAMPELLO_WIDGETS_WASM_SIMD)
    target_compile_options(campello_widgets INTERFACE -msimd128)
    target_link_options(campello_widgets INTERFACE -msimd128)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(BUILD_TESTS)
    include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/googletest.cmake)
    enable_testing()
    add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Design system libraries — campello_ui / campello_material / campello_cupertino
# / campello_fluent
#
# Each is a standalone DesignSystem implementation (see
# inc/campello_widgets/ui/design_system.hpp) that links against
# campello_widgets, never the other way around. Placed after the BUILD_TESTS
# block above so GTest::gtest_main already exists for campello_ui's own
# test target. See TODO.md Phase 16.
# ---------------------------------------------------------------------------
if(BUILD_UI)
    add_subdirectory(campello_ui)
endif()
if(BUILD_MATERIAL)
    add_subdirectory(campello_material)
endif()
if(BUILD_CUPERTINO)
    add_subdirectory(campello_cupertino)
endif()
if(BUILD_FLUENT)
    add_subdirectory(campello_fluent)
endif()

# Cross-cutting abstract-contract suite (needs all three design systems
# defined above plus BUILD_TESTS' GTest, hence the extra guards).
if(BUILD_TESTS AND BUILD_UI AND BUILD_MATERIAL AND BUILD_CUPERTINO)
    add_subdirectory(tests/design_system_contract)
endif()

# ---------------------------------------------------------------------------
# Examples
# ---------------------------------------------------------------------------
if(BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

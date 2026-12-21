cmake_minimum_required(VERSION 3.22.1)

project(campello_widgets VERSION 0.54.0 LANGUAGES CXX)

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

# Packaging (see "Install" below and README.md). Dependencies come from an
# installed package of the pinned minor version when there is one (else they
# are fetched and built from source); `cmake --install` writes a package that
# find_package(campello_widgets CONFIG) reads.
option(CAMPELLO_WIDGETS_USE_INSTALLED_DEPS "Use installed packages of the pinned dependency versions before fetching them" ON)
option(CAMPELLO_WIDGETS_INSTALL "Generate install rules and the find_package package" ${PROJECT_IS_TOP_LEVEL})
include(GNUInstallDirs)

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
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/vector_math.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/campello_image.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/dependencies/clipper2.cmake)

# ---------------------------------------------------------------------------
# Platform-specific build
# ---------------------------------------------------------------------------
# Shared (a library file next to the app) or static (linked into the app).
# Shared by default on Android, macOS, Windows and Linux; iOS and the web are always static. An app can link every campello library statically into its one
# binary: then set this OFF for each of them, or each would carry its own copy.
option(CAMPELLO_WIDGETS_SHARED "Build campello_widgets as a shared library (OFF: static)" ON)
if(CAMPELLO_WIDGETS_SHARED)
    set(CAMPELLO_WIDGETS_LIBRARY_TYPE SHARED)
else()
    set(CAMPELLO_WIDGETS_LIBRARY_TYPE STATIC)
endif()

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

# The sources (and the headers' glyphs) are UTF-8: MSVC reads them in the
# system code page unless told, so text literals like U'。' break. Public:
# the tests, the design systems and apps include the same headers.
if(MSVC)
    target_compile_options(campello_widgets PUBLIC $<$<COMPILE_LANGUAGE:C,CXX>:/utf-8>)
endif()

add_library(campello_widgets::campello_widgets ALIAS campello_widgets)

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

foreach(_cw_design_system campello_ui campello_material campello_cupertino campello_fluent)
    if(TARGET ${_cw_design_system})
        add_library(campello_widgets::${_cw_design_system} ALIAS ${_cw_design_system})
    endif()
endforeach()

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

# ---------------------------------------------------------------------------
# Install: `cmake --install <build>` writes the libraries, headers, the
# fragment-program CMake helpers and lib/cmake/campello_widgets, so that
#
#   find_package(campello_widgets 0.42 CONFIG REQUIRED)
#   target_link_libraries(app PRIVATE campello_widgets::campello_widgets
#                                     campello_widgets::campello_material)
#
# links the prebuilt libraries instead of compiling them. campello_gpu and
# vector_math (public dependencies) are installed with it when this build
# fetched them; campello_image is a shared library installed with it too;
# Clipper2 is linked in. Only shared builds are packaged (macOS, Windows,
# Linux, Android): a static library (iOS, web) would also have to export its
# private dependencies.
# ---------------------------------------------------------------------------
get_target_property(_cw_library_type campello_widgets TYPE)
if(CAMPELLO_WIDGETS_INSTALL AND NOT _cw_library_type STREQUAL "SHARED_LIBRARY")
    message(STATUS "campello_widgets: ${_cw_library_type} on this platform, no install rules")
elseif(CAMPELLO_WIDGETS_INSTALL)
    include(CMakePackageConfigHelpers)
    set(_cw_cmake_dir ${CMAKE_INSTALL_LIBDIR}/cmake/campello_widgets)

    # Installed, the library finds campello_gpu and campello_image next to it.
    if(APPLE)
        set_target_properties(campello_widgets PROPERTIES INSTALL_RPATH "@loader_path")
    elseif(UNIX)
        set_target_properties(campello_widgets PROPERTIES INSTALL_RPATH "$ORIGIN")
    endif()

    set(_cw_install_targets campello_widgets)
    foreach(_cw_design_system campello_ui campello_material campello_cupertino campello_fluent)
        if(TARGET ${_cw_design_system})
            list(APPEND _cw_install_targets ${_cw_design_system})
            install(DIRECTORY ${_cw_design_system}/inc/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
        endif()
    endforeach()
    install(TARGETS ${_cw_install_targets}
        EXPORT campello_widgetsTargets
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY inc/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/campello_widgets_config.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT campello_widgetsTargets
        FILE        campello_widgetsTargets.cmake
        NAMESPACE   campello_widgets::
        DESTINATION ${_cw_cmake_dir})
    install(FILES
        cmake/CampelloWidgetsShaders.cmake
        cmake/CampelloSlang.cmake
        cmake/campello_fragment_embed.cmake
        DESTINATION ${_cw_cmake_dir})

    # Upper bounds of the dependency versions the package accepts (next minor).
    foreach(_cw_dep gpu vm)
        if(_cw_dep STREQUAL "gpu")
            set(_cw_version ${CAMPELLO_WIDGETS_GPU_VERSION})
        else()
            set(_cw_version ${CAMPELLO_WIDGETS_VECTOR_MATH_VERSION})
        endif()
        string(REGEX MATCH "^([0-9]+)\\.([0-9]+)" _cw_match "${_cw_version}")
        math(EXPR _cw_minor "${CMAKE_MATCH_2} + 1")
        set(_cw_${_cw_dep}_next ${CMAKE_MATCH_1}.${_cw_minor})
    endforeach()
    configure_package_config_file(cmake/campello_widgetsConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/campello_widgetsConfig.cmake
        INSTALL_DESTINATION ${_cw_cmake_dir}
        PATH_VARS CMAKE_INSTALL_INCLUDEDIR)
    # 0.x: a minor release may break the API, so only the same minor matches.
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/campello_widgetsConfigVersion.cmake
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion)
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/campello_widgetsConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/campello_widgetsConfigVersion.cmake
        DESTINATION ${_cw_cmake_dir})
endif()

cmake_minimum_required(VERSION 3.22.1)

# The test font (tests/fonts/, SIL OFL) as bytes in a header, so every
# platform's tests have it without files beside them (the web, Android).
set(CW_TEST_FONT ${CMAKE_CURRENT_SOURCE_DIR}/fonts/JetBrainsMono-Regular.ttf)
set(CW_TEST_FONT_HEADER ${CMAKE_CURRENT_BINARY_DIR}/generated/test_font_data.hpp)
if(${CW_TEST_FONT} IS_NEWER_THAN ${CW_TEST_FONT_HEADER})
    file(READ ${CW_TEST_FONT} CW_TEST_FONT_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," CW_TEST_FONT_BYTES "${CW_TEST_FONT_HEX}")
    string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" CW_TEST_FONT_BYTES "${CW_TEST_FONT_BYTES}")
    file(WRITE ${CW_TEST_FONT_HEADER}
        "// Generated from tests/fonts/JetBrainsMono-Regular.ttf (SIL OFL): do not edit.\n"
        "#pragma once\n#include <cstdint>\n"
        "inline constexpr std::uint8_t kTestFontData[] = {\n${CW_TEST_FONT_BYTES}};\n")
endif()

# Universal tests — no GPU/input hardware required
file(GLOB_RECURSE UNIVERSAL_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/universal/*.cpp"
)

# Add testing sources (excluded from main library)
set(TESTING_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing/fidelity.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing/visual_fidelity.cpp"
)

# Offscreen GPU capture: platform-specific draw-backend factory. This wraps
# the same production IDrawBackend (MetalDrawBackend/VulkanDrawBackend/
# D3DDrawBackend) real running apps use — see src/testing/offscreen_draw_backend.hpp.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    list(APPEND TESTING_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing/offscreen_draw_backend_metal.mm")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "Android")
    list(APPEND TESTING_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing/offscreen_draw_backend_vulkan.cpp")
elseif(WIN32)
    list(APPEND TESTING_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing/offscreen_draw_backend_d3d.cpp")
else()
    list(APPEND TESTING_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing/offscreen_draw_backend_stub.cpp")
endif()

if(UNIVERSAL_TEST_SOURCES)
    add_executable(campello_widgets_tests ${UNIVERSAL_TEST_SOURCES} ${TESTING_SOURCES})
    
    # Include directories for stb headers, plus src/ itself so tests can
    # reach backend-internal-but-pure-logic headers (e.g. gpu/stroke_geometry.hpp)
    # the same way src/gpu/*.cpp already includes them ("gpu/foo.hpp").
    target_include_directories(campello_widgets_tests PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing"
        "${CMAKE_CURRENT_SOURCE_DIR}/../src"
    )
    
    target_link_libraries(campello_widgets_tests PRIVATE
        campello_widgets
        campello_image::campello_image  # its own API + the stb_image it carries; widgets links it privately
        GTest::gtest_main
    )

    # Web (run with node): the default 16 MB heap and 64 KB stack are too
    # small for the fidelity tests' framebuffers. Same as the gallery.
    if(EMSCRIPTEN)
        target_link_options(campello_widgets_tests PRIVATE
            -sALLOW_MEMORY_GROWTH=1
            -sSTACK_SIZE=1MB)
    endif()

    # Standalone thematic fidelity harness — renders DesignSystem components to PNG.
    add_executable(campello_widgets_thematic_fidelity
        "${CMAKE_CURRENT_SOURCE_DIR}/visual_fidelity/themed_component_harness.cpp"
        ${TESTING_SOURCES})
    target_include_directories(campello_widgets_thematic_fidelity PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../src/testing"
    )
    target_link_libraries(campello_widgets_thematic_fidelity PRIVATE
        campello_widgets
        campello_image::campello_image  # its own API + the stb_image it carries; widgets links it privately
        campello_ui
        campello_material
        campello_cupertino
        campello_fluent
    )

    # On Windows the DLLs must live next to the test EXEs so they can load
    # them. An OUTPUT-based command that DEPENDS on the DLLs, not a POST_BUILD
    # step on the executables: POST_BUILD only reruns when an executable
    # relinks, so a change confined to campello_widgets.dll (most library
    # edits) left the tests running a stale copy of it (see the same note in
    # examples/gallery/windows/CMakeLists.txt).
    if(WIN32)
        set(_cw_test_dll_stamp ${CMAKE_CURRENT_BINARY_DIR}/campello_widgets_tests_dlls.stamp)
        add_custom_command(
            OUTPUT  ${_cw_test_dll_stamp}
            COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:campello_widgets_tests>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:campello_widgets>
                $<TARGET_FILE:campello_gpu::campello_gpu>
                $<TARGET_FILE:campello_image::campello_image>
                $<TARGET_FILE_DIR:campello_widgets_tests>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:campello_widgets>
                $<TARGET_FILE:campello_gpu::campello_gpu>
                $<TARGET_FILE:campello_image::campello_image>
                $<TARGET_FILE_DIR:campello_widgets_thematic_fidelity>
            COMMAND ${CMAKE_COMMAND} -E touch ${_cw_test_dll_stamp}
            DEPENDS campello_widgets campello_gpu::campello_gpu campello_image::campello_image
                    $<TARGET_FILE:campello_widgets>
                    $<TARGET_FILE:campello_gpu::campello_gpu>
                    $<TARGET_FILE:campello_image::campello_image>
            VERBATIM
        )
        add_custom_target(campello_widgets_tests_copy_dlls DEPENDS ${_cw_test_dll_stamp})
        add_dependencies(campello_widgets_tests campello_widgets_tests_copy_dlls)
        add_dependencies(campello_widgets_thematic_fidelity campello_widgets_tests_copy_dlls)
    endif()

    include(GoogleTest)
    # PRE_TEST defers discovery to ctest time so the post-build copy runs first.
    gtest_discover_tests(campello_widgets_tests DISCOVERY_MODE PRE_TEST)
endif()

# Platform integration tests — require real GPU/input
if(BUILD_INTEGRATION_TESTS)
    file(GLOB_RECURSE PLATFORM_TEST_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/*.cpp"
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        file(GLOB_RECURSE PLATFORM_TEST_OBJC_SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/*.mm"
        )
        list(APPEND PLATFORM_TEST_SOURCES ${PLATFORM_TEST_OBJC_SOURCES})
    endif()
    # EmbeddedApp and the GTK platform menu exist only in the Linux build.
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(FILTER PLATFORM_TEST_SOURCES EXCLUDE REGEX ".*/platform/test_(embedded_app|linux_platform_menu)\\.cpp$")
    endif()
    # <windows.h> defines `near` and `far` (and more) for every file after it
    # in a unity batch: the Windows displays test compiles on its own.
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/platform/test_displays_win.cpp
        PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)

    if(PLATFORM_TEST_SOURCES)
        add_executable(campello_widgets_integration_tests ${PLATFORM_TEST_SOURCES})
        target_link_libraries(campello_widgets_integration_tests PRIVATE campello_widgets
            campello_image::campello_image)  # test_frame_capture: stb_image, carried by campello_image
        target_include_directories(campello_widgets_integration_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/generated)  # test_font_data.hpp
        # Fragment programs for test_fragment_program.cpp, compiled with the
        # helper apps use (slangc downloaded on first configure).
        include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/CampelloWidgetsShaders.cmake)
        foreach(program invert halve uniforms halves)
            campello_widgets_add_fragment_program(
                TARGET campello_widgets_integration_tests
                NAME   test_${program}
                SLANG  ${CMAKE_CURRENT_SOURCE_DIR}/platform/shaders/${program}.slang)
        endforeach()
        if(NOT EMSCRIPTEN)  # the web build gets the browser main below
            target_link_libraries(campello_widgets_integration_tests PRIVATE GTest::gtest_main)
        endif()
        # .mm files must be compiled as Objective-C++ and cannot participate in unity build
        if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
            set_target_properties(campello_widgets_integration_tests PROPERTIES UNITY_BUILD OFF)
            # test_video_frames.mm decodes the gallery's sample video.
            set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/platform/test_video_frames.mm
                PROPERTIES COMPILE_OPTIONS -fobjc-arc)
            target_compile_definitions(campello_widgets_integration_tests PRIVATE
                CAMPELLO_WIDGETS_SAMPLE_VIDEO="${CMAKE_CURRENT_SOURCE_DIR}/../examples/gallery/assets/sample_video.mp4")
            target_link_libraries(campello_widgets_integration_tests PRIVATE
                "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo")
            # test_displays.mm checks the keep-awake power assertion.
            set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/platform/test_displays.mm
                PROPERTIES COMPILE_OPTIONS -fobjc-arc)
            target_link_libraries(campello_widgets_integration_tests PRIVATE "-framework IOKit" "-framework CoreGraphics" "-framework Cocoa" "-framework MetalKit")
        endif()
        if(EMSCRIPTEN)
            # A page run in a browser with real WebGPU, with campello_gpu's
            # runner (headless Chrome through DevTools; see its
            # tests/webgpu/run_in_browser.mjs for CHROME_PATH/CHROME_FLAGS):
            #   node <campello_gpu>/tests/webgpu/run_in_browser.mjs \
            #        tests/campello_widgets_integration_tests.html --timeout=300
            # Blocking GPU waits yield to the browser through ASYNCIFY.
            set(CW_GPU_WEBGPU_TESTS "${campello_gpu_SOURCE_DIR}/tests/webgpu")
            if(NOT EXISTS "${CW_GPU_WEBGPU_TESTS}/gtest_browser_main.cpp")
                message(FATAL_ERROR "Web integration tests need campello_gpu's sources "
                                    "(tests/webgpu/); not found in '${campello_gpu_SOURCE_DIR}'")
            endif()
            target_sources(campello_widgets_integration_tests PRIVATE
                "${CW_GPU_WEBGPU_TESTS}/gtest_browser_main.cpp")
            target_link_libraries(campello_widgets_integration_tests PRIVATE GTest::gtest)
            set_target_properties(campello_widgets_integration_tests PROPERTIES SUFFIX ".html")
            target_link_options(campello_widgets_integration_tests PRIVATE
                -sALLOW_MEMORY_GROWTH=1
                -sSTACK_SIZE=1MB
                -sASYNCIFY_STACK_SIZE=65536
                --shell-file "${CW_GPU_WEBGPU_TESTS}/shell.html")
            find_program(CW_NODE_EXECUTABLE NAMES node nodejs)
            if(CW_NODE_EXECUTABLE)
                add_test(NAME campello_widgets_integration_tests
                    COMMAND ${CW_NODE_EXECUTABLE} "${CW_GPU_WEBGPU_TESTS}/run_in_browser.mjs"
                            $<TARGET_FILE:campello_widgets_integration_tests> --timeout=300)
            endif()
        else()
            include(GoogleTest)
            gtest_discover_tests(campello_widgets_integration_tests)
        endif()
    endif()
endif()

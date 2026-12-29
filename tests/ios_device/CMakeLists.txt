# The GPU tests on a connected iPad or iPhone (Metal on an Apple GPU, which
# the Mac CI and an Intel Mac don't have): chosen tests/universal files built
# into an app that runs them and prints gtest's results. See run.sh.
cmake_minimum_required(VERSION 3.22.1)
project(campello_widgets_device_tests LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 20)

# Everything linked into the app: nothing to embed.
set(CAMPELLO_WIDGETS_SHARED OFF CACHE BOOL "" FORCE)
set(CAMPELLO_GPU_SHARED OFF CACHE BOOL "" FORCE)
set(CAMPELLO_IMAGE_SHARED OFF CACHE BOOL "" FORCE)
set(CAMPELLO_WIDGETS_TESTER ON CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_MATERIAL OFF CACHE BOOL "" FORCE)
set(BUILD_UI OFF CACHE BOOL "" FORCE)
set(BUILD_CUPERTINO OFF CACHE BOOL "" FORCE)
set(BUILD_FLUENT OFF CACHE BOOL "" FORCE)
set(root ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_subdirectory(${root} ${CMAKE_BINARY_DIR}/campello_widgets)
include(${root}/dependencies/googletest.cmake)

# The test files to run (tests/universal/), ;-separated.
set(DEVICE_TESTS "test_layer_blending.cpp;test_blend_formulas.cpp" CACHE STRING "tests/universal files to build in")
set(sources main.mm
    ${root}/src/testing/fidelity.cpp
    ${root}/src/testing/visual_fidelity.cpp
    ${root}/src/testing/offscreen_draw_backend_metal.mm)
foreach(t ${DEVICE_TESTS})
    list(APPEND sources ${root}/tests/universal/${t})
endforeach()

add_executable(campello_widgets_device_tests MACOSX_BUNDLE ${sources})
set_source_files_properties(main.mm PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
set_target_properties(campello_widgets_device_tests PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME          "campello_widgets tests"
    MACOSX_BUNDLE_GUI_IDENTIFIER       "systems.leal.campello-widgets-device-tests"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1.0"
    MACOSX_BUNDLE_INFO_PLIST           "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "16.0")
target_include_directories(campello_widgets_device_tests PRIVATE
    ${root}/tests ${root}/src/testing ${root}/src)
target_compile_options(campello_widgets_device_tests PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(campello_widgets_device_tests PRIVATE
    campello_widgets campello_image::campello_image GTest::gtest
    "-framework UIKit" "-framework Metal" "-framework MetalKit" "-framework CoreText" "-framework CoreGraphics")

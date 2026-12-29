cmake_minimum_required(VERSION 3.22.1)
project(blend_modes_benchmark)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 20)

# Built on its own, against this checkout (Release):
#   cmake -S benchmarks/blend_modes/campello -B build/blend-bench -DCMAKE_BUILD_TYPE=Release
if(NOT TARGET campello_widgets)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../.. ${CMAKE_BINARY_DIR}/campello_widgets)
endif()

add_executable(blend_modes_benchmark MACOSX_BUNDLE main.mm)
set_target_properties(blend_modes_benchmark PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME   "blend modes benchmark"
    MACOSX_BUNDLE_GUI_IDENTIFIER "systems.leal.campello-widgets-blend-bench")
target_link_libraries(blend_modes_benchmark campello_widgets "-framework Cocoa" "-framework Metal" "-framework MetalKit")

cmake_minimum_required(VERSION 3.5.0 FATAL_ERROR)
cmake_policy(SET CMP0077 NEW)

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/CampelloWidgetsDeps.cmake)
set(CAMPELLO_WIDGETS_GPU_VERSION 1.0.0)

# Skip if campello_gpu target is already defined (e.g., by parent project)
if(TARGET campello_gpu OR TARGET campello_gpu::campello_gpu)
    message(STATUS "campello_gpu target already exists, skipping FetchContent")
    campello_widgets_alias(campello_gpu::campello_gpu campello_gpu)
    return()
endif()

campello_widgets_find_installed(campello_gpu ${CAMPELLO_WIDGETS_GPU_VERSION})
if(campello_gpu_FOUND)
    return()
endif()

include(FetchContent)

FetchContent_Declare(
    campello_gpu
    GIT_REPOSITORY https://github.com/rusoleal/campello_gpu.git
    # v1.0.0 by its commit: the tag was moved on its first day, and a build
    # folder that has the first one would keep it. The next version: its tag.
    GIT_TAG        8cd301b61affde441520effcb0cc1ae785837a4a
)

if(NOT campello_gpu_POPULATED)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    FetchContent_Populate(campello_gpu)
    include_directories(${campello_gpu_SOURCE_DIR}/inc)
    # Prevent campello_gpu's own tests from being configured as a subdirectory —
    # v0.3.7 uses CMAKE_SOURCE_DIR in its tests/CMakeLists.txt which resolves to
    # campello_widgets' root when included as a subdirectory.
    set(_saved_BUILD_TESTS "${BUILD_TESTS}")
    set(_saved_BUILD_INTEGRATION_TESTS "${BUILD_INTEGRATION_TESTS}")
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_INTEGRATION_TESTS OFF CACHE BOOL "" FORCE)
    # Installing campello_widgets installs campello_gpu with it (its public
    # dependency); otherwise it stays out of `all` and of the install.
    if(CAMPELLO_WIDGETS_INSTALL)
        add_subdirectory(${campello_gpu_SOURCE_DIR} ${campello_gpu_BINARY_DIR})
    else()
        add_subdirectory(${campello_gpu_SOURCE_DIR} ${campello_gpu_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
    set(BUILD_TESTS "${_saved_BUILD_TESTS}" CACHE BOOL "" FORCE)
    set(BUILD_INTEGRATION_TESTS "${_saved_BUILD_INTEGRATION_TESTS}" CACHE BOOL "" FORCE)
    
    # Disable unity build for campello_gpu - it has naming conflicts with Metal's
    # MTL::Device and MTL::Buffer when using 'using namespace' directives
    if(TARGET campello_gpu)
        set_target_properties(campello_gpu PROPERTIES UNITY_BUILD OFF)
    endif()
endif()

campello_widgets_alias(campello_gpu::campello_gpu campello_gpu)

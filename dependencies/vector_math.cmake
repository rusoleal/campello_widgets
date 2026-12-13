cmake_minimum_required(VERSION 3.5.0 FATAL_ERROR)
cmake_policy(SET CMP0077 NEW)

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/CampelloWidgetsDeps.cmake)
set(CAMPELLO_WIDGETS_VECTOR_MATH_VERSION 0.7.0)

# Skip if vector_math target is already defined (e.g., by parent project)
if(TARGET vector_math OR TARGET vector_math::vector_math)
    message(STATUS "vector_math target already exists, skipping FetchContent")
    campello_widgets_alias(vector_math::vector_math vector_math)
    return()
endif()

campello_widgets_find_installed(vector_math ${CAMPELLO_WIDGETS_VECTOR_MATH_VERSION})
if(vector_math_FOUND)
    return()
endif()

include(FetchContent)

FetchContent_Declare(
    vector_math
    GIT_REPOSITORY https://github.com/rusoleal/vector_math
    GIT_TAG        v${CAMPELLO_WIDGETS_VECTOR_MATH_VERSION}
)

if(NOT vector_math_POPULATED)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    FetchContent_Populate(vector_math)
    include_directories(SYSTEM ${vector_math_SOURCE_DIR}/inc)
    # Installed with campello_widgets (a public dependency), as campello_gpu.
    if(CAMPELLO_WIDGETS_INSTALL)
        add_subdirectory(${vector_math_SOURCE_DIR} ${vector_math_BINARY_DIR})
    else()
        add_subdirectory(${vector_math_SOURCE_DIR} ${vector_math_BINARY_DIR} EXCLUDE_FROM_ALL)
    endif()
endif()

campello_widgets_alias(vector_math::vector_math vector_math)

file(GLOB_RECURSE CAMPELLO_WIDGETS_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
list(FILTER CAMPELLO_WIDGETS_SOURCES EXCLUDE REGEX ".*/src/(macos|ios|windows|linux|gdk|web)/.*")
# src/testing/ is fidelity-testing infrastructure (captureToPng, the offscreen
# GPU capture helpers) that is only compiled into campello_widgets_tests /
# campello_widgets_thematic_fidelity — linking it into the shipped library
# leaves it with unresolved symbols for any non-test executable.
list(FILTER CAMPELLO_WIDGETS_SOURCES EXCLUDE REGEX ".*/src/testing/.*")

add_library(campello_widgets ${CAMPELLO_WIDGETS_LIBRARY_TYPE} ${CAMPELLO_WIDGETS_SOURCES})

# The ink overlay uses SurfaceControl (Android 29+, some of it 31+) as weak
# symbols, checked at run time, so the library still builds for older
# devices. The define must come before any NDK header: its own unit, out of
# the unity build.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/android/ink_overlay.cpp" PROPERTIES
    SKIP_UNITY_BUILD_INCLUSION ON
    COMPILE_DEFINITIONS __ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__)

target_include_directories(campello_widgets
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/inc>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)


target_link_libraries(campello_widgets
    PUBLIC
        campello_gpu::campello_gpu
        vector_math::vector_math
        android
        log
        mediandk
        nativewindow  # AHardwareBuffer (InkOverlay)
        sync          # present fence times (InkOverlay)
    PRIVATE
        # Implementation only: none of their headers is public.
        campello_image::campello_image
        Clipper2::Clipper2
)

target_compile_options(campello_widgets PRIVATE -Wall -Wextra)

file(GLOB_RECURSE CAMPELLO_WIDGETS_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm"
)
list(FILTER CAMPELLO_WIDGETS_SOURCES EXCLUDE REGEX ".*/src/(android|macos|windows|linux|gdk|web)/.*")
# src/testing/ is fidelity-testing infrastructure (captureToPng, the offscreen
# GPU capture helpers) that is only compiled into campello_widgets_tests /
# campello_widgets_thematic_fidelity — linking it into the shipped library
# leaves it with unresolved symbols for any non-test executable.
list(FILTER CAMPELLO_WIDGETS_SOURCES EXCLUDE REGEX ".*/src/testing/.*")
# iOS uses the shared Metal backend (src/gpu/metal/), not Vulkan.
list(FILTER CAMPELLO_WIDGETS_SOURCES EXCLUDE REGEX ".*/src/gpu/vulkan/.*")

add_library(campello_widgets STATIC ${CAMPELLO_WIDGETS_SOURCES})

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
    PRIVATE
        # Implementation only: none of their headers is public.
        campello_image::campello_image
        Clipper2::Clipper2
        "-framework UIKit"
        "-framework Metal"
        "-framework MetalKit"
        "-framework CoreText"
        "-framework CoreGraphics"
        "-framework Foundation"
        "-framework CFNetwork"
        "-framework CoreFoundation"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreVideo"
)

target_compile_options(campello_widgets PRIVATE -Wall -Wextra)

# Enable Automatic Reference Counting for Objective-C++ files.
# This is required for __weak and modern property attributes (strong, weak).
# The flag is ignored for regular C++ sources, so we apply it to all files.
target_compile_options(campello_widgets PRIVATE -fobjc-arc)

# Disable unity build for campello_widgets - it contains .mm (Objective-C++) files
# that cannot be combined with regular C++ files in a unity build
set_target_properties(campello_widgets PROPERTIES UNITY_BUILD OFF)

# campello_widgets_add_fragment_program(): compiles an app's fragment
# program (Slang, see inc/campello_widgets/shaders/fragment.slang) for every
# backend this host can compile for, and generates headers with the
# binaries and their reflection (USER_SHADERS_PROPOSAL.md).
#
#   include(<campello_widgets>/cmake/CampelloWidgetsShaders.cmake)
#   campello_widgets_add_fragment_program(
#       TARGET     my_app                        # gets the dependency and include dir
#       NAME       scanlines                     # a C++ identifier
#       SLANG      shaders/scanlines.slang       # defines shade()
#       OUTPUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shaders/generated   # optional
#       DEPENDS    shaders/common.slang)         # optional: files it #includes
#
#   #include "scanlines_program.h"
#   auto program = cw::FragmentProgram::fromDesc(scanlines_program::desc());
#
# Generates <OUTPUT_DIR>/<NAME>_program.h, and per backend <NAME>_metal.h
# (macOS, iOS, iOS simulator; on Apple hosts), <NAME>_spirv.h (Vulkan),
# <NAME>_wgsl.h (WebGPU) and <NAME>_dxil.h (Direct3D 12; on Windows hosts
# with the Windows SDK's dxc). With OUTPUT_DIR in the source tree the headers
# can be committed: a host that can't compile a backend (no slangc, no
# Metal compiler) keeps the committed one. Default OUTPUT_DIR: the build
# tree.
#
# Committed headers stay byte-identical across hosts: each backend's is
# written by one host family. Metal comes from Apple hosts and DXIL from
# Windows ones, the only hosts that compile them. SPIR-V and WGSL compile
# anywhere, but slangc numbers SPIR-V ids differently per host (same
# program), so only hosts with CAMPELLO_WIDGETS_COMMIT_PORTABLE_HEADERS (by
# default Apple ones) write them to OUTPUT_DIR. Other hosts write theirs to
# the build tree, where they shadow the committed ones.

include("${CMAKE_CURRENT_LIST_DIR}/CampelloSlang.cmake")
set(CAMPELLO_WIDGETS_SHADER_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL "")
# Headers (fragment.slang): the source tree's inc/, or in an installed package
# the include directory campello_widgetsConfig.cmake sets before including this.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../inc/campello_widgets")
    set(CAMPELLO_WIDGETS_SHADER_INCLUDE_DIR "${CMAKE_CURRENT_LIST_DIR}/../inc" CACHE INTERNAL "")
endif()
set(CAMPELLO_WIDGETS_IOS_SHADER_TARGET "16.0" CACHE STRING "iOS deployment target for app fragment programs")
if(CMAKE_HOST_APPLE)
    set(_campello_portable_default ON)
else()
    set(_campello_portable_default OFF)
endif()
option(CAMPELLO_WIDGETS_COMMIT_PORTABLE_HEADERS
       "Write fragment programs' SPIR-V and WGSL headers to OUTPUT_DIR (else to the build tree)"
       ${_campello_portable_default})

function(campello_widgets_add_fragment_program)
    cmake_parse_arguments(ARG "" "TARGET;NAME;SLANG;OUTPUT_DIR" "DEPENDS" ${ARGN})
    if(NOT ARG_TARGET OR NOT ARG_NAME OR NOT ARG_SLANG)
        message(FATAL_ERROR "campello_widgets_add_fragment_program: TARGET, NAME and SLANG are required")
    endif()
    if(NOT ARG_NAME MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR "campello_widgets_add_fragment_program: NAME must be a C++ identifier")
    endif()
    get_filename_component(source "${ARG_SLANG}" ABSOLUTE)
    if(NOT ARG_OUTPUT_DIR)
        set(ARG_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/campello_fragment_programs")
    endif()
    set(out "${ARG_OUTPUT_DIR}")
    # Headers this host must not commit (see above) go here; it comes first
    # on the include path, so they shadow the committed ones.
    set(build_out "${CMAKE_CURRENT_BINARY_DIR}/campello_fragment_programs")
    if(CAMPELLO_WIDGETS_COMMIT_PORTABLE_HEADERS)
        set(portable_out "${out}")
    else()
        set(portable_out "${build_out}")
    endif()
    set(work "${build_out}/${ARG_NAME}")
    file(MAKE_DIRECTORY "${out}" "${work}")

    set(inc "${CAMPELLO_WIDGETS_SHADER_INCLUDE_DIR}")
    set(embed "${CAMPELLO_WIDGETS_SHADER_CMAKE_DIR}/campello_fragment_embed.cmake")
    file(GLOB contract "${inc}/campello_widgets/shaders/*.slang")

    # The app's shade() wrapped in the engine's entry points.
    set(entry "${work}/${ARG_NAME}_entry.slang")
    file(CONFIGURE OUTPUT "${entry}" CONTENT
        "#include \"${source}\"\n#include \"campello_widgets/shaders/fragment_entry.slang\"\n")
    set(slang_args "${entry}" -I "${inc}" -entry vertexMain -stage vertex -entry fragmentMain -stage fragment)
    set(deps "${source}" ${contract} "${embed}")
    foreach(dep IN LISTS ARG_DEPENDS)
        get_filename_component(dep "${dep}" ABSOLUTE)
        list(APPEND deps "${dep}")
    endforeach()

    campello_find_slangc(slangc)
    set(outputs "")
    if(slangc)
        # Vulkan: clip-space Y points down; invert so uv (0,0) is top-left as elsewhere.
        add_custom_command(
            OUTPUT "${portable_out}/${ARG_NAME}_spirv.h"
            COMMAND "${slangc}" ${slang_args} -target spirv -fvk-invert-y
                    -o "${work}/${ARG_NAME}.spv" -reflection-json "${work}/${ARG_NAME}_spirv.json"
            COMMAND "${CMAKE_COMMAND}" -DNAME=${ARG_NAME} -DKIND=spirv
                    "-DREFLECTION=${work}/${ARG_NAME}_spirv.json"
                    "-DBINARIES=spirv=${work}/${ARG_NAME}.spv"
                    "-DOUT=${portable_out}/${ARG_NAME}_spirv.h" -P "${embed}"
            DEPENDS ${deps}
            COMMENT "Fragment program ${ARG_NAME}: SPIR-V"
            VERBATIM)
        list(APPEND outputs "${portable_out}/${ARG_NAME}_spirv.h")

        add_custom_command(
            OUTPUT "${portable_out}/${ARG_NAME}_wgsl.h"
            COMMAND "${slangc}" ${slang_args} -target wgsl
                    -o "${work}/${ARG_NAME}.wgsl" -reflection-json "${work}/${ARG_NAME}_wgsl.json"
            COMMAND "${CMAKE_COMMAND}" -DNAME=${ARG_NAME} -DKIND=wgsl
                    "-DREFLECTION=${work}/${ARG_NAME}_wgsl.json"
                    "-DBINARIES=wgsl=${work}/${ARG_NAME}.wgsl"
                    "-DOUT=${portable_out}/${ARG_NAME}_wgsl.h" -P "${embed}"
            DEPENDS ${deps}
            COMMENT "Fragment program ${ARG_NAME}: WGSL"
            VERBATIM)
        list(APPEND outputs "${portable_out}/${ARG_NAME}_wgsl.h")

        if(CMAKE_HOST_WIN32)
            # Direct3D 12: Slang to HLSL, one file per entry point, then
            # DXIL with dxc. dxc ships with the Windows SDK (bin/<version>/
            # x64), not on PATH: newest SDK first.
            file(GLOB sdk_bins LIST_DIRECTORIES true "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/10.*")
            list(SORT sdk_bins COMPARE NATURAL ORDER DESCENDING)
            list(TRANSFORM sdk_bins APPEND "/x64")
            find_program(CAMPELLO_WIDGETS_DXC dxc HINTS ${sdk_bins})
            if(CAMPELLO_WIDGETS_DXC)
                set(hlsl_vs "${work}/${ARG_NAME}_vertex.hlsl")
                set(hlsl_ps "${work}/${ARG_NAME}_fragment.hlsl")
                add_custom_command(
                    OUTPUT "${out}/${ARG_NAME}_dxil.h"
                    COMMAND "${slangc}" "${entry}" -I "${inc}" -target hlsl
                            -entry vertexMain -stage vertex -o "${hlsl_vs}"
                    COMMAND "${slangc}" "${entry}" -I "${inc}" -target hlsl
                            -entry fragmentMain -stage fragment -o "${hlsl_ps}"
                            -reflection-json "${work}/${ARG_NAME}_dxil.json"
                    COMMAND "${CAMPELLO_WIDGETS_DXC}" -nologo -T vs_6_0 -E vertexMain
                            -Fo "${work}/${ARG_NAME}_vs.dxil" "${hlsl_vs}"
                    COMMAND "${CAMPELLO_WIDGETS_DXC}" -nologo -T ps_6_0 -E fragmentMain
                            -Fo "${work}/${ARG_NAME}_ps.dxil" "${hlsl_ps}"
                    COMMAND "${CMAKE_COMMAND}" -DNAME=${ARG_NAME} -DKIND=dxil
                            "-DREFLECTION=${work}/${ARG_NAME}_dxil.json"
                            "-DBINARIES=dxil=${work}/${ARG_NAME}_ps.dxil"
                            "-DVERTEX=${work}/${ARG_NAME}_vs.dxil"
                            "-DOUT=${out}/${ARG_NAME}_dxil.h" -P "${embed}"
                    DEPENDS ${deps}
                    COMMENT "Fragment program ${ARG_NAME}: DXIL"
                    VERBATIM)
                list(APPEND outputs "${out}/${ARG_NAME}_dxil.h")
            else()
                message(STATUS "Fragment program ${ARG_NAME}: no dxc (Windows SDK), keeping the DXIL header in ${out}")
            endif()
        endif()

        if(CMAKE_HOST_APPLE)
            # One Metal source, a metallib per SDK this Xcode has.
            set(metal_cmds "")
            set(variants "")
            foreach(spec "macosx|macos|" "iphoneos|ios|-mios-version-min=${CAMPELLO_WIDGETS_IOS_SHADER_TARGET}"
                         "iphonesimulator|ios_simulator|-mios-simulator-version-min=${CAMPELLO_WIDGETS_IOS_SHADER_TARGET}")
                string(REPLACE "|" ";" parts "${spec}")
                list(GET parts 0 sdk)
                list(GET parts 1 variant)
                list(LENGTH parts nparts)
                set(flag "")
                if(nparts GREATER 2)
                    list(GET parts 2 flag)
                endif()
                execute_process(COMMAND xcrun -sdk ${sdk} -f metal
                                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
                if(rc EQUAL 0)
                    set(air "${work}/${ARG_NAME}_${variant}.air")
                    set(lib "${work}/${ARG_NAME}_${variant}.metallib")
                    if(flag)
                        list(APPEND metal_cmds COMMAND xcrun -sdk ${sdk} metal ${flag} -c "${work}/${ARG_NAME}.metal" -o "${air}")
                    else()
                        list(APPEND metal_cmds COMMAND xcrun -sdk ${sdk} metal -c "${work}/${ARG_NAME}.metal" -o "${air}")
                    endif()
                    list(APPEND metal_cmds COMMAND xcrun -sdk ${sdk} metallib "${air}" -o "${lib}")
                    list(APPEND variants "${variant}=${lib}")
                endif()
            endforeach()
            if(variants)
                list(JOIN variants "|" variants_arg)
                add_custom_command(
                    OUTPUT "${out}/${ARG_NAME}_metal.h"
                    COMMAND "${slangc}" ${slang_args} -target metal
                            -o "${work}/${ARG_NAME}.metal" -reflection-json "${work}/${ARG_NAME}_metal.json"
                    ${metal_cmds}
                    COMMAND "${CMAKE_COMMAND}" -DNAME=${ARG_NAME} -DKIND=metal
                            "-DREFLECTION=${work}/${ARG_NAME}_metal.json"
                            "-DBINARIES=${variants_arg}"
                            "-DOUT=${out}/${ARG_NAME}_metal.h" -P "${embed}"
                    DEPENDS ${deps}
                    COMMENT "Fragment program ${ARG_NAME}: Metal"
                    VERBATIM)
                list(APPEND outputs "${out}/${ARG_NAME}_metal.h")
            endif()
        endif()
    else()
        message(STATUS "Fragment program ${ARG_NAME}: no slangc, using the headers in ${out}")
    endif()

    # The program: every backend header that exists. Written to the build
    # tree too, so its quoted includes find the shadowing headers first.
    set(program_header
"// Generated by campello_widgets_add_fragment_program(): do not edit.
#pragma once

#include <campello_widgets/ui/fragment_program.hpp>

#if __has_include(\"${ARG_NAME}_metal.h\")
#include \"${ARG_NAME}_metal.h\"
#define CAMPELLO_${ARG_NAME}_HAS_METAL 1
#endif
#if __has_include(\"${ARG_NAME}_spirv.h\")
#include \"${ARG_NAME}_spirv.h\"
#define CAMPELLO_${ARG_NAME}_HAS_SPIRV 1
#endif
#if __has_include(\"${ARG_NAME}_wgsl.h\")
#include \"${ARG_NAME}_wgsl.h\"
#define CAMPELLO_${ARG_NAME}_HAS_WGSL 1
#endif
#if __has_include(\"${ARG_NAME}_dxil.h\")
#include \"${ARG_NAME}_dxil.h\"
#define CAMPELLO_${ARG_NAME}_HAS_DXIL 1
#endif

namespace ${ARG_NAME}_program
{
inline const systems::leal::campello_widgets::FragmentProgramDesc& desc()
{
    static const systems::leal::campello_widgets::FragmentProgramDesc program = [] {
        systems::leal::campello_widgets::FragmentProgramDesc d;
        d.name = \"${ARG_NAME}\";
#ifdef CAMPELLO_${ARG_NAME}_HAS_METAL
        ${ARG_NAME}_program_detail::add_metal(d);
#endif
#ifdef CAMPELLO_${ARG_NAME}_HAS_SPIRV
        ${ARG_NAME}_program_detail::add_spirv(d);
#endif
#ifdef CAMPELLO_${ARG_NAME}_HAS_WGSL
        ${ARG_NAME}_program_detail::add_wgsl(d);
#endif
#ifdef CAMPELLO_${ARG_NAME}_HAS_DXIL
        ${ARG_NAME}_program_detail::add_dxil(d);
#endif
        return d;
    }();
    return program;
}
}
")
    file(CONFIGURE OUTPUT "${out}/${ARG_NAME}_program.h" CONTENT "${program_header}")
    if(NOT build_out STREQUAL out)
        file(CONFIGURE OUTPUT "${build_out}/${ARG_NAME}_program.h" CONTENT "${program_header}")
    endif()

    if(outputs)
        add_custom_target(${ARG_TARGET}_${ARG_NAME}_fragment_program DEPENDS ${outputs})
        add_dependencies(${ARG_TARGET} ${ARG_TARGET}_${ARG_NAME}_fragment_program)
    endif()
    target_include_directories(${ARG_TARGET} BEFORE PRIVATE "${build_out}")
    target_include_directories(${ARG_TARGET} PRIVATE "${out}")
endfunction()

# Script mode (cmake -P), run by campello_widgets_add_fragment_program():
# embeds one backend's compiled fragment program and what slangc's
# reflection says about it (uniform offsets, bindings) in a header.
#
#   -DNAME=<program> -DKIND=metal|spirv|wgsl|dxil -DREFLECTION=<json>
#   -DBINARIES="<variant>=<file>|..."   (metal: macos, ios, ios_simulator)
#   -DVERTEX=<file>                     (dxil: the vertex stage; BINARIES has the pixel one)
#   -DOUT=<header>

foreach(var NAME KIND REFLECTION BINARIES OUT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "campello_fragment_embed: ${var} is required")
    endif()
endforeach()

file(READ "${REFLECTION}" json)

# --- Bindings and the uniform block ----------------------------------------
set(builtins "{}")
set(uniforms_binding "{}")
set(sampler "{}")
set(mask "{}")
set(inputs_list "")
set(uniform_param -1)
set(input_count 0)

function(binding_of index out)
    string(JSON type_kind GET "${json}" parameters ${index} type kind)
    string(JSON slot GET "${json}" parameters ${index} binding index)
    if(type_kind STREQUAL "constantBuffer")
        set(kind buffer)
    elseif(type_kind STREQUAL "resource")
        set(kind texture)
    elseif(type_kind STREQUAL "samplerState")
        set(kind sampler)
    else()
        message(FATAL_ERROR "${NAME}: unsupported shader parameter kind '${type_kind}'")
    endif()
    set(${out} "{cw::FragmentBinding::Kind::${kind}, ${slot}u}" PARENT_SCOPE)
endfunction()

string(JSON count LENGTH "${json}" parameters)
math(EXPR last "${count} - 1")
foreach(i RANGE ${last})
    string(JSON pname GET "${json}" parameters ${i} name)
    binding_of(${i} b)
    if(pname STREQUAL "campelloBuiltins")
        set(builtins "${b}")
    elseif(pname STREQUAL "campelloSampler")
        set(sampler "${b}")
    elseif(pname STREQUAL "campelloMask")
        set(mask "${b}")
    elseif(pname MATCHES "^campelloInput([0-3])$")
        set(input_${CMAKE_MATCH_1} "${b}")
        math(EXPR n "${CMAKE_MATCH_1} + 1")
        if(n GREATER input_count)
            set(input_count ${n})
        endif()
    else()
        string(JSON type_kind GET "${json}" parameters ${i} type kind)
        if(NOT type_kind STREQUAL "constantBuffer")
            message(FATAL_ERROR "${NAME}: '${pname}' isn't part of the contract: declare inputs with CAMPELLO_SAMPLER and uniforms with CAMPELLO_UNIFORMS")
        endif()
        if(NOT uniform_param EQUAL -1)
            message(FATAL_ERROR "${NAME}: one CAMPELLO_UNIFORMS block per program")
        endif()
        set(uniform_param ${i})
        set(uniforms_binding "${b}")
    endif()
endforeach()
if(input_count GREATER 0)
    math(EXPR last_input "${input_count} - 1")
    foreach(i RANGE ${last_input})
        if(NOT DEFINED input_${i})
            message(FATAL_ERROR "${NAME}: inputs must be numbered from 0 without gaps (no input ${i})")
        endif()
        list(APPEND inputs_list "${input_${i}}")
    endforeach()
endif()
list(JOIN inputs_list ", " inputs)

# --- Uniform floats: names, and each float's byte offset ---------------------
set(offsets "")
set(names "")
set(float_index 0)
set(block_bytes 0)

function(field_floats field_json out_count out_stride)
    # Floats in one element (scalar 1, vector n) and the array stride.
    string(JSON kind GET "${field_json}" type kind)
    if(kind STREQUAL "scalar")
        string(JSON st GET "${field_json}" type scalarType)
        if(NOT st STREQUAL "float32")
            message(FATAL_ERROR "${NAME}: uniforms are floats (found ${st})")
        endif()
        set(${out_count} 1 PARENT_SCOPE)
    elseif(kind STREQUAL "vector")
        string(JSON n GET "${field_json}" type elementCount)
        set(${out_count} ${n} PARENT_SCOPE)
    else()
        message(FATAL_ERROR "${NAME}: uniforms are float, float2-4 or arrays of them (found ${kind})")
    endif()
endfunction()

if(NOT uniform_param EQUAL -1)
    string(JSON fields GET "${json}" parameters ${uniform_param} type elementType fields)
    string(JSON nfields LENGTH "${fields}")
    if(nfields GREATER 0)
        math(EXPR lastf "${nfields} - 1")
        foreach(f RANGE ${lastf})
            string(JSON field GET "${fields}" ${f})
            string(JSON fname GET "${field}" name)
            string(JSON base GET "${field}" binding offset)
            string(JSON fsize GET "${field}" binding size)
            string(JSON kind GET "${field}" type kind)
            set(first ${float_index})
            if(kind STREQUAL "array")
                string(JSON elements GET "${field}" type elementCount)
                string(JSON stride GET "${field}" type uniformStride)
                string(JSON element GET "${field}" type elementType)
                set(wrapped "{\"type\":${element}}")
                field_floats("${wrapped}" per_element unused)
                math(EXPR last_e "${elements} - 1")
                foreach(e RANGE ${last_e})
                    math(EXPR last_c "${per_element} - 1")
                    foreach(c RANGE ${last_c})
                        math(EXPR off "${base} + ${e} * ${stride} + ${c} * 4")
                        list(APPEND offsets ${off})
                        math(EXPR float_index "${float_index} + 1")
                    endforeach()
                endforeach()
            else()
                field_floats("${field}" n unused)
                math(EXPR last_c "${n} - 1")
                foreach(c RANGE ${last_c})
                    math(EXPR off "${base} + ${c} * 4")
                    list(APPEND offsets ${off})
                    math(EXPR float_index "${float_index} + 1")
                endforeach()
            endif()
            math(EXPR floats "${float_index} - ${first}")
            list(APPEND names "{\"${fname}\", ${first}u, ${floats}u}")
            math(EXPR end "${base} + ${fsize}")
            if(end GREATER block_bytes)
                set(block_bytes ${end})
            endif()
        endforeach()
    endif()
endif()
# Uniform buffers are bound in 16-byte units.
math(EXPR block_bytes "((${block_bytes} + 15) / 16) * 16")
list(JOIN offsets "u, " offsets_text)
if(offsets_text)
    set(offsets_text "${offsets_text}u")
endif()
list(JOIN names ", " names_text)

# --- Binaries -------------------------------------------------------------
set(arrays "")
set(pushes "")
string(REPLACE "|" ";" binaries "${BINARIES}")
foreach(entry IN LISTS binaries)
    if(NOT entry MATCHES "^([a-z_]+)=(.+)$")
        message(FATAL_ERROR "campello_fragment_embed: bad binary entry '${entry}'")
    endif()
    set(variant "${CMAKE_MATCH_1}")
    set(file "${CMAKE_MATCH_2}")
    if(variant STREQUAL "macos")
        set(target metalMacOS)
    elseif(variant STREQUAL "ios")
        set(target metalIOS)
    elseif(variant STREQUAL "ios_simulator")
        set(target metalIOSSimulator)
    elseif(variant STREQUAL "spirv")
        set(target spirv)
    elseif(variant STREQUAL "wgsl")
        set(target wgsl)
    elseif(variant STREQUAL "dxil")
        set(target dxil)
    else()
        message(FATAL_ERROR "campello_fragment_embed: unknown variant '${variant}'")
    endif()
    file(READ "${file}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    if(variant STREQUAL "wgsl")
        # Text: LF line ends on every host (slangc writes CRLF on Windows).
        string(REPLACE "0x0d,0x0a," "0x0a," bytes "${bytes}")
    endif()
    string(LENGTH "${bytes}" bytes_length)
    math(EXPR size "${bytes_length} / 5")
    if(variant STREQUAL "wgsl")
        string(APPEND bytes "0x00,")  # NUL-terminated, size without it
    endif()
    # Lines of 32 bytes.
    string(REGEX REPLACE "((0x..,){32})" "\\1\n        " bytes "${bytes}")
    string(APPEND arrays "    static const std::uint8_t ${variant}[] = {\n        ${bytes}\n    };\n")
    string(APPEND pushes "    d.binaries.push_back(make(cw::FragmentTarget::${target}, ${variant}, ${size}u));\n")
endforeach()

# DXIL: a blob holds one stage; the vertex stage rides with the pixel one.
if(DEFINED VERTEX)
    file(READ "${VERTEX}" hex HEX)
    string(LENGTH "${hex}" hex_length)
    math(EXPR size "${hex_length} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(REGEX REPLACE "((0x..,){32})" "\\1\n        " bytes "${bytes}")
    string(APPEND arrays "    static const std::uint8_t vertex[] = {\n        ${bytes}\n    };\n")
    string(APPEND pushes "    d.binaries.back().vertex_data = vertex;\n    d.binaries.back().vertex_size = ${size}u;\n")
endif()

set(header "// Generated by campello_widgets_add_fragment_program() from ${NAME}: do not edit.
#pragma once

#include <campello_widgets/ui/fragment_program.hpp>

#include <cstdint>

namespace ${NAME}_program_detail
{
inline void add_${KIND}(systems::leal::campello_widgets::FragmentProgramDesc& d)
{
    namespace cw = systems::leal::campello_widgets;
${arrays}
    const auto make = [](cw::FragmentTarget target, const std::uint8_t* data, std::size_t size) {
        cw::FragmentProgramBinary b;
        b.target = target;
        b.data = data;
        b.size = size;
        b.uniform_bytes = ${block_bytes}u;
        b.float_offsets = {${offsets_text}};
        b.builtins = ${builtins};
        b.uniforms = ${uniforms_binding};
        b.sampler = ${sampler};
        b.mask = ${mask};
        b.inputs = {${inputs}};
        return b;
    };
    if (d.uniforms.empty()) d.uniforms = {${names_text}};
    d.float_count = ${float_index}u;
    d.input_count = ${input_count}u;
${pushes}}
}
")
# Only rewrite when it changes (the header may be committed).
if(EXISTS "${OUT}")
    file(READ "${OUT}" old)
    if(old STREQUAL header)
        return()
    endif()
endif()
file(WRITE "${OUT}" "${header}")

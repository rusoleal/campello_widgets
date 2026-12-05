# campello_find_slangc(<out_var>): the Slang compiler for app fragment
# programs (USER_SHADERS_PROPOSAL.md). In order:
#   1. CAMPELLO_SLANGC (a path), or slangc in $SLANG_DIR/bin or on PATH;
#   2. the pinned release below, downloaded once into the build tree and
#      checked against its SHA-256 (CAMPELLO_SLANG_DOWNLOAD=OFF to forbid).
# <out_var> is empty if there is none: callers then use committed headers.
#
# Slang: https://github.com/shader-slang/slang, Apache-2.0 WITH
# LLVM-exception. A build tool only: nothing of it is linked or shipped.

set(CAMPELLO_SLANG_VERSION "2026.23.1")
option(CAMPELLO_SLANG_DOWNLOAD "Download the pinned slangc when none is installed" ON)

function(campello_find_slangc out_var)
    if(CAMPELLO_SLANGC AND EXISTS "${CAMPELLO_SLANGC}")
        set(${out_var} "${CAMPELLO_SLANGC}" PARENT_SCOPE)
        return()
    endif()
    find_program(_campello_slangc slangc HINTS "$ENV{SLANG_DIR}/bin" NO_CACHE)
    if(_campello_slangc)
        set(${out_var} "${_campello_slangc}" PARENT_SCOPE)
        return()
    endif()
    set(${out_var} "" PARENT_SCOPE)
    if(NOT CAMPELLO_SLANG_DOWNLOAD)
        return()
    endif()

    # The pinned release, per host.
    set(v "${CAMPELLO_SLANG_VERSION}")
    if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$")
        set(arch aarch64)
    else()
        set(arch x86_64)
    endif()
    if(CMAKE_HOST_APPLE)
        set(os macos)
    elseif(CMAKE_HOST_WIN32)
        set(os windows)
    else()
        set(os linux)
    endif()
    set(hashes
        macos-x86_64=7133f615559b3ce894fbb38602c73754ab56dd219afad394d3196ff9f82115b5
        macos-aarch64=34b09a55e2c3b1417e11846a259638f178b725c74613b04e863c095016fb21c6
        linux-x86_64=2f62c0dec237609f810f9a0cdec8c1ee70e84c272a98d51f351773ff0657fdea
        linux-aarch64=a639419b4b4c3ec37e33841384f608a37967f2085b94d473ddbe41b7d77c7444
        windows-x86_64=76382805ade1a6569d86f75c37b1460d938967fa741ea5820e54152058ab06e5
        windows-aarch64=c2cfe9d92588cc359b757f63117e9cd7740afb97bffaad86de50fea4f62f023c)
    set(hash "")
    foreach(entry IN LISTS hashes)
        if(entry MATCHES "^${os}-${arch}=(.+)$")
            set(hash "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    if(NOT hash)
        message(WARNING "No slangc release for ${os}-${arch}: fragment programs use committed headers")
        return()
    endif()

    # Where fetched sources go (FetchContent's _deps/<name>-src): build
    # checks that skip third-party trees (the web CI's side-module scan:
    # slangc ships .so files) skip it too.
    set(dir "${CMAKE_BINARY_DIR}/_deps/slang-src/${v}")
    # The host's suffix: CMAKE_EXECUTABLE_SUFFIX is the target's (".js" on the web).
    set(host_suffix "")
    if(CMAKE_HOST_WIN32)
        set(host_suffix ".exe")
    endif()
    set(exe "${dir}/bin/slangc${host_suffix}")
    if(NOT EXISTS "${exe}")
        set(archive "${CMAKE_BINARY_DIR}/_deps/slang-src/slang-${v}-${os}-${arch}.tar.gz")
        message(STATUS "Downloading slangc ${v} (${os}-${arch})")
        file(DOWNLOAD
            "https://github.com/shader-slang/slang/releases/download/v${v}/slang-${v}-${os}-${arch}.tar.gz"
            "${archive}" EXPECTED_HASH SHA256=${hash} STATUS status TLS_VERIFY ON)
        list(GET status 0 code)
        if(NOT code EQUAL 0)
            list(GET status 1 reason)
            message(WARNING "Couldn't download slangc (${reason}): fragment programs use committed headers")
            file(REMOVE "${archive}")
            return()
        endif()
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dir}")
        file(REMOVE "${archive}")
    endif()
    if(EXISTS "${exe}")
        set(${out_var} "${exe}" PARENT_SCOPE)
    endif()
endfunction()

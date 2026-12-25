include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/psx_dependency_archive.cmake")

# zlib for boot_state v4. System packages first; otherwise FetchContent a pinned
# release so portable Windows cmake-clang-v1 setups can configure without MSYS2.
option(PSX_ZLIB_FETCH
    "Fetch zlib when no system ZLIB package is found"
    ON)
# Builds the pinned zlib and makes it ZLIB::ZLIB.
function(psxrecomp_fetch_zlib)
    message(STATUS "psxrecomp: fetching zlib 1.3.1")
    include(FetchContent)
    set(_psx_zlib_timestamp_args "")
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
        list(APPEND _psx_zlib_timestamp_args DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    endif()
    psxrecomp_dependency_source_dir(psx_zlib
        ENV PSX_ZLIB_SOURCE_DIR
        OUT _psx_zlib_src)
    psxrecomp_dependency_archive(psx_zlib
        SOURCE_DIR "${_psx_zlib_src}"
        OUT_URL _psx_zlib_url OUT_HASH _psx_zlib_hash)
    FetchContent_Declare(psx_zlib
        URL
            "${_psx_zlib_url}"
        URL_HASH
            "${_psx_zlib_hash}"
        ${_psx_zlib_timestamp_args})
    FetchContent_MakeAvailable(psx_zlib)
    # zlib 1.3.1 does not tell its users where its headers are (zconf.h is in
    # the build folder); without this they take whatever the system has.
    foreach(_psx_zlib_target zlibstatic zlib)
        if(TARGET ${_psx_zlib_target})
            target_include_directories(${_psx_zlib_target} INTERFACE
                "${psx_zlib_SOURCE_DIR}" "${psx_zlib_BINARY_DIR}")
        endif()
    endforeach()
    # madler/zlib builds zlibstatic even when a shared zlib target exists.
    # Prefer static when PSX_STATIC_RUNTIME so the host does not import zlib1.dll,
    # and on Android, where the app would have to ship the shared one.
    if((PSX_STATIC_RUNTIME OR ANDROID) AND TARGET zlibstatic AND NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
        message(STATUS "psxrecomp: ZLIB via FetchContent (zlibstatic)")
        return()
    endif()
    if(TARGET ZLIB::ZLIB)
        message(STATUS "psxrecomp: ZLIB via FetchContent (ZLIB::ZLIB)")
        return()
    endif()
    if(TARGET zlibstatic)
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
        message(STATUS "psxrecomp: ZLIB via FetchContent (zlibstatic)")
        return()
    endif()
    if(TARGET zlib)
        add_library(ZLIB::ZLIB ALIAS zlib)
        message(STATUS "psxrecomp: ZLIB via FetchContent (zlib)")
        return()
    endif()
    message(FATAL_ERROR
        "Fetched zlib but no linkable target was produced "
        "(expected zlibstatic or zlib).")
endfunction()

function(psxrecomp_ensure_zlib)
    if(TARGET ZLIB::ZLIB)
        return()
    endif()
    # Prefer pack zlib via ZLIB_ROOT — deps/ (1.0.9+) then legacy pack root.
    # Never use CMAKE_PREFIX_PATH=pack on Windows llvm-mingw (libc++ clash).
    if(NOT ZLIB_ROOT)
        foreach(_psx_tc_pfx IN LISTS _PSX_TOOLCHAIN_PREFIX_HINTS)
            foreach(_psx_z_root IN ITEMS "${_psx_tc_pfx}/deps" "${_psx_tc_pfx}")
                if(EXISTS "${_psx_z_root}/include/zlib.h" AND
                   (EXISTS "${_psx_z_root}/lib/libz.a" OR
                    EXISTS "${_psx_z_root}/lib/zlib.lib"))
                    set(ZLIB_ROOT "${_psx_z_root}")
                    break()
                endif()
            endforeach()
            if(ZLIB_ROOT)
                break()
            endif()
        endforeach()
    endif()
    # PSX_STATIC_RUNTIME promises no non-system DLL imports. MSYS2's
    # ZLIB::ZLIB is usually shared (zlib1.dll); find_package would leave
    # that import in the host even with -static-libgcc.
    set(_psx_zlib_saved_suffixes "")
    if(PSX_STATIC_RUNTIME)
        set(ZLIB_USE_STATIC_LIBS ON)
        if(MINGW)
            set(_psx_zlib_saved_suffixes "${CMAKE_FIND_LIBRARY_SUFFIXES}")
            set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
            # A kept Debug tree may already cache MSYS2's DLL import library.
            # FindZLIB otherwise reuses it despite the new static preference.
            foreach(_psx_zlib_cache ZLIB_LIBRARY_RELEASE ZLIB_LIBRARY_DEBUG)
                if("${${_psx_zlib_cache}}" MATCHES "\\.dll\\.a$")
                    unset(${_psx_zlib_cache} CACHE)
                    unset(${_psx_zlib_cache})
                endif()
            endforeach()
        endif()
    endif()
    find_package(ZLIB QUIET)
    if(NOT "${_psx_zlib_saved_suffixes}" STREQUAL "")
        set(CMAKE_FIND_LIBRARY_SUFFIXES "${_psx_zlib_saved_suffixes}")
    endif()
    if(TARGET ZLIB::ZLIB)
        if(PSX_STATIC_RUNTIME)
            message(STATUS "psxrecomp: ZLIB static (PSX_STATIC_RUNTIME)")
        endif()
        return()
    endif()
    if(NOT PSX_ZLIB_FETCH)
        message(FATAL_ERROR
            "ZLIB was not found. On Windows, use a cmake-clang-v1 pack that "
            "ships deps/include/zlib.h + deps/lib/libz.a (sets ZLIB_ROOT), or "
            "install zlib-devel / mingw-w64-zlib, or configure with "
            "-DPSX_ZLIB_FETCH=ON.")
    endif()
    message(STATUS "psxrecomp: ZLIB not in ZLIB_ROOT / system paths (prefer a toolchain pack that bundles it)")
    psxrecomp_fetch_zlib()
endfunction()

# The NDK's own zlib has uncompress2() only from API 28. The pinned one runs on
# every Android version, so it is always used there, and is chosen before the
# shared cores look for zlib.
if(ANDROID AND NOT TARGET ZLIB::ZLIB)
    psxrecomp_fetch_zlib()
endif()

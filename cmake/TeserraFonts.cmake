# Font compilation at build time (#380, ADR-0031).
#
#   teserra_add_fonts(<target>
#       SOURCES <file.ttf|.otf>...
#       [EMBED [NAMESPACE <namespace>] [HEADER <path>]]
#       [OUTPUT_DIRECTORY <dir>]
#       [RANGES <list>]          # e.g. "32-126,160-255,0xFFFD"; default printable ASCII, Latin-1 and U+FFFD
#       [PIXELS_PER_EM <px>])    # default 32
#
# Compiles each font with teserra_fontc into a .tfont MSDF atlas as part of building <target>. A font is
# recompiled when it or the tool changes; an unreadable font fails the build with the tool's error.
#
# Without EMBED the .tfont files are written to OUTPUT_DIRECTORY (default: assets/fonts in <target>'s output
# directory), so the game loads them as "assets://fonts/<name>.tfont":
#
#   teserra_add_fonts(my_game SOURCES fonts/Title.ttf)       # -> assets://fonts/Title.tfont
#
# With EMBED the fonts are compiled into <target>. The generated header <HEADER> (default <target>/fonts.hpp),
# on the target's include path, declares one constant per font in <NAMESPACE> (default `fonts`), named after the
# file: Title.ttf -> kTitleTtf:
#
#   extern const std::span<const std::byte> kTitleTtf;      // the .tfont bytes, for renderer::FontData::read()
#
# The tool is the executable target teserra_fontc; teserra_renderer cannot use this function, because the tool
# links it.

include_guard(GLOBAL)

function(teserra_add_fonts target)
    set(where "teserra_add_fonts(${target})")
    cmake_parse_arguments(PARSE_ARGV 1 arg "EMBED" "NAMESPACE;HEADER;OUTPUT_DIRECTORY;RANGES;PIXELS_PER_EM" "SOURCES")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "${where}: unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "${where}: '${target}' is not a target")
    endif()
    if(NOT arg_SOURCES)
        message(FATAL_ERROR "${where}: no SOURCES")
    endif()
    if(NOT TARGET teserra_fontc)
        message(FATAL_ERROR "${where}: the font compiler teserra_fontc is not part of this build "
            "(TESERRA_PORTABLE_ONLY is ON)")
    endif()
    if(arg_EMBED AND DEFINED arg_OUTPUT_DIRECTORY)
        message(FATAL_ERROR "${where}: OUTPUT_DIRECTORY is for .tfont files, not EMBED")
    endif()
    if(NOT arg_EMBED AND (DEFINED arg_NAMESPACE OR DEFINED arg_HEADER))
        message(FATAL_ERROR "${where}: NAMESPACE and HEADER need EMBED")
    endif()

    set(tool_options "")
    if(DEFINED arg_RANGES)
        list(APPEND tool_options --ranges "${arg_RANGES}")
    endif()
    if(DEFINED arg_PIXELS_PER_EM)
        list(APPEND tool_options --px "${arg_PIXELS_PER_EM}")
    endif()

    string(SHA1 target_hash "${target}")
    string(SUBSTRING "${target_hash}" 0 8 target_hash)
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/tfn/${target_hash}")
    if(arg_EMBED)
        if(NOT DEFINED arg_NAMESPACE)
            set(arg_NAMESPACE "fonts")
        endif()
        if(NOT DEFINED arg_HEADER)
            set(arg_HEADER "${target}/fonts.hpp")
        endif()
        set(font_dir "${generated}")
    elseif(DEFINED arg_OUTPUT_DIRECTORY)
        cmake_path(ABSOLUTE_PATH arg_OUTPUT_DIRECTORY BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE
            OUTPUT_VARIABLE font_dir)
    else()
        set(font_dir "$<TARGET_FILE_DIR:${target}>/assets/fonts")
    endif()

    set(symbols "")
    set(declarations "")
    foreach(source IN LISTS arg_SOURCES)
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE
            OUTPUT_VARIABLE source_path)
        if(NOT EXISTS "${source_path}")
            message(FATAL_ERROR "${where}: ${source} does not exist")
        endif()
        if(NOT source_path MATCHES "\\.(ttf|otf|TTF|OTF)$")
            message(FATAL_ERROR "${where}: ${source} is not a .ttf or .otf file")
        endif()
        get_filename_component(stem "${source_path}" NAME_WE)
        get_filename_component(name "${source_path}" NAME)
        set(font "${font_dir}/${stem}.tfont")

        if(NOT arg_EMBED)
            add_custom_command(OUTPUT "${font}"
                COMMAND teserra_fontc "${source_path}" -o "${font}" ${tool_options}
                DEPENDS "${source_path}" teserra_fontc
                COMMENT "Compiling font ${name}"
                VERBATIM
            )
            target_sources(${target} PRIVATE "${font}")
            continue()
        endif()

        # The constant's name: k + the file name in PascalCase (Title.ttf -> kTitleTtf).
        string(REGEX REPLACE "[^A-Za-z0-9]+" ";" words "${name}")
        set(symbol "k")
        foreach(word IN LISTS words)
            string(SUBSTRING "${word}" 0 1 first)
            string(SUBSTRING "${word}" 1 -1 rest)
            string(TOUPPER "${first}" first)
            string(APPEND symbol "${first}${rest}")
        endforeach()
        if(symbol IN_LIST symbols)
            message(FATAL_ERROR "${where}: two fonts are both named ${symbol}; rename one of the files")
        endif()
        list(APPEND symbols "${symbol}")
        string(APPEND declarations "/// ${name}, compiled to .tfont\nextern const std::span<const std::byte> ${symbol};\n")

        set(cpp "${font_dir}/${stem}.tfont.cpp")
        add_custom_command(OUTPUT "${font}" "${cpp}"
            COMMAND teserra_fontc "${source_path}" -o "${font}" ${tool_options}
                --cpp "${cpp}" --symbol "${symbol}" --namespace "${arg_NAMESPACE}" --header "${arg_HEADER}"
            DEPENDS "${source_path}" teserra_fontc
            COMMENT "Compiling and embedding font ${name}"
            VERBATIM
        )
        target_sources(${target} PRIVATE "${cpp}")
    endforeach()

    if(arg_EMBED)
        file(CONFIGURE OUTPUT "${generated}/include/${arg_HEADER}" @ONLY CONTENT [[
// Generated by teserra_add_fonts(): do not edit. The .tfont fonts of @target@ (ADR-0031).
#pragma once

#include <cstddef>
#include <span>

namespace @arg_NAMESPACE@ {

@declarations@
} // namespace @arg_NAMESPACE@
]])
        target_include_directories(${target} PRIVATE "${generated}/include")
    endif()
endfunction()

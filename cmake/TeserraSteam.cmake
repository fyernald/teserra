# Shipping a game on Steam (ADR-0046, docs/guides/exporting-a-game.md#shipping-on-steam).
#
#   teserra_steam_library(<target> SDK_DIR <dir>)
#
# Copies the Steam API library of the Steamworks SDK at SDK_DIR (steam_api64.dll on Windows, libsteam_api.so on
# Linux, from the SDK's redistributable_bin folder) next to <target>'s executable after each build, where the
# App finds it and starts Steam. The SDK is downloaded by the developer under Valve's license and never stored
# in the repository; without this call the game runs without Steam.
#
#   teserra_steam_build_scripts(<target> APP_ID <id> DEPOT_ID <id> [DESCRIPTION <text>] [OUTPUT_DIR <dir>])
#
# Writes the build scripts that steamcmd uploads <target>'s output directory with, at configure time:
# app_build_<APP_ID>.vdf and depot_build_<DEPOT_ID>.vdf in OUTPUT_DIR (default: steam, relative to the current
# binary directory), with the output directory as the depot's content and debug symbols and logs left out.
# Upload with `steamcmd +login <account> +run_app_build <OUTPUT_DIR>/app_build_<APP_ID>.vdf +quit`.
#
# Included by the root CMakeLists.txt, so a game that adds Teserra with add_subdirectory() or FetchContent can
# call it.

include_guard(GLOBAL)

function(teserra_steam_library target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SDK_DIR" "")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "teserra_steam_library(${target}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "teserra_steam_library: '${target}' is not a target")
    endif()
    if(NOT DEFINED arg_SDK_DIR)
        message(FATAL_ERROR "teserra_steam_library(${target}): SDK_DIR, the Steamworks SDK's folder, is missing")
    endif()

    if(WIN32)
        set(library "redistributable_bin/win64/steam_api64.dll")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(library "redistributable_bin/linux64/libsteam_api.so")
    else()
        message(FATAL_ERROR "teserra_steam_library(${target}): no Steam library for ${CMAKE_SYSTEM_NAME}")
    endif()
    cmake_path(ABSOLUTE_PATH arg_SDK_DIR BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE
               OUTPUT_VARIABLE sdk)
    set(source "${sdk}/${library}")
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR
            "teserra_steam_library(${target}): '${source}' does not exist; SDK_DIR is the folder of the Steamworks "
            "SDK, the one that holds redistributable_bin")
    endif()

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${source}" "$<TARGET_FILE_DIR:${target}>"
        COMMENT "Copying the Steam library next to ${target}"
        VERBATIM
    )
endfunction()

function(teserra_steam_build_scripts target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "APP_ID;DEPOT_ID;DESCRIPTION;OUTPUT_DIR" "")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "teserra_steam_build_scripts(${target}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "teserra_steam_build_scripts: '${target}' is not a target")
    endif()
    foreach(id IN ITEMS APP_ID DEPOT_ID)
        if(NOT arg_${id} MATCHES "^[1-9][0-9]*$")
            message(FATAL_ERROR
                "teserra_steam_build_scripts(${target}): ${id} '${arg_${id}}' is not a Steam id (a number above 0)")
        endif()
    endforeach()
    if(NOT DEFINED arg_DESCRIPTION)
        set(arg_DESCRIPTION "${target}")
    endif()
    string(REPLACE "\"" "'" description "${arg_DESCRIPTION}") # a VDF string cannot hold a quote
    if(NOT DEFINED arg_OUTPUT_DIR)
        set(arg_OUTPUT_DIR steam)
    endif()
    cmake_path(ABSOLUTE_PATH arg_OUTPUT_DIR BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE
               OUTPUT_VARIABLE output)

    # The output directory is known at generation time: file(GENERATE) writes it in.
    file(GENERATE OUTPUT "${output}/app_build_${arg_APP_ID}.vdf" CONTENT
"\"AppBuild\"
{
\t\"AppID\" \"${arg_APP_ID}\"
\t\"Desc\" \"${description}\"
\t\"ContentRoot\" \"$<TARGET_FILE_DIR:${target}>\"
\t\"BuildOutput\" \"${output}/output\"
\t\"Depots\"
\t{
\t\t\"${arg_DEPOT_ID}\" \"depot_build_${arg_DEPOT_ID}.vdf\"
\t}
}
")
    file(GENERATE OUTPUT "${output}/depot_build_${arg_DEPOT_ID}.vdf" CONTENT
"\"DepotBuildConfig\"
{
\t\"DepotID\" \"${arg_DEPOT_ID}\"
\t\"FileMapping\"
\t{
\t\t\"LocalPath\" \"*\"
\t\t\"DepotPath\" \".\"
\t\t\"recursive\" \"1\"
\t}
\t\"FileExclusion\" \"*.pdb\"
\t\"FileExclusion\" \"teserra.log\"
}
")
endfunction()

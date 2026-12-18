# Packing a game's asset directory for an export (ADR-0035, docs/guides/build-and-ci.md#pack-tool).
#
#   teserra_pack_assets(<target> [SOURCE_DIR <dir>] [OUTPUT <file>])
#
# Packs the files under SOURCE_DIR (default: assets, relative to the current source directory) with
# teserra_pack into OUTPUT (default: assets.tpak) in <target>'s output directory, where engine::App mounts
# assets:// when the file exists. It is the pack counterpart of teserra_copy_assets(): an export calls this
# instead of it, a development build the other. The pack is made again when a file of SOURCE_DIR or the tool
# changes, and files added or removed are noticed by the next build without a reconfigure. A target has one
# pack: a second call for it fails.
#
# Included by the root CMakeLists.txt, so a game that adds Teserra with add_subdirectory() or FetchContent can
# call it.

include_guard(GLOBAL)

function(teserra_pack_assets target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE_DIR;OUTPUT" "")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "teserra_pack_assets(${target}): unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "teserra_pack_assets: '${target}' is not a target")
    endif()
    if(NOT TARGET teserra_pack)
        message(FATAL_ERROR "teserra_pack_assets(${target}): the pack tool teserra_pack is not part of this build")
    endif()
    if(NOT DEFINED arg_SOURCE_DIR)
        set(arg_SOURCE_DIR assets)
    endif()
    if(NOT DEFINED arg_OUTPUT)
        set(arg_OUTPUT assets.tpak)
    endif()

    cmake_path(ABSOLUTE_PATH arg_SOURCE_DIR BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE
               OUTPUT_VARIABLE source)
    if(NOT IS_DIRECTORY "${source}")
        message(FATAL_ERROR "teserra_pack_assets(${target}): '${source}' is not a directory")
    endif()
    if(IS_ABSOLUTE "${arg_OUTPUT}" OR arg_OUTPUT MATCHES "(^|/)\\.\\.(/|$)" OR NOT arg_OUTPUT MATCHES "\\.tpak$")
        message(FATAL_ERROR
            "teserra_pack_assets(${target}): OUTPUT '${arg_OUTPUT}' must be a relative path inside the target's "
            "output directory that ends in .tpak")
    endif()

    if(TARGET ${target}_pack)
        message(FATAL_ERROR "teserra_pack_assets(${target}): ${target} has a pack already; a target has one")
    endif()

    # CONFIGURE_DEPENDS: a file added to or removed from the directory makes the next build look again.
    file(GLOB_RECURSE files CONFIGURE_DEPENDS "${source}/*")

    # The list of the files, rewritten only when it changes: a removed file leaves no newer file behind, so the
    # change of the list is what makes the pack be made again.
    set(pack_directory "${CMAKE_CURRENT_BINARY_DIR}/${target}_pack")
    set(list "${pack_directory}/files.txt")
    list(JOIN files "\n" list_content)
    set(list_content "${list_content}\n")
    set(list_current "")
    if(EXISTS "${list}")
        file(READ "${list}" list_current)
    endif()
    if(NOT list_content STREQUAL list_current)
        file(WRITE "${list}" "${list_content}")
    endif()

    # Made in the build directory, and copied only when it changed, so an unchanged pack leaves the
    # output's time alone.
    set(pack "${pack_directory}/${arg_OUTPUT}")
    add_custom_command(
        OUTPUT "${pack}"
        COMMAND teserra_pack create "${source}" "${pack}"
        DEPENDS teserra_pack "${list}" ${files}
        COMMENT "Packing the assets of ${target} into ${arg_OUTPUT}"
        VERBATIM
    )
    set(destination "$<TARGET_FILE_DIR:${target}>/${arg_OUTPUT}")
    add_custom_target(${target}_pack
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pack}" "${destination}"
        DEPENDS "${pack}"
        COMMENT "Copying the pack of ${target}"
        VERBATIM
    )
    add_dependencies(${target} ${target}_pack)
endfunction()

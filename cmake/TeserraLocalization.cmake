# Checking a game's language tables at build time (#594, docs/architecture/ecs.md#localization).
#
#   teserra_check_localization(<target>
#       REFERENCE <language>                  # the language the game's text is written in first, e.g. en
#       [DIRECTORY <dir>]                     # every *.tlang in it; default assets/lang
#       [TABLES <file>...]                    # the tables instead, e.g. ones still named .json
#       [ALLOW_MISSING <language>:<key>...])  # keys a language lacks on purpose; they fall back at run time
#
# Runs teserra_langcheck on the tables before <target> builds. The build fails, with one line per problem that
# names the table, when a table does not read, two tables are the same language, or a language lacks a key of
# the reference language that ALLOW_MISSING does not name. The check runs again when a table or the tool
# changes; a table added to DIRECTORY is found at the next configure, which the build starts by itself.
#
#   teserra_copy_assets(my_game)
#   teserra_check_localization(my_game REFERENCE en)       # assets/lang/en.tlang, fr.tlang, ...
#
# The tool is the executable target teserra_langcheck, which a TESERRA_PORTABLE_ONLY build does not have.
# Included by the root CMakeLists.txt, so a game that adds Teserra with add_subdirectory() or FetchContent can
# call it.

include_guard(GLOBAL)

function(teserra_check_localization target)
    set(where "teserra_check_localization(${target})")
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "REFERENCE;DIRECTORY" "TABLES;ALLOW_MISSING")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "${where}: unknown arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "${where}: '${target}' is not a target")
    endif()
    if(NOT arg_REFERENCE)
        message(FATAL_ERROR "${where}: no REFERENCE language")
    endif()
    if(DEFINED arg_DIRECTORY AND arg_TABLES)
        message(FATAL_ERROR "${where}: give DIRECTORY or TABLES, not both")
    endif()
    if(NOT TARGET teserra_langcheck)
        message(FATAL_ERROR "${where}: the language table check teserra_langcheck is not part of this build "
            "(TESERRA_PORTABLE_ONLY is ON)")
    endif()

    set(tables "")
    if(arg_TABLES)
        foreach(table IN LISTS arg_TABLES)
            cmake_path(ABSOLUTE_PATH table BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE
                       OUTPUT_VARIABLE path)
            list(APPEND tables "${path}")
        endforeach()
    else()
        if(NOT DEFINED arg_DIRECTORY)
            set(arg_DIRECTORY assets/lang)
        endif()
        cmake_path(ABSOLUTE_PATH arg_DIRECTORY BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE
                   OUTPUT_VARIABLE directory)
        if(NOT IS_DIRECTORY "${directory}")
            message(FATAL_ERROR "${where}: '${directory}' is not a directory")
        endif()
        file(GLOB tables CONFIGURE_DEPENDS "${directory}/*.tlang")
        list(SORT tables)
        if(NOT tables)
            message(FATAL_ERROR "${where}: no .tlang table in '${directory}'")
        endif()
    endif()

    set(tool_options --reference "${arg_REFERENCE}")
    foreach(allowance IN LISTS arg_ALLOW_MISSING)
        list(APPEND tool_options --allow-missing "${allowance}")
    endforeach()

    # The stamp is written only when the check passes, so a failed check runs again on the next build.
    set(stamp "${CMAKE_CURRENT_BINARY_DIR}/${target}_localization.stamp")
    add_custom_command(
        OUTPUT "${stamp}"
        COMMAND teserra_langcheck ${tool_options} ${tables}
        COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
        DEPENDS ${tables} teserra_langcheck
        COMMENT "Checking the language tables of ${target}"
        VERBATIM
    )
    add_custom_target(${target}_localization DEPENDS "${stamp}")
    add_dependencies(${target} ${target}_localization)
endfunction()

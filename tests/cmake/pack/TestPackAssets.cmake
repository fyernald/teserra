# Build-system test of teserra_pack_assets() (cmake/TeserraPack.cmake), registered by tests/cmake/CMakeLists.txt
# as cmake.pack.incremental. It copies the fixture project in project/ to a scratch directory, builds it with
# Ninja and edits its assets:
#
# 1. A full build packs the assets next to the executables, with the right files in them.
# 2. A second build packs nothing again.
# 3. Changing a file, adding one and removing one pack again.
# 4. An output outside the target's directory and a directory that is missing fail configuration.
#
#   cmake -DTESERRA_SOURCE_DIR=<repo> -DTESERRA_PACK=<exe> -DTESERRA_WORK_DIR=<dir>
#         -DTESERRA_GENERATOR=<generator> -DTESERRA_MAKE_PROGRAM=<ninja> -DTESERRA_CXX_COMPILER=<cxx>
#         -P TestPackAssets.cmake

if(NOT TESERRA_GENERATOR MATCHES "Ninja")
    # The checks read Ninja's output; other generators get the same rules from CMake.
    message("TestPackAssets: skipped, needs a Ninja generator (this build uses ${TESERRA_GENERATOR})")
    return()
endif()

set(source "${TESERRA_WORK_DIR}/project")
set(build "${TESERRA_WORK_DIR}/build")
file(REMOVE_RECURSE "${TESERRA_WORK_DIR}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/project" DESTINATION "${TESERRA_WORK_DIR}")

function(_run description)
    cmake_parse_arguments(PARSE_ARGV 1 arg "FAILS" "OUTPUT" "COMMAND")
    execute_process(COMMAND ${arg_COMMAND} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(arg_FAILS AND result EQUAL 0)
        message(FATAL_ERROR "TestPackAssets: ${description} succeeded, but should have failed:\n${output}")
    elseif(NOT arg_FAILS AND NOT result EQUAL 0)
        message(FATAL_ERROR "TestPackAssets: ${description} failed (${result}):\n${output}")
    endif()
    message(STATUS "TestPackAssets: ${description}: ok")
    set(${arg_OUTPUT} "${output}" PARENT_SCOPE)
endfunction()

function(_expect output regex description)
    if(NOT output MATCHES "${regex}")
        message(FATAL_ERROR "TestPackAssets: ${description}: the output does not match '${regex}':\n${output}")
    endif()
endfunction()

function(_expect_not output regex description)
    if(output MATCHES "${regex}")
        message(FATAL_ERROR "TestPackAssets: ${description}: the output matches '${regex}':\n${output}")
    endif()
endfunction()

# The entries of a pack, as teserra_pack list prints them.
function(_list pack out)
    _run("list ${pack}" COMMAND "${TESERRA_PACK}" list "${pack}" OUTPUT listed)
    set(${out} "${listed}" PARENT_SCOPE)
endfunction()

set(configure "${CMAKE_COMMAND}" -S "${source}" -G "${TESERRA_GENERATOR}"
    "-DCMAKE_MAKE_PROGRAM=${TESERRA_MAKE_PROGRAM}"
    "-DCMAKE_CXX_COMPILER=${TESERRA_CXX_COMPILER}"
    "-DTESERRA_SOURCE_DIR=${TESERRA_SOURCE_DIR}"
    "-DTESERRA_PACK=${TESERRA_PACK}"
)
set(rebuild "${CMAKE_COMMAND}" --build "${build}")

# 1. Full build.
_run("configure" COMMAND ${configure} -B "${build}" OUTPUT output)
_run("full build" COMMAND ${rebuild} OUTPUT output)
_expect("${output}" "Packing the assets of game into assets\\.tpak" "full build")
_expect("${output}" "Packing the assets of other into data/extra\\.tpak" "full build")
if(NOT EXISTS "${build}/assets.tpak" OR NOT EXISTS "${build}/data/extra.tpak")
    message(FATAL_ERROR "TestPackAssets: the packs build/assets.tpak and build/data/extra.tpak are missing")
endif()
_list("${build}/assets.tpak" listed)
_expect("${listed}" "maps/level\\.tmj" "the pack of game")
_expect("${listed}" "hero\\.png" "the pack of game")
_expect("${listed}" "2 entries" "the pack of game")
_list("${build}/data/extra.tpak" listed)
_expect("${listed}" "bonus\\.txt" "the pack of other")

# 2. Nothing changed, nothing is packed again. The copy step of a custom target runs on every build, and
# leaves a pack that did not change as it is.
_run("no-op build" COMMAND ${rebuild} OUTPUT output)
_expect_not("${output}" "Packing the assets" "no-op build")

# 3. A changed file, an added one and a removed one. The pause keeps the new times apart from the build's on
# file systems with coarse timestamps.
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1)
file(WRITE "${source}/assets/hero.png" "a much longer hero than before")
_run("build after changing a file" COMMAND ${rebuild} OUTPUT output)
_expect("${output}" "Packing the assets of game" "build after changing a file")
_expect_not("${output}" "Packing the assets of other" "build after changing a file")
_list("${build}/assets.tpak" listed)
_expect("${listed}" "30 30 stored [0-9a-f]+ hero\\.png" "build after changing a file")

file(WRITE "${source}/assets/sounds/click.wav" "click")
_run("build after adding a file" COMMAND ${rebuild} OUTPUT output)
_list("${build}/assets.tpak" listed)
_expect("${listed}" "sounds/click\\.wav" "build after adding a file")

file(REMOVE "${source}/assets/maps/level.tmj")
_run("build after removing a file" COMMAND ${rebuild} OUTPUT output)
_list("${build}/assets.tpak" listed)
_expect_not("${listed}" "level\\.tmj" "build after removing a file")

# 4. Configuration errors.
_run("configure with an output outside the directory" FAILS
    COMMAND ${configure} -B "${TESERRA_WORK_DIR}/bad_output" -DTESERRA_FIXTURE_CASE=bad_output OUTPUT output)
# CMake wraps long messages, so any space in the expectation also matches a line break.
_expect("${output}"
    "OUTPUT[ \t\r\n]+'\\.\\./escape\\.tpak'[ \t\r\n]+must[ \t\r\n]+be[ \t\r\n]+a[ \t\r\n]+relative[ \t\r\n]+path"
    "configure with an output outside the directory")
_run("configure with a second pack for a target" FAILS
    COMMAND ${configure} -B "${TESERRA_WORK_DIR}/twice" -DTESERRA_FIXTURE_CASE=twice OUTPUT output)
_expect("${output}" "teserra_pack_assets\\(game\\):[ \t\r\n]+game[ \t\r\n]+has[ \t\r\n]+a[ \t\r\n]+pack[ \t\r\n]+already"
    "configure with a second pack for a target")
_run("configure with a missing directory" FAILS
    COMMAND ${configure} -B "${TESERRA_WORK_DIR}/no_directory" -DTESERRA_FIXTURE_CASE=no_directory OUTPUT output)
_expect("${output}" "teserra_pack_assets\\(lonely\\):[ \t\r\n]+'[^']*missing'[ \t\r\n]+is[ \t\r\n]+not[ \t\r\n]+a[ \t\r\n]+directory"
    "configure with a missing directory")

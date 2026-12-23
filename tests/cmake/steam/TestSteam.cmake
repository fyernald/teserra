# Build-system test of cmake/TeserraSteam.cmake, registered by tests/cmake/CMakeLists.txt as cmake.steam. It
# copies the fixture project in project/ to a scratch directory and builds it:
#
# 1. The Steam library of the stand-in SDK is next to the executable, and the steamcmd scripts name the app,
#    the depot and the executable's directory as the content.
# 2. An id that is not a Steam id and an SDK folder without the library fail configuration.
#
#   cmake -DTESERRA_SOURCE_DIR=<repo> -DTESERRA_WORK_DIR=<dir> -DTESERRA_GENERATOR=<generator>
#         -DTESERRA_MAKE_PROGRAM=<make program> -DTESERRA_CXX_COMPILER=<cxx> -P TestSteam.cmake

set(source "${TESERRA_WORK_DIR}/project")
set(build "${TESERRA_WORK_DIR}/build")
file(REMOVE_RECURSE "${TESERRA_WORK_DIR}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/project" DESTINATION "${TESERRA_WORK_DIR}")

function(_run description)
    cmake_parse_arguments(PARSE_ARGV 1 arg "FAILS" "OUTPUT" "COMMAND")
    execute_process(COMMAND ${arg_COMMAND} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(arg_FAILS AND result EQUAL 0)
        message(FATAL_ERROR "TestSteam: ${description} succeeded, but should have failed:\n${output}")
    elseif(NOT arg_FAILS AND NOT result EQUAL 0)
        message(FATAL_ERROR "TestSteam: ${description} failed (${result}):\n${output}")
    endif()
    message(STATUS "TestSteam: ${description}: ok")
    set(${arg_OUTPUT} "${output}" PARENT_SCOPE)
endfunction()

function(_expect text regex description)
    if(NOT text MATCHES "${regex}")
        message(FATAL_ERROR "TestSteam: ${description}: the text does not match '${regex}':\n${text}")
    endif()
endfunction()

set(configure "${CMAKE_COMMAND}" -S "${source}" -G "${TESERRA_GENERATOR}"
    "-DCMAKE_MAKE_PROGRAM=${TESERRA_MAKE_PROGRAM}"
    "-DCMAKE_CXX_COMPILER=${TESERRA_CXX_COMPILER}"
    "-DCMAKE_BUILD_TYPE=Release"
    "-DTESERRA_SOURCE_DIR=${TESERRA_SOURCE_DIR}"
)

# 1. Build: the library next to the executable, and the scripts.
_run("configure" COMMAND ${configure} -B "${build}" OUTPUT output)
_run("build" COMMAND "${CMAKE_COMMAND}" --build "${build}" --config Release OUTPUT output)
file(GLOB_RECURSE copied "${build}/libsteam_api.so" "${build}/steam_api64.dll")
list(LENGTH copied count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "TestSteam: the Steam library is not next to the executable once: ${copied}")
endif()
cmake_path(GET copied PARENT_PATH content)

file(READ "${build}/steam/app_build_480.vdf" app)
_expect("${app}" "\"AppID\" \"480\"" "app_build_480.vdf")
_expect("${app}" "\"Desc\" \"Lantern 'Rush' 1\\.0\"" "app_build_480.vdf")
_expect("${app}" "\"ContentRoot\" \"${content}\"" "app_build_480.vdf")
_expect("${app}" "\"481\" \"depot_build_481\\.vdf\"" "app_build_480.vdf")
file(READ "${build}/steam/depot_build_481.vdf" depot)
_expect("${depot}" "\"DepotID\" \"481\"" "depot_build_481.vdf")
_expect("${depot}" "\"LocalPath\" \"\\*\"" "depot_build_481.vdf")
_expect("${depot}" "\"FileExclusion\" \"\\*\\.pdb\"" "depot_build_481.vdf")

# 2. Configuration errors. CMake wraps long messages, so any space in the expectation also matches a line break.
_run("configure with an app id of 0" FAILS
    COMMAND ${configure} -B "${TESERRA_WORK_DIR}/bad_id" -DTESERRA_FIXTURE_CASE=bad_id OUTPUT output)
_expect("${output}" "APP_ID[ \t\r\n]+'0'[ \t\r\n]+is[ \t\r\n]+not[ \t\r\n]+a[ \t\r\n]+Steam[ \t\r\n]+id"
    "configure with an app id of 0")
_run("configure with no SDK" FAILS
    COMMAND ${configure} -B "${TESERRA_WORK_DIR}/no_sdk" -DTESERRA_FIXTURE_CASE=no_sdk OUTPUT output)
_expect("${output}" "does[ \t\r\n]+not[ \t\r\n]+exist;[ \t\r\n]+SDK_DIR" "configure with no SDK")

set(platform_test_sources
    crash_report_test.cpp
    event_queue_test.cpp
    fixed_step_accumulator_test.cpp
    frame_timer_test.cpp
    gamepad_prompt_test.cpp
    gamepad_tracker_test.cpp
    input_actions_test.cpp
    input_presets_test.cpp
    input_test.cpp
    key_test.cpp
    replay_test.cpp
    rumble_tracker_test.cpp
    services_test.cpp
    system_info_parse_test.cpp
    window_mode_test.cpp
)
# The native file system, wherever the OS services are built (also in the portable build on Linux).
if(TESERRA_PLATFORM_OS_SERVICES)
    list(APPEND platform_test_sources crash_bundle_test.cpp discord_services_test.cpp dynamic_library_test.cpp
                                      file_system_test.cpp steam_services_test.cpp system_info_test.cpp)
endif()
# These need a Platform, which the portable build (#68) does not have.
if(NOT TESERRA_PORTABLE_ONLY)
    list(APPEND platform_test_sources clock_test.cpp platform_test.cpp window_test.cpp)
endif()
# OS-specific tests are selected here, like OS-specific sources (no #ifdef in shared code).
if(WIN32)
    list(APPEND platform_test_sources windows/environment_windows_test.cpp windows/window_events_windows_test.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND platform_test_sources posix/discord_ipc_posix_test.cpp posix/environment_posix_test.cpp
                                      posix/file_system_posix_test.cpp)
    if(NOT TESERRA_PORTABLE_ONLY)
        list(APPEND platform_test_sources linux/window_linux_test.cpp)
    endif()
endif()

teserra_add_test(platform
    SOURCES ${platform_test_sources}
    DEPENDS platform
)
# ../src: the gamepad tracker's test reaches the portable backend code in src/common.
target_include_directories(teserra_platform_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" ../src)
# The file system test looks for its own executable in executableDirectory().
target_compile_definitions(teserra_platform_tests PRIVATE
    TESERRA_TEST_EXECUTABLE_NAME="$<TARGET_FILE_NAME:teserra_platform_tests>")

# The crash handler writes a report for each way a process crashes (#554). Under the sanitizers, which report
# these crashes themselves, the handler is not the one that runs.
if(TESERRA_PLATFORM_OS_SERVICES AND NOT TESERRA_ENABLE_SANITIZERS)
    foreach(kind IN ITEMS null-write abort fatal stack-overflow)
        teserra_add_abort_test(platform.crash_handler.${kind}
            SOURCE crash_probe.cpp
            ARGS ${kind} "${CMAKE_CURRENT_BINARY_DIR}/crash_reports/${kind}"
            EXPECT "Crash report: .*crash-[0-9]+-[0-9]+-[0-9]+[.](dmp|txt)"
            DEPENDS platform
        )
        string(MAKE_C_IDENTIFIER "teserra_abort_platform.crash_handler.${kind}" probe)
        if(WIN32)
            target_sources(${probe} PRIVATE windows/crash_probe_windows.cpp)
        else()
            target_sources(${probe} PRIVATE posix/crash_probe_posix.cpp)
        endif()
    endforeach()
endif()

# The shared library the DynamicLibrary test loads, built into the test executable's directory so that the
# test finds it through executableDirectory(). WINDOWS_EXPORT_ALL_SYMBOLS exports its functions on Windows
# without a macro in the source; elsewhere they are visible by default.
if(TESERRA_PLATFORM_OS_SERVICES)
    add_library(teserra_platform_test_library SHARED dynamic_library_fixture.cpp)
    set_target_properties(teserra_platform_test_library PROPERTIES
        CXX_EXTENSIONS OFF
        CXX_SCAN_FOR_MODULES OFF
        WINDOWS_EXPORT_ALL_SYMBOLS ON
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_compile_features(teserra_platform_test_library PRIVATE cxx_std_20)
    teserra_set_warnings(teserra_platform_test_library)
    add_dependencies(teserra_platform_tests teserra_platform_test_library)
    target_compile_definitions(teserra_platform_tests PRIVATE
        TESERRA_TEST_LIBRARY_NAME="$<TARGET_FILE_NAME:teserra_platform_test_library>")

    # A stand-in for the Steam API library with the same flat functions, for the Steam service's test.
    add_library(teserra_platform_fake_steam SHARED fake_steam_api.cpp)
    set_target_properties(teserra_platform_fake_steam PROPERTIES
        CXX_EXTENSIONS OFF
        CXX_SCAN_FOR_MODULES OFF
        WINDOWS_EXPORT_ALL_SYMBOLS ON
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_compile_features(teserra_platform_fake_steam PRIVATE cxx_std_20)
    teserra_set_warnings(teserra_platform_fake_steam)
    add_dependencies(teserra_platform_tests teserra_platform_fake_steam)
    target_compile_definitions(teserra_platform_tests PRIVATE
        TESERRA_TEST_STEAM_LIBRARY_NAME="$<TARGET_FILE_NAME:teserra_platform_fake_steam>")
endif()

# Every public header compiles on its own and keeps private dependencies (GLFW, <windows.h>) out.
teserra_add_header_check(platform)

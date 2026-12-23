teserra_add_module(platform LAYER 1
    DEPENDS core
    PUBLIC_HEADERS
        include/teserra/platform/clock.hpp
        include/teserra/platform/crash_bundle.hpp
        include/teserra/platform/crash_handler.hpp
        include/teserra/platform/discord_services.hpp
        include/teserra/platform/dynamic_library.hpp
        include/teserra/platform/event.hpp
        include/teserra/platform/file_system.hpp
        include/teserra/platform/fixed_step_accumulator.hpp
        include/teserra/platform/frame_timer.hpp
        include/teserra/platform/gamepad.hpp
        include/teserra/platform/input.hpp
        include/teserra/platform/input_actions.hpp
        include/teserra/platform/input_presets.hpp
        include/teserra/platform/key.hpp
        include/teserra/platform/mouse_button.hpp
        include/teserra/platform/opengl_context.hpp
        include/teserra/platform/platform.hpp
        include/teserra/platform/replay.hpp
        include/teserra/platform/services.hpp
        include/teserra/platform/steam_services.hpp
        include/teserra/platform/system_info.hpp
        include/teserra/platform/window.hpp
)

# Portable implementation, shared by every backend.
target_sources(teserra_platform PRIVATE
    src/common/clock.cpp
    src/common/crash_bundle.cpp
    src/common/crash_report.cpp
    src/common/discord_ipc.cpp
    src/common/dynamic_library.cpp
    src/common/fixed_step_accumulator.cpp
    src/common/frame_timer.cpp
    src/common/gamepad.cpp
    src/common/gamepad_tracker.cpp
    src/common/input.cpp
    src/common/input_actions.cpp
    src/common/input_presets.cpp
    src/common/key.cpp
    src/common/mouse_button.cpp
    src/common/native_file_system.cpp
    src/common/replay.cpp
    src/common/rumble_tracker.cpp
    src/common/services.cpp
    src/common/system_info.cpp
    src/common/window_mode.cpp
)

# OS services: the parts of the file system only the OS knows (executable and user-data directories), loading
# shared libraries and crash capture. The portable build (#68) has them too where the OS has an implementation,
# so the Linux job tests them.
if(WIN32)
    target_sources(teserra_platform PRIVATE
        src/windows/crash_handler_windows.cpp
        src/windows/discord_ipc_windows.cpp
        src/windows/dynamic_library_windows.cpp
        src/windows/environment_windows.cpp
        src/windows/file_system_windows.cpp
        src/windows/system_info_windows.cpp
    )
    set(TESERRA_STEAM_LIBRARY_NAME "steam_api64.dll")
    # SHGetKnownFolderPath (shell32), CoTaskMemFree (ole32), the FOLDERID_* GUIDs (uuid),
    # MiniDumpWriteDump (dbghelp) and RegGetValueW (advapi32).
    target_link_libraries(teserra_platform PRIVATE shell32 ole32 uuid dbghelp advapi32)
    set(TESERRA_PLATFORM_OS_SERVICES ON)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(teserra_platform PRIVATE
        src/linux/crash_handler_linux.cpp
        src/posix/discord_ipc_posix.cpp
        src/posix/dynamic_library_posix.cpp
        src/posix/environment_posix.cpp
        src/linux/system_info_linux.cpp
        src/posix/file_system_posix.cpp
    )
    set(TESERRA_STEAM_LIBRARY_NAME "libsteam_api.so")
    # dlopen and dlsym: in libdl on older C libraries, in libc since glibc 2.34 (CMAKE_DL_LIBS is then empty).
    target_link_libraries(teserra_platform PRIVATE ${CMAKE_DL_LIBS})
    set(TESERRA_PLATFORM_OS_SERVICES ON)
elseif(NOT TESERRA_PORTABLE_ONLY)
    message(FATAL_ERROR "teserra_platform: no OS services for ${CMAKE_SYSTEM_NAME} yet (see the new "
        "platform port checklist in platform-abstraction.md)")
endif()

# Steam and Discord as platform services (ADR-0046): Steam loads its library with DynamicLibrary and Discord
# talks over a pipe or socket, OS services both. The Steam library's file name is the one the Steamworks SDK
# ships for the OS.
if(TESERRA_PLATFORM_OS_SERVICES)
    target_sources(teserra_platform PRIVATE src/common/discord_services.cpp src/common/steam_services.cpp)
    target_compile_definitions(teserra_platform PRIVATE TESERRA_STEAM_LIBRARY_NAME="${TESERRA_STEAM_LIBRARY_NAME}")
endif()

# The portable build stops here: the interfaces, the portable sources and the OS services above, without a
# window backend. Nothing in it creates a Platform; the null RHI backend only uses the Window interface.
if(NOT TESERRA_PORTABLE_ONLY)

    # Window backend, chosen at configure time; shared code never uses #ifdef to pick it
    # (docs/architecture/platform-abstraction.md#selection-mechanism). GLFW is the only backend in v1.
    set(TESERRA_WINDOW_BACKEND "GLFW" CACHE STRING "Window backend of teserra_platform")
    set_property(CACHE TESERRA_WINDOW_BACKEND PROPERTY STRINGS GLFW)

    if(TESERRA_WINDOW_BACKEND STREQUAL "GLFW")
        target_sources(teserra_platform PRIVATE
            src/glfw/glfw_key_table.cpp
            src/glfw/glfw_monitors.cpp
            src/glfw/glfw_platform.cpp
            src/glfw/glfw_window.cpp
        )
        if(WIN32)
            target_sources(teserra_platform PRIVATE src/glfw/glfw_native_windows.cpp src/glfw/glfw_rumble_windows.cpp)
        elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            # X11 or Wayland, whichever GLFW picks at run time; vcpkg's glfw3 builds both (vcpkg.json).
            target_sources(teserra_platform PRIVATE src/glfw/glfw_native_linux.cpp src/glfw/glfw_rumble_linux.cpp)
        else()
            message(FATAL_ERROR "teserra_platform: the GLFW backend has no native-handle implementation for "
                "${CMAKE_SYSTEM_NAME} yet (see the new platform port checklist in platform-abstraction.md)")
        endif()
        # GLFW is PRIVATE (ADR-0006). GLFW_INCLUDE_NONE keeps <GLFW/glfw3.h> from including OpenGL headers:
        # GL belongs to the RHI's OpenGL backend.
        find_package(glfw3 CONFIG REQUIRED)
        teserra_link_third_party(platform PRIVATE glfw)
        target_compile_definitions(teserra_platform PRIVATE GLFW_INCLUDE_NONE)
    else()
        message(FATAL_ERROR "teserra_platform: unknown TESERRA_WINDOW_BACKEND '${TESERRA_WINDOW_BACKEND}'")
    endif()
endif()

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()

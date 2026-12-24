teserra_add_module(debug_ui LAYER 6
    # The in-game debug tools (ADR-0013): Dear ImGui with its own renderer backend on the RHI, drawn as an
    # overlay pass of the renderer. Only built with TESERRA_WITH_DEBUG_UI. The engine module owns it.
    DEPENDS core platform rhi assets audio renderer ecs scene
    PUBLIC_HEADERS
        include/teserra/debug_ui/asset_list.hpp
        include/teserra/debug_ui/audio_window.hpp
        include/teserra/debug_ui/behavior_tree_window.hpp
        include/teserra/debug_ui/console_window.hpp
        include/teserra/debug_ui/debug_ui.hpp
        include/teserra/debug_ui/dialogue_window.hpp
        include/teserra/debug_ui/entity_inspector.hpp
        include/teserra/debug_ui/imgui_pass.hpp
        include/teserra/debug_ui/input_window.hpp
        include/teserra/debug_ui/jobs_window.hpp
        include/teserra/debug_ui/log_console.hpp
        include/teserra/debug_ui/physics_window.hpp
        include/teserra/debug_ui/profiler_window.hpp
        include/teserra/debug_ui/services_window.hpp
        include/teserra/debug_ui/state_machine_window.hpp
        include/teserra/debug_ui/ui_contrast_window.hpp
    SOURCES
        src/asset_list.cpp
        src/audio_window.cpp
        src/behavior_tree_window.cpp
        src/console_window.cpp
        src/debug_ui.cpp
        src/dialogue_window.cpp
        src/entity_inspector.cpp
        src/imgui_input.cpp
        src/imgui_pass.cpp
        src/input_window.cpp
        src/jobs_window.cpp
        src/log_console.cpp
        src/physics_window.cpp
        src/profiler_window.cpp
        src/services_window.cpp
        src/state_machine_window.cpp
        src/ui_contrast_window.cpp
)

# PUBLIC: games write their own debug windows with ImGui:: calls (ADR-0013); no module below this one sees
# ImGui.
find_package(imgui CONFIG REQUIRED)
teserra_link_third_party(debug_ui PUBLIC imgui::imgui)

# The ImGui pass's shaders, compiled at build time and embedded: <teserra_debug_ui/shaders.hpp> declares
# teserra::debugui::shaders::kImguiVert and kImguiFrag.
teserra_add_shaders(teserra_debug_ui EMBED
    NAMESPACE teserra::debugui::shaders
    HEADER teserra_debug_ui/shaders.hpp
    SOURCES
        shaders/imgui.vert
        shaders/imgui.frag
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()

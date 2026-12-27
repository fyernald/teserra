teserra_add_test(engine
    SOURCES
        app_allocation_test.cpp
        app_assets_test.cpp
        app_audio_test.cpp
        app_game_view_test.cpp
        app_gpu_particles_gpu_test.cpp
        app_render_target_gpu_test.cpp
        app_render_test.cpp
        app_scene_render_test.cpp
        app_scene_test.cpp
        app_services_test.cpp
        app_test.cpp
        app_window_test.cpp
        app_replay_test.cpp
        app_bot_test.cpp
        default_font_test.cpp
        console_files_test.cpp
        display_settings_test.cpp
        text_input_app_test.cpp
        localization_app_test.cpp
        scene_reload_test.cpp
        input_bindings_test.cpp
        prelude_test.cpp
        project_test.cpp
    DEPENDS engine
)
if(TESERRA_WITH_DEBUG_UI)
    target_sources(teserra_engine_tests PRIVATE app_debug_ui_test.cpp)
endif()
target_include_directories(teserra_engine_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# The tests of the OpenGL device path need to know whether the engine includes that backend.
target_compile_definitions(teserra_engine_tests PRIVATE
    "TESERRA_HAS_RHI_OPENGL=$<TARGET_EXISTS:teserra_rhi_opengl>"
)

teserra_add_header_check(engine)

# Shaders of the GPU tests, compiled and embedded: <engine_tests/shaders.hpp> declares
# teserra::test::shaders::kTintVert and kTintFrag (a sprite material). The renderer's shaders/ holds the
# engine's shader includes (teserra/camera.glsl).
teserra_add_shaders(teserra_engine_tests EMBED
    NAMESPACE teserra::test::shaders
    HEADER engine_tests/shaders.hpp
    INCLUDE_DIRECTORIES ../../renderer/shaders
    SOURCES
        shaders/tint.vert
        shaders/tint.frag
)

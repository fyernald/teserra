teserra_add_test(renderer
    SOURCES
        animation_clip_test.cpp
        aseprite_file_test.cpp
        assets_test.cpp
        atlas_file_test.cpp
        bitmap_font_test.cpp
        camera_test.cpp
        chunk_mesh_cache_test.cpp
        debug_draw_test.cpp
        gpu_particles_test.cpp
        material_test.cpp
        post_process_test.cpp
        renderer_test.cpp
        sprite_sheet_file_test.cpp
        sprite_sheet_test.cpp
        sprite_batcher_test.cpp
        sprite_pass_test.cpp
        text_layout_test.cpp
        upload_ring_test.cpp
    # The null backend runs the renderer without a GPU (docs/guides/testing-strategy.md#rhi-and-renderer-tests).
    DEPENDS renderer rhi_null
)

# Sample asset files the loader tests read (#437).
target_compile_definitions(teserra_renderer_tests PRIVATE
    TESERRA_RENDERER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

# Shaders of the tests, compiled and embedded: <renderer_tests/shaders.hpp> declares
# teserra::test::shaders::kCameraBlockVert, kGlowVert and kGlowFrag (a sprite material), and the changed ones of
# the hot reload tests. ../shaders holds the engine's shader includes (teserra/camera.glsl).
teserra_add_shaders(teserra_renderer_tests EMBED
    NAMESPACE teserra::test::shaders
    HEADER renderer_tests/shaders.hpp
    INCLUDE_DIRECTORIES ../shaders
    SOURCES
        shaders/camera_block.vert
        shaders/glow.vert
        shaders/glow.frag
        shaders/glow_changed.vert
        shaders/glow_changed.frag
        shaders/glow_input.vert
)

# Every public header compiles on its own.
teserra_add_header_check(renderer)

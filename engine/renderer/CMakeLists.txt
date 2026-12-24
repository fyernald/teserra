teserra_add_module(renderer LAYER 3
    # Only the abstract RHI: backends are chosen by teserra_engine (docs/architecture/overview.md).
    DEPENDS core rhi assets
    PUBLIC_HEADERS
        include/teserra/renderer/assets.hpp
        include/teserra/renderer/bitmap_font.hpp
        include/teserra/renderer/camera.hpp
        include/teserra/renderer/camera_data.hpp
        include/teserra/renderer/chunk_mesh_cache.hpp
        include/teserra/renderer/debug_draw.hpp
        include/teserra/renderer/debug_pass.hpp
        include/teserra/renderer/font.hpp
        include/teserra/renderer/font_data.hpp
        include/teserra/renderer/frame_packet.hpp
        include/teserra/renderer/gpu_particles.hpp
        include/teserra/renderer/material.hpp
        include/teserra/renderer/pipeline_cache.hpp
        include/teserra/renderer/post_process.hpp
        include/teserra/renderer/render_pass.hpp
        include/teserra/renderer/render_target.hpp
        include/teserra/renderer/renderer.hpp
        include/teserra/renderer/sprite_batcher.hpp
        include/teserra/renderer/sprite_pass.hpp
        include/teserra/renderer/sprite_vertex.hpp
        include/teserra/renderer/animation_clip.hpp
        include/teserra/renderer/sprite_sheet.hpp
        include/teserra/renderer/text_layout.hpp
        include/teserra/renderer/upload_ring.hpp
    SOURCES
        src/assets.cpp
        src/bitmap_font.cpp
        src/camera.cpp
        src/chunk_mesh_cache.cpp
        src/composite_pass.cpp
        src/composite_pass.hpp
        src/debug_pass.cpp
        src/font.cpp
        src/font_data.cpp
        src/gpu_particle_renderer.cpp
        src/gpu_particle_renderer.hpp
        src/gpu_particles.cpp
        src/material.cpp
        src/pipeline_cache.cpp
        src/post_chain.cpp
        src/post_chain.hpp
        src/post_process.cpp
        src/render_target.cpp
        src/renderer.cpp
        src/sprite_batcher.cpp
        src/sprite_blend.hpp
        src/sprite_pass.cpp
        src/animation_clip.cpp
        src/lighting2d.cpp
        src/lighting2d.hpp
        src/sprite_sheet.cpp
        src/text_layout.cpp
        src/upload_ring.cpp
)

# The built-in materials' shaders and the fallbacks of shader assets, compiled at build time and embedded:
# <teserra_renderer/shaders.hpp> declares teserra::renderer::shaders::kSpriteUnlitVert, kSpriteUnlitFrag,
# kDebugLinesVert, kDebugLinesFrag, kCompositeVert, kCompositeFrag, those of the post-process chain (kBloomDownFrag, kBloomUpFrag, kColorGradeFrag, kColorVisionFrag, kFadeFrag, kVignetteFrag, kLensFrag), kErrorVert, kErrorFrag, kTextMsdfFrag and kTextBitmapFrag, and the GPU particles' kParticlesEmitComp, kParticlesUpdateComp, kParticlesArgsComp and kParticlesVert (ADR-0043). shaders/ also holds the includes of the engine shaders (teserra/camera.glsl, teserra/particles.glsl, teserra/light_facing.glsl).
teserra_add_shaders(teserra_renderer EMBED
    NAMESPACE teserra::renderer::shaders
    HEADER teserra_renderer/shaders.hpp
    INCLUDE_DIRECTORIES shaders
    SOURCES
        shaders/composite.vert
        shaders/composite.frag
        shaders/composite_aces.frag
        shaders/bloom_down.frag
        shaders/bloom_up.frag
        shaders/color_grade.frag
        shaders/color_vision.frag
        shaders/fade.frag
        shaders/fade_picture.frag
        shaders/vignette.frag
        shaders/lens.frag
        shaders/particles.vert
        shaders/particles_args.comp
        shaders/particles_emit.comp
        shaders/particles_update.comp
        shaders/debug_lines.vert
        shaders/debug_lines.frag
        shaders/error.vert
        shaders/light2d.vert
        shaders/light2d.frag
        shaders/light2d_pixel.vert
        shaders/light2d_pixel.frag
        shaders/light2d_area.vert
        shaders/light2d_pixel_area.vert
        shaders/sprite_normal.vert
        shaders/sprite_normal.frag
        shaders/light_apply.frag
        shaders/light_apply_pixel.vert
        shaders/error.frag
        shaders/sprite_unlit.vert
        shaders/sprite_unlit.frag
        shaders/sprite_unlit_premultiplied.frag
        shaders/text_bitmap.frag
        shaders/text_msdf.frag
)

# Debug draw compiles to empty inline functions without TESERRA_WITH_DEBUG_DRAW (docs/architecture/
# renderer.md#debug-draw). PUBLIC: the DebugDrawList calls are in the code of every module and game.
if(TESERRA_WITH_DEBUG_DRAW)
    target_compile_definitions(teserra_renderer PUBLIC TESERRA_WITH_DEBUG_DRAW=1)
else()
    target_compile_definitions(teserra_renderer PUBLIC TESERRA_WITH_DEBUG_DRAW=0)
endif()

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()

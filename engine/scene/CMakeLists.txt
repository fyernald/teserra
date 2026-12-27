# Render extraction (SpriteRenderer, Camera, RenderExtraction) needs the renderer, which the portable build
# leaves out; the rest of the module is built there too.
set(scene_render_headers "")
set(scene_render_sources "")
if(TARGET teserra_renderer)
    set(scene_render_headers
        include/teserra/scene/collision_debug.hpp
        include/teserra/scene/crowd_debug.hpp
        include/teserra/scene/flow_field_debug.hpp
        include/teserra/scene/nav_mesh_debug.hpp
        include/teserra/scene/path_debug.hpp
        include/teserra/scene/parallax.hpp
        include/teserra/scene/particles.hpp
        include/teserra/scene/physics_debug.hpp
        include/teserra/scene/post_process.hpp
        include/teserra/scene/render_components.hpp
        include/teserra/scene/render_enum_names.hpp
        include/teserra/scene/render_extraction.hpp
        include/teserra/scene/shapes.hpp
        include/teserra/scene/sprite_animation.hpp
        include/teserra/scene/text.hpp
        include/teserra/scene/text_images.hpp
        include/teserra/scene/text_markup.hpp
        include/teserra/scene/tiled.hpp
        include/teserra/scene/tileset.hpp
        include/teserra/scene/tileset_file.hpp
        include/teserra/scene/typed_text.hpp
        include/teserra/scene/ui_contrast.hpp
        include/teserra/scene/ui_widgets.hpp
        include/teserra/scene/view_queries.hpp
    )
    set(scene_render_sources src/collision_debug.cpp src/crowd_debug.cpp src/flow_field_debug.cpp src/nav_mesh_debug.cpp src/parallax.cpp src/path_debug.cpp src/particles.cpp src/physics_debug.cpp src/render_components.cpp src/render_extraction.cpp src/scene_file_render.cpp src/shapes.cpp src/sprite_animation.cpp src/markup_layout.cpp
        src/text_effects.cpp src/text_markup.cpp src/tiled.cpp src/tileset.cpp src/tileset_file.cpp src/typed_text.cpp src/ui_contrast.cpp src/ui_widgets.cpp src/view_queries.cpp)
endif()

# Scene files read and write JSON and load assets by path, which needs the assets module that the portable build
# leaves out as well.
set(scene_assets_headers "")
set(scene_assets_sources "")
if(TARGET teserra_assets)
    set(scene_assets_headers include/teserra/scene/animator.hpp include/teserra/scene/animator_file.hpp include/teserra/scene/behavior_tree_file.hpp include/teserra/scene/bone_attachment.hpp include/teserra/scene/dialogue.hpp include/teserra/scene/localization.hpp include/teserra/scene/prefab.hpp include/teserra/scene/property_animation.hpp include/teserra/scene/property_clip_def.hpp include/teserra/scene/scene_entities.hpp include/teserra/scene/scene_file.hpp include/teserra/scene/skeleton.hpp include/teserra/scene/state_machine_file.hpp include/teserra/scene/terrain_wang.hpp include/teserra/scene/variables_file.hpp)
    set(scene_assets_sources src/animator.cpp src/animator_file.cpp src/behavior_tree_file.cpp src/bone_attachment.cpp src/dialogue.cpp src/localization.cpp src/prefab.cpp src/property_animation.cpp src/property_clip_def.cpp src/scene_entities.cpp src/scene_file.cpp src/scene_file_animation.cpp src/scene_file_physics.cpp src/scene_file_skeleton.cpp src/skeleton.cpp src/state_machine_file.cpp src/terrain_wang.cpp src/variable_json.cpp src/variables_file.cpp)
endif()

# LocalizedText (the renderer's Text and the Localizer of the assets module), UI themes (renderer assets in an
# asset file) and skinning (the renderer's meshes and glTF models) need both modules.
set(scene_render_assets_headers "")
set(scene_render_assets_sources "")
if(TARGET teserra_renderer AND TARGET teserra_assets)
    set(scene_render_assets_headers include/teserra/scene/localized_text.hpp include/teserra/scene/skinning.hpp
                                    include/teserra/scene/ui_dock.hpp include/teserra/scene/ui_theme.hpp)
    set(scene_render_assets_sources src/localized_text.cpp src/skinning.cpp src/ui_dock.cpp src/ui_theme.cpp)
endif()

# AudioSource and AudioListener need the audio module, which the portable build leaves out too.
set(scene_audio_headers "")
set(scene_audio_sources "")
if(TARGET teserra_audio)
    set(scene_audio_headers include/teserra/scene/audio_components.hpp)
    set(scene_audio_sources src/audio_system.cpp)
    # With the assets as well, a source's clip is saved by its path in scene files.
    if(TARGET teserra_assets)
        list(APPEND scene_audio_sources src/scene_file_audio.cpp)
    endif()
endif()

teserra_add_module(scene LAYER 5
    # Scenes own worlds (docs/architecture/ecs.md#scenes-own-worlds). No platform or GPU code, so the portable
    # Linux build includes it; with the renderer, scenes also extract render data (TESERRA_HAS_RENDERER), and
    # with audio they play AudioSources (TESERRA_HAS_AUDIO).
    DEPENDS core rhi ecs physics
    OPTIONAL_DEPENDS renderer assets audio
    PUBLIC_HEADERS
        include/teserra/scene/accessibility.hpp
        include/teserra/scene/scene_fade.hpp
        include/teserra/scene/behavior_tree.hpp
        include/teserra/scene/camera_blend.hpp
        include/teserra/scene/captions.hpp
        include/teserra/scene/camera_follow.hpp
        include/teserra/scene/camera_shake.hpp
        include/teserra/scene/camera_transition.hpp
        include/teserra/scene/camera_zoom.hpp
        include/teserra/scene/collision.hpp
        include/teserra/scene/crowd.hpp
        include/teserra/scene/flow_field.hpp
        include/teserra/scene/ease_names.hpp
        include/teserra/scene/hierarchy.hpp
        include/teserra/scene/light_shadows.hpp
        include/teserra/scene/lights.hpp
        include/teserra/scene/name.hpp
        include/teserra/scene/named_functions.hpp
        include/teserra/scene/nav_mesh.hpp
        include/teserra/scene/path_finder.hpp
        include/teserra/scene/path_follower.hpp
        include/teserra/scene/character_controller.hpp
        include/teserra/scene/physics.hpp
        include/teserra/scene/polygon.hpp
        include/teserra/scene/nav_mesh_path_queue.hpp
        include/teserra/scene/path_queue.hpp
        include/teserra/scene/scene.hpp
        include/teserra/scene/scene_manager.hpp
        include/teserra/scene/state_hash.hpp
        include/teserra/scene/state_machine.hpp
        include/teserra/scene/step_motion.hpp
        include/teserra/scene/terrain.hpp
        include/teserra/scene/tile_generation.hpp
        include/teserra/scene/tile_outlines.hpp
        include/teserra/scene/tile_queries.hpp
        include/teserra/scene/tile_regions.hpp
        include/teserra/scene/tilemap.hpp
        include/teserra/scene/time.hpp
        include/teserra/scene/timers.hpp
        include/teserra/scene/transform.hpp
        include/teserra/scene/variables.hpp
        include/teserra/scene/tween.hpp
        include/teserra/scene/ui.hpp
        ${scene_render_headers}
        ${scene_assets_headers}
        ${scene_render_assets_headers}
        ${scene_audio_headers}
    SOURCES
        src/behavior_tree.cpp
        src/camera_blend.cpp
        src/captions.cpp
        src/camera_follow.cpp
        src/camera_shake.cpp
        src/camera_transition.cpp
        src/camera_zoom.cpp
        src/collision.cpp
        src/crowd.cpp
        src/flow_field.cpp
        src/path_finder.cpp
        src/path_follower.cpp
        src/nav_mesh_path_queue.cpp
        src/path_queue.cpp
        src/timers.cpp
        src/hierarchy.cpp
        src/light_shadows.cpp
        src/lights.cpp
        src/nav_mesh.cpp
        src/physics.cpp
        src/polygon.cpp
        src/scene.cpp
        src/state_hash.cpp
        src/state_machine.cpp
        src/step_motion.cpp
        src/terrain.cpp
        src/tile_collision.cpp
        src/tile_generation.cpp
        src/tile_outlines.cpp
        src/tile_queries.cpp
        src/tile_regions.cpp
        src/tilemap.cpp
        src/transform.cpp
        src/variables.cpp
        src/tween.cpp
        src/ui.cpp
        ${scene_render_sources}
        ${scene_assets_sources}
        ${scene_render_assets_sources}
        ${scene_audio_sources}
)

if(TESERRA_BUILD_TESTS)
    add_subdirectory(tests)
endif()

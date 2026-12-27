set(scene_render_tests "")
if(TARGET teserra_renderer)
    set(scene_render_tests component_names_test.cpp scene_file_render_test.cpp physics_tileset_test.cpp tileset_file_test.cpp render_extraction_test.cpp shapes_test.cpp sprite_sheet_sprites_test.cpp tilemap_render_test.cpp tiled_scene_test.cpp tileset_test.cpp text_test.cpp text_markup_test.cpp typed_text_test.cpp ui_contrast_test.cpp particles_test.cpp sprite_animation_test.cpp ui_widgets_test.cpp lights_test.cpp flow_field_debug_test.cpp nav_mesh_debug_test.cpp parallax_test.cpp path_debug_test.cpp physics_debug_test.cpp post_process_test.cpp view_queries_test.cpp)
endif()

set(scene_assets_tests "")
if(TARGET teserra_assets)
    set(scene_assets_tests animator_file_test.cpp animator_test.cpp behavior_tree_file_test.cpp bone_attachment_test.cpp dialogue_test.cpp localization_test.cpp prefab_test.cpp property_animation_test.cpp property_clip_def_test.cpp scene_entities_test.cpp skeleton_test.cpp state_machine_file_test.cpp terrain_wang_test.cpp scene_file_animation_test.cpp scene_file_physics_test.cpp scene_file_test.cpp scene_file_skeleton_test.cpp)
endif()

set(scene_audio_tests "")
if(TARGET teserra_audio)
    set(scene_audio_tests audio_components_test.cpp)
    if(TARGET teserra_assets)
        list(APPEND scene_audio_tests scene_file_audio_test.cpp)
    endif()
endif()

set(scene_render_assets_tests "")
if(TARGET teserra_renderer AND TARGET teserra_assets)
    set(scene_render_assets_tests localized_text_test.cpp skinning_test.cpp ui_dock_test.cpp ui_theme_test.cpp scene_tools_test.cpp)
endif()

teserra_add_test(scene
    SOURCES
        behavior_tree_test.cpp
        camera_blend_test.cpp
        camera_follow_test.cpp
        camera_shake_test.cpp
        camera_transition_test.cpp
        camera_zoom_test.cpp
        captions_test.cpp
        collision_test.cpp
        crowd_test.cpp
        determinism_test.cpp
        flow_field_test.cpp
        nav_mesh_test.cpp
        path_finder_test.cpp
        path_follower_test.cpp
        nav_mesh_path_queue_test.cpp
        path_queue_test.cpp
        character_controller_test.cpp
        physics_test.cpp
        polygon_test.cpp
        time_test.cpp
        timers_test.cpp
        hierarchy_test.cpp
        light_shadows_test.cpp
        scene_systems_test.cpp
        scene_test.cpp
        state_hash_test.cpp
        state_machine_test.cpp
        terrain_test.cpp
        tile_generation_test.cpp
        tile_outlines_test.cpp
        tile_queries_test.cpp
        tile_regions_test.cpp
        tile_shapes_test.cpp
        tilemap_test.cpp
        transform_test.cpp
        tween_test.cpp
        ui_test.cpp
        ${scene_render_tests}
        ${scene_assets_tests}
        ${scene_render_assets_tests}
        ${scene_audio_tests}
    # The null backend gives the sprite sheet tests a device for their texture assets.
    DEPENDS scene rhi_null
)

# Every public header compiles on its own.
teserra_add_header_check(scene)

# The golden files of the scene file format (docs/architecture/ecs.md#scene-files): tests/golden/*.tscene.
target_compile_definitions(teserra_scene_tests PRIVATE "TESERRA_SCENE_GOLDEN_DIR=\"${PROJECT_SOURCE_DIR}/tests/golden\"")

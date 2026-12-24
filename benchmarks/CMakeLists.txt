# Micro-benchmarks (docs/architecture/memory-and-performance.md#benchmarking-policy): Catch2 BENCHMARK programs,
# built with TESERRA_BUILD_BENCHMARKS=ON in Release (preset windows-msvc-bench). They are not tests: run them
# by hand or in the non-blocking bench workflow, and compare numbers only from the same machine.
find_package(Catch2 3 CONFIG REQUIRED)

add_executable(teserra_ecs_bench ecs/ecs_bench.cpp ecs/parallel_systems_bench.cpp)
target_link_libraries(teserra_ecs_bench PRIVATE teserra_ecs Catch2::Catch2WithMain)
target_compile_features(teserra_ecs_bench PRIVATE cxx_std_20)
teserra_set_warnings(teserra_ecs_bench)

add_executable(teserra_core_bench core/linear_arena_bench.cpp core/job_system_bench.cpp core/profiler_bench.cpp)
target_link_libraries(teserra_core_bench PRIVATE teserra_core Catch2::Catch2WithMain)
target_compile_features(teserra_core_bench PRIVATE cxx_std_20)
teserra_set_warnings(teserra_core_bench)

add_executable(teserra_physics_bench physics/world2d_bench.cpp)
target_link_libraries(teserra_physics_bench PRIVATE teserra_physics Catch2::Catch2WithMain)
target_compile_features(teserra_physics_bench PRIVATE cxx_std_20)
teserra_set_warnings(teserra_physics_bench)

# The sprite batcher's CPU work (#138): the renderer alone, no GPU or window.
if(TARGET teserra_renderer)
    add_executable(teserra_sprite_bench renderer/sprite_batcher_bench.cpp)
    target_link_libraries(teserra_sprite_bench PRIVATE teserra_renderer Catch2::Catch2WithMain)
    target_compile_features(teserra_sprite_bench PRIVATE cxx_std_20)
    teserra_set_warnings(teserra_sprite_bench)
endif()

# Benchmarks that draw: they need the whole engine, and a GPU for their GPU cases.
if(TARGET teserra_engine)
    add_executable(teserra_renderer_bench renderer/gpu_particles_bench.cpp renderer/lights_bench.cpp
        renderer/post_bench.cpp)
    target_link_libraries(teserra_renderer_bench PRIVATE teserra_engine Catch2::Catch2WithMain)
    target_compile_features(teserra_renderer_bench PRIVATE cxx_std_20)
    teserra_set_warnings(teserra_renderer_bench)
endif()

add_executable(teserra_scene_bench scene/collision_bench.cpp scene/extraction_bench.cpp scene/particles_bench.cpp scene/animation_bench.cpp scene/tween_bench.cpp scene/ui_bench.cpp scene/flow_field_bench.cpp scene/crowd_bench.cpp scene/navigation_bench.cpp scene/nav_mesh_bench.cpp scene/many_entities_bench.cpp scene/physics_bench.cpp scene/behavior_tree_bench.cpp)
target_link_libraries(teserra_scene_bench PRIVATE teserra_scene teserra_rhi_null Catch2::Catch2WithMain)
target_compile_features(teserra_scene_bench PRIVATE cxx_std_20)
teserra_set_warnings(teserra_scene_bench)

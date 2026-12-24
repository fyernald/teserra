// Bodies of a scene (#982, docs/architecture/physics.md#cost): a fixed step of crates that stay awake in a
// pit, with the components kept in line with the solver, and the transforms of a frame between two steps.
// Run the Release build: `teserra_scene_bench "[physics]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <format>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;

void addWall(Scene& level, Vec2 position, Vec2 size) {
    const ecs::Entity wall = level.spawn();
    level.add<Transform>(wall, Transform{.position = {position, 0.0F}});
    level.add<Collider2D>(wall, Collider2D{.size = size});
}

// `count` crates piled up in a pit, after two seconds: the pile of world2d_bench.cpp.
void pile(Scene& level, u32 count) {
    addWall(level, {0.0F, -0.5F}, {104.0F, 1.0F});
    addWall(level, {-51.5F, 200.0F}, {1.0F, 400.0F});
    addWall(level, {51.5F, 200.0F}, {1.0F, 400.0F});
    constexpr u32 kColumns = 80;
    for (u32 i = 0; i < count; ++i) {
        const u32 row = i / kColumns;
        const ecs::Entity crate = level.spawn();
        level.add<Transform>(crate, Transform{.position = {(static_cast<f32>(i % kColumns) * 1.25F) - 49.0F +
                                                               (static_cast<f32>(row % 3) * 0.2F),
                                                           0.75F + (static_cast<f32>(row) * 1.25F), 0.0F}});
        level.add<RigidBody2D>(crate, RigidBody2D{.canSleep = false});
        level.add<Collider2D>(crate);
    }
    for (int i = 0; i < 120; ++i) {
        level.time().advance(kStep, kStep);
        level.run(ecs::Phase::FixedUpdate);
    }
}

} // namespace

TEST_CASE("Rigid bodies of a scene", "[scene][physics][!benchmark]") {
    for (const u32 bodies : {1000U, 5000U}) {
        for (const u32 workers : {0U, 7U}) {
            JobSystem jobs({.workerThreads = workers});
            Scene level("pit");
            level.systems().setJobSystem(&jobs);
            pile(level, bodies);
            BENCHMARK(std::format("{} bodies, {} workers: step", bodies, workers)) {
                level.run(ecs::Phase::FixedUpdate);
                return level.world().entityCount();
            };
            BENCHMARK(std::format("{} bodies, {} workers: transforms", bodies, workers)) {
                level.run(ecs::Phase::PostUpdate);
                return level.world().entityCount();
            };
        }
    }
}

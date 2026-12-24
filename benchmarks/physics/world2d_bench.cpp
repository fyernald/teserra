// Physics steps (#973, docs/architecture/physics.md#cost): one step of boxes that stay awake in a pit, on the
// calling thread and with 1, 3, 7 and all workers. Run the Release build: `teserra_physics_bench
// "[physics]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>
#include <teserra/physics/world2d.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <format>
#include <utility>

using namespace teserra;
using namespace teserra::physics;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;

// `count` boxes piled up in a pit, after two seconds.
World2D pile(JobSystem& jobs, int count) {
    Result<World2D> created = World2D::create({.jobs = &jobs});
    REQUIRE(created.has_value());
    World2D world = std::move(*created);
    const BodyHandle pit = world.createBody({.settings = {.type = BodyType::Static}});
    REQUIRE(world.addShape(pit, Box{.size = {104.0F, 1.0F}, .center = {0.0F, -0.5F}}).has_value());
    REQUIRE(world.addShape(pit, Box{.size = {1.0F, 400.0F}, .center = {-51.5F, 200.0F}}).has_value());
    REQUIRE(world.addShape(pit, Box{.size = {1.0F, 400.0F}, .center = {51.5F, 200.0F}}).has_value());
    constexpr int kColumns = 80;
    for (int i = 0; i < count; ++i) {
        const int row = i / kColumns;
        const Vec2 position{(static_cast<f32>(i % kColumns) * 1.25F) - 49.0F +
                                (static_cast<f32>(row % 3) * 0.2F),
                            0.75F + (static_cast<f32>(row) * 1.25F)};
        const BodyHandle box = world.createBody({.settings = {.canSleep = false}, .position = position});
        REQUIRE(world.addShape(box, Box{}).has_value());
    }
    for (int i = 0; i < 120; ++i) {
        world.step(kStep);
    }
    return world;
}

} // namespace

TEST_CASE("World2D step", "[physics][!benchmark]") {
    for (const int bodies : {100, 250, 500, 1000, 5000}) {
        for (const u32 workers : {0U, 1U, 3U, 7U, JobSystem::defaultWorkerCount()}) {
            JobSystem jobs({.workerThreads = workers});
            World2D world = pile(jobs, bodies);
            BENCHMARK(std::format("{} bodies, {} workers", bodies, workers)) {
                world.step(kStep);
                return world.moves().size();
            };
        }
    }
}

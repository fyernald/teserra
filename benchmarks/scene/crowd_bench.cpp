// Crowds (#459): 5,000 agents piled around a target, the way a horde ends up: the grid built, every agent's
// separation and steering on one thread and on the job system, and the congestion priced into a 64 x 64 nav
// grid. Run the Release build: `teserra_scene_bench "[crowd]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/crowd.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

TEST_CASE("Crowd: 5,000 agents around a target", "[scene][crowd][!benchmark]") {
    u32 seed = 11;
    const auto next = [&seed] {
        seed = (seed * 1103515245U) + 12345U;
        return static_cast<f32>((seed >> 8U) & 0xFFFFU) / 65535.0F;
    };
    std::vector<CrowdBody> bodies(5000);
    for (CrowdBody& body : bodies) {
        const f32 angle = next() * 6.2831853F;
        const f32 distance = std::sqrt(next()) * 14.0F;
        body = {.position = {32.0F + (std::cos(angle) * distance), 32.0F + (std::sin(angle) * distance)},
                .radius = 0.35F,
                .velocity = {-std::cos(angle), -std::sin(angle)}};
    }
    CrowdGrid crowd;
    const auto rebuild = [&] {
        crowd.clear();
        for (const CrowdBody& body : bodies) {
            crowd.add(body);
        }
        crowd.build(0.75F);
    };
    rebuild();
    std::vector<Vec2> out(bodies.size());
    const auto act = [&](usize first, usize last) {
        for (usize i = first; i < last; ++i) {
            const auto index = static_cast<u32>(i);
            out[i] = crowd.steer(index, {1.0F, 0.0F}) + crowd.separation(index);
        }
    };

    BENCHMARK("add and build") {
        rebuild();
        return crowd.width();
    };
    BENCHMARK("steer and separation, one thread") {
        act(0, bodies.size());
        return out[17].x;
    };
    JobSystem jobs;
    BENCHMARK("steer and separation, job system") {
        jobs.parallelFor(0, bodies.size(), 256, act);
        return out[17].x;
    };
    NavGrid grid(64, 64);
    bool full = false;
    BENCHMARK("congestion into a 64 x 64 nav grid") {
        full = !full;
        crowd.applyCongestion(grid, {.freeBodies = full ? 1U : 2U});
        return grid.revision();
    };
    FlowField field;
    BENCHMARK("flow field over the priced grid") {
        field.build(grid, Vec2{32.0F, 32.0F});
        return field.cost({0, 0});
    };
}

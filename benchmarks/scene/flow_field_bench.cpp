// Flow fields (#439): building a 128 x 128 and a 256 x 256 field on one thread and with the job system, and
// 5,000 agents sampling one. Run the Release build: `teserra_scene_bench "[flow_field]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// A grid with scattered 3 x 3 obstacles, about an eighth of the cells.
NavGrid arena(u32 size) {
    NavGrid grid(size, size);
    const u32 obstacles = (size * size) / 72;
    u32 random = 0x2545F491U;
    const auto next = [&random](u32 below) {
        random ^= random << 13U;
        random ^= random >> 17U;
        random ^= random << 5U;
        return static_cast<i32>(random % below);
    };
    for (u32 i = 0; i < obstacles; ++i) {
        const IVec2 at{next(size), next(size)};
        for (i32 y = 0; y < 3; ++y) {
            for (i32 x = 0; x < 3; ++x) {
                grid.setBlocked(at + IVec2{x, y});
            }
        }
    }
    return grid;
}

} // namespace

TEST_CASE("Flow field: building", "[scene][flow_field][!benchmark]") {
    JobSystem jobs;
    for (const u32 size : {128U, 256U}) {
        const NavGrid grid = arena(size);
        const Vec2 goal = grid.centerOf({static_cast<i32>(size / 2), static_cast<i32>(size / 2)});
        FlowField field;
        const std::string cells = std::to_string(size) + " x " + std::to_string(size);

        BENCHMARK(cells + ", one thread") {
            field.build(grid, goal);
            return field.cost({0, 0});
        };
        BENCHMARK(cells + ", job system") {
            field.build(grid, goal, &jobs);
            return field.cost({0, 0});
        };
    }
}

TEST_CASE("Flow field: 5,000 agents sampling it", "[scene][flow_field][!benchmark]") {
    JobSystem jobs;
    const NavGrid grid = arena(128);
    FlowField field;
    field.build(grid, grid.centerOf({64, 64}));
    std::vector<Vec2> agents(5000);
    std::vector<Vec2> ways(agents.size());
    for (usize i = 0; i < agents.size(); ++i) {
        agents[i] = {static_cast<f32>((i * 37) % 1280) * 0.1F, static_cast<f32>((i * 91) % 1280) * 0.1F};
    }
    const auto sample = [&](usize first, usize last) {
        for (usize i = first; i < last; ++i) {
            ways[i] = field.sample(agents[i]);
        }
    };

    BENCHMARK("one thread") {
        sample(0, agents.size());
        return ways.back().x;
    };
    BENCHMARK("job system, 512 a job") {
        jobs.parallelFor(0, agents.size(), 512, sample);
        return ways.back().x;
    };
}

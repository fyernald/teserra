// Parallel systems (#355, docs/architecture/threading.md): eight systems that each write their own component
// of 100 000 entities with about 50 ns of work per entity, run by a Schedule one by one and as one parallel
// wave with 1, 2, 4, 8 and all workers. Run the Release build: `teserra_ecs_bench "[parallel]"`.

#include <teserra/core/job_system.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::ecs;

namespace parallel_bench {
template <int N>
struct Value {
    f32 value = 1.0F;
};
} // namespace parallel_bench

TESERRA_COMPONENT(parallel_bench::Value<0>, "BenchValue0");
TESERRA_COMPONENT(parallel_bench::Value<1>, "BenchValue1");
TESERRA_COMPONENT(parallel_bench::Value<2>, "BenchValue2");
TESERRA_COMPONENT(parallel_bench::Value<3>, "BenchValue3");
TESERRA_COMPONENT(parallel_bench::Value<4>, "BenchValue4");
TESERRA_COMPONENT(parallel_bench::Value<5>, "BenchValue5");
TESERRA_COMPONENT(parallel_bench::Value<6>, "BenchValue6");
TESERRA_COMPONENT(parallel_bench::Value<7>, "BenchValue7");

namespace {

using parallel_bench::Value;

constexpr int kEntities = 100'000;

template <int N>
void step(SystemContext& ctx) {
    for (auto [entity, value] : ctx.view<Value<N>>()) {
        f32 v = value.value;
        for (int i = 0; i < 3; ++i) {
            v = std::sqrt((v * 1.0001F) + 3.0F) + std::sin(v);
        }
        value.value = v;
    }
}

template <int N>
void addValue(World& world, Entity entity) {
    world.add<Value<N>>(entity);
}

template <int... N>
void populate(World& world, std::integer_sequence<int, N...> /*types*/) {
    for (int i = 0; i < kEntities; ++i) {
        const Entity entity = world.create();
        (addValue<N>(world, entity), ...);
    }
}

template <int... N>
void addSystems(Schedule& schedule, std::integer_sequence<int, N...> /*types*/) {
    (schedule.add(Phase::Update, std::format("step{}", N), step<N>).template writes<Value<N>>().parallel(),
     ...);
}

} // namespace

TEST_CASE("Schedule: eight independent systems over 100k entities", "[!benchmark][ecs][parallel]") {
    constexpr auto kTypes = std::make_integer_sequence<int, 8>{};
    World world;
    populate(world, kTypes);
    Schedule schedule;
    addSystems(schedule, kTypes);
    REQUIRE(schedule.waves(Phase::Update).size() == 1);

    BENCHMARK("one by one") {
        schedule.run(Phase::Update, world);
    };
    std::vector<u32> counts{1, 2, 4, 8};
    const u32 all = JobSystem::defaultWorkerCount();
    std::erase_if(counts, [all](u32 count) { return count > all; });
    if (std::ranges::find(counts, all) == counts.end()) {
        counts.push_back(all);
    }
    for (const u32 workers : counts) {
        JobSystem jobs({.workerThreads = workers});
        schedule.setJobSystem(&jobs);
        BENCHMARK(std::format("parallel, {} workers", workers)) {
            schedule.run(Phase::Update, world);
        };
        schedule.setJobSystem(nullptr);
    }
}

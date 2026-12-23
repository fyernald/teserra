// Parallel systems (#355): waves of non-conflicting parallel() systems, the same world state as one by one,
// commands applied in the systems' order, pools created before a wave, and commands().create() refused while
// systems run in parallel.

#include <teserra/core/job_system.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/test/assert.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>
#include <vector>

using namespace teserra;
using namespace teserra::ecs;

namespace parallel_types {
struct A {
    i64 value = 0;
};
struct B {
    i64 value = 0;
};
struct C {
    i64 value = 0;
};
struct D {
    i64 value = 0;
};
struct Total {
    i64 value = 0;
};
struct Spawned {};
} // namespace parallel_types

TESERRA_COMPONENT(parallel_types::A, "ParallelA");
TESERRA_COMPONENT(parallel_types::B, "ParallelB");
TESERRA_COMPONENT(parallel_types::C, "ParallelC");
TESERRA_COMPONENT(parallel_types::D, "ParallelD");
TESERRA_COMPONENT(parallel_types::Total, "ParallelTotal");
TESERRA_COMPONENT(parallel_types::Spawned, "ParallelSpawned");

using parallel_types::A;
using parallel_types::B;
using parallel_types::C;
using parallel_types::D;
using parallel_types::Spawned;
using parallel_types::Total;

namespace {

using Waves = std::vector<std::vector<std::string_view>>;

void noop(SystemContext& /*context*/) {
}

// A world of `count` entities with A, B, C and D.
void populate(World& world, i64 count) {
    for (i64 i = 0; i < count; ++i) {
        const Entity entity = world.create();
        world.add<A>(entity, A{.value = i});
        world.add<B>(entity, B{.value = 2 * i});
        world.add<C>(entity, C{.value = 3 * i});
        world.add<D>(entity, D{});
    }
}

// Four systems that each write their own component, then one that reads them all into D, then one that sums
// into a resource; plus a system that destroys entities through commands.
void addSystems(Schedule& schedule) {
    schedule
        .add(Phase::Update, "grow_a",
             [](SystemContext& ctx) {
                 for (auto [entity, a] : ctx.view<A>()) {
                     a.value = (a.value * 3) + 1;
                 }
             })
        .writes<A>()
        .parallel();
    schedule
        .add(Phase::Update, "grow_b",
             [](SystemContext& ctx) {
                 for (auto [entity, b] : ctx.view<B>()) {
                     b.value = (b.value * 5) - 2;
                 }
             })
        .writes<B>()
        .parallel();
    schedule
        .add(Phase::Update, "grow_c",
             [](SystemContext& ctx) {
                 for (auto [entity, c] : ctx.view<C>()) {
                     c.value = (c.value % 1000) + 7;
                 }
             })
        .writes<C>()
        .parallel();
    schedule
        .add(Phase::Update, "combine",
             [](SystemContext& ctx) {
                 for (auto [entity, a, b, c, d] : ctx.view<const A, const B, const C, D>()) {
                     d.value = a.value + b.value - c.value;
                 }
             })
        .reads<A>()
        .reads<B>()
        .reads<C>()
        .writes<D>()
        .parallel();
    schedule
        .add(Phase::Update, "cull",
             [](SystemContext& ctx) {
                 for (const auto [entity, d] : ctx.view<const D>()) {
                     if (d.value % 7 == 0) {
                         ctx.commands().destroy(entity);
                     }
                 }
             })
        .reads<D>()
        .parallel();
    schedule
        .add(Phase::Update, "sum",
             [](SystemContext& ctx) {
                 i64 sum = 0;
                 for (const auto [entity, d] : ctx.view<const D>()) {
                     sum += d.value;
                 }
                 ctx.resource<Total>().value += sum;
             })
        .reads<D>()
        .writesResource<Total>()
        .parallel();
}

// The world's state as numbers: entity count, the resource and every component value.
std::vector<i64> snapshot(World& world) {
    std::vector<i64> values{static_cast<i64>(world.entityCount()), world.resource<Total>().value};
    world.forEachEntity([&](Entity entity) {
        values.push_back(static_cast<i64>(entity.index()));
        values.push_back(world.get<A>(entity).value);
        values.push_back(world.get<B>(entity).value);
        values.push_back(world.get<C>(entity).value);
        values.push_back(world.get<D>(entity).value);
    });
    return values;
}

} // namespace

TEST_CASE("Schedule: consecutive parallel systems that don't conflict form a wave",
          "[ecs][schedule][parallel]") {
    Schedule schedule;
    addSystems(schedule);
    // grow_a/b/c write different components; combine reads them all; cull and sum only read D, but sum writes
    // a resource nobody else uses.
    CHECK(schedule.waves(Phase::Update) ==
          Waves{{"grow_a", "grow_b", "grow_c"}, {"combine"}, {"cull", "sum"}});
}

TEST_CASE("Schedule: systems without parallel() and ordered systems run alone", "[ecs][schedule][parallel]") {
    Schedule schedule;
    schedule.add(Phase::Update, "p1", noop).writes<A>().parallel();
    schedule.add(Phase::Update, "main", noop).writes<B>(); // not parallel: a wave of its own
    schedule.add(Phase::Update, "p2", noop).writes<B>().parallel();
    schedule.add(Phase::Update, "p3", noop).writes<C>().parallel().after("p2"); // ordered against p2
    schedule.add(Phase::Update, "p4", noop).readsResource<Total>().parallel();
    schedule.add(Phase::Update, "p5", noop).writesResource<Total>().parallel(); // conflicts with p4
    CHECK(schedule.waves(Phase::Update) == Waves{{"p1"}, {"main"}, {"p2"}, {"p3", "p4"}, {"p5"}});
}

TEST_CASE("Schedule: parallel systems end in the same world state as one by one",
          "[ecs][schedule][parallel]") {
    const auto run = [](JobSystem* jobs, bool parallel) {
        World world;
        world.insertResource<Total>();
        populate(world, 5000);
        Schedule schedule;
        addSystems(schedule);
        schedule.setJobSystem(jobs);
        schedule.setParallel(parallel);
        for (int frame = 0; frame < 5; ++frame) {
            schedule.run(Phase::Update, world);
        }
        return snapshot(world);
    };
    const std::vector<i64> serial = run(nullptr, true);
    JobSystem jobs({.workerThreads = 4});
    CHECK(run(&jobs, true) == serial);
    CHECK(run(&jobs, false) == serial); // setParallel(false): one by one with a job system
    JobSystem inlineJobs({.workerThreads = 0});
    CHECK(run(&inlineJobs, true) == serial);
}

TEST_CASE("Schedule: systems of a wave run on several threads", "[ecs][schedule][parallel]") {
    JobSystem jobs({.workerThreads = 3});
    World world;
    Schedule schedule;
    std::mutex mutex;
    std::set<std::thread::id> threads;
    std::atomic<int> running{0};
    std::atomic<int> mostAtOnce{0};
    // A system goes on once two have been running at once, however long a busy machine takes to give a worker
    // its turn (#913). The limit is only for a schedule that never runs two, which must fail and not hang.
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    const auto system = [&](SystemContext&) {
        const int now = running.fetch_add(1) + 1;
        int seen = mostAtOnce.load();
        while (now > seen && !mostAtOnce.compare_exchange_weak(seen, now)) {
        }
        while (mostAtOnce.load() < 2 && std::chrono::steady_clock::now() < limit) {
            std::this_thread::yield();
        }
        {
            const std::lock_guard lock(mutex);
            threads.insert(std::this_thread::get_id());
        }
        running.fetch_sub(1);
    };
    schedule.add(Phase::Update, "w1", system).writes<A>().parallel();
    schedule.add(Phase::Update, "w2", system).writes<B>().parallel();
    schedule.add(Phase::Update, "w3", system).writes<C>().parallel();
    schedule.add(Phase::Update, "w4", system).writes<D>().parallel();
    schedule.setJobSystem(&jobs);
    schedule.run(Phase::Update, world);

    CHECK(threads.size() > 1);
    CHECK(mostAtOnce.load() > 1);
    CHECK(world.poolCount() == 5); // created before the wave, and Disabled
}

TEST_CASE("Schedule: a system gets the job system through its context", "[ecs][schedule][parallel]") {
    JobSystem jobs({.workerThreads = 2});
    World world;
    populate(world, 1000);
    Schedule schedule;
    JobSystem* seen = nullptr;
    schedule
        .add(Phase::Update, "split",
             [&](SystemContext& ctx) {
                 seen = ctx.jobs();
                 std::vector<A*> items;
                 for (auto [entity, a] : ctx.view<A>()) {
                     items.push_back(&a);
                 }
                 ctx.jobs()->parallelFor(0, items.size(), 64, [&](usize first, usize last) {
                     for (usize i = first; i < last; ++i) {
                         items[i]->value = -items[i]->value;
                     }
                 });
             })
        .writes<A>();
    schedule.setJobSystem(&jobs);
    schedule.run(Phase::Update, world);

    CHECK(seen == &jobs);
    i64 sum = 0;
    for (const auto [entity, a] : world.view<const A>()) {
        sum += a.value;
    }
    CHECK(sum == -(999 * 1000 / 2));
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("Schedule: commands().create() asserts in a system that runs in parallel",
          "[ecs][schedule][parallel]") {
    // No workers: the wave's systems run on this thread, so the test handler's exception reaches Catch2.
    JobSystem jobs({.workerThreads = 0});
    World world;
    Schedule schedule;
    schedule.add(Phase::Update, "reads_a", noop).reads<A>().parallel();
    schedule
        .add(Phase::Update, "spawner",
             [](SystemContext& ctx) { ctx.commands().add<Spawned>(ctx.commands().create()); })
        .reads<B>()
        .parallel();
    schedule.setJobSystem(&jobs);
    REQUIRE(schedule.waves(Phase::Update) == Waves{{"reads_a", "spawner"}});
    REQUIRE_ASSERTS(schedule.run(Phase::Update, world));

    // Without parallel() it creates as before.
    Schedule alone;
    alone.add(Phase::Update, "spawner",
              [](SystemContext& ctx) { ctx.commands().add<Spawned>(ctx.commands().create()); });
    alone.setJobSystem(&jobs);
    alone.run(Phase::Update, world);
    CHECK(world.entityCount() == 1);
}
#endif

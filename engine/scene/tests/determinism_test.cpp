// A scene repeats on any number of threads (part of #605): the same busy scene runs without a job system and
// on 0, 1, 2 and 8 workers, and every frame's state hashes the same. Its parallel systems do what games do:
// draw from their own random streams, sum over a parallelFor in slice order, read collision events, send
// events, and destroy entities through commands, beside a main-thread system that spawns them.

#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace determinism_test {
struct Velocity {
    Vec2 value{0.0F};
};
struct Health {
    i32 points = 3;
};
struct Glow {
    f32 phase = 0.0F;
};
// The sum of the speeds, written by a system that splits its loop over the workers.
struct Energy {
    f32 total = 0.0F;
};
// Sent when a collision costs an entity a point.
struct Bumped {
    ecs::Entity entity{};
};
} // namespace determinism_test

TESERRA_COMPONENT(determinism_test::Velocity, "DeterminismTestVelocity");
TESERRA_COMPONENT(determinism_test::Health, "DeterminismTestHealth");
TESERRA_COMPONENT(determinism_test::Glow, "DeterminismTestGlow");

namespace {

using determinism_test::Bumped;
using determinism_test::Energy;
using determinism_test::Glow;
using determinism_test::Health;
using determinism_test::Velocity;

constexpr f32 kStep = 1.0F / 60.0F;
constexpr Vec2 kHalfField{12.0F, 8.0F}; // small enough for many collisions
constexpr u32 kFirstEntities = 400;
constexpr usize kFrames = 300;
constexpr usize kEnergyGrain = 64;

// FNV-1a over 64-bit words.
class Hash {
public:
    void add(ecs::Entity entity) noexcept { add((u64{entity.generation()} << 32U) | entity.index()); }
    void add(u64 word) noexcept {
        for (int byte = 0; byte < 8; ++byte) {
            m_value = (m_value ^ ((word >> (byte * 8)) & 0xFFU)) * 0x100000001B3ULL;
        }
    }
    void add(f32 value) noexcept { add(u64{std::bit_cast<u32>(value)}); }
    [[nodiscard]] u64 value() const noexcept { return m_value; }

private:
    u64 m_value = 0xCBF29CE484222325ULL;
};

void spawnMover(Scene& level, Random& random) {
    const ecs::Entity entity = level.spawn();
    level.add<Transform>(entity, Transform{.position = {random.range(-kHalfField.x, kHalfField.x),
                                                        random.range(-kHalfField.y, kHalfField.y), 0.0F}});
    level.add<Collider>(entity, Collider{.size = Vec2{0.6F}});
    level.add<Velocity>(entity, Velocity{.value = random.insideUnitCircle() * 4.0F});
    level.add<Health>(entity);
    level.add<Glow>(entity, Glow{.phase = random.range(0.0F, 6.0F)});
}

// The scene: its systems keep their own state (random streams) in their captures, as a game's do.
void build(Scene& level) {
    level.world().insertResource<Energy>();
    level.addEvents<Bumped>();
    Random setup{605};
    for (u32 index = 0; index < kFirstEntities; ++index) {
        spawnMover(level, setup);
    }

    // Parallel, and in one wave: each writes only its own component.
    level.systems()
        .add(ecs::Phase::Update, "wander",
             [random = Random{605}.stream(1)](ecs::SystemContext& ctx) mutable {
                 for (auto [entity, velocity] : ctx.view<Velocity>()) {
                     velocity.value += random.insideUnitCircle() * 0.5F;
                     const f32 speed = math::length(velocity.value);
                     if (speed > 5.0F) {
                         velocity.value *= 5.0F / speed;
                     }
                 }
             })
        .writes<Velocity>()
        .parallel();
    level.systems()
        .add(ecs::Phase::Update, "damage",
             [](ecs::SystemContext& ctx) {
                 ctx.readEvents<CollisionStarted>([&](const CollisionStarted& hit) {
                     for (const ecs::Entity entity : {hit.a, hit.b}) {
                         Health* health = ctx.tryGet<Health>(entity);
                         if (health == nullptr || health->points <= 0) {
                             continue;
                         }
                         --health->points;
                         ctx.sendEvent(Bumped{.entity = entity});
                         if (health->points == 0) {
                             ctx.commands().destroy(entity);
                         }
                     }
                 });
             })
        .writes<Health>()
        .readsEvents<CollisionStarted>()
        .sendsEvents<Bumped>()
        .parallel();
    level.systems()
        .add(ecs::Phase::Update, "glow",
             [](ecs::SystemContext& ctx) {
                 const f32 dt = ctx.resource<const Time>().deltaSeconds();
                 for (auto [entity, glow] : ctx.view<Glow>()) {
                     glow.phase = std::fmod(glow.phase + (3.0F * dt), 6.2831853F);
                 }
             })
        .writes<Glow>()
        .readsResource<Time>()
        .parallel();

    // An ordered reduction: the slices are the same for any number of workers, and their sums are added in
    // slice order, so the total is too. Without a job system the same slices run one after another.
    level.systems()
        .add(ecs::Phase::Update, "energy",
             [speeds = std::vector<f32>{}, sums = std::vector<f32>{}](ecs::SystemContext& ctx) mutable {
                 speeds.clear();
                 for (auto [entity, velocity] : ctx.view<const Velocity>()) {
                     speeds.push_back(math::length(velocity.value));
                 }
                 sums.assign(JobSystem::sliceCount(0, speeds.size(), kEnergyGrain), 0.0F);
                 const auto sumSlice = [&](usize first, usize last) {
                     f32 sum = 0.0F;
                     for (usize i = first; i < last; ++i) {
                         sum += speeds[i];
                     }
                     sums[first / kEnergyGrain] = sum;
                 };
                 if (JobSystem* jobs = ctx.jobs()) {
                     jobs->parallelFor(0, speeds.size(), kEnergyGrain, sumSlice);
                 } else {
                     for (usize first = 0; first < speeds.size(); first += kEnergyGrain) {
                         sumSlice(first, std::min(first + kEnergyGrain, speeds.size()));
                     }
                 }
                 f32 total = 0.0F;
                 for (const f32 sum : sums) {
                     total += sum;
                 }
                 ctx.resource<Energy>().total = total;
             })
        .reads<Velocity>()
        .writesResource<Energy>()
        .after("wander")
        .parallel();

    // Not parallel: moves everything, and spawns new movers now and then through commands.
    level.systems()
        .add(ecs::Phase::Update, "move",
             [](ecs::SystemContext& ctx) {
                 const f32 dt = ctx.resource<const Time>().deltaSeconds();
                 for (auto [entity, transform, velocity] : ctx.view<Transform, Velocity>()) {
                     Vec2 position = transform.position2D() + (velocity.value * dt);
                     if (std::abs(position.x) > kHalfField.x) {
                         velocity.value.x = -velocity.value.x;
                         position.x = std::clamp(position.x, -kHalfField.x, kHalfField.x);
                     }
                     if (std::abs(position.y) > kHalfField.y) {
                         velocity.value.y = -velocity.value.y;
                         position.y = std::clamp(position.y, -kHalfField.y, kHalfField.y);
                     }
                     transform.setPosition2D(position);
                 }
             })
        .writes<Transform>()
        .writes<Velocity>()
        .readsResource<Time>()
        .after("energy");
    level.systems()
        .add(ecs::Phase::Update, "spawn",
             [random = Random{605}.stream(2), frame = u32{0}](ecs::SystemContext& ctx) mutable {
                 if (++frame % 20 != 0) {
                     return;
                 }
                 for (int count = 0; count < 10; ++count) {
                     const Vec2 at{random.range(-kHalfField.x, kHalfField.x),
                                   random.range(-kHalfField.y, kHalfField.y)};
                     ecs::Commands& commands = ctx.commands();
                     const ecs::Entity entity = commands.create();
                     commands.add<Transform>(entity, Transform{.position = {at, 0.0F}});
                     commands.add<Collider>(entity, Collider{.size = Vec2{0.6F}});
                     commands.add<Velocity>(entity, Velocity{.value = random.insideUnitCircle() * 4.0F});
                     commands.add<Health>(entity);
                     commands.add<Glow>(entity);
                 }
             })
        .after("move");
    level.run(ecs::Phase::Startup);
}

// What a run did: the hash of each frame's state (every entity's id, position, velocity, health and glow in
// view order, the energy, and the Bumped events in the order they came), and counts that show the test
// covers collisions, events and destruction.
struct Run {
    std::vector<u64> hashes;
    usize bumps = 0;
    usize survivors = 0;
};

// Runs the scene for kFrames frames with `workers` workers, or without a job system for std::nullopt.
Run run(std::optional<u32> workers) {
    Scene level("determinism");
    build(level);
    std::optional<JobSystem> jobs;
    if (workers) {
        jobs.emplace(JobSystemConfig{.workerThreads = workers});
        level.systems().setJobSystem(&*jobs);
    }
    ecs::EventCursor bumpedCursor;
    Run result;
    result.hashes.reserve(kFrames);
    for (usize frame = 0; frame < kFrames; ++frame) {
        level.time().advance(kStep, kStep);
        for (const ecs::Phase phase : {ecs::Phase::PreUpdate, ecs::Phase::Update, ecs::Phase::PostUpdate}) {
            level.run(phase);
        }
        Hash hash;
        ecs::World& world = level.world();
        for (auto [entity, transform, velocity, health, glow] :
             world.view<const Transform, const Velocity, const Health, const Glow>()) {
            hash.add(entity);
            hash.add(transform.position.x);
            hash.add(transform.position.y);
            hash.add(velocity.value.x);
            hash.add(velocity.value.y);
            hash.add(static_cast<u64>(health.points));
            hash.add(glow.phase);
        }
        hash.add(world.resource<Energy>().total);
        result.bumps += world.resource<ecs::Events<Bumped>>().read(
            bumpedCursor, [&](const Bumped& bump) { hash.add(bump.entity); });
        result.hashes.push_back(hash.value());
    }
    result.survivors = level.world().entityCount();
    level.systems().setJobSystem(nullptr);
    return result;
}

// The first frame where `hashes` differs from `reference`, or kFrames.
usize firstDifference(const std::vector<u64>& reference, const std::vector<u64>& hashes) {
    return static_cast<usize>(std::ranges::mismatch(reference, hashes).in1 - reference.begin());
}

} // namespace

TEST_CASE("A scene with parallel systems runs the same on any number of workers", "[scene][determinism]") {
    {
        Scene level("waves");
        build(level);
        const auto waves = level.systems().waves(ecs::Phase::Update);
        REQUIRE(std::ranges::any_of(waves, [](const auto& wave) { return wave.size() == 3; }));
    }

    const Run reference = run(std::nullopt);
    // The run collides, sends events and destroys entities (10 are spawned every 20 frames).
    CHECK(reference.bumps > 100);
    CHECK(reference.survivors < kFirstEntities + ((kFrames / 20) * 10));
    CHECK(firstDifference(reference.hashes, run(std::nullopt).hashes) == kFrames); // a run repeats at all
    for (const u32 workers : {0U, 1U, 2U, 8U}) {
        INFO(workers << " workers");
        CHECK(firstDifference(reference.hashes, run(workers).hashes) == kFrames);
    }
}

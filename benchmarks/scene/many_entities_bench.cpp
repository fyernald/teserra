// Many entities (#357, docs/architecture/threading.md): whole frames of a busy scene without a window or a
// GPU. 20 000 entities move and bounce inside a field, pulse in color and collide with each other, and are
// extracted as sprites: the game's systems are parallel(), the engine's transforms, collisions and extraction
// run as they do in a game. The frame runs one by one, then on 1, 2, 4, 8 and all workers, so the gain of the
// parallel systems shows next to the work that stays on the main thread. Run the Release build:
// `teserra_scene_bench "[many]"`. examples/perf_baseline times the same kind of scene in a window.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/random.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace many_bench {
struct Velocity {
    Vec2 value{0.0F};
};
struct Pulse {
    f32 phase = 0.0F;
    f32 rate = 1.0F; // radians per second
};
} // namespace many_bench

TESERRA_COMPONENT(many_bench::Velocity, "ManyBenchVelocity");
TESERRA_COMPONENT(many_bench::Pulse, "ManyBenchPulse");

namespace {

using many_bench::Pulse;
using many_bench::Velocity;

constexpr u32 kEntities = 20'000;
constexpr Vec2 kHalfField{100.0F, 60.0F}; // about two entities per square unit: many collision pairs
constexpr f32 kStep = 1.0F / 60.0F;
constexpr std::array kFramePhases{ecs::Phase::PreUpdate, ecs::Phase::Update, ecs::Phase::PostUpdate,
                                  ecs::Phase::Extract};

Result<renderer::Texture> makeTexture(rhi::Device& device) {
    const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    return renderer::Texture::create(device, {1, 1}, white, rhi::Format::Rgba8Srgb, "White");
}

// Entities move and bounce at the edges of the field.
void move(ecs::SystemContext& ctx) {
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
}

// Sprites pulse in color: work that does not touch the transforms, so it runs beside move().
void pulse(ecs::SystemContext& ctx) {
    const f32 dt = ctx.resource<const Time>().deltaSeconds();
    for (auto [entity, sprite, state] : ctx.view<SpriteRenderer, Pulse>()) {
        state.phase += state.rate * dt;
        const f32 light = 0.5F + (0.5F * std::sin(state.phase));
        sprite.tint = {.r = light, .g = 0.6F, .b = 1.0F - light, .a = 1.0F};
    }
}

// A camera that sees the whole field, and kEntities moving sprites with a collider each.
void build(Scene& level, const assets::Asset<renderer::Texture>& texture) {
    const ecs::Entity camera = level.spawn();
    level.add<Transform>(camera);
    level.add<Camera>(camera, Camera{.projection = Orthographic{.height = kHalfField.y * 2.2F}});
    Random random{357};
    for (u32 index = 0; index < kEntities; ++index) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity,
                             Transform{.position = {random.range(-kHalfField.x, kHalfField.x),
                                                    random.range(-kHalfField.y, kHalfField.y), 0.0F}});
        level.add<SpriteRenderer>(entity, SpriteRenderer{.texture = texture, .size = Vec2{0.5F}});
        level.add<Collider>(entity, Collider{.size = Vec2{0.5F}});
        level.add<Velocity>(entity, Velocity{.value = random.insideUnitCircle() * 6.0F});
        level.add<Pulse>(entity, Pulse{.phase = random.range(0.0F, 6.0F), .rate = random.range(1.0F, 4.0F)});
    }
    level.systems()
        .add(ecs::Phase::Update, "move", move)
        .writes<Transform>()
        .writes<Velocity>()
        .readsResource<Time>()
        .parallel();
    level.systems()
        .add(ecs::Phase::Update, "pulse", pulse)
        .writes<SpriteRenderer>()
        .writes<Pulse>()
        .readsResource<Time>()
        .parallel();
    level.world().resource<RenderExtraction>().targetSize = {1600U, 900U};
    level.run(ecs::Phase::Startup);
}

// One frame as the App runs it, without the fixed steps (the scene has no FixedUpdate systems).
void frame(Scene& level) {
    level.time().advance(kStep, kStep);
    for (const ecs::Phase phase : kFramePhases) {
        level.run(phase);
    }
}

} // namespace

TEST_CASE("A frame of 20 000 moving, colliding sprites", "[scene][many][!benchmark]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const assets::Asset<renderer::Texture> texture =
        registry.load<renderer::Texture>("bench://white", [&] { return makeTexture(*device); });
    Scene level("many");
    build(level, texture);
    const std::vector<std::vector<std::string_view>> waves = level.systems().waves(ecs::Phase::Update);
    REQUIRE(std::ranges::find(waves, std::vector<std::string_view>{"move", "pulse"}) != waves.end());
    for (int warmup = 0; warmup < 10; ++warmup) {
        frame(level); // the packet's and the collision grid's memory reach their size
    }
    REQUIRE(level.world().resource<RenderExtraction>().packet.sprites.size() == kEntities);

    BENCHMARK("one by one") {
        frame(level);
    };
    std::vector<u32> counts{1, 2, 4, 8};
    const u32 all = JobSystem::defaultWorkerCount();
    std::erase_if(counts, [all](u32 count) { return count > all; });
    if (std::ranges::find(counts, all) == counts.end()) {
        counts.push_back(all);
    }
    for (const u32 workers : counts) {
        JobSystem jobs({.workerThreads = workers});
        level.systems().setJobSystem(&jobs);
        BENCHMARK(std::format("parallel, {} workers", workers)) {
            frame(level);
        };
        level.systems().setJobSystem(nullptr);
    }
}

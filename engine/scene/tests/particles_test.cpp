// Particles (#408): emission by rate and burst, lifetimes, the cap, motion, world and local space, the same
// sequence for the same seed, extraction into sprite items, and no allocation in steady state. Turning, sway,
// wind and pixel snapping (#457). Curves over life, sub-emitters and emitAt(), collision with tiles and
// colliders, and emitters on the GPU path (#595).

#include <teserra/scene/particles.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/gpu_particles.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/assert.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

struct Fixture {
    Fixture() {
        constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        white = registry.load<renderer::Texture>(
            "test://white", [&] { return renderer::Texture::create(*device, {1, 1}, kWhite); });
        const ecs::Entity camera = level.spawn();
        level.add<Transform>(camera);
        // With a 200 x 100 target: x in [-10, 10], y in [-5, 5].
        level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
    }

    ecs::Entity addEmitter(ParticleEmitter emitter, Vec3 position = Vec3{0.0F}) {
        if (emitter.texture.isNull()) {
            emitter.texture = white;
        }
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity, Transform{.position = position});
        level.add<ParticleEmitter>(entity, std::move(emitter));
        // The transform system gives the entity its GlobalTransform at the end of this PostUpdate; the
        // emitter runs from the next one. Time has not advanced, so nothing is emitted yet.
        level.run(ecs::Phase::PostUpdate);
        return entity;
    }

    ParticleEmitter& emitter(ecs::Entity entity) { return level.world().get<ParticleEmitter>(entity); }

    // A tilemap at the origin whose "ground" layer has a solid full tile at each of `full` and a solid slope
    // rising to the right at each of `slopes`; tile (x, y) covers [x, x + 1) x [y, y + 1).
    ecs::Entity addGround(std::initializer_list<IVec2> full, std::initializer_list<IVec2> slopes = {}) {
        const assets::Asset<Tileset> tileset = registry.load<Tileset>("test://tiles", [&] {
            constexpr std::array<std::byte, 8> kTwoTexels{};
            const assets::Asset<renderer::Texture> art = registry.load<renderer::Texture>(
                "test://tiles.png", [&] { return renderer::Texture::create(*device, {2, 1}, kTwoTexels); });
            return Tileset::grid(art, {.cellSize = {1, 1}},
                                 {{.solid = true}, {.solid = true, .shape = TileShape::Slope}});
        });
        Tilemap tiles{.tileSize = {1.0F, 1.0F}, .layers = {}};
        TilemapLayer& ground = tiles.addLayer("ground");
        for (const IVec2 tile : full) {
            ground.setTile(tile, 1);
        }
        for (const IVec2 tile : slopes) {
            ground.setTile(tile, 2);
        }
        const ecs::Entity map = level.spawn();
        level.add<Transform>(map);
        level.add<Tilemap>(map, std::move(tiles));
        level.add<TilemapRenderer>(map, TilemapRenderer{.tileset = tileset});
        return map;
    }

    // A collider box centered at `center`, on collider layer `layer`.
    ecs::Entity addBox(Vec2 center, Vec2 size, u32 layer) {
        const ecs::Entity box = level.spawn();
        level.add<Transform>(box, Transform{.position = {center, 0.0F}});
        level.add<Collider>(box, Collider{.size = size, .layer = layer});
        return box;
    }

    // One frame of `dt` seconds: PostUpdate (transforms, then particles).
    void step(f32 dt = 0.1F) {
        level.time().advance(dt, dt);
        level.run(ecs::Phase::PostUpdate);
    }

    RenderExtraction& extract() {
        RenderExtraction& extraction = level.world().resource<RenderExtraction>();
        extraction.targetSize = {200U, 100U};
        level.run(ecs::Phase::Extract);
        return extraction;
    }

    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    assets::Asset<renderer::Texture> white;
    Scene level{"particles"};
};

} // namespace

TEST_CASE("Particles: a rate emits its share of each frame, carrying fractions over", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.addEmitter({.rate = 15.0F, .lifetime = 100.0F});
    fixture.step(0.1F); // 1.5 particles: 1, carrying 0.5
    CHECK(fixture.emitter(entity).live().size() == 1);
    fixture.step(0.1F); // 0.5 + 1.5 = 2: 2 more
    CHECK(fixture.emitter(entity).live().size() == 3);
    for (int i = 0; i < 8; ++i) {
        fixture.step(0.1F);
    }
    CHECK(fixture.emitter(entity).live().size() == 15); // one second at 15 a second

    fixture.emitter(entity).emitting = false;
    fixture.step(0.1F);
    CHECK(fixture.emitter(entity).live().size() == 15);
}

TEST_CASE("Particles: bursts, lifetimes and the cap", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.addEmitter({.rate = 0.0F, .maxParticles = 8, .lifetime = 0.25F});
    fixture.emitter(entity).burst(5);
    fixture.step();
    CHECK(fixture.emitter(entity).live().size() == 5);
    CHECK(fixture.emitter(entity).particles.capacity() >= 8);
    fixture.step(); // age 0.1
    fixture.step(); // age 0.2
    CHECK(fixture.emitter(entity).live().size() == 5);
    fixture.step(); // age 0.3: past the lifetime
    CHECK(fixture.emitter(entity).live().empty());

    // More than the cap: the rest is dropped, not queued.
    fixture.emitter(entity).burst(20);
    fixture.step();
    CHECK(fixture.emitter(entity).live().size() == 8);
    fixture.step();
    CHECK(fixture.emitter(entity).live().size() == 8);
    CHECK(fixture.emitter(entity).pendingBurst == 0);
}

TEST_CASE("Particles: velocity, gravity and drag move them", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.addEmitter(
        {.rate = 0.0F, .lifetime = 10.0F, .speed = 2.0F, .spread = 0.0F, .gravity = {0.0F, -10.0F}});
    fixture.emitter(entity).burst(1);
    fixture.step(); // spawned at the origin moving +x at 2 units a second
    const Particle first = fixture.emitter(entity).live()[0];
    CHECK(first.position.x == Approx(0.0F));
    CHECK(first.velocity.x == Approx(2.0F));
    fixture.step(0.5F);
    const Particle moved = fixture.emitter(entity).live()[0];
    CHECK(moved.velocity.y == Approx(-5.0F));
    CHECK(moved.position.x == Approx(1.0F));
    CHECK(moved.position.y == Approx(-2.5F));

    // Drag 1 a second removes half the velocity in half a second.
    fixture.emitter(entity).gravity = {};
    fixture.emitter(entity).drag = 1.0F;
    fixture.step(0.5F);
    CHECK(fixture.emitter(entity).live()[0].velocity.x == Approx(1.0F));
}

TEST_CASE("Particles: direction and spread aim them, the spawn area spreads their start",
          "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity up = fixture.addEmitter({.rate = 0.0F,
                                               .lifetime = 10.0F,
                                               .speed = 1.0F,
                                               .direction = math::radians(90.0F),
                                               .spread = math::radians(20.0F),
                                               .spawnArea = {2.0F, 0.0F}});
    fixture.emitter(up).burst(64);
    fixture.step();
    for (const Particle& particle : fixture.emitter(up).live()) {
        CHECK(particle.velocity.y > 0.98F); // within 10 degrees of straight up
        CHECK(std::abs(particle.position.x) <= 2.0F);
        CHECK(particle.position.y == Approx(0.0F).margin(1.0e-5F));
    }
}

TEST_CASE("Particles: world space stays put, local space follows the emitter", "[scene][particles]") {
    Fixture fixture;
    const ParticleEmitter settings{.rate = 0.0F, .lifetime = 10.0F, .speed = 0.0F, .startSize = 0.5F};
    const ecs::Entity world = fixture.addEmitter(settings, {1.0F, 0.0F, 0.0F});
    ParticleEmitter localSettings = settings;
    localSettings.localSpace = true;
    const ecs::Entity local = fixture.addEmitter(localSettings, {1.0F, 0.0F, 0.0F});
    fixture.emitter(world).burst(1);
    fixture.emitter(local).burst(1);
    fixture.step();
    CHECK(fixture.emitter(world).live()[0].position.x == Approx(1.0F)); // in the world, at the emitter
    CHECK(fixture.emitter(local).live()[0].position.x == Approx(0.0F)); // at the origin of its space

    // Both emitters move 3 units right.
    fixture.level.world().get<Transform>(world).position.x = 4.0F;
    fixture.level.world().get<Transform>(local).position.x = 4.0F;
    fixture.step();
    const RenderExtraction& extraction = fixture.extract();
    REQUIRE(extraction.packet.sprites.size() == 2);
    std::array<f32, 2> xs{extraction.packet.sprites[0].world[3].x, extraction.packet.sprites[1].world[3].x};
    std::ranges::sort(xs);
    CHECK(xs[0] == Approx(1.0F)); // the world-space particle stayed
    CHECK(xs[1] == Approx(4.0F)); // the local one moved with its emitter
}

TEST_CASE("Particles: the same seed gives the same particles", "[scene][particles]") {
    const auto run = [] {
        Fixture fixture;
        const ecs::Entity entity = fixture.addEmitter(
            {.rate = 30.0F, .lifetime = 2.0F, .speed = 1.0F, .speedJitter = 0.5F, .seed = 42});
        for (int i = 0; i < 10; ++i) {
            fixture.step();
        }
        const auto live = fixture.emitter(entity).live();
        return std::vector<Particle>(live.begin(), live.end());
    };
    const std::vector<Particle> a = run();
    const std::vector<Particle> b = run();
    REQUIRE(a.size() == b.size());
    for (usize i = 0; i < a.size(); ++i) {
        CHECK(a[i].position == b[i].position);
        CHECK(a[i].velocity == b[i].velocity);
    }
}

TEST_CASE("Particles: extraction draws each live particle with its size and color over life",
          "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.addEmitter({.rate = 0.0F,
                                                   .lifetime = 1.0F,
                                                   .speed = 0.0F,
                                                   .startSize = 1.0F,
                                                   .endSize = 0.0F,
                                                   .startColor = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F},
                                                   .endColor = {.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 0.0F},
                                                   .layer = 7});
    fixture.emitter(entity).burst(3);
    fixture.step();
    fixture.step(0.25F); // a quarter of the way through their life
    const RenderExtraction& extraction = fixture.extract();
    REQUIRE(extraction.packet.sprites.size() == 3);
    for (const renderer::SpriteDrawItem& item : extraction.packet.sprites) {
        CHECK(item.size.x == Approx(0.75F));
        CHECK(item.tint.r == Approx(0.75F));
        CHECK(item.tint.b == Approx(0.25F));
        CHECK(item.tint.a == Approx(0.75F));
        CHECK(item.layer == 7);
        CHECK(item.blend == renderer::SpriteBlend::Additive);
    }
}

TEST_CASE("Particles: off-screen emitters and missing textures draw nothing", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity far =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 10.0F, .speed = 0.0F}, {50.0F, 0.0F, 0.0F});
    fixture.emitter(far).burst(4);
    ParticleEmitter noTexture{.rate = 0.0F, .lifetime = 10.0F, .speed = 0.0F};
    noTexture.texture = assets::Asset<renderer::Texture>{};
    const ecs::Entity bare = fixture.level.spawn();
    fixture.level.add<Transform>(bare);
    fixture.level.add<ParticleEmitter>(bare, noTexture);
    fixture.level.run(ecs::Phase::PostUpdate);
    fixture.emitter(bare).burst(4);
    fixture.step();
    CHECK(fixture.emitter(bare).live().size() == 4); // they still live
    const RenderExtraction& extraction = fixture.extract();
    CHECK(extraction.packet.sprites.empty());
    CHECK(extraction.culledSprites == 4); // the far emitter's, culled with one test
}

TEST_CASE("Particles: steady state allocates nothing", "[scene][particles][allocation]") {
    Fixture fixture;
    fixture.addEmitter(
        {.rate = 2000.0F, .maxParticles = 2048, .lifetime = 0.5F, .speed = 1.0F, .startSize = 0.1F});
    for (int i = 0; i < 20; ++i) { // warm-up: storage reserved, the packet grows
        fixture.step(0.05F);
        static_cast<void>(fixture.extract());
    }
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        fixture.step(0.05F);
        static_cast<void>(fixture.extract());
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

TEST_CASE("Particles: they spawn turned and spin on", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.addEmitter({.rate = 0.0F,
                                                   .lifetime = 10.0F,
                                                   .speed = 0.0F,
                                                   .startAngle = math::radians(30.0F),
                                                   .angularVelocity = math::radians(90.0F)});
    fixture.emitter(entity).burst(1);
    fixture.step();
    CHECK(fixture.emitter(entity).live()[0].angle == Approx(math::radians(30.0F)));
    fixture.step(0.5F);
    CHECK(fixture.emitter(entity).live()[0].angle == Approx(math::radians(75.0F)));

    const RenderExtraction& extraction = fixture.extract();
    REQUIRE(extraction.packet.sprites.size() == 1);
    const Mat4& world = extraction.packet.sprites[0].world;
    CHECK(world[0].x == Approx(std::cos(math::radians(75.0F))));
    CHECK(world[0].y == Approx(std::sin(math::radians(75.0F))));
    CHECK(world[1].x == Approx(-std::sin(math::radians(75.0F))));
}

TEST_CASE("Particles: jitters spread the start angle and the spin, the same for the same seed",
          "[scene][particles]") {
    const auto run = [] {
        Fixture fixture;
        const ecs::Entity entity = fixture.addEmitter({.rate = 0.0F,
                                                       .lifetime = 10.0F,
                                                       .seed = 7,
                                                       .startAngleJitter = 1.0F,
                                                       .angularVelocity = 2.0F,
                                                       .angularVelocityJitter = 0.5F});
        fixture.emitter(entity).burst(32);
        fixture.step();
        const auto live = fixture.emitter(entity).live();
        return std::vector<Particle>(live.begin(), live.end());
    };
    const std::vector<Particle> a = run();
    const std::vector<Particle> b = run();
    REQUIRE(a.size() == 32);
    bool differ = false;
    for (usize i = 0; i < a.size(); ++i) {
        CHECK(std::abs(a[i].angle) <= 1.0F);
        CHECK(a[i].spin >= 1.5F);
        CHECK(a[i].spin <= 2.5F);
        CHECK(a[i].angle == b[i].angle);
        CHECK(a[i].spin == b[i].spin);
        differ = differ || a[i].angle != a[0].angle;
    }
    CHECK(differ);
}

TEST_CASE("Particles: sway swings them from side to side and back", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.addEmitter(
        {.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .swayAmplitude = 0.5F, .swayFrequency = 1.0F});
    fixture.emitter(entity).burst(1);
    fixture.step();
    const Particle first = fixture.emitter(entity).live()[0];
    CHECK(first.position.x == Approx(0.0F).margin(1.0e-6F));
    f32 lowest = 0.0F;
    f32 highest = 0.0F;
    for (int i = 0; i < 20; ++i) { // one swing, a second
        fixture.step(0.05F);
        const Particle now = fixture.emitter(entity).live()[0];
        CHECK(now.position.y == 0.0F);
        lowest = std::min(lowest, now.position.x);
        highest = std::max(highest, now.position.x);
    }
    CHECK(fixture.emitter(entity).live()[0].position.x ==
          Approx(0.0F).margin(1.0e-4F));                   // back where it began
    CHECK(highest - lowest == Approx(1.0F).margin(0.05F)); // twice the amplitude
}

TEST_CASE("Particles: the wind carries those it influences", "[scene][particles]") {
    Fixture fixture;
    const ecs::Entity half =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .windInfluence = 0.5F});
    const ecs::Entity none = fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F});
    fixture.emitter(half).burst(1);
    fixture.emitter(none).burst(1);
    fixture.step();
    fixture.level.world().resource<Wind>().velocity = {2.0F, -1.0F};
    fixture.step(1.0F);
    CHECK(fixture.emitter(half).live()[0].position.x == Approx(1.0F));
    CHECK(fixture.emitter(half).live()[0].position.y == Approx(-0.5F));
    CHECK(fixture.emitter(none).live()[0].position == Vec2{0.0F});
}

TEST_CASE("Particles: snapping draws them on the pixel grid", "[scene][particles]") {
    Fixture fixture;
    fixture.level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 4.0F});
    const ecs::Entity snapped = fixture.addEmitter(
        {.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .snapToPixels = true}, {1.13F, 0.0F, 0.0F});
    const ecs::Entity free =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F}, {-1.13F, 0.0F, 0.0F});
    fixture.emitter(snapped).burst(1);
    fixture.emitter(free).burst(1);
    fixture.step();
    const RenderExtraction& extraction = fixture.extract();
    REQUIRE(extraction.packet.sprites.size() == 2);
    std::array<f32, 2> xs{extraction.packet.sprites[0].world[3].x, extraction.packet.sprites[1].world[3].x};
    std::ranges::sort(xs);
    CHECK(xs[0] == Approx(-1.13F));
    CHECK(xs[1] == Approx(1.25F));
}

namespace {

ecs::Entity addAttractor(Fixture& fixture, ParticleAttractor attractor, Vec3 position) {
    const ecs::Entity entity = fixture.level.spawn();
    fixture.level.add<Transform>(entity, Transform{.position = position});
    fixture.level.add<ParticleAttractor>(entity, attractor);
    return entity;
}

} // namespace

TEST_CASE("Particles: an attractor pulls those it influences, less the farther they are",
          "[scene][particles][attractor]") {
    Fixture fixture;
    // Strength 10 at the center, nothing at 4 units: 5 at the emitters, 2 units away.
    addAttractor(fixture, {.strength = 10.0F, .radius = 4.0F}, {2.0F, 0.0F, 0.0F});
    const ecs::Entity full =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .attractorInfluence = 1.0F});
    const ecs::Entity half =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .attractorInfluence = 0.5F});
    const ecs::Entity none = fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F});
    const ecs::Entity far = fixture.addEmitter(
        {.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .attractorInfluence = 1.0F}, {-3.0F, 0.0F, 0.0F});
    for (const ecs::Entity emitter : {full, half, none, far}) {
        fixture.emitter(emitter).burst(1);
    }
    fixture.step(); // emitted
    fixture.step(0.1F);

    CHECK(fixture.emitter(full).live()[0].velocity.x == Approx(0.5F));
    CHECK(fixture.emitter(full).live()[0].velocity.y == Approx(0.0F).margin(1.0e-6F));
    CHECK(fixture.emitter(full).live()[0].position.x == Approx(0.05F));
    CHECK(fixture.emitter(half).live()[0].velocity.x == Approx(0.25F));
    CHECK(fixture.emitter(none).live()[0].position == Vec2{0.0F});
    CHECK(fixture.emitter(far).live()[0].position == Vec2{-3.0F, 0.0F}); // 5 units away: out of reach
}

TEST_CASE("Particles: a negative strength pushes, and several attractors add up",
          "[scene][particles][attractor]") {
    Fixture fixture;
    addAttractor(fixture, {.strength = -10.0F, .radius = 4.0F}, {2.0F, 0.0F, 0.0F});
    addAttractor(fixture, {.strength = 10.0F, .radius = 4.0F}, {0.0F, 2.0F, 0.0F});
    const ecs::Entity entity =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .attractorInfluence = 1.0F});
    fixture.emitter(entity).burst(1);
    fixture.step();
    fixture.step(0.1F);

    const Particle& particle = fixture.emitter(entity).live()[0];
    CHECK(particle.velocity.x == Approx(-0.5F)); // pushed away from the first
    CHECK(particle.velocity.y == Approx(0.5F));  // pulled toward the second
}

TEST_CASE("Particles: an attractor swallows those that come close, and only the ones it influences",
          "[scene][particles][attractor]") {
    Fixture fixture;
    const ecs::Entity sink =
        addAttractor(fixture, {.strength = 0.0F, .radius = 0.0F, .absorbRadius = 0.5F}, {0.2F, 0.0F, 0.0F});
    const ecs::Entity swallowed =
        fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .attractorInfluence = 1.0F});
    const ecs::Entity kept = fixture.addEmitter({.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F});
    fixture.emitter(swallowed).burst(3);
    fixture.emitter(kept).burst(3);
    fixture.step();
    CHECK(fixture.emitter(swallowed).live().size() == 3); // emitted this frame, after the pull

    fixture.step();
    CHECK(fixture.emitter(swallowed).live().empty());
    CHECK(fixture.emitter(kept).live().size() == 3);

    // A disabled attractor does nothing.
    fixture.level.world().get<ParticleAttractor>(sink).enabled = false;
    fixture.emitter(swallowed).burst(2);
    fixture.step();
    fixture.step();
    CHECK(fixture.emitter(swallowed).live().size() == 2);
}

TEST_CASE("Particles: attractors leave local-space particles alone", "[scene][particles][attractor]") {
    Fixture fixture;
    addAttractor(fixture, {.strength = 10.0F, .radius = 4.0F, .absorbRadius = 0.5F}, {0.2F, 0.0F, 0.0F});
    const ecs::Entity local = fixture.addEmitter(
        {.rate = 0.0F, .lifetime = 100.0F, .speed = 0.0F, .localSpace = true, .attractorInfluence = 1.0F});
    fixture.emitter(local).burst(1);
    fixture.step();
    fixture.step();
    REQUIRE(fixture.emitter(local).live().size() == 1);
    CHECK(fixture.emitter(local).live()[0].position == Vec2{0.0F});
}

TEST_CASE("Particles: the accessibility share scales the rate and the bursts",
          "[scene][particles][accessibility]") {
    Fixture fixture;
    const ecs::Entity stream = fixture.addEmitter(
        ParticleEmitter{.rate = 100.0F, .maxParticles = 1000, .lifetime = 10.0F, .speed = 0.0F}, Vec3{0.0F});
    const ecs::Entity puff = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .maxParticles = 1000, .lifetime = 10.0F, .speed = 0.0F}, Vec3{0.0F});

    // The defaults change nothing: 100 a second for a second, and a burst of 40.
    fixture.emitter(puff).burst(40);
    fixture.step(1.0F);
    CHECK(fixture.emitter(stream).live().size() == 100);
    CHECK(fixture.emitter(puff).live().size() == 40);

    // Half the share: half of the rate and half of a burst. What is alive stays.
    fixture.level.world().resource<AccessibilitySettings>().particles = 0.5F;
    fixture.emitter(puff).burst(40);
    fixture.step(1.0F);
    CHECK(fixture.emitter(stream).live().size() == 150);
    CHECK(fixture.emitter(puff).live().size() == 60);

    // None: nothing new, the live ones go on.
    fixture.level.world().resource<AccessibilitySettings>().particles = 0.0F;
    fixture.emitter(puff).burst(40);
    fixture.step(1.0F);
    CHECK(fixture.emitter(stream).live().size() == 150);
    CHECK(fixture.emitter(puff).live().size() == 60);

    // The preset keeps a quarter.
    CHECK(AccessibilitySettings::reducedMotion().particles == 0.25F);
}

TEST_CASE("Particles: a death sub-emitter emits where each particle dies, on the next update",
          "[scene][particles][sub_emitter]") {
    Fixture fixture;
    const ecs::Entity sparks = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .maxParticles = 100, .lifetime = 10.0F, .speed = 0.0F}, Vec3{0.0F});
    const ecs::Entity rocket = fixture.addEmitter(
        ParticleEmitter{
            .rate = 0.0F,
            .lifetime = 0.25F,
            .speed = 0.0F,
            .subEmitters = {{.emitter = sparks, .trigger = SubEmitterTrigger::Death, .count = 4}}},
        Vec3{2.0F, 1.0F, 0.0F});
    fixture.emitter(rocket).burst(3);
    fixture.step(); // born
    fixture.step(); // age 0.1
    fixture.step(); // age 0.2
    CHECK(fixture.emitter(sparks).live().empty());
    fixture.step(); // age 0.3: they die, and the sparks are told
    CHECK(fixture.emitter(rocket).live().empty());
    CHECK(fixture.emitter(sparks).live().empty());
    fixture.step(); // the sparks emit 4 for each
    REQUIRE(fixture.emitter(sparks).live().size() == 12);
    for (const Particle& particle : fixture.emitter(sparks).live()) {
        CHECK(particle.position.x == Approx(2.0F));
        CHECK(particle.position.y == Approx(1.0F));
    }
    fixture.step(); // nothing more
    CHECK(fixture.emitter(sparks).live().size() == 12);
}

TEST_CASE("Particles: a birth sub-emitter emits where each particle is born",
          "[scene][particles][sub_emitter]") {
    Fixture fixture;
    const ecs::Entity trail = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .maxParticles = 100, .lifetime = 10.0F, .speed = 0.0F}, Vec3{0.0F});
    const ecs::Entity source = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F,
                        .lifetime = 10.0F,
                        .speed = 0.0F,
                        .subEmitters = {{.emitter = trail, .trigger = SubEmitterTrigger::Birth, .count = 3}}},
        Vec3{-4.0F, 0.0F, 0.0F});
    fixture.emitter(source).burst(2);
    fixture.step();
    CHECK(fixture.emitter(source).live().size() == 2);
    fixture.step();
    REQUIRE(fixture.emitter(trail).live().size() == 6);
    CHECK(fixture.emitter(trail).live().front().position.x == Approx(-4.0F));
    fixture.step();
    CHECK(fixture.emitter(trail).live().size() == 6); // births only: the two live ones fire no more
}

TEST_CASE("Particles: emitAt emits at a place in the world, by the accessibility share",
          "[scene][particles][sub_emitter]") {
    Fixture fixture;
    const ecs::Entity puff = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .maxParticles = 100, .lifetime = 10.0F, .speed = 0.0F}, Vec3{1.0F});
    fixture.emitter(puff).emitAt({-3.0F, 2.0F}, 5);
    fixture.step();
    REQUIRE(fixture.emitter(puff).live().size() == 5);
    CHECK(fixture.emitter(puff).live().back().position == Vec2{-3.0F, 2.0F});
    CHECK(fixture.emitter(puff).pendingSpawns.empty());

    fixture.level.world().resource<AccessibilitySettings>().particles = 0.5F;
    fixture.emitter(puff).emitAt({0.0F, 0.0F}, 4);
    fixture.step();
    CHECK(fixture.emitter(puff).live().size() == 7);
}

TEST_CASE("Particles: a local-space emitter takes a sub-emitter's place into its own space",
          "[scene][particles][sub_emitter]") {
    Fixture fixture;
    const ecs::Entity ring = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .lifetime = 10.0F, .speed = 0.0F, .localSpace = true},
        Vec3{5.0F, 0.0F, 0.0F});
    fixture.emitter(ring).emitAt({2.0F, 1.0F}, 1);
    fixture.step();
    REQUIRE(fixture.emitter(ring).live().size() == 1);
    CHECK(fixture.emitter(ring).live().front().position.x == Approx(-3.0F));
    CHECK(fixture.emitter(ring).live().front().position.y == Approx(1.0F));
}

TEST_CASE("Particles: an emitter that names itself grows one step an update, up to its cap",
          "[scene][particles][sub_emitter]") {
    Fixture fixture;
    const ecs::Entity chain = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .maxParticles = 8, .lifetime = 0.05F, .speed = 0.0F});
    fixture.emitter(chain).subEmitters = {
        {.emitter = chain, .trigger = SubEmitterTrigger::Death, .count = 2}};
    fixture.emitter(chain).burst(1);
    fixture.step(); // 1 born
    CHECK(fixture.emitter(chain).live().size() == 1);
    fixture.step(); // it dies; 2 wait
    CHECK(fixture.emitter(chain).live().empty());
    fixture.step(); // 2 born
    CHECK(fixture.emitter(chain).live().size() == 2);
    fixture.step(); // they die; 4 wait
    fixture.step();
    CHECK(fixture.emitter(chain).live().size() == 4);
    fixture.step();
    fixture.step(); // 8 wanted, 8 fit
    CHECK(fixture.emitter(chain).live().size() == 8);
    fixture.step();
    fixture.step(); // 16 wanted, the cap keeps 8
    CHECK(fixture.emitter(chain).live().size() == 8);
}

TEST_CASE(
    "Particles: a sub-emitter without an emitter does nothing, and one that cannot emit does not pile up",
    "[scene][particles][sub_emitter]") {
    Fixture fixture;
    // An emitter without a transform is not simulated, so what reaches it waits; never more than its cap.
    const ecs::Entity idle = fixture.level.spawn();
    fixture.level.add<ParticleEmitter>(idle, ParticleEmitter{.maxParticles = 4});
    const ecs::Entity nothing = fixture.level.spawn();
    const ecs::Entity source = fixture.addEmitter(ParticleEmitter{
        .rate = 100.0F,
        .lifetime = 10.0F,
        .speed = 0.0F,
        .subEmitters = {{.emitter = idle, .trigger = SubEmitterTrigger::Birth, .count = 1},
                        {.emitter = nothing, .trigger = SubEmitterTrigger::Birth, .count = 1},
                        {.emitter = ecs::Entity{}, .trigger = SubEmitterTrigger::Birth, .count = 1}}});
    for (int i = 0; i < 5; ++i) {
        fixture.step();
    }
    CHECK(fixture.emitter(source).live().size() == 50);
    CHECK(fixture.emitter(source).fired.empty());
    CHECK(fixture.emitter(idle).pendingSpawns.size() == 4);
}

namespace {

// One particle, shot from `position` with `velocity` and no spread, by an emitter that collides as
// `collision` says.
ParticleEmitter shooter(Vec2 velocity, ParticleCollision collision) {
    return ParticleEmitter{.rate = 0.0F,
                           .lifetime = 10.0F,
                           .speed = math::length(velocity),
                           .direction = std::atan2(velocity.y, velocity.x),
                           .spread = 0.0F,
                           .collision = std::move(collision)};
}

} // namespace

TEST_CASE("Particles: a particle bounces off solid tiles, keeping the bounce of its speed",
          "[scene][particles][particle_collision]") {
    Fixture fixture;
    const ecs::Entity map = fixture.addGround({{-1, -1}, {0, -1}, {1, -1}}); // the floor's top at y = 0
    const ecs::Entity entity = fixture.addEmitter(
        shooter({0.0F, -10.0F}, {.tilemap = map, .layer = "ground", .bounce = 0.5F, .friction = 0.0F}),
        Vec3{0.5F, 0.5F, 0.0F});
    fixture.emitter(entity).burst(1);
    fixture.step(); // born
    fixture.step(); // a whole step would end at y = -0.5: it stops on the floor and turns back up
    REQUIRE(fixture.emitter(entity).live().size() == 1);
    const Particle& particle = fixture.emitter(entity).live()[0];
    CHECK(particle.position.y == Approx(0.0F).margin(0.01F));
    CHECK(particle.position.y > 0.0F);
    CHECK(particle.velocity.y == Approx(5.0F));
    fixture.step(); // and moves up from there
    CHECK(fixture.emitter(entity).live()[0].position.y == Approx(0.5F).margin(0.01F));
}

TEST_CASE("Particles: friction slows a particle along a surface, and each hit takes its share of life",
          "[scene][particles][particle_collision]") {
    Fixture fixture;
    const ecs::Entity map = fixture.addGround({{0, -1}, {1, -1}});
    const ecs::Entity entity = fixture.addEmitter(
        shooter({3.0F, -10.0F},
                {.tilemap = map, .layer = "ground", .bounce = 0.0F, .friction = 0.5F, .lifeLost = 0.25F}),
        Vec3{0.5F, 0.5F, 0.0F});
    fixture.emitter(entity).burst(1);
    fixture.step();
    fixture.step();
    REQUIRE(fixture.emitter(entity).live().size() == 1);
    const Particle& particle = fixture.emitter(entity).live()[0];
    CHECK(particle.velocity.x == Approx(1.5F));
    CHECK(particle.velocity.y == Approx(0.0F).margin(1e-4F));
    CHECK(particle.age == Approx(0.1F + 2.5F)); // a quarter of its 10 seconds
}

TEST_CASE("Particles: a slope turns a bounce along its normal", "[scene][particles][particle_collision]") {
    Fixture fixture;
    const ecs::Entity map = fixture.addGround({}, {{0, -1}}); // ground rising from (0, -1) to (1, 0)
    const ecs::Entity entity = fixture.addEmitter(
        shooter({0.0F, -10.0F}, {.tilemap = map, .layer = "ground", .bounce = 1.0F, .friction = 0.0F}),
        Vec3{0.5F, 0.0F, 0.0F});
    fixture.emitter(entity).burst(1);
    fixture.step();
    fixture.step(); // meets the slope at y = -0.5 and leaves to the left
    REQUIRE(fixture.emitter(entity).live().size() == 1);
    const Particle& particle = fixture.emitter(entity).live()[0];
    CHECK(particle.velocity.x == Approx(-10.0F));
    CHECK(particle.velocity.y == Approx(0.0F).margin(1e-3F));
    CHECK(particle.position.y == Approx(-0.5F).margin(0.01F));
}

TEST_CASE("Particles: a hit that takes all the life ends the particle, setting off its sub-emitters",
          "[scene][particles][particle_collision][sub_emitter]") {
    Fixture fixture;
    const ecs::Entity map = fixture.addGround({{0, -1}});
    const ecs::Entity puffs = fixture.addEmitter(
        ParticleEmitter{.rate = 0.0F, .maxParticles = 100, .lifetime = 10.0F, .speed = 0.0F}, Vec3{0.0F});
    ParticleEmitter drops = shooter({0.0F, -10.0F}, {.tilemap = map, .layer = "ground", .lifeLost = 1.0F});
    drops.subEmitters = {{.emitter = puffs, .trigger = SubEmitterTrigger::Collision, .count = 2},
                         {.emitter = puffs, .trigger = SubEmitterTrigger::Death, .count = 3}};
    const ecs::Entity entity = fixture.addEmitter(std::move(drops), Vec3{0.5F, 0.5F, 0.0F});
    fixture.emitter(entity).burst(1);
    fixture.step();
    fixture.step(); // hits the floor and ends there
    CHECK(fixture.emitter(entity).live().empty());
    fixture.step(); // the puffs emit 2 for the hit and 3 for the death, where it hit
    REQUIRE(fixture.emitter(puffs).live().size() == 5);
    for (const Particle& particle : fixture.emitter(puffs).live()) {
        CHECK(particle.position.x == Approx(0.5F));
        CHECK(particle.position.y == Approx(0.0F).margin(0.01F));
    }
}

TEST_CASE("Particles: colliders on the collision layers stop particles, others let them through",
          "[scene][particles][particle_collision]") {
    Fixture fixture;
    fixture.addBox({0.0F, -1.0F}, {4.0F, 2.0F}, 0b100U); // its top at y = 0
    const ecs::Entity stopped = fixture.addEmitter(
        shooter({0.0F, -10.0F}, {.colliders = 0b100U, .bounce = 0.0F}), Vec3{0.5F, 0.5F, 0.0F});
    const ecs::Entity through =
        fixture.addEmitter(shooter({0.0F, -10.0F}, {.colliders = 0b010U}), Vec3{-0.5F, 0.5F, 0.0F});
    fixture.emitter(stopped).burst(1);
    fixture.emitter(through).burst(1);
    fixture.step();
    fixture.step();
    REQUIRE(fixture.emitter(stopped).live().size() == 1);
    CHECK(fixture.emitter(stopped).live()[0].position.y == Approx(0.0F).margin(0.01F));
    CHECK(fixture.emitter(stopped).live()[0].velocity.y == Approx(0.0F).margin(1e-4F));
    REQUIRE(fixture.emitter(through).live().size() == 1);
    CHECK(fixture.emitter(through).live()[0].position.y == Approx(-0.5F));
}

TEST_CASE("Particles: local-space particles and a missing map collide with nothing",
          "[scene][particles][particle_collision]") {
    Fixture fixture;
    const ecs::Entity map = fixture.addGround({{0, -1}, {0, -2}});
    ParticleEmitter local = shooter({0.0F, -10.0F}, {.tilemap = map, .layer = "ground"});
    local.localSpace = true;
    const ecs::Entity inLocal = fixture.addEmitter(std::move(local), Vec3{0.5F, 0.5F, 0.0F});
    fixture.emitter(inLocal).burst(1);
    fixture.step();
    fixture.step();
    CHECK(fixture.emitter(inLocal).live()[0].position.y == Approx(-1.0F)); // in its own space, through

    fixture.level.world().destroy(map);
    const ecs::Entity orphan = fixture.addEmitter(
        shooter({0.0F, -10.0F}, {.tilemap = map, .layer = "ground"}), Vec3{0.5F, 0.5F, 0.0F});
    fixture.emitter(orphan).burst(1);
    fixture.step();
    fixture.step();
    CHECK(fixture.emitter(orphan).live()[0].position.y == Approx(-0.5F));
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("Particles: a collision layer the tilemap does not have asserts",
          "[scene][particles][particle_collision][validation]") {
    Fixture fixture;
    const ecs::Entity map = fixture.addGround({{0, -1}});
    const ecs::Entity entity =
        fixture.addEmitter(shooter({0.0F, -10.0F}, {.tilemap = map, .layer = "grund"}));
    CHECK(test::requireAssert([&] { fixture.step(); }).message() ==
          std::format("ParticleCollision: the tilemap of entity {} has no layer 'grund'", map));
    static_cast<void>(entity);
}
#endif

TEST_CASE("Particles: curves over life set their size, color and speed", "[scene][particles][curve]") {
    Fixture fixture;
    ParticleEmitter settings{.rate = 0.0F, .lifetime = 1.0F, .speed = 4.0F, .spread = 0.0F};
    // Grows to 2 at the middle of its life and shrinks back; white, then red with an eased fade.
    settings.sizeOverLife = {
        {.time = 0.0F, .value = 0.0F}, {.time = 0.5F, .value = 2.0F}, {.time = 1.0F, .value = 0.0F}};
    settings.colorOverLife = {
        {.time = 0.0F, .value = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F}},
        {.time = 0.5F, .value = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}, .ease = Ease::QuadIn},
        {.time = 1.0F, .value = {.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F}}};
    // Full speed for the first half of its life, then stopped.
    settings.speedOverLife = {
        {.time = 0.0F, .value = 1.0F}, {.time = 0.5F, .value = 1.0F}, {.time = 0.5F, .value = 0.0F}};
    const ecs::Entity entity = fixture.addEmitter(std::move(settings));
    fixture.emitter(entity).burst(1);
    fixture.step(); // spawned at the origin, age 0

    fixture.step(0.25F);
    const RenderExtraction& quarter = fixture.extract();
    REQUIRE(quarter.packet.sprites.size() == 1);
    CHECK(quarter.packet.sprites[0].size.x == Approx(1.0F));
    CHECK(quarter.packet.sprites[0].tint.g == Approx(0.5F));
    CHECK(fixture.emitter(entity).live()[0].position.x == Approx(1.0F)); // 4 a second for a quarter

    fixture.step(0.5F); // past the middle: stopped where the step began
    const RenderExtraction& threeQuarters = fixture.extract();
    REQUIRE(threeQuarters.packet.sprites.size() == 1);
    CHECK(threeQuarters.packet.sprites[0].size.x == Approx(1.0F));
    CHECK(threeQuarters.packet.sprites[0].tint.g == Approx(0.0F));
    CHECK(threeQuarters.packet.sprites[0].tint.a == Approx(0.75F)); // QuadIn: a quarter of the fade at half
    CHECK(fixture.emitter(entity).live()[0].position.x == Approx(1.0F));
}

TEST_CASE("Particles: an emitter without curves keeps its start and end values",
          "[scene][particles][curve]") {
    ParticleEmitter emitter{.startSize = 1.0F, .endSize = 3.0F};
    CHECK(emitter.sizeAt(0.5F) == Approx(2.0F));
    CHECK(emitter.colorAt(1.0F).a == Approx(0.0F));
    CHECK(emitter.speedAt(0.5F) == 1.0F);
    CHECK(emitter.largestSize() == 3.0F);

    emitter.sizeOverLife = {{.time = 0.0F, .value = 0.5F}, {.time = 0.2F, .value = 5.0F}, {.time = 1.0F}};
    CHECK(emitter.sizeAt(0.1F) == Approx(2.75F));
    CHECK(emitter.largestSize() == 5.0F);
}

TEST_CASE("Particles: the largest size of a curve keeps its particles on screen",
          "[scene][particles][curve]") {
    Fixture fixture;
    // Just past the right edge (x = 10) at its center, but 4 units wide at the middle of its life.
    ParticleEmitter settings{
        .rate = 0.0F, .lifetime = 10.0F, .speed = 0.0F, .startSize = 0.0F, .endSize = 0.0F};
    settings.sizeOverLife = {{.time = 0.0F, .value = 4.0F}, {.time = 1.0F, .value = 4.0F}};
    const ecs::Entity entity = fixture.addEmitter(std::move(settings), Vec3{11.0F, 0.0F, 0.0F});
    fixture.emitter(entity).burst(1);
    fixture.step();
    const RenderExtraction& extraction = fixture.extract();
    CHECK(extraction.packet.sprites.size() == 1);
    CHECK(extraction.culledSprites == 0);
}

// ---- GPU particles (ADR-0043)

namespace {

// An emitter on the GPU path, at 20 particles a second that live long.
ParticleEmitter gpuEmitter() {
    ParticleEmitter emitter{.rate = 20.0F, .maxParticles = 500, .lifetime = 10.0F};
    emitter.simulation = ParticleSimulation::Gpu;
    return emitter;
}

} // namespace

TEST_CASE("Particles: what keeps an emitter off the GPU", "[scene][particles][gpu]") {
    CHECK(gpuParticleLimit(gpuEmitter()).empty());
    ParticleEmitter emitter = gpuEmitter();
    emitter.subEmitters.push_back({});
    CHECK(gpuParticleLimit(emitter) == "sub-emitters");
    emitter = gpuEmitter();
    emitter.collision.colliders = 1;
    CHECK(gpuParticleLimit(emitter) == "collision");
    emitter.localSpace = true; // local-space particles never collide
    CHECK(gpuParticleLimit(emitter).empty());
    emitter = gpuEmitter();
    emitter.windInfluence = 0.5F;
    CHECK(gpuParticleLimit(emitter) == "wind");
    emitter = gpuEmitter();
    emitter.emissive = true;
    CHECK(gpuParticleLimit(emitter) == "emissive");
    emitter = gpuEmitter();
    emitter.emitAt({1.0F, 2.0F}, 3);
    CHECK(gpuParticleLimit(emitter) == "emitAt()");
}

TEST_CASE("Particles: a GPU emitter runs on the CPU, quietly, in a scene that is not rendered",
          "[scene][particles][gpu]") {
    Fixture fixture;
    const test::LogCapture logs;
    const ecs::Entity entity = fixture.addEmitter(gpuEmitter());
    fixture.step(0.5F);
    CHECK_FALSE(fixture.emitter(entity).onGpu);
    CHECK(fixture.emitter(entity).live().size() == 10);
    CHECK(std::ranges::none_of(logs.records(), [](const test::CapturedLog& record) {
        return record.message.find("runs on the CPU") != std::string::npos;
    }));
    CHECK(fixture.extract().packet.gpuParticles.empty());
}

TEST_CASE("Particles: a GPU emitter hands its spawns and step to its pool, and draws without sprites",
          "[scene][particles][gpu]") {
    Fixture fixture;
    renderer::GpuParticlePoolCache pools{*fixture.device};
    fixture.level.world().resource<RenderExtraction>().gpuParticles = &pools;
    ParticleEmitter settings = gpuEmitter();
    settings.layer = 4;
    settings.gravity = {0.0F, -2.0F};
    const ecs::Entity entity = fixture.addEmitter(settings, {3.0F, 1.0F, 0.0F});

    fixture.step(0.5F);
    const ParticleEmitter& emitter = fixture.emitter(entity);
    CHECK(emitter.onGpu);
    CHECK(emitter.live().empty()); // the particles are on the GPU
    CHECK(emitter.gpuSpawns == 10);
    const RenderExtraction& extraction = fixture.extract();
    CHECK(extraction.packet.sprites.empty());
    REQUIRE(extraction.packet.gpuParticles.size() == 1);
    const renderer::GpuParticleDrawItem& item = extraction.packet.gpuParticles[0];
    REQUIRE(item.pool != nullptr);
    CHECK(item.pool->capacity() == 500);
    CHECK(item.emission.spawnCount == 10);
    CHECK(item.emission.deltaTime == Approx(0.5F));
    CHECK(item.emission.origin == Vec2{3.0F, 1.0F});
    CHECK(item.emission.gravity == Vec2{0.0F, -2.0F});
    CHECK(item.layer == 4);
    CHECK(item.texture == fixture.white.get().handle());
    CHECK(pools.size() == 1);

    // A frame without a particle update (time moves on, PostUpdate does not run) draws the same pool,
    // spawning and stepping nothing.
    const renderer::GpuParticlePool* const pool = item.pool;
    fixture.level.time().advance(0.5F, 0.5F);
    const RenderExtraction& again = fixture.extract();
    REQUIRE(again.packet.gpuParticles.size() == 1);
    CHECK(again.packet.gpuParticles[0].pool == pool);
    CHECK(again.packet.gpuParticles[0].emission.spawnCount == 0);
    CHECK(again.packet.gpuParticles[0].emission.deltaTime == 0.0F);
}

TEST_CASE("Particles: a GPU emitter's curves are baked again only when they change",
          "[scene][particles][gpu]") {
    Fixture fixture;
    renderer::GpuParticlePoolCache pools{*fixture.device};
    fixture.level.world().resource<RenderExtraction>().gpuParticles = &pools;
    const ecs::Entity entity = fixture.addEmitter(gpuEmitter());
    fixture.step();
    const renderer::GpuParticlePool* const pool = fixture.extract().packet.gpuParticles.at(0).pool;
    const u64 first = pool->curvesTag();
    CHECK(first != 0);
    fixture.step();
    static_cast<void>(fixture.extract());
    CHECK(pool->curvesTag() == first);
    fixture.emitter(entity).sizeOverLife = {{.time = 0.0F, .value = 1.0F}, {.time = 1.0F, .value = 0.0F}};
    fixture.step();
    static_cast<void>(fixture.extract());
    CHECK(pool->curvesTag() != first);
}

TEST_CASE("Particles: a GPU emitter that uses a feature the GPU lacks warns once and runs on the CPU",
          "[scene][particles][gpu]") {
    Fixture fixture;
    renderer::GpuParticlePoolCache pools{*fixture.device};
    fixture.level.world().resource<RenderExtraction>().gpuParticles = &pools;
    const test::LogCapture logs;
    ParticleEmitter settings = gpuEmitter();
    settings.swayAmplitude = 0.5F;
    const ecs::Entity entity = fixture.addEmitter(settings);
    fixture.step(0.5F);
    fixture.step(0.5F);
    CHECK_FALSE(fixture.emitter(entity).onGpu);
    CHECK(fixture.emitter(entity).live().size() == 20);
    const auto warnings = std::ranges::count_if(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.message.find("no sway") != std::string::npos;
    });
    CHECK(warnings == 1);
    CHECK(fixture.extract().packet.gpuParticles.empty());
}

TEST_CASE("Particles: GPU emitters allocate nothing in steady state", "[scene][particles][gpu][allocation]") {
    Fixture fixture;
    renderer::GpuParticlePoolCache pools{*fixture.device};
    fixture.level.world().resource<RenderExtraction>().gpuParticles = &pools;
    fixture.addEmitter(gpuEmitter());
    for (int i = 0; i < 5; ++i) {
        fixture.step(0.05F);
        static_cast<void>(fixture.extract());
    }
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        fixture.step(0.05F);
        static_cast<void>(fixture.extract());
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

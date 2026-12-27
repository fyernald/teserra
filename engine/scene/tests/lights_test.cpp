// 2D lights: extraction turns every visible PointLight2D that reaches a view into a LightDrawItem, with the
// AmbientLight resource beside them; sprites, texts and particles carry their emissive flag; flicker is
// smooth and repeatable; lights with shadows become the parts of their squares that LightOccluder2D outlines
// leave them (ADR-0047); and a steady-state Extract with lights allocates nothing.

#include <teserra/scene/lights.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/particles.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// A camera at the origin: with a 200 x 100 target it sees x in [-10, 10] and y in [-5, 5].
void addCamera(Scene& scene) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera);
    scene.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
}

ecs::Entity addLight(Scene& scene, Vec3 position, PointLight2D light = {}) {
    const ecs::Entity entity = scene.spawn();
    scene.add<Transform>(entity, Transform{.position = position});
    scene.add<PointLight2D>(entity, light);
    return entity;
}

RenderExtraction& extract(Scene& scene) {
    RenderExtraction& extraction = scene.world().resource<RenderExtraction>();
    extraction.targetSize = {200U, 100U};
    scene.run(ecs::Phase::PostUpdate);
    scene.run(ecs::Phase::Extract);
    return extraction;
}

} // namespace

TEST_CASE("2D lights: a scene starts unlit, with a white ambient", "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    CHECK(level.world().hasResource<AmbientLight>());

    const RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.lights.empty());
    CHECK_FALSE(extraction.packet.lit());
}

TEST_CASE("2D lights: a light becomes a draw item", "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    const ecs::Entity torch = addLight(level, {2.0F, 1.0F, 0.0F},
                                       {.color = {.r = 1.0F, .g = 0.5F, .b = 0.25F, .a = 1.0F},
                                        .intensity = 2.0F,
                                        .radius = 3.0F,
                                        .falloff = 1.5F});
    level.world().tryGet<Transform>(torch)->scale = {0.5F, 2.0F, 1.0F};

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.packet.lights.size() == 1);
    const renderer::LightDrawItem& light = extraction.packet.lights[0];
    CHECK(light.position == Vec3{2.0F, 1.0F, 0.0F});
    CHECK(light.radius == Catch::Approx(6.0F)); // the larger scale
    CHECK(light.color == Vec3{2.0F, 1.0F, 0.5F});
    CHECK(light.falloff == 1.5F);
    CHECK(light.height == Catch::Approx(3.0F)); // half the radius by default
    CHECK(extraction.packet.lit());
}

TEST_CASE("2D lights: hidden, dark and unseen lights are left out", "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    addLight(level, Vec3{0.0F}, {.visible = false});
    addLight(level, Vec3{0.0F}, {.intensity = 0.0F});
    addLight(level, Vec3{0.0F}, {.radius = 0.0F});
    addLight(level, {20.0F, 0.0F, 0.0F}, {.radius = 4.0F});                  // its square ends at x = 16
    addLight(level, {13.0F, 0.0F, 0.0F}, {.radius = 4.0F, .falloff = 0.0F}); // reaches in from outside

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.packet.lights.size() == 1);
    CHECK(extraction.packet.lights[0].position.x == 13.0F);
    CHECK(extraction.packet.lights[0].falloff == kMinLightFalloff);
    CHECK(extraction.culledLights == 1);
}

TEST_CASE("2D lights: the ambient light goes into the packet", "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    level.world().resource<AmbientLight>() = {
        .color = {.r = 0.1F, .g = 0.1F, .b = 0.2F, .a = 1.0F}, .bufferScale = 0.25F, .showBuffer = true};

    RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.ambient.b == 0.2F);
    CHECK(extraction.packet.lightScale == 0.25F);
    CHECK(extraction.packet.showLightBuffer);
    CHECK(extraction.packet.lit());

    level.world().resource<AmbientLight>() = {};
    extract(level);
    CHECK_FALSE(extraction.packet.showLightBuffer);
    CHECK_FALSE(extraction.packet.lit());
}

TEST_CASE("2D lights: a tool's unlit view leaves lights and darkness out, and the scene's light as it is",
          "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    addLight(level, Vec3{0.0F}, {.radius = 2.0F});
    level.world().resource<AmbientLight>() = {.color = {.r = 0.1F, .g = 0.1F, .b = 0.2F, .a = 1.0F}};
    RenderExtraction& extraction = level.world().resource<RenderExtraction>();
    extraction.toolView = ToolView{.camera = Camera{.projection = Orthographic{.height = 4.0F}}};
    extract(level);
    CHECK(extraction.packet.lights.size() == 1); // lit by default, as the game shows it

    extraction.toolView->lit = false;
    extract(level);
    CHECK(extraction.packet.lights.empty());
    CHECK_FALSE(extraction.packet.lit());
    CHECK(level.world().resource<AmbientLight>().enabled);
}

TEST_CASE("2D lights: switching the ambient light off leaves lights and darkness out", "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    addLight(level, Vec3{0.0F}, {.radius = 2.0F});
    level.world().resource<AmbientLight>() = {.color = {.r = 0.1F, .g = 0.1F, .b = 0.2F, .a = 1.0F}};

    RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.lights.size() == 1);
    CHECK(extraction.packet.lit());

    level.world().resource<AmbientLight>().enabled = false;
    extract(level);
    CHECK(extraction.packet.lights.empty());
    CHECK(extraction.packet.ambient.b == 1.0F); // white, as without lighting
    CHECK_FALSE(extraction.packet.lit());

    // On again: the lights and the darkness are as they were.
    level.world().resource<AmbientLight>().enabled = true;
    extract(level);
    CHECK(extraction.packet.lights.size() == 1);
    CHECK(extraction.packet.ambient.b == 0.2F);
}

TEST_CASE("2D lights: pixel-art lights take their texels from the PixelSnap", "[scene][lights]") {
    Scene level("level");
    addCamera(level);
    level.world().resource<AmbientLight>() = {.pixelated = true, .bands = 4, .dither = true};

    RenderExtraction& extraction = extract(level);
    CHECK(extraction.packet.lightPixelsPerUnit == 0.0F); // no PixelSnap: smooth
    CHECK(extraction.packet.lightBands == 4);
    CHECK(extraction.packet.lightDither);

    level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 32.0F});
    extract(level);
    CHECK(extraction.packet.lightPixelsPerUnit == 32.0F);

    level.world().resource<AmbientLight>().pixelated = false;
    extract(level);
    CHECK(extraction.packet.lightPixelsPerUnit == 0.0F);
}

TEST_CASE("2D lights: sprites and particles carry their emissive flag", "[scene][lights]") {
    auto device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    const assets::Asset<renderer::Texture> white = registry.load<renderer::Texture>(
        "test://white", [&] { return renderer::Texture::create(*device, {1, 1}, kWhite); });

    Scene level("level");
    addCamera(level);
    const ecs::Entity bolt = level.spawn();
    level.add<Transform>(bolt);
    level.add<SpriteRenderer>(bolt, SpriteRenderer{.texture = white, .emissive = true});
    const ecs::Entity sparks = level.spawn();
    level.add<Transform>(sparks);
    level.add<ParticleEmitter>(sparks, ParticleEmitter{.texture = white, .rate = 0.0F, .emissive = true});
    level.run(ecs::Phase::PostUpdate); // the GlobalTransform the particle system needs
    level.world().tryGet<ParticleEmitter>(sparks)->burst(3);
    level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.packet.sprites.size() == 4);
    CHECK(std::ranges::all_of(extraction.packet.sprites, &renderer::SpriteDrawItem::emissive));
}

TEST_CASE("2D lights: a sprite's normal map goes into its draw item when it is ready",
          "[scene][lights][normals]") {
    auto device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    constexpr std::array kFlat{std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}};
    const assets::Asset<renderer::Texture> stone = registry.load<renderer::Texture>(
        "test://stone", [&] { return renderer::Texture::create(*device, {1, 1}, kFlat); });
    const assets::Asset<renderer::Texture> bumps = registry.load<renderer::Texture>(
        "test://stone_normals", [&] { return renderer::Texture::create(*device, {1, 1}, kFlat); });

    Scene level("level");
    addCamera(level);
    const ecs::Entity wall = level.spawn();
    level.add<Transform>(wall);
    level.add<SpriteRenderer>(wall, SpriteRenderer{.texture = stone, .normalMap = bumps});
    const ecs::Entity plain = level.spawn();
    level.add<Transform>(plain);
    level.add<SpriteRenderer>(plain, SpriteRenderer{.texture = stone});

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.packet.sprites.size() == 2);
    const auto mapped =
        std::ranges::count_if(extraction.packet.sprites, [&](const renderer::SpriteDrawItem& sprite) {
            return sprite.normalMap == bumps.get().handle();
        });
    const auto flat =
        std::ranges::count_if(extraction.packet.sprites, [](const renderer::SpriteDrawItem& sprite) {
            return sprite.normalMap.isNull();
        });
    CHECK(mapped == 1);
    CHECK(flat == 1);
}

TEST_CASE("2D lights: flicker is smooth, bounded and repeatable", "[scene][lights]") {
    CHECK(flickerFactor({.flicker = 0.0F}, 7, 3.25) == 1.0F);

    const PointLight2D torch{.flicker = 0.4F, .flickerRate = 10.0F};
    f32 lowest = 1.0F;
    f32 highest = 0.0F;
    f32 previous = flickerFactor(torch, 7, 0.0);
    for (int step = 1; step <= 600; ++step) {
        const f64 seconds = static_cast<f64>(step) / 600.0;
        const f32 factor = flickerFactor(torch, 7, seconds);
        CHECK(factor >= 0.6F);
        CHECK(factor <= 1.0F);
        CHECK(std::abs(factor - previous) < 0.05F); // a sixtieth of a flicker moves it little
        lowest = std::min(lowest, factor);
        highest = std::max(highest, factor);
        previous = factor;
    }
    CHECK(highest - lowest > 0.1F); // it does flicker
    CHECK(flickerFactor(torch, 7, 0.37) == flickerFactor(torch, 7, 0.37));
    CHECK(flickerFactor(torch, 7, 0.37) != flickerFactor(torch, 8, 0.37));
}

TEST_CASE("2D lights: components describe their fields", "[scene][lights]") {
    CHECK(ecs::componentName<PointLight2D>() == "PointLight2D");
    CHECK(ecs::componentMeta<PointLight2D>().fields.size() == 10);
    CHECK(ecs::componentMeta<AmbientLight>().fields.size() == 5);
}

TEST_CASE("2D lights: a steady-state Extract allocates nothing", "[scene][lights][allocation]") {
    Scene level("level");
    addCamera(level);
    for (u32 i = 0; i < 1000; ++i) {
        addLight(level, {static_cast<f32>(i % 16) - 8.0F, 0.0F, 0.0F}, {.radius = 1.0F, .flicker = 0.2F});
    }
    RenderExtraction& extraction = extract(level);
    extract(level);
    REQUIRE(extraction.packet.lights.size() == 1000);

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        level.run(ecs::Phase::Extract);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

namespace {

ecs::Entity addOccluder(Scene& scene, Vec3 position, LightOccluder2D occluder) {
    const ecs::Entity entity = scene.spawn();
    scene.add<Transform>(entity, Transform{.position = position});
    scene.add<LightOccluder2D>(entity, std::move(occluder));
    return entity;
}

// A wall from (x, -1) to (x, 1), in its entity's space at the origin.
LightOccluder2D wall() {
    return LightOccluder2D{.points = {{0.0F, -1.0F}, {0.0F, 1.0F}}, .closed = false};
}

} // namespace

TEST_CASE("2D lights: a light with shadows draws the part of its square that an occluder leaves it",
          "[scene][lights][shadows]") {
    Scene level("level");
    addCamera(level);
    addLight(level, {0.0F, 0.0F, 0.0F}, {.radius = 4.0F, .shadows = true});
    addLight(level, {0.0F, 0.0F, 0.0F}, {.radius = 4.0F}); // no shadows: a whole square as before
    addLight(level, {-8.0F, 0.0F, 0.0F}, {.radius = 1.0F, .shadows = true}); // nothing in its reach
    addOccluder(level, {2.0F, 0.0F, 0.0F}, wall());
    addOccluder(level, {-2.0F, 0.0F, 0.0F}, LightOccluder2D{.points = {{0.0F, 0.0F}}}); // one point: no edge
    addOccluder(level, {1.0F, 0.0F, 0.0F}, LightOccluder2D{.points = wall().points, .visible = false});

    const RenderExtraction& extraction = extract(level);
    REQUIRE(extraction.packet.lights.size() == 2);
    REQUIRE(extraction.packet.lightAreas.size() == 1);
    const renderer::LightAreaDrawItem& area = extraction.packet.lightAreas[0];
    CHECK(area.light.radius == 4.0F);
    CHECK(area.light.color == Vec3{1.0F});
    CHECK(area.firstVertex == 0);
    CHECK(area.vertexCount == extraction.packet.lightAreaVertices.size());
    CHECK(area.vertexCount % 3 == 0);
    // Nothing of it is behind the wall at x = 2.
    for (const Vec2 vertex : extraction.packet.lightAreaVertices) {
        CHECK_FALSE((vertex.x > 2.01F && vertex.y > -0.9F && vertex.y < 0.9F));
    }
    CHECK(extraction.packet.lit());
}

TEST_CASE("2D lights: a soft shadow is traced from the points of its source, each with its share",
          "[scene][lights][shadows]") {
    Scene level("level");
    addCamera(level);
    level.world().resource<AmbientLight>().shadowSamples = 4;
    const ecs::Entity torch = addLight(level, Vec3{0.0F},
                                       {.color = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F},
                                        .intensity = 2.0F,
                                        .radius = 4.0F,
                                        .shadows = true,
                                        .shadowSoftness = 0.5F});
    const ecs::Entity box = addOccluder(level, {2.0F, 0.0F, 0.0F}, wall());

    {
        const RenderExtraction& extraction = extract(level);
        REQUIRE(extraction.packet.lightAreas.size() == 4);
        Vec3 total{0.0F};
        u32 next = 0;
        for (const renderer::LightAreaDrawItem& area : extraction.packet.lightAreas) {
            total += area.light.color;
            CHECK(area.light.position == Vec3{0.0F}); // every sample fades from the light's own center
            CHECK(area.firstVertex == next);
            next += area.vertexCount;
        }
        CHECK(total == Vec3{2.0F});
        CHECK(next == extraction.packet.lightAreaVertices.size());
    }

    // Too many samples are the most there are; a hard light is traced once.
    level.world().resource<AmbientLight>().shadowSamples = 100;
    CHECK(extract(level).packet.lightAreas.size() == kMaxShadowSamples);
    level.world().get<PointLight2D>(torch).shadowSoftness = 0.0F;
    CHECK(extract(level).packet.lightAreas.size() == 1);
    // Without the occluder the light is a whole square again.
    level.world().get<LightOccluder2D>(box).visible = false;
    const RenderExtraction& open = extract(level);
    CHECK(open.packet.lightAreas.empty());
    CHECK(open.packet.lights.size() == 1);
}

TEST_CASE("2D lights: a steady-state Extract with shadows allocates nothing",
          "[scene][lights][shadows][allocation]") {
    Scene level("level");
    addCamera(level);
    for (u32 i = 0; i < 8; ++i) {
        addLight(level, {static_cast<f32>(i) * 2.0F - 8.0F, 0.0F, 0.0F},
                 {.radius = 3.0F, .flicker = 0.2F, .shadows = true, .shadowSoftness = 0.3F});
    }
    for (u32 i = 0; i < 50; ++i) {
        const u32 column = i % 10;
        const u32 row = i / 10;
        addOccluder(level, {static_cast<f32>(column) * 2.0F - 9.0F, static_cast<f32>(row) - 2.0F, 0.0F},
                    LightOccluder2D{.points = {{-0.3F, -0.3F}, {0.3F, -0.3F}, {0.3F, 0.3F}, {-0.3F, 0.3F}}});
    }
    RenderExtraction& extraction = extract(level);
    extract(level);
    REQUIRE(extraction.packet.lightAreas.size() == usize{8} * 4); // every light, at 4 samples

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        level.run(ecs::Phase::Extract);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

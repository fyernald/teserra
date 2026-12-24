// Sprite animation (#416): frame timing in each mode, the sprite written from the sheet, one-shots ending
// with an event, play() restarting, a sheet that is not ready, framesNamed(), and no allocation in steady
// state.

#include <teserra/scene/sprite_animation.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// A 64 x 16 texture cut into four 16 x 16 cells, "walk0" to "walk3", at 16 pixels per unit.
struct Fixture {
    Fixture() {
        const std::vector<std::byte> texels(usize{64} * 16 * 4, std::byte{255});
        texture = registry.load<renderer::Texture>(
            "test://strip", [&] { return renderer::Texture::create(*device, {64, 16}, texels); });
        sheet = registry.load<renderer::SpriteSheet>("test://strip.sheet", [&] {
            return renderer::SpriteSheet::grid(texture, {.cellSize = {16, 16}, .namePrefix = "walk"});
        });
    }

    ecs::Entity add(SpriteAnimation animation) {
        if (animation.sheet.isNull()) {
            animation.sheet = sheet;
        }
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity);
        level.add<SpriteRenderer>(entity);
        level.add<SpriteAnimation>(entity, std::move(animation));
        return entity;
    }

    void step(f32 dt) {
        level.time().advance(dt, dt);
        level.run(ecs::Phase::PostUpdate);
    }

    SpriteAnimation& animation(ecs::Entity entity) { return level.world().get<SpriteAnimation>(entity); }
    SpriteRenderer& sprite(ecs::Entity entity) { return level.world().get<SpriteRenderer>(entity); }

    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    assets::Asset<renderer::Texture> texture;
    assets::Asset<renderer::SpriteSheet> sheet;
    Scene level{"animation"};
};

} // namespace

TEST_CASE("animationFrame: loop, once and ping-pong", "[scene][animation]") {
    // 4 frames at 10 a second: a frame every 0.1 s.
    CHECK(animationFrame(0.0F, 10.0F, 4, AnimationMode::Loop) == 0);
    CHECK(animationFrame(0.15F, 10.0F, 4, AnimationMode::Loop) == 1);
    CHECK(animationFrame(0.39F, 10.0F, 4, AnimationMode::Loop) == 3);
    CHECK(animationFrame(0.41F, 10.0F, 4, AnimationMode::Loop) == 0);
    CHECK(animationFrame(0.35F, 10.0F, 4, AnimationMode::Once) == 3);
    CHECK(animationFrame(5.0F, 10.0F, 4, AnimationMode::Once) == 3);
    // 0 1 2 3 2 1 0 1 ...
    const std::vector<u32> expected{0, 1, 2, 3, 2, 1, 0, 1, 2};
    for (usize step = 0; step < expected.size(); ++step) {
        CHECK(animationFrame((static_cast<f32>(step) + 0.5F) * 0.1F, 10.0F, 4, AnimationMode::PingPong) ==
              expected[step]);
    }
    CHECK(animationFrame(3.0F, 10.0F, 1, AnimationMode::Loop) == 0);
    CHECK(animationFrame(3.0F, 0.0F, 4, AnimationMode::Loop) == 0);
}

TEST_CASE("SpriteAnimation: writes the frame's texture, UVs and size to the sprite", "[scene][animation]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.add({.fps = 10.0F});
    fixture.step(0.0F);
    CHECK(fixture.sprite(entity).texture.handle() == fixture.texture.handle());
    CHECK(fixture.sprite(entity).uv == fixture.sheet.get().uv(0));
    CHECK(fixture.sprite(entity).size.x == Approx(1.0F)); // 16 texels at 16 per unit
    fixture.step(0.25F);
    CHECK(fixture.animation(entity).frame == 2);
    CHECK(fixture.sprite(entity).uv == fixture.sheet.get().uv(2));
    CHECK(fixture.sprite(entity).uv.min.x == Approx(0.5F));

    // Speed doubles the rate; setSize = false leaves the size alone.
    fixture.animation(entity).speed = 2.0F;
    fixture.animation(entity).setSize = false;
    fixture.sprite(entity).size = Vec2{3.0F};
    fixture.step(0.05F); // 0.25 + 0.1 = 0.35: frame 3
    CHECK(fixture.animation(entity).frame == 3);
    CHECK(fixture.sprite(entity).size.x == Approx(3.0F));
}

TEST_CASE("SpriteAnimation: a sprite showing a texture of another registry takes the sheet's",
          "[scene][animation]") {
    // The first texture of another registry has the same slot as the sheet's, but is another texture. The
    // registry outlives the scene, which may still hold its texture.
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry other;
    Fixture fixture;
    const std::vector<std::byte> texels(usize{4}, std::byte{255});
    const assets::Asset<renderer::Texture> stranger = other.load<renderer::Texture>(
        "test://stranger", [&] { return renderer::Texture::create(*device, {1, 1}, texels); });
    REQUIRE(stranger.handle() == fixture.texture.handle());
    const ecs::Entity entity = fixture.add({});
    fixture.sprite(entity).texture = stranger;
    fixture.step(0.0F);
    CHECK(fixture.sprite(entity).texture == fixture.texture);
}

TEST_CASE("SpriteAnimation: chosen frames, by index or by name", "[scene][animation]") {
    Fixture fixture;
    CHECK(framesNamed(fixture.sheet.get(), "walk") == std::vector<u32>{0, 1, 2, 3});
    CHECK(framesNamed(fixture.sheet.get(), "walk2") == std::vector<u32>{2});
    CHECK(framesNamed(fixture.sheet.get(), "run").empty());
    const ecs::Entity entity = fixture.add({.frames = {3, 1}, .fps = 10.0F});
    fixture.step(0.0F);
    CHECK(fixture.sprite(entity).uv == fixture.sheet.get().uv(3));
    fixture.step(0.15F);
    CHECK(fixture.sprite(entity).uv == fixture.sheet.get().uv(1));
}

TEST_CASE("SpriteAnimation: a one-shot stops on its last frame and sends AnimationFinished once",
          "[scene][animation]") {
    Fixture fixture;
    const ecs::Entity entity = fixture.add({.fps = 10.0F, .mode = AnimationMode::Once});
    auto& events = fixture.level.world().resource<ecs::Events<AnimationFinished>>();
    ecs::EventCursor cursor;
    std::vector<ecs::Entity> finished;
    const auto read = [&] {
        events.read(cursor, [&](const AnimationFinished& event) { finished.push_back(event.entity); });
    };
    fixture.step(0.35F);
    read();
    CHECK(fixture.animation(entity).playing);
    CHECK(finished.empty());
    fixture.step(0.1F); // 0.45 s: past the fourth frame
    read();
    CHECK_FALSE(fixture.animation(entity).playing);
    CHECK(fixture.animation(entity).finished);
    CHECK(fixture.animation(entity).frame == 3);
    CHECK(finished == std::vector<ecs::Entity>{entity});
    fixture.step(0.5F);
    read();
    CHECK(finished.size() == 1);

    fixture.animation(entity).play();
    fixture.step(0.05F);
    CHECK(fixture.animation(entity).frame == 0);
    CHECK(fixture.animation(entity).playing);
}

TEST_CASE("SpriteAnimation: paused, or without a ready sheet, it leaves the sprite alone",
          "[scene][animation]") {
    Fixture fixture;
    const ecs::Entity paused = fixture.add({.fps = 10.0F, .playing = false});
    fixture.step(1.0F);
    CHECK(fixture.animation(paused).frame == 0);
    CHECK(fixture.sprite(paused).uv == fixture.sheet.get().uv(0));

    const ecs::Entity bare = fixture.level.spawn();
    fixture.level.add<Transform>(bare);
    fixture.level.add<SpriteRenderer>(bare);
    fixture.level.add<SpriteAnimation>(bare, SpriteAnimation{.fps = 10.0F});
    fixture.step(0.5F);
    CHECK(fixture.sprite(bare).texture.isNull());
    CHECK(fixture.sprite(bare).uv == renderer::UvRect{});
}

TEST_CASE("SpriteAnimation: steady state allocates nothing", "[scene][animation][allocation]") {
    Fixture fixture;
    for (int i = 0; i < 100; ++i) {
        fixture.add({.fps = 12.0F, .mode = i % 2 == 0 ? AnimationMode::Loop : AnimationMode::PingPong});
    }
    fixture.step(0.016F);
    fixture.step(0.016F);
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        fixture.step(0.016F);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

TEST_CASE("animationFrame: frames with their own durations", "[scene][animation]") {
    const std::vector<f32> durations{0.5F, 0.25F, 1.0F};
    CHECK(animationFrame(0.0F, durations, AnimationMode::Loop) == 0);
    CHECK(animationFrame(0.49F, durations, AnimationMode::Loop) == 0);
    CHECK(animationFrame(0.5F, durations, AnimationMode::Loop) == 1);
    CHECK(animationFrame(0.75F, durations, AnimationMode::Loop) == 2);
    CHECK(animationFrame(1.75F, durations, AnimationMode::Loop) == 0); // 1.75 s is one whole loop
    CHECK(animationFrame(9.0F, durations, AnimationMode::Once) == 2);
    // Ping-pong: 0 1 2, back through 1, then 0 again after 2 s.
    CHECK(animationFrame(1.0F, durations, AnimationMode::PingPong) == 2);
    CHECK(animationFrame(1.8F, durations, AnimationMode::PingPong) == 1);
    CHECK(animationFrame(2.1F, durations, AnimationMode::PingPong) == 0);
    CHECK(animationFrame(3.0F, std::vector<f32>{0.1F}, AnimationMode::Loop) == 0);
}

TEST_CASE("SpriteAnimation: plays a clip file, and a changed one without starting over",
          "[scene][animation][hot_reload]") {
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    const std::vector<u8> texels(usize{64} * 16 * 4, 255);
    files.addFile("/game/assets/strip.png", test::writePng(64, 16, test::PngColor::Rgba, texels));
    files.addTextFile("/game/assets/strip.tsheet",
                      R"({"texture": "strip.png", "grid": {"cellSize": [16, 16]}})");
    files.addTextFile("/game/assets/blink.tanim",
                      R"({"sheet": "strip.tsheet", "frames": [3, 1], "durations": [500, 250]})");

    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    REQUIRE(renderer::registerAssetLoaders(registry, *device));
    Scene level{"clips"};
    const ecs::Entity entity = level.spawn();
    level.add<Transform>(entity);
    level.add<SpriteRenderer>(entity);
    level.add<SpriteAnimation>(
        entity, SpriteAnimation{.clip = registry.load<renderer::AnimationClip>("assets://blink.tanim")});
    const auto step = [&](f32 dt) {
        level.time().advance(dt, dt);
        level.run(ecs::Phase::PostUpdate);
    };
    const auto uvOfCell = [](f32 cell) { return cell / 4.0F; };
    const auto sprite = [&]() -> const SpriteRenderer& { return level.world().get<SpriteRenderer>(entity); };

    step(0.125F);
    CHECK(sprite().uv.min.x == Approx(uvOfCell(3)));
    CHECK(sprite().size.x == Approx(1.0F));
    step(0.5F); // 0.625 s: the second frame
    CHECK(sprite().uv.min.x == Approx(uvOfCell(1)));

    // Retimed on disk: 4 a second from the same moment. 0.875 s is then the fourth step, the second frame.
    files.addTextFile("/game/assets/blink.tanim", R"({"sheet": "strip.tsheet", "frames": [0, 2], "fps": 4})");
    static_cast<void>(registry.reloadChanged());
    REQUIRE(registry.reloadChanged() == 1);
    step(0.25F);
    CHECK(sprite().uv.min.x == Approx(uvOfCell(2)));
    CHECK(level.world().get<SpriteAnimation>(entity).time == Approx(0.875F));
}

TEST_CASE("SpriteAnimation: a one-shot clip ends after its durations", "[scene][animation]") {
    Fixture fixture;
    const assets::Asset<renderer::AnimationClip> clip =
        fixture.registry.load<renderer::AnimationClip>("test://once.anim", [&] {
            return Result<renderer::AnimationClip>(renderer::AnimationClip{.sheet = fixture.sheet,
                                                                           .frames = {0, 1},
                                                                           .durations = {0.5F, 0.5F},
                                                                           .mode = AnimationMode::Once});
        });
    const ecs::Entity entity = fixture.add({.clip = clip});
    fixture.step(0.75F);
    CHECK_FALSE(fixture.animation(entity).finished);
    fixture.step(0.5F);
    CHECK(fixture.animation(entity).finished);
    CHECK_FALSE(fixture.animation(entity).playing);
    CHECK(fixture.animation(entity).frame == 1);
}

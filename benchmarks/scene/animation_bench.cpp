// Sprite animation (#416): 10,000 SpriteAnimations on a four-frame sheet, half looping and half ping-pong,
// the cost of a frame's animation system alone; then the same playing clips with per-frame durations (#437).
// Run the Release build: `teserra_scene_bench "[animation]"`.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// The animation system alone, in a schedule of its own with the same access as Scene's.
ecs::Schedule animationSchedule() {
    ecs::Schedule schedule;
    schedule.add(ecs::Phase::PostUpdate, "animation", spriteAnimationSystem)
        .writes<SpriteAnimation>()
        .writes<SpriteRenderer>()
        .readsResource<Time>()
        .sendsEvents<AnimationFinished>();
    return schedule;
}

} // namespace

TEST_CASE("Sprite animation: 10,000 sprites playing clips", "[scene][animation][!benchmark]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const std::vector<std::byte> texels(usize{64} * 16 * 4, std::byte{255});
    const auto texture = registry.load<renderer::Texture>(
        "bench://strip", [&] { return renderer::Texture::create(*device, {64, 16}, texels); });
    const auto sheet = registry.load<renderer::SpriteSheet>(
        "bench://strip.sheet", [&] { return renderer::SpriteSheet::grid(texture, {.cellSize = {16, 16}}); });
    const auto clip = registry.load<renderer::AnimationClip>("bench://walk.anim", [&] {
        return Result<renderer::AnimationClip>(renderer::AnimationClip{
            .sheet = sheet, .frames = {0, 1, 2, 3}, .durations = {0.1F, 0.15F, 0.1F, 0.2F}});
    });
    Scene level("bench");
    for (int i = 0; i < 10'000; ++i) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity);
        level.add<SpriteRenderer>(entity);
        level.add<SpriteAnimation>(
            entity, SpriteAnimation{.clip = clip, .speed = 1.0F + (0.1F * static_cast<f32>(i % 5))});
    }
    ecs::Schedule schedule = animationSchedule();
    level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
    schedule.run(ecs::Phase::PostUpdate, level.world());

    BENCHMARK("animate clips") {
        schedule.run(ecs::Phase::PostUpdate, level.world());
        return level.world().resource<Time>().frame();
    };
}

TEST_CASE("Sprite animation: 10,000 animated sprites", "[scene][animation][!benchmark]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const std::vector<std::byte> texels(usize{64} * 16 * 4, std::byte{255});
    const auto texture = registry.load<renderer::Texture>(
        "bench://strip", [&] { return renderer::Texture::create(*device, {64, 16}, texels); });
    const auto sheet = registry.load<renderer::SpriteSheet>(
        "bench://strip.sheet", [&] { return renderer::SpriteSheet::grid(texture, {.cellSize = {16, 16}}); });
    Scene level("bench");
    for (int i = 0; i < 10'000; ++i) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity);
        level.add<SpriteRenderer>(entity);
        level.add<SpriteAnimation>(
            entity, SpriteAnimation{.sheet = sheet,
                                    .fps = 8.0F + static_cast<f32>(i % 5),
                                    .mode = i % 2 == 0 ? AnimationMode::Loop : AnimationMode::PingPong});
    }
    ecs::Schedule schedule = animationSchedule();
    level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
    schedule.run(ecs::Phase::PostUpdate, level.world());

    BENCHMARK("animate") {
        schedule.run(ecs::Phase::PostUpdate, level.world());
        return level.world().resource<Time>().frame();
    };
}

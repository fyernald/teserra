// Scene micro-benchmarks (#339): render extraction of 10 000 sprites, the per-frame cost of turning
// SpriteRenderer components into draw items. The world is built and its GlobalTransforms computed outside the
// measured part, so only the Extract phase is timed. Run the Release build: `teserra_scene_bench`.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr u32 kSide = 100; // 100 x 100 sprites, all inside the camera's view

Result<renderer::Texture> makeTexture(rhi::Device& device) {
    const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    return renderer::Texture::create(device, {1, 1}, white, rhi::Format::Rgba8Srgb, "White");
}

void addSprites(Scene& scene, const SpriteRenderer& sprite) {
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera, Transform{.position = {static_cast<f32>(kSide) / 2.0F, 0.0F, 0.0F}});
    scene.add<Camera>(camera, Camera{.projection = Orthographic{.height = static_cast<f32>(kSide) * 1.2F}});
    for (u32 y = 0; y < kSide; ++y) {
        for (u32 x = 0; x < kSide; ++x) {
            const ecs::Entity entity = scene.spawn();
            const Vec3 position{static_cast<f32>(x), static_cast<f32>(y) - static_cast<f32>(kSide) / 2.0F,
                                0.0F};
            scene.add<Transform>(entity, Transform{.position = position});
            scene.add<SpriteRenderer>(entity, sprite);
        }
    }
    auto& extraction = scene.world().resource<RenderExtraction>();
    extraction.targetSize = {1600U, 900U};
    scene.run(ecs::Phase::PostUpdate);
    scene.run(ecs::Phase::Extract); // warm-up: the packet's vectors reach their size
}

} // namespace

TEST_CASE("Render extraction of 10 000 sprites", "[scene][!benchmark]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const assets::Asset<renderer::Texture> texture =
        registry.load<renderer::Texture>("bench://white", [&] { return makeTexture(*device); });
    Scene level("bench");
    addSprites(level, SpriteRenderer{.texture = texture});
    REQUIRE(level.world().resource<RenderExtraction>().packet.sprites.size() == usize{kSide} * kSide);

    BENCHMARK("Extract") {
        level.run(ecs::Phase::Extract);
        return level.world().resource<RenderExtraction>().packet.sprites.size();
    };
}

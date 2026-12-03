// UI layout (#431): 1,000 nested rects (100 chains of 10), the cost of a frame's layout system alone. Then
// 200 widgets (#432: buttons, sliders, bars, nine-slices) through a frame's systems and extraction. Run the
// Release build: `teserra_scene_bench "[ui]"`.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

TEST_CASE("UI: layout of 1,000 nested rects", "[scene][ui][!benchmark]") {
    Scene level("bench");
    level.world().resource<UiScreen>() = {.outputSize = {1920, 1080}, .windowSize = {1920, 1080}};
    for (int chain = 0; chain < 100; ++chain) {
        ecs::Entity parent{};
        for (int depth = 0; depth < 10; ++depth) {
            const ecs::Entity entity = level.spawn();
            UiRect rect = UiRect::filled(2.0F);
            rect.clipChildren = depth % 3 == 0;
            level.add<UiRect>(entity, rect);
            if (depth % 4 == 0) {
                level.add<Transform>(entity);
            }
            if (!parent.isNull()) {
                setParent(level.world(), entity, parent);
            }
            parent = entity;
        }
    }
    ecs::Schedule schedule;
    schedule.add(ecs::Phase::PostUpdate, "layout", uiLayoutSystem)
        .reads<UiRect>()
        .reads<Transform>()
        .reads<Parent>()
        .writes<UiResolved>()
        .readsResource<UiScreen>()
        .readsResource<UiSettings>()
        .writesResource<UiLayoutScratch>();
    schedule.run(ecs::Phase::PostUpdate, level.world());

    BENCHMARK("layout") {
        schedule.run(ecs::Phase::PostUpdate, level.world());
        return level.world().resource<UiLayoutScratch>().resolved.size();
    };
}

TEST_CASE("UI: 200 widgets updated and drawn", "[scene][ui][!benchmark]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const std::vector<std::byte> texels(usize{9} * 9 * 4, std::byte{255});
    const auto texture = registry.load<renderer::Texture>(
        "bench://panel", [&] { return renderer::Texture::create(*device, {9, 9}, texels); });
    Scene level("widgets");
    level.world().resource<UiScreen>() = {.outputSize = {1920, 1080}, .windowSize = {1920, 1080}};
    for (int i = 0; i < 200; ++i) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(
            entity, UiRect::anchored({0.0F, 0.0F},
                                     {static_cast<f32>(i % 20) * 90.0F, static_cast<f32>(i / 20) * 60.0F},
                                     {80.0F, 48.0F}));
        level.add<SpriteRenderer>(entity, SpriteRenderer{.texture = texture});
        switch (i % 4) {
            case 0:
                level.add<UiButton>(entity);
                break;
            case 1:
                level.add<UiProgressBar>(entity);
                break;
            case 2:
                level.add<UiNineSlice>(entity, UiNineSlice{.border = Vec4{3.0F}, .unitsPerTexel = 4.0F});
                break;
            default:
                level.add<UiButton>(entity);
                level.add<UiSlider>(entity);
                break;
        }
    }
    level.run(ecs::Phase::PostUpdate);
    level.world().resource<RenderExtraction>().targetSize = {1920, 1080};

    BENCHMARK("a frame of 200 widgets") {
        level.time().advance(1.0F / 60.0F, 1.0F / 60.0F);
        // Bars drain, so their trails move too.
        for (auto [entity, bar] : level.world().view<UiProgressBar>()) {
            bar.value = bar.value > 0.1F ? bar.value - 0.01F : 1.0F;
        }
        level.run(ecs::Phase::PreUpdate);
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        return level.world().resource<RenderExtraction>().packet.uiSprites.size();
    };
}

// UI layout (#431): 1,000 nested rects (100 chains of 10), the cost of a frame's layout system alone. Run the
// Release build: `teserra_scene_bench "[ui]"`.

#include <teserra/core/types.hpp>
#include <teserra/ecs/schedule.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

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

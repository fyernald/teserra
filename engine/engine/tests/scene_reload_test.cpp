// The App reading scene files and prefabs again while the game runs (#671): hot reload shows an edited scene
// file, and the instances of an edited prefab are made again, without the game calling anything.

#include <teserra/engine/app.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string_view>
#include <utility>

using namespace teserra;
using namespace teserra::engine;
using namespace teserra::scene;

namespace {

constexpr std::string_view kLevelV1 = R"({"version": 1, "entities": [
  {"id": "a", "components": {"Transform": {"position": [1, 0, 0]}}},
  {"id": "c", "prefab": "assets://goblin.prefab.json", "components": {"Transform": {"position": [5, 0, 0]}}}]})";

constexpr std::string_view kLevelV2 = R"({"version": 1, "entities": [
  {"id": "a", "components": {"Transform": {"position": [3, 0, 0]}}},
  {"id": "b", "components": {"Transform": {"position": [4, 0, 0]}}},
  {"id": "c", "prefab": "assets://goblin.prefab.json", "components": {"Transform": {"position": [5, 0, 0]}}}]})";

constexpr std::string_view kGoblinV1 = R"({"version": 1, "root": "1", "entities": [
  {"id": "1", "components": {"Transform": {}}},
  {"id": "2", "components": {"Transform": {"position": [1, 0, 0]}, "Parent": {"entity": "1"}}}]})";

constexpr std::string_view kGoblinV2 = R"({"version": 1, "root": "1", "entities": [
  {"id": "1", "components": {"Transform": {}}},
  {"id": "2", "components": {"Transform": {"position": [1, 0, 0]}, "Parent": {"entity": "1"}}},
  {"id": "3", "components": {"Transform": {"position": [2, 0, 0]}, "Parent": {"entity": "1"}}}]})";

ecs::Entity withId(ecs::World& world, u64 id) {
    ecs::Entity found;
    world.forEachEntity([&](ecs::Entity entity) {
        const StableId* stable = world.tryGet<StableId>(entity);
        if (stable != nullptr && stable->value == id && !world.has<PrefabPart>(entity)) {
            found = entity;
        }
    });
    return found;
}

} // namespace

TEST_CASE("App: an edited scene file and an edited prefab show while the game runs",
          "[engine][app][scene][hot_reload]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({std::chrono::milliseconds{100}});
    test::MemoryFileSystem& files =
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addTextFile("/game/assets/level.scene.json", kLevelV1);
    files.addTextFile("/game/assets/goblin.prefab.json", kGoblinV1);
    App app({.title = "Scene reload test", .backend = rhi::Backend::Null, .hotReload = {.enabled = true}},
            std::move(platform));
    REQUIRE(app.isInitialized());

    Scene& level = app.scenes().create("level");
    const assets::Asset<SceneFile> file = app.assets().load<SceneFile>("assets://level.scene.json");
    REQUIRE(file.isLoaded());
    const SceneReadOptions options{.assets = &app.assets()};
    Result<SceneLoad> loaded = readScene(level.world(), app.sceneSchema(), file.get().json, options);
    REQUIRE(loaded.has_value());
    app.watchSceneFile(level, "assets://level.scene.json", std::move(*loaded));
    const ecs::Entity a = withId(level.world(), 0xa);
    const ecs::Entity goblin = withId(level.world(), 0xc);
    REQUIRE_FALSE(a.isNull());
    REQUIRE(level.world().get<Children>(goblin).entities.size() == 1);

    bool sceneShown = false;
    bool prefabShown = false;
    const int exitCode = app.run({.update = [&](App& self, f32) {
        if (self.frameCount() == 1) {
            files.addTextFile("/game/assets/level.scene.json", kLevelV2);
            files.addTextFile("/game/assets/goblin.prefab.json", kGoblinV2);
        }
        ecs::World& world = level.world();
        const ecs::Entity a2 = withId(world, 0xa);
        sceneShown = sceneShown ||
                     (a2 == a && world.get<Transform>(a2).position.x == 3.0F && !withId(world, 0xb).isNull());
        const ecs::Entity c2 = withId(world, 0xc);
        prefabShown = prefabShown || (c2 == goblin && world.has<Children>(c2) &&
                                      world.get<Children>(c2).entities.size() == 2);
        if (self.frameCount() == 30) {
            self.quit();
        }
    }});
    CHECK(exitCode == 0);
    CHECK(sceneShown);
    CHECK(prefabShown);
}

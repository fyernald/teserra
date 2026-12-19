// Prefabs (#663): `*.tprefab` assets, instances made by spawnPrefab() and by scene files, overrides that
// change a field of one instance, nested prefabs, and an instance that saves as itself and not as its
// entities.

#include <teserra/scene/prefab.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// The prefabs of a game, as files.
constexpr std::string_view kGoblin = R"({
  "version": 1,
  "root": "1",
  "entities": [
    {"id": "1", "components": {"Transform": {"position": [0, 0, 0]}}},
    {"id": "2", "components": {"Transform": {"position": [1, 0, 0]}, "Parent": {"entity": "1"},
                               "Collider": {"size": [0.5, 0.5]}}}
  ]
})";

// A goblin with a sword: the sword is a prefab in a prefab, with an override of its own.
constexpr std::string_view kArmed = R"({
  "version": 1,
  "root": "a",
  "entities": [
    {"id": "a", "components": {"Transform": {}}},
    {"id": "b", "prefab": "assets://sword.tprefab",
     "overrides": [{"path": "1/Collider/size", "value": [2, 2]}],
     "components": {"Parent": {"entity": "a"}, "Transform": {"position": [0, 1, 0]}}}
  ]
})";

constexpr std::string_view kSword = R"({
  "version": 1,
  "root": "1",
  "entities": [{"id": "1", "components": {"Collider": {"size": [1, 1]}, "Transform": {}}}]
})";

// A prefab that has itself inside, and one whose root is an instance.
constexpr std::string_view kLoop = R"({"version": 1, "root": "1", "entities": [
  {"id": "1", "components": {"Transform": {}}},
  {"id": "2", "prefab": "assets://loop.tprefab", "components": {"Parent": {"entity": "1"}}}]})";

constexpr std::string_view kRootInstance = R"({"version": 1, "root": "1", "entities": [
  {"id": "1", "prefab": "assets://sword.tprefab"}]})";

struct Files {
    Files() {
        files.addTextFile("/game/goblin.tprefab", kGoblin);
        files.addTextFile("/game/armed.tprefab", kArmed);
        files.addTextFile("/game/sword.tprefab", kSword);
        files.addTextFile("/game/loop.tprefab", kLoop);
        files.addTextFile("/game/variant.tprefab", kRootInstance);
        files.addTextFile("/game/broken.tprefab", R"({"version": 1, "entities": []})");
        files.addTextFile("/game/rootless.tprefab", R"({"version": 1, "root": "9", "entities": []})");
        REQUIRE(mounts.mount("assets", "/game"));
        REQUIRE_NOTHROW(registerSceneAssetLoaders(registry));
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    assets::AssetRegistry registry{{.mounts = &mounts}};
    SceneSchema schema = SceneSchema::builtIn();
    SceneReadOptions options{.assets = &registry};
};

ecs::Entity childOf(ecs::World& world, ecs::Entity root) {
    const Children* children = world.tryGet<Children>(root);
    REQUIRE(children != nullptr);
    REQUIRE(children->entities.size() >= 1);
    return children->entities.front();
}

SceneWriteOptions counting() {
    return {.newId = [next = u64{0x100}]() mutable { return next++; }};
}

} // namespace

TEST_CASE("PrefabLoader: a prefab has a root and a list of entities", "[scene][prefab]") {
    const test::LogCapture logs;
    Files game;
    const assets::Asset<Prefab> goblin = game.registry.load<Prefab>("assets://goblin.tprefab");
    CHECK(goblin.isLoaded());
    CHECK(goblin.get().json.find("\"root\": \"1\"") != std::string::npos);
    CHECK_FALSE(game.registry.load<Prefab>("assets://broken.tprefab").isLoaded());
    CHECK_FALSE(game.registry.load<Prefab>("assets://missing.tprefab").isLoaded());
}

TEST_CASE("Scene asset loaders: files named before ADR-0039 still load", "[scene][prefab][scene_file]") {
    Files game;
    game.files.addTextFile("/game/old/goblin.prefab.json", kGoblin);
    game.files.addTextFile("/game/old/level.scene.json", R"({"version": 1, "entities": []})");
    game.files.addTextFile("/game/old/door.clip.json", R"({"version": 1, "tracks": []})");
    CHECK(game.registry.load<Prefab>("assets://old/goblin.prefab.json").isLoaded());
    CHECK(game.registry.load<SceneFile>("assets://old/level.scene.json").isLoaded());
    CHECK(game.registry.load<ClipFile>("assets://old/door.clip.json").isLoaded());
}

TEST_CASE("spawnPrefab: the entities of a prefab are made under a root that is an instance",
          "[scene][prefab]") {
    Files game;
    ecs::World world;
    const Result<ecs::Entity> spawned =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options);
    REQUIRE(spawned.has_value());
    const ecs::Entity root = spawned.value_or(ecs::Entity{});
    CHECK(world.entityCount() == 2);
    CHECK(world.get<PrefabInstance>(root).prefab == "assets://goblin.tprefab");
    CHECK(world.get<PrefabInstance>(root).rootId == 1);
    CHECK_FALSE(world.has<PrefabPart>(root));
    const ecs::Entity child = childOf(world, root);
    CHECK(world.get<PrefabPart>(child).instance == root);
    CHECK(world.get<PrefabPart>(child).source == 2);
    CHECK(world.get<Parent>(child).entity == root);
    CHECK(world.get<Transform>(child).position.x == 1.0F);
    CHECK(world.get<Collider>(child).size == Vec2{0.5F});

    // Another instance is another set of entities.
    const Result<ecs::Entity> second =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options);
    REQUIRE(second.has_value());
    CHECK(world.entityCount() == 4);
    CHECK(second.value_or(ecs::Entity{}) != root);
}

TEST_CASE("spawnPrefab: a parent attaches the root, and a bad prefab makes nothing", "[scene][prefab]") {
    const test::LogCapture logs;
    Files game;
    ecs::World world;
    const ecs::Entity holder = world.create();
    world.add<Transform>(holder);
    const Result<ecs::Entity> spawned =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options, holder);
    REQUIRE(spawned.has_value());
    CHECK(world.get<Parent>(spawned.value_or(ecs::Entity{})).entity == holder);

    const usize before = world.entityCount();
    for (const char* path : {"assets://missing.tprefab", "assets://broken.tprefab",
                             "assets://rootless.tprefab", "assets://variant.tprefab"}) {
        CHECK_FALSE(spawnPrefab(world, game.schema, path, game.options).has_value());
        CHECK(world.entityCount() == before);
    }
    CHECK_FALSE(spawnPrefab(world, game.schema, "assets://goblin.tprefab", {}).has_value()); // no registry

    // A prefab with itself inside makes what it can and stops at the depth limit, with a warning for the
    // last.
    const usize beforeLoop = world.entityCount();
    CHECK(spawnPrefab(world, game.schema, "assets://loop.tprefab", game.options).has_value());
    CHECK(world.entityCount() > beforeLoop + 10);
    CHECK(world.entityCount() < beforeLoop + 100);
}

TEST_CASE("setPrefabOverride: one field of one instance changes, and is remembered", "[scene][prefab]") {
    Files game;
    ecs::World world;
    const ecs::Entity first =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    const ecs::Entity second =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    REQUIRE(setPrefabOverride(world, game.schema, first, "2/Transform/position", "[5, 6, 7]", game.options)
                .has_value());
    CHECK(world.get<Transform>(childOf(world, first)).position == Vec3{5.0F, 6.0F, 7.0F});
    CHECK(world.get<Transform>(childOf(world, second)).position ==
          Vec3{1.0F, 0.0F, 0.0F}); // the other is as it was
    REQUIRE(world.get<PrefabInstance>(first).overrides.size() == 1);
    CHECK(world.get<PrefabInstance>(first).overrides[0].path == "2/Transform/position");

    // The root is named by its id too, and the same path again replaces its value.
    REQUIRE(setPrefabOverride(world, game.schema, first, "1/Transform/position", "[1, 1, 1]", game.options)
                .has_value());
    REQUIRE(setPrefabOverride(world, game.schema, first, "1/Transform/position", "[2, 2, 2]", game.options)
                .has_value());
    CHECK(world.get<PrefabInstance>(first).overrides.size() == 2);
    CHECK(world.get<Transform>(first).position == Vec3{2.0F});
}

TEST_CASE("setPrefabOverride: a path or a value that does not fit changes nothing", "[scene][prefab]") {
    Files game;
    ecs::World world;
    const ecs::Entity goblin =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    const ecs::Entity plain = world.create();
    const auto refuses = [&](ecs::Entity target, std::string_view path, std::string_view value) {
        CHECK_FALSE(setPrefabOverride(world, game.schema, target, path, value, game.options).has_value());
        CHECK(world.get<PrefabInstance>(goblin).overrides.empty());
    };
    refuses(goblin, "2/Transform", "[1]");                 // no field
    refuses(goblin, "2/Transform/position/x", "1");        // too long, and not nested
    refuses(goblin, "9/Transform/position", "[1, 2, 3]");  // no such entity in the prefab
    refuses(goblin, "zz/Transform/position", "[1, 2, 3]"); // not an id
    refuses(goblin, "1/Collider/size", "[1, 2]");          // the root has no Collider
    refuses(goblin, "2/Nothing/size", "[1, 2]");           // not a component of the schema
    refuses(goblin, "2/Collider/bounce", "1");             // not a field
    refuses(goblin, "2/Transform/position", "\"up\"");     // not a vector
    refuses(goblin, "2/Transform/position", "[1, 2");      // not JSON
    CHECK_FALSE(
        setPrefabOverride(world, game.schema, plain, "1/Transform/position", "[1, 2, 3]", game.options)
            .has_value());
    CHECK(world.get<Transform>(childOf(world, goblin)).position.x == 1.0F);
}

TEST_CASE("A prefab within a prefab is made, and its entities can be overridden from outside",
          "[scene][prefab]") {
    Files game;
    ecs::World world;
    const ecs::Entity armed =
        spawnPrefab(world, game.schema, "assets://armed.tprefab", game.options).value_or(ecs::Entity{});
    REQUIRE_FALSE(armed.isNull());
    CHECK(world.entityCount() == 2); // the armed goblin's root and the sword, which is one entity
    const ecs::Entity sword = childOf(world, armed);
    CHECK(world.has<PrefabInstance>(sword)); // the sword is an instance in its own right
    CHECK(world.get<PrefabPart>(sword).instance == armed);
    CHECK(world.get<Transform>(sword).position == Vec3{0.0F, 1.0F, 0.0F});
    CHECK(world.get<Collider>(sword).size == Vec2{2.0F}); // the override that the armed prefab puts on it

    // From outside: the sword by its id in the armed prefab, then its own entity by the id in its prefab.
    REQUIRE(setPrefabOverride(world, game.schema, armed, "b/1/Collider/size", "[3, 3]", game.options)
                .has_value());
    CHECK(world.get<Collider>(sword).size == Vec2{3.0F});
    CHECK_FALSE(setPrefabOverride(world, game.schema, armed, "a/1/Collider/size", "[3, 3]", game.options)
                    .has_value());
}

TEST_CASE("A scene saves an instance as itself, and loads it again with its overrides", "[scene][prefab]") {
    Files game;
    ecs::World world;
    const ecs::Entity goblin =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    REQUIRE(
        setPrefabOverride(world, game.schema, goblin, "2/Collider/size", "[4, 4]", game.options).has_value());
    world.get<Transform>(goblin).position = {10.0F, 20.0F, 0.0F}; // where the scene puts it
    const ecs::Entity camera = world.create();
    world.add<CameraFollow>(camera, CameraFollow{.target = goblin});
    world.add<Transform>(camera);

    const std::string saved = [&] {
        const Result<std::string> text = writeScene(world, game.schema, counting());
        REQUIRE(text.has_value());
        return text.value_or("");
    }();
    CHECK(saved.find("\"prefab\": \"assets://goblin.tprefab\"") != std::string::npos);
    CHECK(saved.find("\"path\": \"2/Collider/size\"") != std::string::npos);
    CHECK(saved.find("\"Collider\"") == std::string::npos); // the goblin's entities are not in the file
    CHECK(saved.find("\"position\": [10, 20, 0]") != std::string::npos); // but where it stands is

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, game.schema, saved, game.options);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    CHECK(loaded.entityCount() == 3); // the camera, and the goblin with its child
    ecs::Entity newGoblin;
    ecs::Entity newCamera;
    loaded.forEachEntity([&](ecs::Entity entity) {
        newGoblin = loaded.has<PrefabInstance>(entity) ? entity : newGoblin;
        newCamera = loaded.has<CameraFollow>(entity) ? entity : newCamera;
    });
    REQUIRE_FALSE(newGoblin.isNull());
    CHECK(loaded.get<CameraFollow>(newCamera).target == newGoblin);
    CHECK(loaded.get<Transform>(newGoblin).position == Vec3{10.0F, 20.0F, 0.0F});
    CHECK(loaded.get<Collider>(childOf(loaded, newGoblin)).size == Vec2{4.0F}); // the override was applied
    CHECK(loaded.get<PrefabInstance>(newGoblin).overrides.size() == 1);
    CHECK(loaded.get<StableId>(newGoblin).value == world.get<StableId>(goblin).value);

    // Saving what was loaded gives the same file.
    const Result<std::string> again = writeScene(loaded, game.schema, counting());
    REQUIRE(again.has_value());
    CHECK(again.value_or("") == saved);
}

TEST_CASE("A scene with an instance whose prefab is gone loads, and keeps the instance for the next save",
          "[scene][prefab]") {
    const test::LogCapture logs;
    Files game;
    const std::string text = R"({"version": 1, "entities": [
        {"id": "7", "prefab": "assets://deleted.tprefab", "overrides": [{"path": "1/Transform/position", "value": [1, 2, 3]}],
         "components": {"Transform": {"position": [4, 5, 6]}}}]})";
    ecs::World world;
    const Result<SceneLoad> load = readScene(world, game.schema, text, game.options);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 1);
    CHECK(world.entityCount() == 1);
    const ecs::Entity entity = load->entities[0];
    CHECK(world.get<Transform>(entity).position == Vec3{4.0F, 5.0F, 6.0F});
    CHECK(world.has<PrefabInstance>(entity));
    const Result<std::string> saved = writeScene(world, game.schema, counting());
    REQUIRE(saved.has_value());
    CHECK(saved.value_or("").find("deleted.tprefab") != std::string::npos); // the instance is not lost
    CHECK(saved.value_or("").find("\"path\": \"1/Transform/position\"") != std::string::npos);
}

TEST_CASE("A scene that has instances and no asset registry loads them as empty instances",
          "[scene][prefab]") {
    const test::LogCapture logs;
    Files game;
    ecs::World world;
    const Result<SceneLoad> load =
        readScene(world, game.schema,
                  R"({"version": 1, "entities": [{"id": "1", "prefab": "assets://goblin.tprefab"}]})");
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 1);
    CHECK(world.entityCount() == 1);
    CHECK(world.get<PrefabInstance>(load->entities[0]).prefab == "assets://goblin.tprefab");
}

TEST_CASE("A file with a malformed instance is refused before anything is made", "[scene][prefab]") {
    Files game;
    ecs::World world;
    for (const char* entities :
         {R"([{"id": "1", "prefab": 3}])", R"([{"id": "1", "prefab": "a", "overrides": {}}])"}) {
        const Result<SceneLoad> load = readScene(
            world, game.schema, std::string(R"({"version": 1, "entities": )") + entities + "}", game.options);
        CHECK_FALSE(load.has_value());
        CHECK(world.entityCount() == 0);
    }
}

TEST_CASE("refreshPrefabInstances: nothing changed, nothing is made again", "[scene][prefab][reload]") {
    Files game;
    ecs::World world;
    const ecs::Entity goblin =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    REQUIRE_FALSE(goblin.isNull());
    CHECK(refreshPrefabInstances(world, game.schema, game.options) == 0);
    CHECK(refreshPrefabInstances(world, game.schema, {}) == 0); // no registry
    CHECK(world.entityCount() == 2);
}

TEST_CASE(
    "refreshPrefabInstances: a reloaded prefab is made again, with the overrides and the placement kept",
    "[scene][prefab][reload]") {
    Files game;
    ecs::World world;
    const assets::Asset<Prefab> asset = game.registry.load<Prefab>("assets://goblin.tprefab");
    const ecs::Entity goblin =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    const ecs::Entity other =
        spawnPrefab(world, game.schema, "assets://sword.tprefab", game.options).value_or(ecs::Entity{});
    REQUIRE(
        setPrefabOverride(world, game.schema, goblin, "2/Collider/size", "[4, 4]", game.options).has_value());
    world.get<Transform>(goblin).position = {10.0F, 20.0F, 0.0F};
    const ecs::Entity oldChild = childOf(world, goblin);

    // The file changes: the child moves, there is one more child, and the root has a Collider now.
    game.files.addTextFile("/game/goblin.tprefab", R"({"version": 1, "root": "1", "entities": [
        {"id": "1", "components": {"Transform": {"position": [0, 0, 0]}, "Collider": {"size": [0.1, 0.1]}}},
        {"id": "2", "components": {"Transform": {"position": [2, 0, 0]}, "Parent": {"entity": "1"},
                                   "Collider": {"size": [0.5, 0.5]}}},
        {"id": "3", "components": {"Transform": {"position": [3, 0, 0]}, "Parent": {"entity": "1"}}}]})");
    REQUIRE(game.registry.reload(asset.id()).has_value());
    CHECK(asset.version() == 1);

    CHECK(refreshPrefabInstances(world, game.schema, game.options) == 1); // the sword is not made again
    CHECK(world.entityCount() == 4); // the goblin, two children and the sword
    CHECK(world.isAlive(goblin));    // the instance is the same entity
    CHECK_FALSE(world.isAlive(oldChild));
    CHECK(world.isAlive(other));
    CHECK(world.get<Transform>(goblin).position == Vec3{10.0F, 20.0F, 0.0F}); // where it stood
    CHECK(world.get<Collider>(goblin).size == Vec2{0.1F});                    // from the new file
    CHECK(world.get<Children>(goblin).entities.size() == 2);
    bool moved = false;
    for (const ecs::Entity child : world.get<Children>(goblin).entities) {
        if (world.get<PrefabPart>(child).source == 2) {
            moved = world.get<Transform>(child).position.x == 2.0F;
            CHECK(world.get<Collider>(child).size == Vec2{4.0F}); // the override of the instance, again
        }
    }
    CHECK(moved);
    CHECK(world.get<PrefabInstance>(goblin).overrides.size() == 1);
    CHECK(refreshPrefabInstances(world, game.schema, game.options) == 0); // up to date now
}

TEST_CASE("refreshPrefabInstances: a prefab that stops being one leaves its instances as they are",
          "[scene][prefab][reload]") {
    const test::LogCapture logs;
    Files game;
    ecs::World world;
    const assets::Asset<Prefab> asset = game.registry.load<Prefab>("assets://goblin.tprefab");
    const ecs::Entity goblin =
        spawnPrefab(world, game.schema, "assets://goblin.tprefab", game.options).value_or(ecs::Entity{});
    game.files.addTextFile("/game/goblin.tprefab", "{not json");
    CHECK_FALSE(game.registry.reload(asset.id()).has_value()); // the asset keeps the old text
    CHECK(asset.version() == 0);
    CHECK(refreshPrefabInstances(world, game.schema, game.options) == 0);
    CHECK(world.entityCount() == 2);
    CHECK(world.isAlive(goblin));
}

TEST_CASE("refreshPrefabInstances: a prefab inside a prefab changing makes the outer instance again",
          "[scene][prefab][reload]") {
    Files game;
    ecs::World world;
    const assets::Asset<Prefab> sword = game.registry.load<Prefab>("assets://sword.tprefab");
    const ecs::Entity armed =
        spawnPrefab(world, game.schema, "assets://armed.tprefab", game.options).value_or(ecs::Entity{});
    REQUIRE(setPrefabOverride(world, game.schema, armed, "b/1/Collider/size", "[3, 3]", game.options)
                .has_value());
    game.files.addTextFile("/game/sword.tprefab", R"({"version": 1, "root": "1", "entities": [
        {"id": "1", "components": {"Collider": {"size": [1, 1]}, "Transform": {}}},
        {"id": "2", "components": {"Transform": {"position": [0, 1, 0]}, "Parent": {"entity": "1"}}}]})");
    REQUIRE(game.registry.reload(sword.id()).has_value());
    CHECK(refreshPrefabInstances(world, game.schema, game.options) == 1);
    CHECK(world.entityCount() == 3); // the armed root, the sword and its new child
    const ecs::Entity newSword = childOf(world, armed);
    CHECK(world.get<Collider>(newSword).size == Vec2{3.0F}); // the override from outside, again
    CHECK(world.isAlive(armed));
}

namespace {

constexpr std::string_view kLevel = R"({"version": 1, "entities": [
  {"id": "a", "components": {"Transform": {"position": [1, 0, 0]}, "Collider": {"size": [1, 1]}}},
  {"id": "b", "components": {"Transform": {"position": [2, 0, 0]}, "Parent": {"entity": "a"}}},
  {"id": "c", "prefab": "assets://goblin.tprefab", "components": {"Transform": {"position": [5, 0, 0]}}},
  {"id": "d", "components": {"Transform": {"position": [9, 0, 0]}}}]})";

// A component of a game that the scene schema does not know.
struct Touched {};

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

TEST_CASE("reloadScene: entities of the file keep their identity, and the file's new content is read",
          "[scene][scene_file][reload]") {
    Files game;
    ecs::World world;
    const Result<SceneLoad> first = readScene(world, game.schema, kLevel, game.options);
    REQUIRE(first.has_value());
    const ecs::Entity a = withId(world, 0xa);
    const ecs::Entity b = withId(world, 0xb);
    const ecs::Entity c = withId(world, 0xc);
    const ecs::Entity d = withId(world, 0xd);
    REQUIRE_FALSE(d.isNull());
    world.add<Touched>(a);                                  // added by the game: stays
    world.get<Transform>(d).position = {50.0F, 0.0F, 0.0F}; // a runtime change to a file entity: lost

    // The file changes: a moves and loses its Collider, b is no longer under a, c is new at another place,
    // d is gone, and e is new.
    const Result<SceneLoad> again = reloadScene(world, game.schema, R"({"version": 1, "entities": [
      {"id": "a", "components": {"Transform": {"position": [7, 0, 0]}}},
      {"id": "b", "components": {"Transform": {"position": [2, 0, 0]}}},
      {"id": "c", "prefab": "assets://goblin.tprefab", "components": {"Transform": {"position": [6, 0, 0]}}},
      {"id": "e", "components": {"Transform": {"position": [8, 0, 0]}}}]})",
                                                *first, game.options);
    REQUIRE(again.has_value());
    CHECK(again->entities.size() == 4);
    CHECK(again->skippedMembers == 0);
    CHECK(withId(world, 0xa) == a); // the same entities
    CHECK(withId(world, 0xb) == b);
    CHECK(withId(world, 0xc) == c);
    CHECK(world.get<Transform>(a).position == Vec3{7.0F, 0.0F, 0.0F});
    CHECK_FALSE(world.has<Collider>(a));
    CHECK(world.has<Touched>(a));
    CHECK_FALSE(world.has<Parent>(b));
    CHECK((!world.has<Children>(a) || world.get<Children>(a).entities.empty())); // b left a
    CHECK(world.get<Transform>(c).position == Vec3{6.0F, 0.0F, 0.0F});
    CHECK(world.get<Children>(c).entities.size() == 1); // the goblin's part, made again
    CHECK_FALSE(world.isAlive(d));
    CHECK_FALSE(withId(world, 0xe).isNull());
    // a, b, c with its part, e: and not the old part of the goblin, nor d.
    CHECK(world.entityCount() == 5);
    // The result is what the next reload takes as `previous`, and what a save writes.
    const Result<std::string> saved = writeScene(world, game.schema, counting());
    REQUIRE(saved.has_value());
    CHECK(saved->find("\"prefab\": \"assets://goblin.tprefab\"") != std::string::npos);
}

TEST_CASE("reloadScene: a file that cannot be read leaves the world as it is",
          "[scene][scene_file][reload]") {
    Files game;
    ecs::World world;
    const Result<SceneLoad> first = readScene(world, game.schema, kLevel, game.options);
    REQUIRE(first.has_value());
    const usize before = world.entityCount();
    CHECK_FALSE(reloadScene(world, game.schema, "{not json", *first, game.options).has_value());
    CHECK_FALSE(reloadScene(world, game.schema, R"({"version": 1, "entities": [{"components": {}}]})", *first,
                            game.options)
                    .has_value()); // an entry without an id
    CHECK(world.entityCount() == before);
    CHECK(world.get<Transform>(withId(world, 0xa)).position == Vec3{1.0F, 0.0F, 0.0F});
}

TEST_CASE(
    "reloadScene: a game's children of a destroyed entity are set free, and a parent gets its children again",
    "[scene][scene_file][reload]") {
    Files game;
    ecs::World world;
    const Result<SceneLoad> first = readScene(world, game.schema, kLevel, game.options);
    REQUIRE(first.has_value());
    const ecs::Entity a = withId(world, 0xa);
    const ecs::Entity spawned = world.create();
    world.add<Transform>(spawned);
    setParent(world, spawned, a); // a game's entity under a file's
    // `a` is gone from the file.
    const Result<SceneLoad> again = reloadScene(world, game.schema, R"({"version": 1, "entities": [
      {"id": "b", "components": {"Transform": {}}}]})",
                                                *first, game.options);
    REQUIRE(again.has_value());
    CHECK_FALSE(world.isAlive(a));
    CHECK(world.isAlive(spawned));
    CHECK_FALSE(world.has<Parent>(spawned)); // free, not pointing at a dead entity
}

TEST_CASE("SceneFileLoader: a scene file is an asset that a changed file reloads",
          "[scene][scene_file][reload]") {
    const test::LogCapture logs;
    Files game;
    game.files.addTextFile("/game/level.tscene", kLevel);
    const assets::Asset<SceneFile> level = game.registry.load<SceneFile>("assets://level.tscene");
    REQUIRE(level.isLoaded());
    CHECK(level.version() == 0);
    CHECK(level.get().json.find("\"id\": \"c\"") != std::string::npos);

    game.files.addTextFile("/game/level.tscene", R"({"version": 1, "entities": []})");
    CHECK(game.registry.reload(level.id()).has_value());
    CHECK(level.version() == 1);
    CHECK(level.get().json.find("\"entities\": []") != std::string::npos);

    game.files.addTextFile("/game/level.tscene", "{oops");
    CHECK_FALSE(game.registry.reload(level.id()).has_value());
    CHECK(level.version() == 1); // the asset keeps the text it had
    game.files.addTextFile("/game/level.tscene", R"({"version": 1})");
    CHECK_FALSE(game.registry.reload(level.id()).has_value()); // no list of entities
}

TESERRA_COMPONENT(Touched, "Touched");

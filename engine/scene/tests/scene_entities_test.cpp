// Some entities of a scene as text, and that text back (#1019): names, undoing a change and a delete with
// the same file as before, copies with ids of their own, and destroying a tree at once.

#include <teserra/scene/scene_entities.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr std::string_view kCrate = R"({
  "version": 1,
  "root": "1",
  "entities": [
    {"id": "1", "components": {"Transform": {}}},
    {"id": "2", "components": {"Transform": {}, "Parent": {"entity": "1"}, "Collider": {"size": [1, 1]}}}
  ]
})";

// A scene: a room with a door and its handle, a camera that follows the door, a crate from a prefab inside
// the room, and a lamp with a component that this build does not know.
constexpr std::string_view kRoom = R"({
  "version": 1,
  "entities": [
    {"id": "10", "components": {"Name": {"value": "Room"}, "Transform": {}}},
    {"id": "11", "components": {"Name": {"value": "Door"}, "Transform": {"position": [2, 0, 0]},
                                "Parent": {"entity": "10"}}},
    {"id": "12", "components": {"Name": {"value": "Handle"}, "Transform": {"position": [0.5, 1, 0]},
                                "Parent": {"entity": "11"}, "Collider": {"size": [0.25, 0.25]}}},
    {"id": "13", "components": {"Name": {"value": "Camera"}, "Transform": {},
                                "CameraFollow": {"target": "11", "smoothTime": 0.5}}},
    {"id": "14", "prefab": "assets://crate.tprefab",
     "overrides": [{"path": "2/Collider/size", "value": [3, 3]}],
     "components": {"Transform": {"position": [4, 0, 0]}, "Parent": {"entity": "10"}}},
    {"id": "15", "components": {"Name": {"value": "Lamp"}, "Transform": {}, "Parent": {"entity": "10"},
                                "FutureGlow": {"strength": 3}}}
  ]
})";

struct Level {
    Level() {
        files.addTextFile("/game/crate.tprefab", kCrate);
        REQUIRE(mounts.mount("assets", "/game"));
        registerSceneAssetLoaders(registry);
        const Result<SceneLoad> loaded = readScene(world, schema, kRoom, read);
        REQUIRE(loaded.has_value());
        REQUIRE(loaded->entities.size() == 6);
        entities = loaded->entities;
    }

    [[nodiscard]] std::string file() {
        const Result<std::string> text = writeScene(world, schema, write);
        REQUIRE(text.has_value());
        return *text;
    }

    [[nodiscard]] std::string text(std::span<const ecs::Entity> some) {
        const Result<std::string> written = writeEntities(world, schema, some, write);
        REQUIRE(written.has_value());
        return *written;
    }

    // The entity of the file's id `id`.
    [[nodiscard]] ecs::Entity byId(u64 id) {
        ecs::Entity found;
        world.forEachEntity([&](ecs::Entity entity) {
            if (const StableId* stable = world.tryGet<StableId>(entity); stable && stable->value == id) {
                found = entity;
            }
        });
        return found;
    }

    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    assets::AssetRegistry registry{{.mounts = &mounts}};
    SceneSchema schema = SceneSchema::builtIn();
    SceneReadOptions read{.assets = &registry};
    SceneWriteOptions write{.newId = [next = u64{0x100}]() mutable { return next++; }, .assets = &registry};
    ecs::World world;
    std::vector<ecs::Entity> entities;
};

} // namespace

TEST_CASE("Name: scene files save it, and an empty one is left out", "[scene][scene_file][names]") {
    ecs::World world;
    const ecs::Entity hero = world.create();
    world.add<Name>(hero, Name{.value = "Hero \"the brave\""});
    world.add<Name>(world.create());
    const SceneSchema schema = SceneSchema::builtIn();
    const Result<std::string> text = writeScene(world, schema);
    REQUIRE(text.has_value());
    // Named because MSVC 19.44 misreads a raw string with \" as the argument of a macro.
    const std::string_view saved = R"("value": "Hero \"the brave\"")";
    CHECK(text->find(saved) != std::string::npos);
    CHECK(text->find(R"("Name": {})") != std::string::npos);
    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, schema, *text);
    REQUIRE(load.has_value());
    std::vector<std::string> names;
    for (const ecs::Entity entity : load->entities) {
        names.push_back(loaded.get<Name>(entity).value);
    }
    std::ranges::sort(names);
    CHECK(names == std::vector<std::string>{"", "Hero \"the brave\""});
}

TEST_CASE("entityTree: a root and what is below it, parents first in the order they were attached",
          "[scene][scene_entities]") {
    Level level;
    const ecs::Entity room = level.byId(0x10);
    const std::vector<ecs::Entity> tree = entityTree(level.world, room);
    REQUIRE(tree.size() >= 5); // room, door, handle, crate (and its part), lamp
    CHECK(tree.front() == room);
    const auto at = [&](u64 id) { return std::ranges::find(tree, level.byId(id)) - tree.begin(); };
    CHECK(at(0x11) < at(0x12));                                     // the door before its handle
    CHECK(at(0x11) < at(0x14));                                     // attached before the crate
    CHECK(std::ranges::find(tree, level.byId(0x13)) == tree.end()); // the camera is not below the room
    CHECK(entityTree(level.world, ecs::Entity{}).empty());
}

TEST_CASE("writeEntities: only the entities given, with references to the others by their ids",
          "[scene][scene_entities]") {
    Level level;
    const std::vector<ecs::Entity> some{level.byId(0x12), level.byId(0x13)};
    const std::string text = level.text(some);
    CHECK(text.find(R"("id": "12")") != std::string::npos);
    CHECK(text.find(R"("id": "13")") != std::string::npos);
    CHECK(text.find(R"("id": "11")") == std::string::npos);     // not written,
    CHECK(text.find(R"("entity": "11")") != std::string::npos); // but the handle's parent is named
    CHECK(text.find(R"("target": "11")") != std::string::npos); // and so is the camera's target
    // An entity just made, with nothing saved yet, is written too, with an id of its own.
    const ecs::Entity fresh = level.world.create();
    const std::string empty = level.text(std::vector<ecs::Entity>{fresh});
    REQUIRE(level.world.has<StableId>(fresh));
    CHECK(empty.find(R"("components": {})") != std::string::npos);
}

TEST_CASE("updateEntities: changes undone give the same scene file as before", "[scene][scene_entities]") {
    Level level;
    const std::string before = level.file();
    const std::vector<ecs::Entity> door = entityTree(level.world, level.byId(0x11));
    const std::vector<ecs::Entity> touched{door[0], door[1], level.byId(0x13), level.byId(0x14),
                                           level.byId(0x15)};
    const std::string undo = level.text(touched);

    // The edits: a field, a component taken off and one added, a new parent, a prefab override, a name.
    ecs::World& world = level.world;
    world.get<Transform>(door[0]).position = {9.0F, 9.0F, 0.0F};
    world.remove<Collider>(door[1]);
    world.add<Collider>(door[0]);
    setParent(world, door[0], level.byId(0x13));
    world.get<Name>(level.byId(0x15)).value = "Lantern";
    world.get<PrefabInstance>(level.byId(0x14)).overrides.clear();
    REQUIRE(level.file() != before);

    const ecs::Entity handle = door[1];
    const Result<SceneLoad> undone = updateEntities(world, level.schema, undo, level.read);
    REQUIRE(undone.has_value());
    CHECK(undone->skippedMembers == 0);
    CHECK(level.file() == before);
    CHECK(level.byId(0x12) == handle); // the same entity, so handles to it stay valid
    CHECK(world.get<Parent>(door[0]).entity == level.byId(0x10));
    CHECK(world.get<CameraFollow>(level.byId(0x13)).target == door[0]);
    const Children* room = world.tryGet<Children>(level.byId(0x10));
    REQUIRE(room != nullptr);
    CHECK(std::ranges::count(room->entities, door[0]) == 1);
    CHECK(std::ranges::count(world.get<Children>(level.byId(0x13)).entities, door[0]) == 0);
}

TEST_CASE("updateEntities: a deleted tree comes back with its ids, its instance and what the build does not "
          "know",
          "[scene][scene_entities]") {
    Level level;
    const std::string before = level.file();
    // What a tool keeps to undo a delete: the tree, and the entities that refer to it.
    std::vector<ecs::Entity> kept = entityTree(level.world, level.byId(0x10));
    const std::vector<ecs::Entity> referring = entitiesReferringTo(level.world, level.schema, kept);
    REQUIRE(referring == std::vector<ecs::Entity>{level.byId(0x13)}); // the camera follows the door
    kept.insert(kept.end(), referring.begin(), referring.end());
    const std::string undo = level.text(kept);
    destroyTree(level.world, level.byId(0x10));
    REQUIRE(level.byId(0x10).isNull());

    const Result<SceneLoad> restored = updateEntities(level.world, level.schema, undo, level.read);
    REQUIRE(restored.has_value());
    CHECK(restored->unknownComponents == 1); // FutureGlow, kept again
    CHECK(level.file() == before);
    // The camera, which was not deleted, follows the door that came back.
    CHECK(level.world.get<CameraFollow>(level.byId(0x13)).target == level.byId(0x11));
    // The crate is an instance again, with its part and its override.
    const ecs::Entity crate = level.byId(0x14);
    REQUIRE(level.world.has<PrefabInstance>(crate));
    const ecs::Entity part = level.world.get<Children>(crate).entities.front();
    CHECK(level.world.get<Collider>(part).size == Vec2{3.0F, 3.0F});
}

TEST_CASE("entitiesReferringTo: fields and parents that name a target, and nothing else",
          "[scene][scene_entities]") {
    Level level;
    const std::vector<ecs::Entity> door{level.byId(0x11)};
    std::vector<ecs::Entity> referring = entitiesReferringTo(level.world, level.schema, door);
    std::ranges::sort(referring);
    std::vector<ecs::Entity> expected{level.byId(0x12), level.byId(0x13)}; // its handle and the camera
    std::ranges::sort(expected);
    CHECK(referring == expected);
    CHECK(entitiesReferringTo(level.world, level.schema, std::vector<ecs::Entity>{level.byId(0x15)}).empty());
    const std::string before = level.file();
    static_cast<void>(entitiesReferringTo(level.world, level.schema, door));
    CHECK(level.file() == before); // nothing changed, no id given
}

TEST_CASE("updateEntities: a text that cannot be read touches nothing", "[scene][scene_entities]") {
    Level level;
    const std::string before = level.file();
    CHECK_FALSE(updateEntities(level.world, level.schema, "{not json").has_value());
    CHECK_FALSE(updateEntities(level.world, level.schema, R"({"version": 1, "entities": [{"id": "zz"}]})"));
    CHECK(level.file() == before);
}

TEST_CASE(
    "copyEntities: a copy of a tree has its own ids and hierarchy, and keeps the parent of the original",
    "[scene][scene_entities]") {
    Level level;
    const std::vector<ecs::Entity> door = entityTree(level.world, level.byId(0x11));
    const std::string text = level.text(door);
    const usize count = [&] {
        usize n = 0;
        level.world.forEachEntity([&](ecs::Entity) { ++n; });
        return n;
    }();

    const Result<SceneLoad> copied = copyEntities(level.world, level.schema, text, level.read,
                                                  [next = u64{0x500}]() mutable { return next++; });
    REQUIRE(copied.has_value());
    REQUIRE(copied->entities.size() == 2);
    const ecs::Entity copyDoor = copied->entities[0];
    const ecs::Entity copyHandle = copied->entities[1];
    ecs::World& world = level.world;
    CHECK(world.get<StableId>(copyDoor).value == 0x500);
    CHECK(world.get<StableId>(copyHandle).value == 0x501);
    CHECK(world.get<Name>(copyDoor).value == "Door");
    CHECK(world.get<Parent>(copyHandle).entity == copyDoor);       // its own hierarchy
    CHECK(world.get<Parent>(copyDoor).entity == level.byId(0x10)); // in the room, beside the original
    CHECK(world.get<Parent>(door[1]).entity == door[0]);           // the original is untouched
    CHECK(world.get<Collider>(copyHandle).size == Vec2{0.25F, 0.25F});
    usize after = 0;
    world.forEachEntity([&](ecs::Entity) { ++after; });
    CHECK(after == count + 2);

    // An id the world has already is not given to a copy.
    const Result<SceneLoad> again =
        copyEntities(world, level.schema, text, level.read, [next = u64{0x10}]() mutable { return next++; });
    REQUIRE(again.has_value());
    for (const ecs::Entity entity : again->entities) {
        CHECK(world.get<StableId>(entity).value >= 0x16);
    }
}

TEST_CASE("destroyTree: an entity and everything below it go at once, and its parent lets it go",
          "[scene][scene_entities]") {
    Level level;
    ecs::World& world = level.world;
    const ecs::Entity room = level.byId(0x10);
    const ecs::Entity door = level.byId(0x11);
    const ecs::Entity handle = level.byId(0x12);
    const ecs::Entity lamp = level.byId(0x15);
    destroyTree(world, door);
    CHECK_FALSE(world.isAlive(door));
    CHECK_FALSE(world.isAlive(handle));
    CHECK(world.isAlive(lamp)); // a sibling stays
    CHECK(std::ranges::count(world.get<Children>(room).entities, door) == 0);

    // An instance goes with its parts.
    const ecs::Entity crate = level.byId(0x14);
    const ecs::Entity part = world.get<Children>(crate).entities.front();
    destroyTree(world, room);
    CHECK_FALSE(world.isAlive(crate));
    CHECK_FALSE(world.isAlive(part));
    CHECK_FALSE(world.isAlive(lamp));
    destroyTree(world, room); // not alive: nothing
}

// Scene files (#661): a world written as JSON and read back, with stable ids, references mapped to the new
// entities, defaults left out, a version with migrations, and components that this build does not know kept.

#include <teserra/scene/scene_file.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/ecs/disabled.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// A component of every field type, for the round trip, and a tag.
enum class Gait : u8 {
    Walk,
    Run = 4
};
// NOLINTNEXTLINE(performance-enum-size): signed and four bytes on purpose
enum class Mood : i32 {
    Calm = -1,
    Angry = 2
};

} // namespace

TESERRA_ENUM(Gait, Walk, Run);
TESERRA_ENUM(Mood, Calm, Angry);

namespace {

struct Gear {
    bool alive = true;
    i32 count = -3;
    u32 flags = 7;
    i16 layer = -12;
    u8 level = 200;
    f32 speed = 0.1F;
    Vec2 offset{1.0F, 2.0F};
    Vec3 position{1.0F, 2.0F, 3.0F};
    Vec4 tint{0.25F, 0.5F, 0.75F, 1.0F};
    Quat rotation = Quat(1.0F, 0.0F, 0.0F, 0.0F);
    Color color{0.5F, 0.25F, 1.0F, 1.0F};
    Rect area{.position = {1.0F, 2.0F}, .size = {30.0F, 40.0F}};
    ecs::Entity target{};
    std::string label = "gear";
    Gait gait = Gait::Walk;
    Mood mood = Mood::Calm;
};

struct Marker {};

} // namespace

TESERRA_COMPONENT(Gear, "Gear");
TESERRA_FIELDS(Gear, alive, count, flags, layer, level, speed, offset, position, tint, rotation, color, area,
               target, label, gait, mood);
TESERRA_COMPONENT(Marker, "Marker");

namespace {

SceneSchema schema() {
    SceneSchema made = SceneSchema::builtIn();
    made.add<Gear>();
    made.add<Marker>();
    return made;
}

// Ids 1, 2, 3, ... in the order entities need one.
SceneWriteOptions countingIds(u64 first = 1) {
    return {.newId = [next = first]() mutable { return next++; }};
}

std::string write(ecs::World& world, const SceneSchema& withSchema, const SceneWriteOptions& options = {}) {
    const Result<std::string> text = writeScene(world, withSchema, options);
    REQUIRE(text.has_value());
    return text.value_or("");
}

SceneLoad read(ecs::World& world, const SceneSchema& withSchema, std::string_view text) {
    const Result<SceneLoad> loaded = readScene(world, withSchema, text);
    REQUIRE(loaded.has_value());
    return loaded.value_or(SceneLoad{});
}

// The text of a scene file with `entities` (JSON text of a list) at version `version`.
std::string file(std::string_view entities, i64 version = kSceneFileVersion) {
    return "{\"version\": " + std::to_string(version) + ", \"entities\": " + std::string(entities) + "}";
}

} // namespace

TEST_CASE("writeScene: an entity is its id and the components that differ from the defaults",
          "[scene][scene_file]") {
    ecs::World world;
    const ecs::Entity hero = world.create();
    world.add<Transform>(hero, Transform{.position = {1.0F, 2.0F, 3.0F}});
    world.add<Marker>(hero);
    const ecs::Entity bare = world.create();
    world.add<Transform>(bare);

    const std::string text = write(world, schema(), countingIds());
    CHECK(text == "{\n"
                  "  \"version\": 1,\n"
                  "  \"entities\": [\n"
                  "    {\n"
                  "      \"id\": \"1\",\n"
                  "      \"components\": {\n"
                  "        \"Transform\": {\n"
                  "          \"position\": [1, 2, 3]\n"
                  "        },\n"
                  "        \"Marker\": {}\n"
                  "      }\n"
                  "    },\n"
                  "    {\n"
                  "      \"id\": \"2\",\n"
                  "      \"components\": {\n"
                  "        \"Transform\": {}\n"
                  "      }\n"
                  "    }\n"
                  "  ]\n"
                  "}\n");
    CHECK(world.get<StableId>(hero).value == 1);
    CHECK(world.get<StableId>(bare).value == 2);
}

TEST_CASE("writeScene: the same world is the same text, whatever made the ids", "[scene][scene_file]") {
    ecs::World world;
    for (int i = 0; i < 5; ++i) {
        const ecs::Entity entity = world.create();
        world.add<Transform>(entity, Transform{.position = {static_cast<f32>(i), 0.0F, 0.0F}});
    }
    const std::string first = write(world, schema()); // random ids
    const std::string second = write(world, schema());
    CHECK(first == second); // the ids are kept on the entities
    std::set<u64> ids;
    world.forEachEntity([&](ecs::Entity entity) { ids.insert(world.get<StableId>(entity).value); });
    CHECK(ids.size() == 5);
    CHECK_FALSE(ids.contains(0));
}

TEST_CASE("writeScene: entities are ordered by id, and a duplicated id is given to one of them only",
          "[scene][scene_file]") {
    ecs::World world;
    const ecs::Entity a = world.create();
    const ecs::Entity b = world.create();
    const ecs::Entity c = world.create();
    world.add<Transform>(a);
    world.add<Transform>(b);
    world.add<Transform>(c);
    world.add<StableId>(a, StableId{.value = 0xff});
    world.add<StableId>(b, StableId{.value = 0x10});
    world.add<StableId>(c, StableId{.value = 0xff}); // a copy of a's
    static_cast<void>(write(world, schema(), countingIds(0x77)));
    CHECK(world.get<StableId>(a).value == 0xff);
    CHECK(world.get<StableId>(b).value == 0x10);
    CHECK(world.get<StableId>(c).value == 0x77);

    const std::string text = write(world, schema());
    CHECK(text.find("\"id\": \"10\"") < text.find("\"id\": \"77\""));
    CHECK(text.find("\"id\": \"77\"") < text.find("\"id\": \"ff\""));
}

TEST_CASE("A scene round trips: save, load, save again is the same text", "[scene][scene_file]") {
    ecs::World world;
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    const ecs::Entity camera = world.create();
    world.add<Transform>(parent, Transform{.position = {1.0F, 2.0F, 3.0F}, .scale = {2.0F, 2.0F, 2.0F}});
    world.add<Marker>(parent);
    world.add<Transform>(child, Transform{.position = {0.5F, 0.0F, 0.0F}});
    world.add<Collider>(child,
                        Collider{.size = {0.5F, 1.5F}, .offset = {0.0F, 0.25F}, .layer = 4, .mask = 0xF0U});
    world.add<PointLight2D>(child);
    setParent(world, child, parent);
    world.add<Transform>(camera);
    world.add<CameraFollow>(camera,
                            CameraFollow{.target = child, .offset = {0.0F, 1.0F}, .smoothTime = 0.3F});
    world.add<CameraZoom>(camera, CameraZoom{.zoom = 2.0F, .min = 1.0F, .max = 4.0F, .wholePixels = true});
    world.add<CameraTransition>(
        camera, CameraTransition{.position = {5.0F, 6.0F}, .duration = 2.0F, .ease = Ease::QuadInOut});
    world.add<ParallaxLayer>(
        child, ParallaxLayer{.camera = camera, .factor = {0.25F, 1.0F}, .repeat = {32.0F, 0.0F}});
    world.add<CameraBlend>(camera, CameraBlend{.to = child, .duration = 1.5F, .ease = Ease::BackOut});
    world.disable(camera);

    const SceneSchema full = schema();
    const std::string saved = write(world, full);

    ecs::World loaded;
    const SceneLoad load = read(loaded, full, saved);
    CHECK(load.entities.size() == 3);
    CHECK(load.skippedMembers == 0);
    CHECK(load.unknownComponents == 0);
    CHECK(write(loaded, full) == saved);

    // The data came back, and the references are to the new entities.
    ecs::Entity newParent;
    ecs::Entity newChild;
    ecs::Entity newCamera;
    loaded.forEachEntity([&](ecs::Entity entity) {
        newParent = loaded.has<Marker>(entity) ? entity : newParent;
        newChild = loaded.has<Collider>(entity) ? entity : newChild;
        newCamera = loaded.has<CameraFollow>(entity) ? entity : newCamera;
    });
    REQUIRE_FALSE(newParent.isNull());
    CHECK(loaded.get<Transform>(newParent).position == Vec3{1.0F, 2.0F, 3.0F});
    CHECK(loaded.get<Transform>(newParent).scale == Vec3{2.0F});
    CHECK(loaded.get<Collider>(newChild).layer == 4);
    CHECK(loaded.get<Collider>(newChild).mask == 0xF0U);
    CHECK(loaded.get<CameraFollow>(newCamera).target == newChild);
    CHECK(loaded.get<CameraFollow>(newCamera).smoothTime == Approx(0.3F));
    CHECK(loaded.get<CameraZoom>(newCamera).wholePixels);
    CHECK(loaded.get<CameraTransition>(newCamera).ease == Ease::QuadInOut);
    CHECK(loaded.get<ParallaxLayer>(newChild).camera == newCamera);
    CHECK(loaded.get<CameraBlend>(newCamera).to == newChild);
    CHECK(loaded.get<CameraBlend>(newCamera).from.isNull());
    CHECK(loaded.get<CameraBlend>(newCamera).ease == Ease::BackOut);
    CHECK_FALSE(loaded.get<CameraBlend>(newCamera).started); // the state of a blend is not saved
    CHECK(loaded.isDisabled(newCamera));
    CHECK(loaded.get<StableId>(newChild).value == world.get<StableId>(child).value);
    // The hierarchy is made: the Parent and the Children of the parent.
    CHECK(loaded.get<Parent>(newChild).entity == newParent);
    REQUIRE(loaded.tryGet<Children>(newParent) != nullptr);
    CHECK(loaded.get<Children>(newParent).entities == std::vector<ecs::Entity>{newChild});
}

TEST_CASE("A component of every field type round trips, and a default is left out", "[scene][scene_file]") {
    ecs::World world;
    const ecs::Entity other = world.create();
    world.add<Marker>(other);
    const ecs::Entity entity = world.create();
    Gear gear;
    gear.alive = false;
    gear.count = 41;
    gear.flags = 4000000000U;
    gear.layer = 30000;
    gear.level = 3;
    gear.speed = 0.3F;
    gear.offset = {-1.5F, 0.0F};
    gear.position = {1.0F, -2.0F, 3.5F};
    gear.tint = {0.0F, 0.1F, 0.2F, 0.3F};
    gear.rotation = Quat(0.5F, 0.5F, 0.5F, 0.5F);
    gear.color = {0.0F, 1.0F, 0.0F, 0.5F};
    gear.area = {.position = {-1.0F, -2.0F}, .size = {3.0F, 4.0F}};
    gear.target = other;
    gear.label = "quote \" and \xC3\xA9"; // and an e with an acute accent
    gear.gait = Gait::Run;
    gear.mood = Mood::Angry;
    world.add<Gear>(entity, gear);

    const SceneSchema full = schema();
    const std::string saved = write(world, full);
    CHECK(saved.find("\"gait\": \"Run\"") != std::string::npos);
    CHECK(saved.find("\"mood\": \"Angry\"") != std::string::npos);
    CHECK(saved.find("\"speed\": 0.3") !=
          std::string::npos); // the shortest text of the f32, not 0.30000001192...

    ecs::World loaded;
    const SceneLoad load = read(loaded, full, saved);
    CHECK(load.skippedMembers == 0);
    Gear* back = nullptr;
    ecs::Entity backTarget;
    loaded.forEachEntity([&](ecs::Entity candidate) {
        back = loaded.has<Gear>(candidate) ? loaded.tryGet<Gear>(candidate) : back;
        backTarget = loaded.has<Marker>(candidate) ? candidate : backTarget;
    });
    REQUIRE(back != nullptr);
    CHECK_FALSE(back->alive);
    CHECK(back->count == 41);
    CHECK(back->flags == 4000000000U);
    CHECK(back->layer == 30000);
    CHECK(back->level == 3);
    CHECK(back->speed == 0.3F);
    CHECK(back->offset == Vec2{-1.5F, 0.0F});
    CHECK(back->position == Vec3{1.0F, -2.0F, 3.5F});
    CHECK(back->tint == Vec4{0.0F, 0.1F, 0.2F, 0.3F});
    CHECK(back->rotation == Quat(0.5F, 0.5F, 0.5F, 0.5F));
    CHECK(back->color.g == 1.0F);
    CHECK(back->color.a == 0.5F);
    CHECK(back->area.size == Vec2{3.0F, 4.0F});
    CHECK(back->target == backTarget);
    CHECK(back->label == gear.label);
    CHECK(back->gait == Gait::Run);
    CHECK(back->mood == Mood::Angry);
    CHECK(write(loaded, full) == saved);

    // A Gear with the default values has no fields in the file.
    ecs::World plain;
    plain.add<Gear>(plain.create());
    CHECK(write(plain, full).find("\"Gear\": {}") != std::string::npos);
}

TEST_CASE("readScene: a reference to an entity that comes later in the file is mapped",
          "[scene][scene_file]") {
    ecs::World world;
    const SceneLoad load =
        read(world, schema(), file(R"([{"id": "a", "components": {"CameraFollow": {"target": "b"}}},
                 {"id": "b", "components": {"Transform": {"position": [9, 0, 0]}}}])"));
    REQUIRE(load.entities.size() == 2);
    CHECK(load.skippedMembers == 0);
    CHECK(world.get<CameraFollow>(load.entities[0]).target == load.entities[1]);
    CHECK(world.get<Transform>(load.entities[1]).position.x == 9.0F);
    CHECK(world.get<StableId>(load.entities[0]).value == 0xa);
}

TEST_CASE("readScene: a member that cannot be used is skipped and counted, and the rest loads",
          "[scene][scene_file]") {
    const test::LogCapture logs;
    ecs::World world;
    const SceneLoad load = read(world, schema(), file(R"([{"id": "1", "components": {
        "Transform": {"position": "up", "rotation": [0, 0, 0, 1], "scale": [1, 1], "bounce": 2},
        "Gear": {"count": 1.5, "flags": -4, "layer": 70000, "level": 256, "gait": "Fly", "mood": "Angry",
                 "target": "dead", "label": 3, "alive": 1, "speed": "fast"}}}])"));
    CHECK(load.skippedMembers == 12);
    const ecs::Entity entity = load.entities[0];
    CHECK(world.get<Transform>(entity).position == Vec3{0.0F}); // the default stayed
    CHECK(world.get<Gear>(entity).mood == Mood::Angry);         // the one usable member of Gear
    CHECK(world.get<Gear>(entity).count == -3);
}

TEST_CASE("readScene: components the schema does not know are kept and written back", "[scene][scene_file]") {
    ecs::World world;
    const SceneLoad load = read(world, schema(), file(R"([{"id": "5", "components": {
        "Transform": {"position": [1, 2, 3]},
        "Future": {"mode": "x", "levels": [1, 2, {"a": null}], "on": true, "ratio": 0.5},
        "Another": {}}}])"));
    CHECK(load.unknownComponents == 2);
    REQUIRE(world.tryGet<UnknownComponents>(load.entities[0]) != nullptr);
    CHECK(world.get<UnknownComponents>(load.entities[0]).components.size() == 2);

    const std::string saved = write(world, schema());
    CHECK(saved.find("\"Future\"") != std::string::npos);
    CHECK(saved.find("\"levels\": [") != std::string::npos);
    CHECK(saved.find("\"ratio\": 0.5") != std::string::npos);
    CHECK(saved.find("\"Another\": {}") != std::string::npos);
    // Loaded again, the same unknown data is there, and the text is the same.
    ecs::World again;
    CHECK(read(again, schema(), saved).unknownComponents == 2);
    CHECK(write(again, schema()) == saved);
}

TEST_CASE("readScene: a file that is not a scene is refused and the world is untouched",
          "[scene][scene_file]") {
    const test::LogCapture logs;
    ecs::World world;
    world.add<Marker>(world.create());
    const usize before = world.entityCount();
    const auto refused = [&](std::string_view text, ErrorCode code) {
        const Result<SceneLoad> loaded = readScene(world, schema(), text);
        REQUIRE_FALSE(loaded.has_value());
        CHECK(loaded.error().code == code);
        CHECK(world.entityCount() == before);
    };
    refused("{not json", ErrorCode::InvalidData);
    refused("[1, 2]", ErrorCode::InvalidData);
    refused(R"({"entities": []})", ErrorCode::InvalidData); // no version
    refused(R"({"version": "one", "entities": []})", ErrorCode::InvalidData);
    refused(R"({"version": 1})", ErrorCode::InvalidData);                          // no entities
    refused(file(R"([{"components": {}}])"), ErrorCode::InvalidData);              // no id
    refused(file(R"([{"id": "xyz", "components": {}}])"), ErrorCode::InvalidData); // not hex
    refused(file(R"([{"id": "0", "components": {}}])"), ErrorCode::InvalidData);   // 0 is no id
    refused(file(R"([{"id": "11111111111111111", "components": {}}])"), ErrorCode::InvalidData); // 17 digits
    refused(file(R"([{"id": "1"}, {"id": "1"}])"), ErrorCode::InvalidData);                      // twice
    refused(file(R"([{"id": "1", "components": [1]}])"), ErrorCode::InvalidData);
    // After the second entity is found bad nothing of the first was made.
    refused(file(R"([{"id": "1", "components": {"Transform": {}}}, {"id": ""}])"), ErrorCode::InvalidData);
}

TEST_CASE("readScene: an empty scene is a scene", "[scene][scene_file]") {
    ecs::World world;
    const SceneLoad load = read(world, schema(), file("[]"));
    CHECK(load.entities.empty());
    CHECK(world.entityCount() == 0);
    ecs::World empty;
    CHECK(write(empty, schema()) == "{\n  \"version\": 1,\n  \"entities\": []\n}\n");
}

TEST_CASE("readScene: a file of a newer version is refused, an older one is migrated",
          "[scene][scene_file]") {
    ecs::World world;
    const Result<SceneLoad> newer = readScene(world, schema(), file("[]", kSceneFileVersion + 1));
    REQUIRE_FALSE(newer.has_value());
    CHECK(newer.error().code == ErrorCode::Unsupported);

    // Pretend the layout is at version 2: a version 1 file is turned into version 2 by its migration.
    CHECK(kSceneFileVersion ==
          1); // the migrations below need a version 0 file: a file of version 0 has no migration
    const Result<SceneLoad> orphan = readScene(world, schema(), file("[]", 0));
    REQUIRE_FALSE(orphan.has_value());
    CHECK(orphan.error().code == ErrorCode::Unsupported);

    SceneSchema migrating = schema();
    migrating.addMigration(0, [](const assets::JsonValue& root) -> Result<std::string> {
        // Version 0 called the list "things".
        std::string text = R"({"version": 1, "entities": [)";
        bool first = true;
        root["things"].forEach([&](const assets::JsonValue& thing) {
            text += std::string(first ? "" : ", ") + R"({"id": ")" +
                    std::string(thing["name"].asString().value_or("")) +
                    R"(", "components": {"Transform": {}}})";
            first = false;
        });
        return text + "]}";
    });
    const SceneLoad old =
        read(world, migrating, R"({"version": 0, "things": [{"name": "a"}, {"name": "b"}]})");
    CHECK(old.fileVersion == 0);
    CHECK(old.entities.size() == 2);
    CHECK(world.has<Transform>(old.entities[1]));

    // A migration that fails, or that makes the wrong version, refuses the file.
    SceneSchema failing = schema();
    failing.addMigration(0, [](const assets::JsonValue&) -> Result<std::string> {
        return fail(ErrorCode::InvalidData, Module::Scene, "no way");
    });
    CHECK_FALSE(readScene(world, failing, file("[]", 0)).has_value());
    SceneSchema wrong = schema();
    wrong.addMigration(
        0, [](const assets::JsonValue&) -> Result<std::string> { return std::string(R"({"version": 5})"); });
    CHECK_FALSE(readScene(world, wrong, file("[]", 0)).has_value());
}

TEST_CASE("writeScene: a reference to an entity that is not saved is written as null",
          "[scene][scene_file]") {
    const test::LogCapture logs;
    ecs::World world;
    const ecs::Entity unsaved = world.create(); // no component of the schema
    const ecs::Entity camera = world.create();
    world.add<CameraFollow>(camera, CameraFollow{.target = unsaved});
    // Null is the default, so a reference that cannot be written leaves the field out.
    CHECK(write(world, schema(), countingIds()).find("\"target\"") == std::string::npos);
    const ecs::Entity gear = world.create();
    world.add<Gear>(gear, Gear{.target = unsaved});
    CHECK(write(world, schema()).find("\"target\"") == std::string::npos);
}

TEST_CASE("SceneSchema: components are found by name, in the order they were added", "[scene][scene_file]") {
    const SceneSchema full = schema();
    REQUIRE(full.find("Transform") != nullptr);
    CHECK(full.find("Transform")->meta->name == "Transform");
    CHECK(full.find("Gear")->meta->fields.size() == 16);
    CHECK(full.find("Nothing") == nullptr);
    CHECK(full.entries().front().name == "Transform");
    CHECK(full.entries().back().name == "Marker");
    CHECK(SceneSchema::builtIn().find("Parent")->finish != nullptr);
}

TEST_CASE("Numbers come back as the same f32, to the bit", "[scene][scene_file]") {
    const std::array values{-0.0F,           0.0F,        0.1F,     1.0F / 3.0F,
                            16777216.0F,     1.0e10F,     -2.5e-8F, 3.4028235e38F,
                            1.17549435e-38F, 123456.789F, -7.0F};
    ecs::World world;
    std::vector<ecs::Entity> made;
    for (const f32 value : values) {
        made.push_back(world.create());
        world.add<Transform>(made.back(), Transform{.position = {value, -value, 1.0F}});
    }
    const SceneSchema full = schema();
    const std::string saved = write(world, full);
    ecs::World loaded;
    const SceneLoad load = read(loaded, full, saved);
    REQUIRE(load.entities.size() == values.size());
    // The file is in the order of the ids, so an entity is found by its id.
    for (usize i = 0; i < values.size(); ++i) {
        const u64 id = world.get<StableId>(made[i]).value;
        ecs::Entity found;
        for (const ecs::Entity entity : load.entities) {
            found = loaded.get<StableId>(entity).value == id ? entity : found;
        }
        REQUIRE_FALSE(found.isNull());
        const Vec3 position = loaded.get<Transform>(found).position;
        CHECK(std::bit_cast<u32>(position.x) == std::bit_cast<u32>(values[i]));
        CHECK(std::bit_cast<u32>(position.y) == std::bit_cast<u32>(-values[i]));
    }
    CHECK(write(loaded, full) == saved);
}

namespace {

// The text of the file `name` in tests/golden/, without carriage returns; nothing if it is not there.
std::optional<std::string> goldenText(std::string_view name) {
    std::ifstream in(std::filesystem::path(TESERRA_SCENE_GOLDEN_DIR) / std::string(name), std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::erase(text, '\r');
    return text;
}

// Whether TESERRA_UPDATE_GOLDENS is set in the environment.
bool updateGoldens() {
#ifdef _MSC_VER
    char* value = nullptr;
    usize size = 0;
    const bool set = _dupenv_s(&value, &size, "TESERRA_UPDATE_GOLDENS") == 0 && value != nullptr;
    std::free(value); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    return set;
#else
    return std::getenv("TESERRA_UPDATE_GOLDENS") != nullptr; // NOLINT(concurrency-mt-unsafe)
#endif
}

// With TESERRA_UPDATE_GOLDENS set, the file is written instead of compared, like --update-goldens of the
// snapshots.
void checkGolden(std::string_view name, const std::string& actual) {
    if (updateGoldens()) {
        std::ofstream out(std::filesystem::path(TESERRA_SCENE_GOLDEN_DIR) / std::string(name),
                          std::ios::binary);
        out << actual;
        return;
    }
    const std::optional<std::string> golden = goldenText(name);
    REQUIRE(golden.has_value());
    // A change of the format is a change of this file, which a review sees: run the tests with
    // TESERRA_UPDATE_GOLDENS=1 to write it, and bump kSceneFileVersion with a migration if old files break.
    CHECK(actual == golden.value_or(""));
}

} // namespace

TEST_CASE("The format of a scene file is the golden file", "[scene][scene_file][golden]") {
    ecs::World world;
    const ecs::Entity parent = world.create();
    const ecs::Entity child = world.create();
    const ecs::Entity camera = world.create();
    const ecs::Entity bare = world.create();
    world.add<Transform>(parent, Transform{.position = {1.5F, -2.0F, 0.0F}, .scale = {2.0F, 2.0F, 1.0F}});
    world.add<Marker>(parent);
    world.add<Transform>(child, Transform{.position = {0.25F, 0.0F, 0.0F}});
    world.add<Collider>(child,
                        Collider{.size = {0.5F, 1.5F}, .offset = {0.0F, 0.25F}, .layer = 4, .mask = 0xF0U});
    world.add<PointLight2D>(child);
    setParent(world, child, parent);
    world.add<Transform>(camera);
    world.add<CameraFollow>(camera,
                            CameraFollow{.target = child, .offset = {0.0F, 1.0F}, .smoothTime = 0.3F});
    world.add<CameraZoom>(camera, CameraZoom{.zoom = 2.0F, .min = 1.0F, .max = 4.0F, .wholePixels = true});
    world.add<CameraTransition>(
        camera, CameraTransition{.position = {5.0F, 6.0F}, .duration = 2.0F, .ease = Ease::QuadInOut});
    world.add<CameraBlend>(camera, CameraBlend{.to = child, .duration = 1.5F, .ease = Ease::BackOut});
    world.add<ParallaxLayer>(
        child, ParallaxLayer{.camera = camera, .factor = {0.25F, 1.0F}, .repeat = {32.0F, 0.0F}});
    world.disable(camera);
    Gear gear;
    gear.alive = false;
    gear.count = 41;
    gear.speed = 0.3F;
    gear.target = parent;
    gear.label = "golden \"gear\"";
    gear.gait = Gait::Run;
    gear.mood = Mood::Angry;
    world.add<Gear>(bare, gear);

    const std::string text = write(world, schema(), countingIds());
    checkGolden("scene_v1.scene.json", text);

    // And the golden file loads and saves as itself, which is what keeps old files readable.
    const std::optional<std::string> golden = goldenText("scene_v1.scene.json");
    if (golden) {
        ecs::World loaded;
        const SceneSchema full = schema();
        const SceneLoad load = read(loaded, full, *golden);
        CHECK(load.skippedMembers == 0);
        CHECK(load.entities.size() == 4);
        CHECK(write(loaded, full) == *golden);
    }
}

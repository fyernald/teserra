// Property animation (#695): a clip animates fields of the components of its entity by name, with keyframes
// and easing, read from JSON and played by an AnimationPlayer.

#include <teserra/scene/property_animation.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

constexpr std::string_view kSlide = R"({"version": 1, "duration": 2.0, "tracks": [
  {"target": "Transform.position", "keys": [
      {"t": 0, "v": [0, 0, 0]}, {"t": 1, "v": [4, 2, 0]}, {"t": 2, "v": [4, 2, 6]}]},
  {"target": "CameraFollow.smoothTime", "keys": [{"t": 0, "v": 1.0}, {"t": 2, "v": 3.0}]}]})";

std::shared_ptr<const PropertyClip> clip(std::string_view json, const SceneSchema& schema) {
    Result<PropertyClip> parsed = parsePropertyClip(json, schema);
    REQUIRE(parsed.has_value());
    return std::make_shared<PropertyClip>(std::move(*parsed));
}

struct Level {
    Level() { scene.world().resource<AnimationContext>().schema = &schema; }

    // One Update of `seconds`, and the ids of the entities whose clip finished in it.
    std::vector<ecs::Entity> step(f32 seconds) {
        auto& events = scene.world().resource<ecs::Events<ClipFinished>>();
        ecs::EventCursor cursor = events.latest();
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
        std::vector<ecs::Entity> done;
        events.read(cursor, [&](const ClipFinished& finished) { done.push_back(finished.entity); });
        return done;
    }

    SceneSchema schema = SceneSchema::builtIn();
    Scene scene{"clips"};
};

} // namespace

TEST_CASE("PropertyClip: keys are sampled between, before and after, with the easing of the key before",
          "[scene][animation]") {
    const SceneSchema schema = SceneSchema::builtIn();
    const std::shared_ptr<const PropertyClip> slide = clip(kSlide, schema);
    REQUIRE(slide->tracks().size() == 2);
    CHECK(slide->duration() == Approx(2.0F));
    CHECK_FALSE(slide->loops());
    const PropertyTrack& position = slide->tracks()[0];
    CHECK(position.width() == 3);
    CHECK(PropertyClip::sample(position, -1.0F)[0] == Approx(0.0F)); // before the first key
    CHECK(PropertyClip::sample(position, 0.5F)[0] == Approx(2.0F));  // halfway between the first two
    CHECK(PropertyClip::sample(position, 1.5F)[2] == Approx(3.0F));
    CHECK(PropertyClip::sample(position, 9.0F)[2] == Approx(6.0F)); // after the last
    const PropertyTrack& smooth = slide->tracks()[1];
    CHECK(smooth.width() == 1);
    CHECK(PropertyClip::sample(smooth, 1.0F)[0] == Approx(2.0F));

    const std::shared_ptr<const PropertyClip> eased = clip(R"({"version": 1, "tracks": [
        {"target": "Transform.position", "keys": [{"t": 0, "v": [0, 0, 0], "ease": "QuadIn"}, {"t": 1, "v": [8, 0, 0]}]}]})",
                                                           schema);
    CHECK(PropertyClip::sample(eased->tracks()[0], 0.5F)[0] == Approx(2.0F)); // quad in: 0.25 of 8
    CHECK(eased->duration() == Approx(1.0F));                                 // the last key
}

TEST_CASE("AnimationPlayer: a clip writes the fields of its entity and a one-shot ends once",
          "[scene][animation]") {
    Level level;
    const ecs::Entity door = level.scene.spawn();
    level.scene.add<Transform>(door);
    level.scene.add<CameraFollow>(door);
    level.scene.add<AnimationPlayer>(door, AnimationPlayer{.clip = clip(kSlide, level.schema)});
    const Transform& transform = level.scene.world().get<Transform>(door);

    CHECK(level.step(0.5F).empty());
    CHECK(transform.position.x == Approx(2.0F));
    CHECK(transform.position.y == Approx(1.0F));
    CHECK(level.scene.world().get<CameraFollow>(door).smoothTime == Approx(1.5F)); // 0.5 s of 2 s, 1 to 3
    CHECK(level.step(1.0F).empty());
    CHECK(transform.position.z == Approx(3.0F));            // 1.5 s: halfway to z = 6
    const std::vector<ecs::Entity> done = level.step(1.0F); // 2.5 s: past the end
    REQUIRE(done.size() == 1);
    CHECK(done[0] == door);
    CHECK(transform.position.z == Approx(6.0F));
    CHECK_FALSE(level.scene.world().get<AnimationPlayer>(door).playing);
    CHECK(level.step(1.0F).empty()); // finished clips send nothing more
}

TEST_CASE("AnimationPlayer: looping, speed, pause and seek", "[scene][animation]") {
    Level level;
    const std::shared_ptr<const PropertyClip> loop = clip(R"({"version": 1, "loop": true, "tracks": [
        {"target": "Transform.position", "keys": [{"t": 0, "v": [0, 0, 0]}, {"t": 1, "v": [10, 0, 0]}]}]})",
                                                          level.schema);
    CHECK(loop->loops());
    const ecs::Entity bob = level.scene.spawn();
    level.scene.add<Transform>(bob);
    level.scene.add<AnimationPlayer>(bob, AnimationPlayer{.clip = loop, .speed = 2.0F});
    const Transform& transform = level.scene.world().get<Transform>(bob);
    AnimationPlayer& player = level.scene.world().get<AnimationPlayer>(bob);

    CHECK(level.step(0.25F).empty());
    CHECK(transform.position.x == Approx(5.0F)); // 0.5 s of the clip at double speed
    CHECK(level.step(0.5F).empty());             // 1.5 s: wrapped to 0.5
    CHECK(transform.position.x == Approx(5.0F));
    player.pause();
    static_cast<void>(level.step(1.0F));
    CHECK(transform.position.x == Approx(5.0F)); // paused
    player.seek(0.25F);
    static_cast<void>(level.step(0.0F));
    CHECK(transform.position.x == Approx(2.5F)); // a seek shows even while paused
    player.resume();
    player.speed = -1.0F;
    static_cast<void>(level.step(0.1F));
    CHECK(transform.position.x == Approx(1.5F)); // backwards
}

TEST_CASE("AnimationPlayer: a component the entity lacks is skipped, and no context plays nothing",
          "[scene][animation]") {
    Level level;
    const ecs::Entity bare = level.scene.spawn();
    level.scene.add<AnimationPlayer>(bare, AnimationPlayer{.clip = clip(kSlide, level.schema)});
    static_cast<void>(level.step(0.5F)); // no Transform, no CameraFollow: nothing to write, nothing breaks
    CHECK(level.scene.world().get<AnimationPlayer>(bare).time == Approx(0.5F));

    Scene unplugged{"no context"};
    const ecs::Entity entity = unplugged.spawn();
    unplugged.add<Transform>(entity);
    unplugged.add<AnimationPlayer>(entity, AnimationPlayer{.clip = clip(kSlide, level.schema)});
    unplugged.time().advance(0.5F, 0.02F);
    unplugged.run(ecs::Phase::Update);
    CHECK(unplugged.world().get<Transform>(entity).position.x == Approx(0.0F)); // the schema was never given
}

TEST_CASE("parsePropertyClip: a bad clip is refused with the track named", "[scene][animation]") {
    const SceneSchema schema = SceneSchema::builtIn();
    const auto message = [&](std::string_view json) {
        const Result<PropertyClip> parsed = parsePropertyClip(json, schema);
        return parsed ? std::string{} : parsed.error().message;
    };
    const auto one = [](std::string_view track) {
        return R"({"version": 1, "tracks": [)" + std::string(track) + "]}";
    };
    CHECK_FALSE(message("{not json").empty());
    CHECK_FALSE(message(R"({"version": 2, "tracks": [{}]})").empty());
    CHECK_FALSE(message(R"({"version": 1, "tracks": []})").empty());
    CHECK(message(one(R"({"target": "Position", "keys": []})")).find("Component.field") != std::string::npos);
    CHECK(message(one(R"({"target": "Nothing.x", "keys": []})")).find("Nothing") != std::string::npos);
    CHECK(message(one(R"({"target": "Transform.nowhere", "keys": []})")).find("nowhere") !=
          std::string::npos);
    CHECK(message(one(R"({"target": "Parent.entity", "keys": [{"t": 0, "v": 1}]})")).find("f32, Vec2") !=
          std::string::npos); // an entity is not animatable
    CHECK(message(one(R"({"target": "Transform.position", "keys": []})")).find("tracks[0]") !=
          std::string::npos);
    CHECK(message(one(R"({"target": "Transform.position", "keys": [{"t": 0, "v": [1, 2]}]})"))
              .find("3 numbers") != std::string::npos);
    CHECK(
        message(
            one(R"({"target": "Transform.position", "keys": [{"t": 1, "v": [0,0,0]}, {"t": 1, "v": [1,1,1]}]})"))
            .find("keys[1]") != std::string::npos);
    CHECK(message(
              one(R"({"target": "Transform.position", "keys": [{"t": 0, "v": [0,0,0], "ease": "Wobble"}]})"))
              .find("ease") != std::string::npos);
    CHECK_FALSE(message(R"({"version": 1, "duration": 0.5, "tracks": [{"target": "Transform.position",
        "keys": [{"t": 0, "v": [0,0,0]}, {"t": 1, "v": [1,1,1]}]}]})")
                    .empty()); // shorter than the last key
}

// ---- events and clip files (#696) -------------------------------------------------------------------------

#include <teserra/assets/mount_table.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

namespace {

// One Update of `seconds` and the names of the events that went off in it.
std::vector<std::string> events(Level& level, f32 seconds) {
    auto& sent = level.scene.world().resource<ecs::Events<AnimationEvent>>();
    ecs::EventCursor cursor = sent.latest();
    level.scene.time().advance(seconds, 0.02F);
    level.scene.run(ecs::Phase::Update);
    std::vector<std::string> names;
    sent.read(cursor, [&](const AnimationEvent& event) { names.emplace_back(event.name); });
    return names;
}

std::shared_ptr<const PropertyClip> stepClip(const SceneSchema& schema, std::string_view loop) {
    const std::string json = R"({"version": 1, "duration": 1.0, "loop": )" + std::string(loop) +
                             R"(, "tracks": [{"target": "Transform.position", "keys": [
        {"t": 0, "v": [0, 0, 0]}, {"t": 1, "v": [1, 0, 0]}]}],
        "events": [{"t": 0, "name": "start"}, {"t": 0.5, "name": "step"}, {"t": 1, "name": "end"}]})";
    return clip(json, schema);
}

} // namespace

TEST_CASE("AnimationEvent: an event goes off once when the clip passes it", "[scene][animation][events]") {
    Level level;
    const ecs::Entity walker = level.scene.spawn();
    level.scene.add<Transform>(walker);
    level.scene.add<AnimationPlayer>(walker, AnimationPlayer{.clip = stepClip(level.schema, "false")});
    CHECK(events(level, 0.25F) == std::vector<std::string>{"start"}); // the event at time 0, once
    CHECK(events(level, 0.1F).empty());                               // 0.35
    CHECK(events(level, 0.3F) == std::vector<std::string>{"step"});   // 0.65: passed 0.5
    CHECK(events(level, 0.1F).empty());
    CHECK(events(level, 0.5F) == std::vector<std::string>{"end"}); // reached the end: the clip is over
    CHECK(events(level, 0.5F).empty());                            // and sends nothing more
}

TEST_CASE("AnimationEvent: a looping clip fires each pass, also with a long frame and a high speed",
          "[scene][animation][events]") {
    Level level;
    const ecs::Entity walker = level.scene.spawn();
    level.scene.add<Transform>(walker);
    level.scene.add<AnimationPlayer>(walker, AnimationPlayer{.clip = stepClip(level.schema, "true")});
    CHECK(events(level, 0.6F) == (std::vector<std::string>{"start", "step"}));
    // 0.6 to 1.9: the end and start of one loop (the end at 1.0, the start at 1.0 of the next), step at 1.5.
    const std::vector<std::string> across = events(level, 1.3F);
    CHECK(std::count(across.begin(), across.end(), "end") == 1);
    CHECK(std::count(across.begin(), across.end(), "start") == 1);
    CHECK(std::count(across.begin(), across.end(), "step") == 1);

    // Five times the speed over 1 s: five loops, so five of each, and not more.
    level.scene.world().get<AnimationPlayer>(walker).speed = 5.0F;
    const std::vector<std::string> fast = events(level, 1.0F);
    CHECK(std::count(fast.begin(), fast.end(), "step") == 5);
    CHECK(std::count(fast.begin(), fast.end(), "start") == 5);
    CHECK(std::count(fast.begin(), fast.end(), "end") == 5);
}

TEST_CASE("AnimationEvent: playing backwards fires the events it passes, and play() fires the first again",
          "[scene][animation][events]") {
    Level level;
    const ecs::Entity walker = level.scene.spawn();
    level.scene.add<Transform>(walker);
    level.scene.add<AnimationPlayer>(
        walker, AnimationPlayer{.clip = stepClip(level.schema, "false"), .time = 1.0F, .speed = -1.0F});
    AnimationPlayer& player = level.scene.world().get<AnimationPlayer>(walker);
    player.play(); // backwards: from the end
    CHECK(events(level, 0.3F) == std::vector<std::string>{"end"});
    CHECK(events(level, 0.3F) == std::vector<std::string>{"step"});  // passed 0.5 going down (0.4)
    CHECK(events(level, 0.5F) == std::vector<std::string>{"start"}); // reached 0
    player.speed = 1.0F;
    player.play(); // from the start again: the event at time 0 once more
    CHECK(events(level, 0.1F) == std::vector<std::string>{"start"});
}

TEST_CASE("parsePropertyClip: events are sorted, stretch the duration, and a bad one is refused",
          "[scene][animation][events]") {
    const SceneSchema schema = SceneSchema::builtIn();
    const std::shared_ptr<const PropertyClip> made =
        clip(R"({"version": 1, "tracks": [{"target": "Transform.position",
        "keys": [{"t": 0, "v": [0, 0, 0]}]}], "events": [{"t": 2, "name": "late"}, {"t": 0.5, "name": "early"}]})",
             schema);
    REQUIRE(made->events().size() == 2);
    CHECK(made->events()[0].name == "early");
    CHECK(made->duration() == Approx(2.0F)); // an event after the last key keeps the clip going
    const auto refused = [&](std::string_view events) {
        return !parsePropertyClip(R"({"version": 1, "tracks": [{"target": "Transform.position",
            "keys": [{"t": 0, "v": [0, 0, 0]}]}], "events": )" +
                                      std::string(events) + "}",
                                  schema)
                    .has_value();
    };
    CHECK(refused(R"({"t": 1})"));
    CHECK(refused(R"([{"name": "x"}])"));
    CHECK(refused(R"([{"t": -1, "name": "x"}])"));
    CHECK(refused(R"([{"t": 1, "name": ""}])"));
}

TEST_CASE("AnimationPlayer: a clip file is read when it is ready, and again when it changes",
          "[scene][animation][assets]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addTextFile("/game/door.tclip", R"({"version": 1, "tracks": [{"target": "Transform.position",
        "keys": [{"t": 0, "v": [1, 0, 0]}]}]})");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registry.registerLoader<ClipFile>(std::make_unique<ClipFileLoader>());
    const assets::Asset<ClipFile> file = registry.load<ClipFile>("assets://door.tclip");
    REQUIRE(file.isLoaded());

    Level level;
    const ecs::Entity door = level.scene.spawn();
    level.scene.add<Transform>(door);
    level.scene.add<AnimationPlayer>(door, AnimationPlayer{.source = file});
    static_cast<void>(level.step(0.1F));
    CHECK(level.scene.world().get<Transform>(door).position.x == Approx(1.0F)); // read from the file

    files.addTextFile("/game/door.tclip", R"({"version": 1, "tracks": [{"target": "Transform.position",
        "keys": [{"t": 0, "v": [7, 0, 0]}]}]})");
    REQUIRE(registry.reload(file.id()).has_value());
    static_cast<void>(level.step(0.1F));
    CHECK(level.scene.world().get<Transform>(door).position.x ==
          Approx(7.0F)); // the new clip, without a call

    // A file that is JSON but a bad clip leaves the clip that plays.
    files.addTextFile("/game/door.tclip",
                      R"({"version": 1, "tracks": [{"target": "Transform.nowhere", "keys": []}]})");
    REQUIRE(registry.reload(file.id()).has_value());
    static_cast<void>(level.step(0.1F));
    CHECK(level.scene.world().get<Transform>(door).position.x == Approx(7.0F));
    // A file that is not JSON is refused by the loader, and the asset keeps its text.
    files.addTextFile("/game/door.tclip", "{oops");
    CHECK_FALSE(registry.reload(file.id()).has_value());
}

TEST_CASE("AnimationPlayer: a steady frame of looping clips with events and blends allocates nothing",
          "[scene][animation][allocation]") {
    Level level;
    // Names longer than any string keeps inside itself: an event that copied its name would allocate.
    const std::shared_ptr<const PropertyClip> walk = clip(
        R"({"version": 1, "duration": 1.0, "loop": true, "tracks": [{"target": "Transform.position", "keys": [
            {"t": 0, "v": [0, 0, 0]}, {"t": 1, "v": [1, 0, 0]}]}],
            "events": [{"t": 0, "name": "left_foot_on_wooden_planks"},
                       {"t": 0.5, "name": "right_foot_on_wooden_planks"}]})",
        level.schema);
    const std::shared_ptr<const PropertyClip> slide = clip(kSlide, level.schema);
    std::vector<ecs::Entity> walkers;
    for (int i = 0; i < 64; ++i) {
        const ecs::Entity walker = level.scene.spawn();
        level.scene.add<Transform>(walker);
        level.scene.add<CameraFollow>(walker);
        level.scene.add<AnimationPlayer>(walker, AnimationPlayer{.clip = walk});
        walkers.push_back(walker);
    }
    // Each frame passes an event of every walker, and half of them fade into the other clip and back.
    const auto frame = [&](int index) {
        for (usize i = 0; i < walkers.size(); i += 2) {
            AnimationPlayer& player = level.scene.world().get<AnimationPlayer>(walkers[i]);
            player.crossfadeTo(index % 2 == 0 ? slide : walk, 0.2F);
        }
        level.scene.time().advance(0.3F, 0.02F);
        level.scene.run(ecs::Phase::PreUpdate); // a frame: last frame's events make room for this one's
        level.scene.run(ecs::Phase::Update);
    };
    for (int index = 0; index < 8; ++index) {
        frame(index); // the event buffers grow to what a frame sends
    }
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        for (int index = 8; index < 16; ++index) {
            frame(index);
        }
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

TEST_CASE("AnimationEvent: the name is the clip's, and the event keeps the clip alive",
          "[scene][animation][events]") {
    Level level;
    const ecs::Entity walker = level.scene.spawn();
    level.scene.add<Transform>(walker);
    level.scene.add<AnimationPlayer>(walker, AnimationPlayer{.clip = stepClip(level.schema, "false")});
    auto& sent = level.scene.world().resource<ecs::Events<AnimationEvent>>();
    ecs::EventCursor cursor = sent.latest();
    level.scene.time().advance(0.25F, 0.02F);
    level.scene.run(ecs::Phase::Update);
    std::vector<AnimationEvent> kept;
    sent.read(cursor, [&](const AnimationEvent& event) { kept.push_back(event); });
    REQUIRE(kept.size() == 1);
    // The player drops its clip; the event still holds it, so the name is still there.
    level.scene.world().get<AnimationPlayer>(walker).clip = nullptr;
    sent.clear();
    CHECK(kept[0].name == "start");
    CHECK(kept[0].clip != nullptr);
    CHECK(kept[0].entity == walker);
}

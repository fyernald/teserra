// Property animation (#695): a clip animates fields of the components of its entity by name, with keyframes
// and easing, read from JSON and played by an AnimationPlayer.

#include <teserra/scene/property_animation.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

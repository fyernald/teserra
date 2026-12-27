// What a clip file says as data (#1034): read from a clip, changed key by key, and written back to a file
// that reads to the same clip; and the fields of an entity that a clip can animate.

#include <teserra/scene/property_clip_def.hpp>

#include <teserra/scene/name.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr const char* kClip = R"({"version": 1, "duration": 2, "loop": true, "tracks": [
    {"target": "Transform.position", "keys": [{"t": 0, "v": [0, 0, 0], "ease": "QuadOut"}, {"t": 1, "v": [4, 0, 0]}]},
    {"target": "Transform.scale", "keys": [{"t": 0.5, "v": [1, 1, 1]}]}],
    "events": [{"t": 0.25, "name": "step"}]})";

PropertyClipDef read(std::string_view text) {
    const Result<PropertyClip> clip = parsePropertyClip(text, SceneSchema::builtIn());
    REQUIRE(clip.has_value());
    return PropertyClipDef::of(clip.value_or(PropertyClip{}));
}

} // namespace

TEST_CASE("PropertyClipDef: what a clip holds, written to a file that reads to the same clip",
          "[scene][property_animation]") {
    const PropertyClipDef def = read(kClip);
    CHECK(def.duration == 2.0F);
    CHECK(def.loop);
    REQUIRE(def.tracks.size() == 2);
    CHECK(def.tracks[0].target == "Transform.position");
    CHECK(def.tracks[0].width == 3);
    CHECK(def.tracks[0].keys[0].ease == Ease::QuadOut);
    CHECK(def.events.size() == 1);

    const std::string written = writePropertyClip(def);
    const PropertyClipDef again = read(written);
    CHECK(again.tracks == def.tracks);
    CHECK(again.duration == def.duration);
    CHECK(again.loop == def.loop);
    CHECK(again.events.size() == 1);
    CHECK(writePropertyClip(again) == written);
}

TEST_CASE("PropertyClipDef: keys are set in order, replaced at the same time, and moved",
          "[scene][property_animation]") {
    PropertyClipDef def = read(kClip);
    ClipTrackDef& position = def.tracks[0];
    CHECK(setKey(position, PropertyKey{.time = 0.5F, .value = {2, 0, 0, 0}}) == 1U);
    CHECK(position.keys.size() == 3);
    CHECK(setKey(position, PropertyKey{.time = 0.50001F, .value = {3, 0, 0, 0}}) == 1U); // the same time
    CHECK(position.keys.size() == 3);
    CHECK(position.keys[1].value[0] == 3.0F);
    CHECK(setKey(position, PropertyKey{.time = -1.0F}) == 0U); // at 0, in place of the first
    CHECK(position.keys.size() == 3);

    CHECK(moveKey(position, 1, 1.5F) == 2U);
    CHECK(position.keys[2].time == 1.5F);
    CHECK_FALSE(moveKey(position, 0, 1.0F).has_value()); // a key is there
    CHECK_FALSE(moveKey(position, 9, 1.0F).has_value());

    // A key past the duration lengthens the clip in the file.
    setKey(position, PropertyKey{.time = 3.0F});
    CHECK(def.lastTime() == 3.0F);
    CHECK(read(writePropertyClip(def)).duration == 3.0F);
}

TEST_CASE("PropertyClipDef: the fields of an entity a clip can animate, read and written",
          "[scene][property_animation]") {
    const SceneSchema schema = SceneSchema::builtIn();
    ecs::World world;
    const ecs::Entity entity = world.create();
    world.add<Transform>(entity, Transform{.position = {1.0F, 2.0F, 3.0F}});
    world.add<Name>(entity, Name{.value = "Door"});
    const std::vector<std::string> targets = clipTargets(world, schema, entity);
    CHECK(std::ranges::find(targets, "Transform.position") != targets.end());
    CHECK(std::ranges::find(targets, "Name.value") == targets.end()); // text is not animated

    const std::optional<ClipField> found = findClipField(schema, "Transform.position");
    REQUIRE(found.has_value());
    const ClipField field = found.value_or(ClipField{});
    CHECK(field.width == 3);
    CHECK(readClipField(world, schema, entity, field) ==
          std::optional(std::array<f32, 4>{1.0F, 2.0F, 3.0F, 0.0F}));
    writeClipField(world, schema, entity, field, {5.0F, 6.0F, 7.0F, 0.0F});
    CHECK(world.get<Transform>(entity).position == Vec3{5.0F, 6.0F, 7.0F});
    CHECK_FALSE(findClipField(schema, "Name.value").has_value());
    CHECK_FALSE(findClipField(schema, "Missing.field").has_value());
    CHECK_FALSE(findClipField(schema, "Transform").has_value());
}

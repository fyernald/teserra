// Scene files with animation (#866): an AnimationPlayer saves the clip file it plays by path and its clock,
// an Animator the animator file by path and its parameters; the clip and the definition they read and the
// state are what the systems make and are not saved.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/animator.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/scene_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

SceneWriteOptions countingIds(const assets::AssetRegistry* registry) {
    return {.newId = [next = u64{1}]() mutable { return next++; }, .assets = registry};
}

} // namespace

TEST_CASE("The built-in schema has the animation components", "[scene][scene_file][animation]") {
    const SceneSchema schema = SceneSchema::builtIn();
    CHECK(schema.find("AnimationPlayer") != nullptr);
    CHECK(schema.find("Animator") != nullptr);
}

TEST_CASE("An animation player and an animator round trip with their files and parameters",
          "[scene][scene_file][animation]") {
    assets::AssetRegistry registry;
    const assets::Asset<ClipFile> clip =
        registry.load<ClipFile>("game://door.tclip", [] { return Result<ClipFile>(ClipFile{.json = "{}"}); });
    const assets::Asset<AnimatorFile> file = registry.load<AnimatorFile>(
        "game://hero.tanimator", [] { return Result<AnimatorFile>(AnimatorFile{.json = "{}"}); });
    ecs::World world;
    const ecs::Entity door = world.create();
    world.add<AnimationPlayer>(
        door, AnimationPlayer{.source = clip, .time = 0.5F, .speed = 2.0F, .playing = false});
    const ecs::Entity hero = world.create();
    Animator animator{.source = file};
    animator.parameters.set("speed", 3.5F);
    animator.parameters.set("armed", true);
    animator.parameters.set("lives", 3);
    animator.parameters.set("mood", "calm");
    animator.state = 2; // running state
    world.add<Animator>(hero, std::move(animator));
    world.add<AnimationPlayer>(world.create()); // all at rest

    const Result<std::string> saved = writeScene(world, SceneSchema::builtIn(), countingIds(&registry));
    REQUIRE(saved.has_value());
    CHECK(saved->find("\"source\": \"game://door.tclip\"") != std::string::npos);
    CHECK(saved->find("\"source\": \"game://hero.tanimator\"") != std::string::npos);
    CHECK(saved->find("\"state\"") == std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, SceneSchema::builtIn(), *saved, {.assets = &registry});
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    int players = 0;
    int animators = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const AnimationPlayer* back = loaded.tryGet<AnimationPlayer>(entity)) {
            ++players;
            if (!back->source.isNull()) {
                CHECK(back->source.id() == clip.id());
                CHECK(back->time == Approx(0.5F));
                CHECK(back->speed == Approx(2.0F));
                CHECK_FALSE(back->playing);
            } else {
                CHECK(back->speed == 1.0F);
                CHECK(back->playing);
            }
            CHECK(back->clip == nullptr);
        }
        if (const Animator* back = loaded.tryGet<Animator>(entity)) {
            ++animators;
            CHECK(back->source.id() == file.id());
            CHECK(back->def == nullptr);
            CHECK(back->state == kAnyAnimatorState);
            CHECK(back->parameters.getOr<f32>("speed", 0.0F) == Approx(3.5F));
            CHECK(back->parameters.getOr<bool>("armed", false));
            CHECK(back->parameters.getOr<i32>("lives", 0) == 3);
            CHECK(back->parameters.getOr<std::string>("mood", "") == "calm");
        }
    });
    CHECK(players == 2);
    CHECK(animators == 1);
    const Result<std::string> again = writeScene(loaded, SceneSchema::builtIn(), countingIds(&registry));
    REQUIRE(again.has_value());
    CHECK(*again == *saved);
}

TEST_CASE("An animator parameter that is not a value is skipped and counted",
          "[scene][scene_file][animation]") {
    const std::string text = R"({"version": 1, "entities": [{"id": "1", "components": {
        "Animator": {"parameters": {"speed": 2.5, "nested": {"a": 1}}}}}]})";
    ecs::World world;
    const Result<SceneLoad> load = readScene(world, SceneSchema::builtIn(), text);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 1);
}

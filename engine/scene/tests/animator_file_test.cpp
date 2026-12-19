// Animators from JSON (part of #589): a file names its clips, states and transitions, reads into the same
// AnimatorDef as code builds, drives a character, and is refused with the part of the file that is wrong.

#include <teserra/scene/animator_file.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <variant>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// A clip that holds the x of the position at `x`.
std::shared_ptr<const PropertyClip> holdAt(const SceneSchema& schema, f32 x, bool loop) {
    const std::string json = std::format(
        R"({{"version": 1, "duration": 0.5, "loop": {}, "tracks": [{{"target": "Transform.position",
            "keys": [{{"t": 0, "v": [{}, 0, 0]}}]}}]}})",
        loop ? "true" : "false", x);
    Result<PropertyClip> parsed = parsePropertyClip(json, schema);
    REQUIRE(parsed.has_value());
    return std::make_shared<PropertyClip>(std::move(*parsed));
}

constexpr std::string_view kHero = R"({"version": 1,
    "states": [{"name": "idle", "clip": "idle"},
               {"name": "run", "clip": "run", "speed": 1.5},
               {"name": "attack", "clip": "attack"}],
    "transitions": [
        {"from": "idle", "to": "run", "blendSeconds": 0.15,
         "when": [{"var": "speed", "op": ">", "value": 0.1}]},
        {"from": "run", "to": "idle", "when": [{"var": "speed", "op": "<=", "value": 0.1}]},
        {"from": "*", "to": "attack",
         "when": [{"var": "attack", "op": "==", "value": true, "consume": true}]},
        {"from": "attack", "to": "idle", "waitForEnd": true, "blendSeconds": 0.1}]})";

struct Clips {
    SceneSchema schema = SceneSchema::builtIn();
    AnimatorClips clips{{"idle", holdAt(schema, 1.0F, true)},
                        {"run", holdAt(schema, 2.0F, true)},
                        {"attack", holdAt(schema, 10.0F, false)}};
};

// The error of reading `json`, or "" when it reads.
std::string errorOf(std::string_view json) {
    const Clips made;
    const Result<AnimatorDef> def = parseAnimatorDef(json, made.clips);
    return def ? std::string{} : def.error().message;
}

bool says(std::string_view json, std::string_view part) {
    const std::string message = errorOf(json);
    INFO(message);
    return message.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("parseAnimatorDef: states, clips, speeds and transitions read as code would build them",
          "[scene][animator]") {
    const Clips made;
    const Result<AnimatorDef> def = parseAnimatorDef(kHero, made.clips);
    REQUIRE(def.has_value());
    REQUIRE(def->stateCount() == 3);
    CHECK(def->states()[0].name == "idle");
    CHECK(def->states()[0].clip == made.clips.at("idle"));
    CHECK(def->states()[0].speed == 1.0F);
    CHECK(def->states()[1].clip == made.clips.at("run"));
    CHECK(def->states()[1].speed == 1.5F);
    CHECK(def->find("attack") == 2);

    const auto& transitions = def->transitions();
    REQUIRE(transitions.size() == 4);
    CHECK(transitions[0].from == 0);
    CHECK(transitions[0].to == 1);
    REQUIRE(transitions[0].conditions.size() == 1);
    CHECK(transitions[0].conditions[0].parameter == "speed");
    CHECK(transitions[0].conditions[0].op == CompareOp::Greater);
    CHECK(std::get<f32>(transitions[0].conditions[0].value) == Approx(0.1F));
    CHECK_FALSE(transitions[0].conditions[0].consume);
    CHECK(transitions[0].options.blendSeconds == Approx(0.15F));
    CHECK_FALSE(transitions[0].options.waitForEnd);

    CHECK(transitions[2].from == kAnyAnimatorState);
    CHECK(transitions[2].to == 2);
    REQUIRE(transitions[2].conditions.size() == 1);
    CHECK(std::get<bool>(transitions[2].conditions[0].value));
    CHECK(transitions[2].conditions[0].consume);

    CHECK(transitions[3].conditions.empty()); // no "when": always holds
    CHECK(transitions[3].options.waitForEnd);
    CHECK(transitions[3].options.blendSeconds == Approx(0.1F));
}

TEST_CASE("parseAnimatorDef: an animator read from a file runs a character", "[scene][animator]") {
    Clips made;
    const Result<AnimatorDef> def = parseAnimatorDef(kHero, made.clips);
    REQUIRE(def.has_value());
    Scene scene("hero");
    scene.world().resource<AnimationContext>().schema = &made.schema;
    const ecs::Entity hero = scene.spawn();
    scene.add<Transform>(hero);
    scene.add<AnimationPlayer>(hero);
    scene.add<Animator>(hero, Animator{.def = std::make_shared<AnimatorDef>(*def)});
    const auto step = [&](f32 seconds) {
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
    };
    const auto animator = [&]() -> Animator& { return scene.world().get<Animator>(hero); };
    const auto x = [&] { return scene.world().get<Transform>(hero).position.x; };

    step(0.1F);
    CHECK(animator().stateName() == "idle");
    CHECK(x() == Approx(1.0F));

    animator().parameters.set("speed", 3.0F);
    step(0.1F);
    CHECK(animator().stateName() == "run");
    step(0.2F); // past the blend
    CHECK(x() == Approx(2.0F));

    animator().parameters.set("attack", true);
    step(0.1F);
    CHECK(animator().stateName() == "attack");
    CHECK_FALSE(animator().parameters.getOr<bool>("attack", true)); // the trigger is used up
    CHECK(x() == Approx(10.0F));
    step(0.5F);  // the one-shot attack ends ...
    step(0.02F); // ... and the animator returns to idle
    CHECK(animator().stateName() == "idle");
}

TEST_CASE("parseAnimatorDef: a bad file is refused with the part that is wrong", "[scene][animator]") {
    CHECK(says("not json", "is JSON"));
    CHECK(says(R"({"version": 2, "states": [{"name": "idle", "clip": "idle"}]})", "\"version\" 1"));
    CHECK(says(R"({"version": 1, "states": []})", "a list of \"states\""));
    CHECK(says(R"({"version": 1, "states": [{"clip": "idle"}]})", "states[0]: a state has a \"name\""));
    CHECK(says(R"({"version": 1, "states": [{"name": "*", "clip": "idle"}]})", "states[0]"));
    CHECK(says(
        R"({"version": 1, "states": [{"name": "idle", "clip": "idle"}, {"name": "idle", "clip": "run"}]})",
        "states[1]: there are two states called 'idle'"));
    CHECK(says(R"({"version": 1, "states": [{"name": "idle", "clip": "swim"}]})",
               "states[0]: \"clip\" names no clip ('swim')"));
    CHECK(says(R"({"version": 1, "states": [{"name": "idle"}]})",
               "states[0]: a state names a \"clip\" or a \"skeletalClip\""));
    CHECK(says(R"({"version": 1, "states": [{"name": "idle", "skeletalClip": "wave"}]})",
               "states[0]: \"skeletalClip\" names no clip ('wave')"));
    CHECK(says(R"({"version": 1, "states": [{"name": "idle", "clip": "idle", "speed": "fast"}]})",
               "states[0]: \"speed\" is a number"));
    CHECK(says(R"({"version": 1, "states": [{"name": "idle", "clip": "idle"}], "transitions": {}})",
               "\"transitions\" is a list"));

    const auto withTransition = [](std::string_view transition) {
        return std::format(R"({{"version": 1, "states": [{{"name": "idle", "clip": "idle"}},
            {{"name": "run", "clip": "run"}}], "transitions": [{{"from": "idle", "to": "run"}}, {}]}})",
                           transition);
    };
    CHECK(says(withTransition(R"({"from": "swim", "to": "run"})"),
               "transitions[1].from: \"swim\" is not a state"));
    CHECK(says(withTransition(R"({"from": "idle", "to": "*"})"), "transitions[1].to: \"*\" is not a state"));
    CHECK(says(withTransition(R"({"from": "idle", "to": "run", "when": {}})"), "\"when\" is a list"));
    const auto withCondition = [&](std::string_view condition) {
        return withTransition(std::format(R"({{"from": "idle", "to": "run", "when": [{}]}})", condition));
    };
    CHECK(says(withCondition(R"({"var": "speed", "op": "~", "value": 1})"),
               "transitions[1].when[0]: a condition has a \"var\""));
    CHECK(says(withCondition(R"({"var": "go", "op": "==", "value": 1, "consume": true})"),
               "transitions[1].when[0]: a consumed condition"));
    CHECK(says(withCondition(R"({"var": "go", "op": "==", "value": true, "consume": 1})"),
               "\"consume\" is a boolean"));
    CHECK(says(withTransition(R"({"from": "idle", "to": "run", "blendSeconds": -1})"),
               "transitions[1]: \"blendSeconds\" is 0 or more"));
    CHECK(says(withTransition(R"({"from": "idle", "to": "run", "waitForEnd": "yes"})"),
               "transitions[1]: \"waitForEnd\" is a boolean"));
    CHECK(errorOf(withTransition(R"({"from": "*", "to": "idle"})")).empty());
}

TEST_CASE("parseAnimatorDef: a state names a skeletal clip, alone or with a property clip",
          "[scene][animator]") {
    assets::GltfModel model;
    model.joints.resize(1);
    assets::GltfAnimation wave;
    wave.name = "wave";
    model.animations = {wave};
    assets::AssetRegistry registry;
    const assets::Asset<assets::GltfModel> arm =
        registry.load<assets::GltfModel>("game://arm", [&] { return Result<assets::GltfModel>(model); });
    const auto waving = std::make_shared<const SkeletalClip>(*SkeletalClip::make(arm, "wave"));
    const Clips made;
    const SkeletalClips skeletal{{"wave", waving}};

    const Result<AnimatorDef> def = parseAnimatorDef(
        R"({"version": 1, "states": [{"name": "wave", "skeletalClip": "wave"},
            {"name": "both", "clip": "idle", "skeletalClip": "wave", "speed": 2}]})",
        made.clips, skeletal);
    REQUIRE(def.has_value());
    REQUIRE(def->stateCount() == 2);
    CHECK(def->states()[0].clip == nullptr);
    CHECK(def->states()[0].skeletalClip == waving);
    CHECK(def->states()[1].clip == made.clips.at("idle"));
    CHECK(def->states()[1].skeletalClip == waving);
    CHECK(def->states()[1].speed == 2.0F);
}

TEST_CASE("Animator: a file is read when it is ready and again when it changes, keeping the state",
          "[scene][animator][assets]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addTextFile("/game/hero.tanimator", std::string(kHero));
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registry.registerLoader<AnimatorFile>(std::make_unique<AnimatorFileLoader>());
    const assets::Asset<AnimatorFile> file = registry.load<AnimatorFile>("assets://hero.tanimator");
    REQUIRE(file.isLoaded());

    Clips made;
    Scene scene("hero");
    scene.world().resource<AnimationContext>().schema = &made.schema;
    scene.world().resource<AnimatorContext>().clips = &made.clips;
    const ecs::Entity hero = scene.spawn();
    scene.add<Transform>(hero);
    scene.add<AnimationPlayer>(hero);
    scene.add<Animator>(hero, Animator{.source = file});
    const auto step = [&](f32 seconds) {
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
    };
    const auto animator = [&]() -> Animator& { return scene.world().get<Animator>(hero); };
    const auto x = [&] { return scene.world().get<Transform>(hero).position.x; };

    // The definition comes from the file.
    step(0.1F);
    REQUIRE(animator().def != nullptr);
    CHECK(animator().def->stateCount() == 3);
    CHECK(animator().stateName() == "idle");
    CHECK(x() == Approx(1.0F));
    animator().parameters.set("speed", 3.0F);
    step(0.3F);
    CHECK(animator().stateName() == "run");
    CHECK(x() == Approx(2.0F));
    const std::shared_ptr<const AnimatorDef> first = animator().def;

    // The file changes: `run` plays the idle clip now. The animator stays in `run` and plays the new clip.
    const auto withRunClip = [](std::string_view name) {
        std::string text(kHero);
        constexpr std::string_view kOld = R"("clip": "run")";
        text.replace(text.find(kOld), kOld.size(), std::format(R"("clip": "{}")", name));
        return text;
    };
    const std::string changed = withRunClip("idle");
    files.addTextFile("/game/hero.tanimator", changed);
    REQUIRE(registry.reload(file.id()).has_value());
    step(0.02F);
    CHECK(animator().def != first);
    CHECK(animator().stateName() == "run");
    CHECK(x() == Approx(1.0F));

    // Without a change of the file, nothing is read again.
    const std::shared_ptr<const AnimatorDef> second = animator().def;
    step(0.1F);
    CHECK(animator().def == second);

    // A file with a clip it does not know is logged and leaves the definition that plays.
    files.addTextFile("/game/hero.tanimator", withRunClip("nope"));
    REQUIRE(registry.reload(file.id()).has_value());
    step(0.02F);
    CHECK(animator().def == second);
    CHECK(animator().stateName() == "run");

    // A file that is not JSON is refused by the loader, and the asset keeps its text.
    files.addTextFile("/game/hero.tanimator", "{oops");
    CHECK_FALSE(registry.reload(file.id()).has_value());

    // A file without the state the animator is in sends it to the first state.
    files.addTextFile("/game/hero.tanimator",
                      R"({"version": 1, "states": [{"name": "rest", "clip": "attack"}]})");
    REQUIRE(registry.reload(file.id()).has_value());
    step(0.02F);
    CHECK(animator().def->stateCount() == 1);
    CHECK(animator().stateName() == "rest");
    CHECK(x() == Approx(10.0F));
}

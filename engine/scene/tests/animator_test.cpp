// Animation state machines (#697): states that play clips, transitions on parameters with a blend between
// them, a trigger that is used up, an attack that returns to idle when it ends, and frame events on the way.

#include <teserra/scene/animator.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// A clip that holds the x of the position at `x`, with a hit event at 0.2 s.
std::shared_ptr<const PropertyClip> holdAt(const SceneSchema& schema, f32 x, bool loop, f32 duration = 1.0F) {
    const std::string json = std::format(
        R"({{"version": 1, "duration": {}, "loop": {}, "tracks": [{{"target": "Transform.position",
            "keys": [{{"t": 0, "v": [{}, 0, 0]}}]}}], "events": [{{"t": 0.2, "name": "hit"}}]}})",
        duration, loop ? "true" : "false", x);
    Result<PropertyClip> parsed = parsePropertyClip(json, schema);
    REQUIRE(parsed.has_value());
    return std::make_shared<PropertyClip>(std::move(*parsed));
}

struct Hero {
    Hero() {
        scene.world().resource<AnimationContext>().schema = &schema;
        auto made = std::make_shared<AnimatorDef>();
        const u32 idle = made->addState("idle", holdAt(schema, 1.0F, true));
        const u32 run = made->addState("run", holdAt(schema, 2.0F, true), 2.0F);
        const u32 attack = made->addState("attack", holdAt(schema, 10.0F, false, 0.5F));
        made->addTransition(idle, run, {{"speed", CompareOp::Greater, 0.1F}}, {.blendSeconds = 0.2F});
        made->addTransition(run, idle, {{"speed", CompareOp::AtMost, 0.1F}}, {.blendSeconds = 0.2F});
        made->addTransition(kAnyAnimatorState, attack, {{"attack", CompareOp::Equal, true, true}});
        made->addTransition(attack, idle, {}, {.waitForEnd = true});
        def = made;
        entity = scene.spawn();
        scene.add<Transform>(entity);
        scene.add<AnimationPlayer>(entity);
        scene.add<Animator>(entity, Animator{.def = def});
    }

    Animator& animator() { return scene.world().get<Animator>(entity); }
    AnimationPlayer& player() { return scene.world().get<AnimationPlayer>(entity); }
    f32 x() { return scene.world().get<Transform>(entity).position.x; }

    // One Update; the names of the animation events and the state changes (from, to) of it.
    void step(f32 seconds, std::vector<std::string>* names = nullptr,
              std::vector<std::pair<u32, u32>>* changes = nullptr) {
        auto& sent = scene.world().resource<ecs::Events<AnimationEvent>>();
        auto& moved = scene.world().resource<ecs::Events<AnimatorStateChanged>>();
        ecs::EventCursor first = sent.latest();
        ecs::EventCursor second = moved.latest();
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
        if (names != nullptr) {
            sent.read(first, [&](const AnimationEvent& event) { names->emplace_back(event.name); });
        }
        if (changes != nullptr) {
            moved.read(second, [&](const AnimatorStateChanged& change) {
                changes->emplace_back(change.from, change.to);
            });
        }
    }

    SceneSchema schema = SceneSchema::builtIn();
    Scene scene{"hero"};
    std::shared_ptr<const AnimatorDef> def;
    ecs::Entity entity;
};

} // namespace

TEST_CASE("AnimatorDef: states are numbered in order and found by name", "[scene][animator]") {
    Hero hero;
    CHECK(hero.def->stateCount() == 3);
    CHECK(hero.def->find("run") == 1);
    CHECK(hero.def->find("fly") == kAnyAnimatorState);
    CHECK(hero.def->transitions().size() == 4);
}

TEST_CASE("AnimatorDef: a state can play no clip", "[scene][animator]") {
    AnimatorDef def;
    const u32 waiting = def.addState("waiting", nullptr);
    CHECK(def.states()[waiting].clip == nullptr);
    CHECK(def.states()[waiting].skeletalClip == nullptr);
}

TEST_CASE("Animator: the first state plays, and a parameter moves it to another with a blend",
          "[scene][animator]") {
    Hero hero;
    std::vector<std::pair<u32, u32>> changes;
    hero.step(0.1F, nullptr, &changes);
    CHECK(changes == std::vector<std::pair<u32, u32>>{{kAnyAnimatorState, 0}});
    CHECK(hero.animator().stateName() == "idle");
    CHECK(hero.x() == Approx(1.0F));

    hero.animator().parameters.set("speed", 3.0F);
    changes.clear();
    hero.step(0.1F, nullptr, &changes);
    CHECK(changes == std::vector<std::pair<u32, u32>>{{0, 1}});
    CHECK(hero.animator().stateName() == "run");
    CHECK(hero.player().speed == Approx(2.0F)); // the state's own speed
    // Halfway through the 0.2 s blend (0.1 s in): between idle (1) and run (2).
    CHECK(hero.x() > 1.0F);
    CHECK(hero.x() < 2.0F);
    hero.step(0.2F);
    CHECK(hero.x() == Approx(2.0F)); // the blend is over: run alone
    CHECK(hero.player().blendFrom == nullptr);

    hero.animator().parameters.set("speed", 0.0F);
    hero.step(0.1F);
    CHECK(hero.animator().stateName() == "idle");
}

TEST_CASE(
    "Animator: a trigger starts the attack from any state and is used up, and the attack ends back in idle",
    "[scene][animator]") {
    Hero hero;
    hero.step(0.1F);
    hero.animator().parameters.set("speed", 3.0F);
    hero.step(0.5F);
    CHECK(hero.animator().stateName() == "run");

    hero.animator().parameters.set("attack", true);
    std::vector<std::pair<u32, u32>> changes;
    std::vector<std::string> names;
    hero.step(0.1F, &names, &changes);
    CHECK(changes == std::vector<std::pair<u32, u32>>{{1, 2}}); // from run, at once (no blend asked)
    CHECK(hero.animator().stateName() == "attack");
    CHECK_FALSE(hero.animator().parameters.getOr<bool>("attack", true)); // used up
    CHECK(hero.x() == Approx(10.0F));
    CHECK(names.empty()); // 0.1 s of 0.2

    changes.clear();
    names.clear();
    hero.step(0.2F, &names, &changes); // 0.3 s: the hit at 0.2 went off, once
    CHECK(names == std::vector<std::string>{"hit"});
    CHECK(changes.empty()); // the attack is not over: waitForEnd
    hero.step(0.1F, &names, &changes);
    CHECK(changes.empty());
    hero.step(0.3F, nullptr, &changes); // 0.7 s: the one-shot attack of 0.5 s ends in this frame ...
    CHECK(changes.empty());
    hero.step(0.02F, nullptr, &changes); // ... and the animator sees it ended in the next, so back to idle
    CHECK(changes == std::vector<std::pair<u32, u32>>{{2, 0}});
    CHECK(hero.animator().stateName() == "idle");

    // The player is still running by the parameters, so the animator goes on to run; and the trigger has to
    // be set again to attack again.
    hero.step(0.1F);
    CHECK(hero.animator().stateName() == "run");
    CHECK_FALSE(hero.animator().parameters.getOr<bool>("attack", true));
}

TEST_CASE("Animator: an animator without a definition or a player does nothing", "[scene][animator]") {
    Hero hero;
    const ecs::Entity bare = hero.scene.spawn();
    hero.scene.add<Animator>(bare);
    hero.scene.add<AnimationPlayer>(bare);
    const ecs::Entity noPlayer = hero.scene.spawn();
    hero.scene.add<Animator>(noPlayer, Animator{.def = hero.def});
    hero.step(0.1F);
    CHECK(hero.scene.world().get<Animator>(bare).state == kAnyAnimatorState);
    CHECK(hero.scene.world().get<Animator>(noPlayer).state == kAnyAnimatorState);
}

TEST_CASE("AnimationPlayer: crossfadeTo mixes the new clip over the old one, and 0 seconds switches at once",
          "[scene][animator]") {
    Hero hero;
    AnimationPlayer& player = hero.player();
    player.clip = holdAt(hero.schema, 1.0F, true);
    hero.step(0.1F);
    CHECK(hero.x() == Approx(1.0F));
    player.crossfadeTo(holdAt(hero.schema, 5.0F, true), 0.4F);
    hero.step(0.1F); // a quarter of the way
    CHECK(hero.x() == Approx(2.0F));
    hero.step(0.2F); // three quarters
    CHECK(hero.x() == Approx(4.0F));
    hero.step(0.2F); // done
    CHECK(hero.x() == Approx(5.0F));
    player.crossfadeTo(holdAt(hero.schema, 9.0F, true), 0.0F);
    hero.step(0.0F);
    CHECK(hero.x() == Approx(9.0F));
}

namespace {

// A model with one joint, an arm: "point" holds it at 90 degrees, "wave" turns it from 0 to 90 over a second.
assets::GltfModel arm() {
    const auto turned = [](f32 degrees) {
        const Quat rotation = math::angleAxis(math::radians(degrees), Vec3(0.0F, 0.0F, 1.0F));
        return Vec4(rotation.x, rotation.y, rotation.z, rotation.w);
    };
    assets::GltfModel model;
    assets::GltfJoint joint;
    joint.name = "arm";
    model.joints = {joint};
    assets::GltfChannel held;
    held.joint = 0;
    held.path = assets::GltfChannelPath::Rotation;
    held.times = {0.0F};
    held.values = {turned(90.0F)};
    assets::GltfAnimation point;
    point.name = "point";
    point.duration = 1.0F;
    point.channels = {held};
    assets::GltfChannel turning = held;
    turning.times = {0.0F, 1.0F};
    turning.values = {turned(0.0F), turned(90.0F)};
    assets::GltfAnimation wave;
    wave.name = "wave";
    wave.duration = 1.0F;
    wave.channels = {turning};
    wave.events = {{.time = 0.5F, .name = "wave"}};
    model.animations = {point, wave};
    return model;
}

// The registry of the model, a base so that it outlives the scene and the clips that hold the model.
struct ArmModel {
    assets::AssetRegistry registry;
};

// A hero whose idle points (skeleton) and holds x at 1 (property clip), and who waves once on a trigger, a
// state with only a skeletal clip, then returns to idle when the wave ends.
struct Waver : ArmModel, Hero {
    Waver() {
        model =
            registry.load<assets::GltfModel>("game://arm", [] { return Result<assets::GltfModel>(arm()); });
        auto made = std::make_shared<AnimatorDef>();
        const u32 idle = made->addState("idle", holdAt(schema, 1.0F, true),
                                        std::make_shared<SkeletalClip>(*SkeletalClip::make(model, "point")));
        const u32 waving =
            made->addState("wave", std::make_shared<SkeletalClip>(*SkeletalClip::make(model, "wave", false)));
        made->addTransition(idle, waving, {{"wave", CompareOp::Equal, true, true}}, {.blendSeconds = 0.2F});
        made->addTransition(waving, idle, {}, {.waitForEnd = true});
        def = made;
        scene.add<Skeleton>(entity, Skeleton{.model = model});
        scene.add<SkeletalPlayer>(entity);
        animator() = Animator{.def = def};
    }

    SkeletalPlayer& skeletal() { return scene.world().get<SkeletalPlayer>(entity); }
    f32 armDegrees() {
        scene.run(ecs::Phase::PostUpdate);
        const Vec3 along = scene.world().get<Skeleton>(entity).pose[0].rotation * Vec3(1.0F, 0.0F, 0.0F);
        return math::degrees(std::atan2(along.y, along.x));
    }

    assets::Asset<assets::GltfModel> model;
};

} // namespace

TEST_CASE("Animator: states play skeletal clips, alone or with a property clip, and blend their poses",
          "[scene][animator]") {
    Waver hero;
    hero.step(0.1F);
    CHECK(hero.animator().stateName() == "idle");
    CHECK(hero.x() == Approx(1.0F));                        // the property clip
    CHECK(hero.armDegrees() == Approx(90.0F).margin(1e-3)); // and the skeletal one, together

    hero.animator().parameters.set("wave", true);
    std::vector<std::string> names;
    hero.step(0.1F, &names);
    CHECK(hero.animator().stateName() == "wave");
    // Halfway through the 0.2 s fade from point (90) into wave (at 0.1 s: 9 degrees).
    CHECK(hero.armDegrees() == Approx(49.5F).margin(1e-3));
    // The wave has no property clip: the property player stops, and the x it wrote last stays.
    CHECK(hero.player().clip == nullptr);
    CHECK(hero.x() == Approx(1.0F));
    CHECK(hero.skeletal().clip == hero.def->states()[1].skeletalClip);

    hero.step(0.5F, &names);
    CHECK(names == std::vector<std::string>{"wave"}); // the skeletal clip's event, as any clip's
    CHECK(hero.animator().stateName() == "wave");     // still waving: 0.6 s of 1

    hero.step(0.5F); // the wave ends in this frame; the animator sees it in the next
    CHECK(hero.armDegrees() == Approx(90.0F).margin(1e-3));
    hero.step(0.1F);
    CHECK(hero.animator().stateName() == "idle");
    CHECK(hero.player().clip == hero.def->states()[0].clip); // both clips start again
    CHECK(hero.skeletal().clip == hero.def->states()[0].skeletalClip);
}

TEST_CASE("Animator: an entity with only a SkeletalPlayer is driven, and one with no player is left alone",
          "[scene][animator]") {
    Waver hero;
    hero.scene.world().remove<AnimationPlayer>(hero.entity);
    hero.step(0.1F);
    CHECK(hero.animator().stateName() == "idle");
    CHECK(hero.armDegrees() == Approx(90.0F).margin(1e-3));

    hero.scene.world().remove<SkeletalPlayer>(hero.entity);
    hero.animator() = Animator{.def = hero.def};
    hero.step(0.1F);
    CHECK(hero.animator().state == kAnyAnimatorState);
}

TEST_CASE("Animator: a steady frame of state changes, blends, triggers and events allocates nothing",
          "[scene][animator][allocation]") {
    Hero hero;
    // More heroes on the same definition, so a frame moves many animators.
    for (int i = 0; i < 31; ++i) {
        const ecs::Entity other = hero.scene.spawn();
        hero.scene.add<Transform>(other);
        hero.scene.add<AnimationPlayer>(other);
        hero.scene.add<Animator>(other, Animator{.def = hero.def});
    }
    // A frame: last frame's events make room for this one's, then the animators and the players run.
    const auto tick = [&](f32 seconds) {
        hero.scene.time().advance(seconds, 0.02F);
        hero.scene.run(ecs::Phase::PreUpdate);
        hero.scene.run(ecs::Phase::Update);
    };
    // A round: run, stop, attack (its hit event and its end back in idle).
    const auto round = [&] {
        for (auto [entity, animator] : hero.scene.world().view<Animator>()) {
            animator.parameters.set("speed", 3.0F);
        }
        tick(0.1F);
        tick(0.3F);
        for (auto [entity, animator] : hero.scene.world().view<Animator>()) {
            animator.parameters.set("speed", 0.0F);
            animator.parameters.set("attack", true);
        }
        tick(0.1F);
        tick(0.3F);
        tick(0.3F);
        tick(0.02F);
    };
    round();
    round();
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        round();
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(hero.animator().stateName() == "idle");
}

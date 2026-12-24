// Skeletons (ADR-0038, part of #589): the joints of a glTF model posed from their local transforms, and
// skeletal clips sampled into a pose.

#include <teserra/scene/skeleton.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kEpsilon = 1e-5F;
constexpr Vec3 kZ{0.0F, 0.0F, 1.0F};

void checkNear(const Vec3& actual, const Vec3& expected) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, kEpsilon));
    CHECK_THAT(actual.y, WithinAbs(expected.y, kEpsilon));
    CHECK_THAT(actual.z, WithinAbs(expected.z, kEpsilon));
}

Vec3 transformed(const Mat4& matrix, const Vec3& point) {
    const Vec4 moved = matrix * Vec4(point, 1.0F);
    return {moved.x, moved.y, moved.z};
}

Quat turn(f32 degrees) {
    return math::angleAxis(math::radians(degrees), kZ);
}

// glTF's x, y, z, w order for a rotation key.
Vec4 key(const Quat& rotation) {
    return {rotation.x, rotation.y, rotation.z, rotation.w};
}

// A body under an armature that lifts it by 1, an arm 2 to the right of the body and a hat 1 above it. "wave"
// turns the arm from 0 to 90 degrees over a second and moves the body right by 1 in a step at 0.5 s; the hat
// has no keys.
assets::GltfModel waving() {
    assets::GltfModel model;
    assets::GltfJoint body;
    body.name = "body";
    body.parentOffset = math::compose({0.0F, 1.0F, 0.0F}, Quat{1.0F, 0.0F, 0.0F, 0.0F}, Vec3(1.0F));
    assets::GltfJoint arm;
    arm.name = "arm";
    arm.parent = 0;
    arm.translation = {2.0F, 0.0F, 0.0F};
    assets::GltfJoint hat;
    hat.name = "hat";
    hat.parent = 0;
    hat.translation = {0.0F, 1.0F, 0.0F};
    hat.scale = {2.0F, 2.0F, 2.0F};
    model.joints = {body, arm, hat};

    assets::GltfAnimation wave;
    wave.name = "wave";
    wave.duration = 1.0F;
    assets::GltfChannel rotation;
    rotation.joint = 1;
    rotation.path = assets::GltfChannelPath::Rotation;
    rotation.times = {0.0F, 1.0F};
    rotation.values = {key(turn(0.0F)), key(turn(90.0F))};
    assets::GltfChannel step;
    step.joint = 0;
    step.path = assets::GltfChannelPath::Translation;
    step.interpolation = assets::GltfInterpolation::Step;
    step.times = {0.0F, 0.5F};
    step.values = {Vec4(0.0F), Vec4(1.0F, 0.0F, 0.0F, 0.0F)};
    wave.channels = {rotation, step};
    wave.events = {{.time = 0.25F, .name = "footstep"}};
    // "point" holds the arm at 90 degrees.
    assets::GltfAnimation point;
    point.name = "point";
    point.duration = 1.0F;
    assets::GltfChannel held;
    held.joint = 1;
    held.path = assets::GltfChannelPath::Rotation;
    held.times = {0.0F};
    held.values = {key(turn(90.0F))};
    point.channels = {held};
    model.animations = {wave, point};
    return model;
}

struct Models {
    assets::Asset<assets::GltfModel> load(const std::string& path, assets::GltfModel model) {
        return registry.load<assets::GltfModel>(path,
                                                [&] { return Result<assets::GltfModel>(std::move(model)); });
    }

    assets::AssetRegistry registry;
};

// Where the tip of the arm (one unit along the arm from its joint) is in the model's space.
Vec3 armTip(std::span<const Mat4> joints) {
    return transformed(joints[1], {1.0F, 0.0F, 0.0F});
}

} // namespace

TEST_CASE("Skeleton: joints are posed from their parents, the nodes between and their own pose",
          "[scene][skeleton]") {
    const assets::GltfModel model = waving();
    std::vector<JointPose> pose(3);
    std::vector<Mat4> joints(3);
    restPose(model, pose);
    checkNear(pose[1].translation, {2.0F, 0.0F, 0.0F});
    checkNear(pose[2].scale, {2.0F, 2.0F, 2.0F});

    poseJoints(model, pose, joints);
    checkNear(transformed(joints[0], Vec3(0.0F)), {0.0F, 1.0F, 0.0F}); // lifted by the armature
    checkNear(transformed(joints[1], Vec3(0.0F)), {2.0F, 1.0F, 0.0F});
    checkNear(armTip(joints), {3.0F, 1.0F, 0.0F});
    checkNear(transformed(joints[2], {1.0F, 0.0F, 0.0F}), {2.0F, 2.0F, 0.0F}); // the hat's own scale

    // Turning the body turns its children with it.
    pose[0].rotation = turn(90.0F);
    poseJoints(model, pose, joints);
    checkNear(transformed(joints[1], Vec3(0.0F)), {0.0F, 3.0F, 0.0F});
    checkNear(armTip(joints), {0.0F, 4.0F, 0.0F});
}

TEST_CASE("SkeletalClip: made from a ready model's animation, with its events", "[scene][skeleton]") {
    Models models;
    const assets::Asset<assets::GltfModel> hero = models.load("game://hero", waving());

    const Result<SkeletalClip> wave = SkeletalClip::make(hero, "wave", false);
    REQUIRE(wave.has_value());
    CHECK(wave->name() == "wave");
    CHECK(wave->duration() == 1.0F);
    CHECK_FALSE(wave->loops());
    REQUIRE(wave->events().size() == 1);
    CHECK(wave->events()[0].name == "footstep");
    CHECK(wave->events()[0].time == 0.25F);
    CHECK(SkeletalClip::make(hero, "wave")->loops());

    const Result<SkeletalClip> missing = SkeletalClip::make(hero, "jump");
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == ErrorCode::NotFound);
    CHECK(missing.error().message.find("jump") != std::string::npos);

    const Result<SkeletalClip> unready = SkeletalClip::make({}, "wave");
    REQUIRE_FALSE(unready.has_value());
    CHECK(unready.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("SkeletalClip: keys are sampled between, before and after, linearly, spherically or in steps",
          "[scene][skeleton]") {
    Models models;
    const assets::Asset<assets::GltfModel> hero = models.load("game://hero", waving());
    const SkeletalClip wave = *SkeletalClip::make(hero, "wave", false);
    const assets::GltfModel& model = hero.get();
    std::vector<JointPose> pose(3);
    std::vector<Mat4> joints(3);
    const auto tipAt = [&](f32 time) {
        wave.sample(time, pose);
        poseJoints(model, pose, joints);
        return armTip(joints);
    };

    // A rotation is interpolated by angle: halfway through is 45 degrees, a quarter is 22.5.
    const f32 half = math::radians(45.0F);
    const f32 quarter = math::radians(22.5F);
    checkNear(tipAt(0.0F), {3.0F, 1.0F, 0.0F});
    checkNear(tipAt(0.25F), {2.0F + std::cos(quarter), 1.0F + std::sin(quarter), 0.0F});
    // The body steps right by 1 at 0.5 s and holds there.
    checkNear(tipAt(0.5F), {3.0F + std::cos(half), 1.0F + std::sin(half), 0.0F});
    static_cast<void>(tipAt(0.49F));
    CHECK(pose[0].translation.x == 0.0F); // not yet
    // Past the end of a clip that does not loop, the last keys hold; before the start, the first.
    checkNear(tipAt(5.0F), {3.0F, 2.0F, 0.0F});
    checkNear(tipAt(-1.0F), {3.0F, 1.0F, 0.0F});
    // A joint without keys stays at rest, whatever the pose held before.
    pose[2].translation = {9.0F, 9.0F, 9.0F};
    wave.sample(0.75F, pose);
    checkNear(pose[2].translation, {0.0F, 1.0F, 0.0F});
    checkNear(pose[2].scale, {2.0F, 2.0F, 2.0F});
}

TEST_CASE("SkeletalClip: a clip that loops wraps its time, forwards and backwards", "[scene][skeleton]") {
    Models models;
    const assets::Asset<assets::GltfModel> hero = models.load("game://hero", waving());
    const SkeletalClip wave = *SkeletalClip::make(hero, "wave");
    std::vector<JointPose> wrapped(3);
    std::vector<JointPose> within(3);

    for (const auto& [time, same] :
         {std::pair{1.25F, 0.25F}, std::pair{3.75F, 0.75F}, std::pair{-0.25F, 0.75F}}) {
        wave.sample(time, wrapped);
        wave.sample(same, within);
        for (usize joint = 0; joint < wrapped.size(); ++joint) {
            checkNear(wrapped[joint].translation, within[joint].translation);
            checkNear(Vec3(wrapped[joint].rotation * Vec3(1.0F, 0.0F, 0.0F)),
                      Vec3(within[joint].rotation * Vec3(1.0F, 0.0F, 0.0F)));
        }
    }
}

TEST_CASE("Skeleton: the scene sizes the pose once the model is ready and poses the joints every frame",
          "[scene][skeleton]") {
    Models models;
    Scene scene{"skeletons"};
    const ecs::Entity hero = scene.spawn();
    const ecs::Entity waiting = scene.spawn();
    scene.add<Skeleton>(hero, Skeleton{.model = models.load("game://hero", waving())});
    scene.add<Skeleton>(waiting, Skeleton{});

    scene.run(ecs::Phase::PostUpdate);
    Skeleton& skeleton = scene.world().get<Skeleton>(hero);
    REQUIRE(skeleton.pose.size() == 3);
    REQUIRE(skeleton.joints.size() == 3);
    checkNear(skeleton.pose[1].translation, {2.0F, 0.0F, 0.0F});
    checkNear(armTip(skeleton.joints), {3.0F, 1.0F, 0.0F});
    CHECK(scene.world().get<Skeleton>(waiting).joints.empty());
    CHECK_FALSE(scene.world().get<Skeleton>(waiting).findJoint("arm").has_value());

    // The game (or a clip) writes the pose; the next frame shows it, in the same storage.
    const JointPose* poseData = skeleton.pose.data();
    const Mat4* jointData = skeleton.joints.data();
    const std::optional<u32> found = skeleton.findJoint("arm");
    REQUIRE(found == 1U);
    const u32 arm = found.value_or(0);
    skeleton.pose[arm].rotation = turn(90.0F);
    scene.run(ecs::Phase::PostUpdate);
    checkNear(armTip(skeleton.joints), {2.0F, 2.0F, 0.0F});
    CHECK(skeleton.pose.data() == poseData);
    CHECK(skeleton.joints.data() == jointData);

    skeleton.resetPose();
    scene.run(ecs::Phase::PostUpdate);
    checkNear(armTip(skeleton.joints), {3.0F, 1.0F, 0.0F});

    // A steady frame that plays a clip allocates nothing.
    const SkeletalClip wave = *SkeletalClip::make(skeleton.model, "wave");
    {
        const test::AllocationCounter allocations;
        wave.sample(0.5F, skeleton.pose);
        scene.run(ecs::Phase::PostUpdate);
        CHECK(allocations.count() == 0);
    }
    checkNear(transformed(skeleton.joints[1], Vec3(0.0F)), {3.0F, 1.0F, 0.0F});

    // Another model starts from its own rest pose.
    assets::GltfModel longer = waving();
    longer.joints[1].translation = {5.0F, 0.0F, 0.0F};
    skeleton.pose[arm].rotation = turn(90.0F);
    skeleton.model = models.load("game://giant", std::move(longer));
    scene.run(ecs::Phase::PostUpdate);
    checkNear(armTip(skeleton.joints), {6.0F, 1.0F, 0.0F});
}

TEST_CASE("blendPoses: translations and scales mix linearly, rotations spherically", "[scene][skeleton]") {
    const std::vector<JointPose> from{
        JointPose{.translation = {0.0F, 0.0F, 0.0F}, .rotation = turn(0.0F), .scale = Vec3(1.0F)}};
    const std::vector<JointPose> to{
        JointPose{.translation = {4.0F, 2.0F, 0.0F}, .rotation = turn(90.0F), .scale = Vec3(3.0F)}};
    std::vector<JointPose> out(1);

    blendPoses(from, to, 0.5F, out);
    checkNear(out[0].translation, {2.0F, 1.0F, 0.0F});
    checkNear(out[0].scale, Vec3(2.0F));
    const f32 half = math::radians(45.0F);
    checkNear(out[0].rotation * Vec3(1.0F, 0.0F, 0.0F), {std::cos(half), std::sin(half), 0.0F});

    // The ends are the poses themselves, and the result may go into one of them.
    blendPoses(from, to, 0.0F, out);
    checkNear(out[0].translation, from[0].translation);
    std::vector<JointPose> in = to;
    blendPoses(from, in, 1.0F, in);
    checkNear(in[0].translation, to[0].translation);
    checkNear(in[0].scale, to[0].scale);
}

namespace {

// A scene with a skeleton of the waving model and a SkeletalPlayer on it.
struct Player {
    Player() {
        hero = models.load("game://hero", waving());
        wave = std::make_shared<SkeletalClip>(*SkeletalClip::make(hero, "wave"));
        point = std::make_shared<SkeletalClip>(*SkeletalClip::make(hero, "point"));
        entity = scene.spawn();
        scene.add<Skeleton>(entity, Skeleton{.model = hero});
        scene.add<SkeletalPlayer>(entity, SkeletalPlayer{.clip = wave});
    }

    Skeleton& skeleton() { return scene.world().get<Skeleton>(entity); }
    SkeletalPlayer& player() { return scene.world().get<SkeletalPlayer>(entity); }

    // One frame of Update and PostUpdate; the names of the animation events and how many clips finished.
    void step(f32 seconds, std::vector<std::string>* names = nullptr, usize* finishedCount = nullptr) {
        auto& sent = scene.world().resource<ecs::Events<AnimationEvent>>();
        auto& finished = scene.world().resource<ecs::Events<ClipFinished>>();
        ecs::EventCursor firstEvent = sent.latest();
        ecs::EventCursor firstFinish = finished.latest();
        scene.time().advance(seconds, 0.02F);
        scene.run(ecs::Phase::Update);
        scene.run(ecs::Phase::PostUpdate);
        if (names != nullptr) {
            sent.read(firstEvent, [&](const AnimationEvent& event) { names->emplace_back(event.name); });
        }
        if (finishedCount != nullptr) {
            finished.read(firstFinish, [&](const ClipFinished& /*done*/) { ++*finishedCount; });
        }
    }

    // How far the arm is turned, in degrees.
    f32 armDegrees() {
        const Vec3 along = skeleton().pose[1].rotation * Vec3(1.0F, 0.0F, 0.0F);
        return math::degrees(std::atan2(along.y, along.x));
    }

    Models models;
    Scene scene{"skeletal player"};
    assets::Asset<assets::GltfModel> hero;
    std::shared_ptr<const SkeletalClip> wave;
    std::shared_ptr<const SkeletalClip> point;
    ecs::Entity entity;
};

} // namespace

TEST_CASE("SkeletalPlayer: plays its clip into the skeleton from the first frame, with events and an end",
          "[scene][skeleton]") {
    Player hero;
    std::vector<std::string> names;
    hero.step(0.5F, &names);
    // The skeleton is sized and posed in the frame the model is first seen: halfway, 45 degrees.
    REQUIRE(hero.skeleton().pose.size() == 3);
    CHECK_THAT(hero.armDegrees(), WithinAbs(45.0F, 1e-3F));
    checkNear(transformed(hero.skeleton().joints[1], Vec3(0.0F)), {3.0F, 1.0F, 0.0F}); // stepped at 0.5 s
    CHECK(names == std::vector<std::string>{"footstep"});

    // The clip loops: the footstep goes off again on the next pass, and the time wraps.
    names.clear();
    hero.step(0.8F, &names);
    CHECK(names == std::vector<std::string>{"footstep"});
    CHECK_THAT(hero.player().time, WithinAbs(0.3F, 1e-5F));

    // Paused, the pose holds; a seek shows the new time even paused.
    hero.player().pause();
    hero.step(0.2F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(27.0F, 1e-3F));
    hero.player().seek(1.0F);
    hero.step(0.2F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(0.0F, 1e-3F)); // a clip that loops is at its start at its end

    // A clip that does not loop stops at its end with ClipFinished, holding the last keys.
    hero.player().clip = std::make_shared<SkeletalClip>(*SkeletalClip::make(hero.hero, "wave", false));
    hero.player().play();
    usize finished = 0;
    hero.step(0.6F, nullptr, &finished);
    hero.step(0.6F, nullptr, &finished);
    CHECK(finished == 1);
    CHECK_FALSE(hero.player().playing);
    CHECK_THAT(hero.armDegrees(), WithinAbs(90.0F, 1e-3F));
}

TEST_CASE("SkeletalPlayer: a crossfade blends the two clips' poses joint by joint", "[scene][skeleton]") {
    Player hero;
    hero.step(0.0F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(0.0F, 1e-3F)); // wave at its start

    hero.player().crossfadeTo(hero.point, 0.4F);
    hero.player().blendFromSpeed = 0.0F; // wave holds at 0 degrees while it fades out
    hero.step(0.1F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(22.5F, 1e-3F)); // a quarter of the way to point's 90
    hero.step(0.2F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(67.5F, 1e-3F));
    hero.step(0.2F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(90.0F, 1e-3F)); // over: point alone
    CHECK(hero.player().blendFrom == nullptr);
}

TEST_CASE("SkeletalPlayer: waits for the model, leaves another model's skeleton alone and allocates nothing "
          "once playing",
          "[scene][skeleton]") {
    Player hero;
    // A clip of another model does not pose this skeleton; its clock still runs.
    const assets::Asset<assets::GltfModel> other = hero.models.load("game://other", waving());
    hero.player().clip = std::make_shared<SkeletalClip>(*SkeletalClip::make(other, "point"));
    hero.step(0.5F);
    CHECK_THAT(hero.armDegrees(), WithinAbs(0.0F, 1e-3F)); // the rest pose
    CHECK_THAT(hero.player().time, WithinAbs(0.5F, 1e-5F));

    // A skeleton without a model is not posed and keeps no joints.
    const ecs::Entity waiting = hero.scene.spawn();
    hero.scene.add<Skeleton>(waiting, Skeleton{});
    hero.scene.add<SkeletalPlayer>(waiting, SkeletalPlayer{.clip = hero.wave});
    hero.step(0.1F);
    CHECK(hero.scene.world().get<Skeleton>(waiting).pose.empty());
    hero.scene.world().get<SkeletalPlayer>(waiting).pause(); // its footsteps would send events below

    // Playing and crossfading, a steady frame allocates nothing.
    hero.player().clip = hero.wave;
    hero.player().crossfadeTo(hero.point, 10.0F);
    hero.step(0.1F); // sizes the pose of the clip that fades out
    {
        const test::AllocationCounter allocations;
        hero.step(0.1F);
        hero.step(0.1F);
        CHECK(allocations.count() == 0);
    }
}

TEST_CASE("SkeletalPlayer: plays an animation by name once the model is ready, and another when the name "
          "changes",
          "[scene][skeleton]") {
    Player hero;
    hero.player() = SkeletalPlayer{.animation = "wave"};
    CHECK(hero.player().clip == nullptr);
    hero.step(0.5F);
    REQUIRE(hero.player().clip != nullptr);
    CHECK(hero.player().clip->name() == "wave");
    CHECK(hero.player().clip->loops());
    CHECK_THAT(hero.armDegrees(), WithinAbs(45.0F, 1e-3F)); // posed in the first frame, as with a clip

    // Another name plays that animation from its start.
    hero.player().animation = "point";
    hero.step(0.1F);
    CHECK(hero.player().clip->name() == "point");
    CHECK_THAT(hero.player().time, WithinAbs(0.1F, 1e-5F));
    CHECK_THAT(hero.armDegrees(), WithinAbs(90.0F, 1e-3F));

    // A name the model does not have leaves the animation that plays, and is not tried again every frame.
    const test::LogCapture logs;
    hero.player().animation = "fly";
    hero.step(0.1F);
    hero.step(0.1F);
    CHECK(hero.player().clip->name() == "point");
    CHECK_THAT(hero.player().time, WithinAbs(0.3F, 1e-5F));

    // A change of `loop` makes the clip again and keeps the time.
    hero.player().animation = "point";
    hero.player().loop = false;
    hero.step(0.1F);
    CHECK_FALSE(hero.player().clip->loops());
    CHECK(hero.player().clip->name() == "point");

    // A skeleton whose model is not ready has no animation to play yet.
    const ecs::Entity waiting = hero.scene.spawn();
    hero.scene.add<Skeleton>(waiting, Skeleton{});
    hero.scene.add<SkeletalPlayer>(waiting, SkeletalPlayer{.animation = "wave"});
    hero.step(0.1F);
    CHECK(hero.scene.world().get<SkeletalPlayer>(waiting).clip == nullptr);
}

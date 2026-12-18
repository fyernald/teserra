// Skeletons (ADR-0038, part of #589): the joints of a glTF model posed from their local transforms, and
// skeletal clips sampled into a pose.

#include <teserra/scene/skeleton.hpp>

#include <teserra/scene/scene.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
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
    model.animations = {wave};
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

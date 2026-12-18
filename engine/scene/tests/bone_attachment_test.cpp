// Bone attachments (ADR-0038, part of #589): an entity that follows a joint of its parent's Skeleton.

#include <teserra/scene/bone_attachment.hpp>

#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/skeleton.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>
#include <utility>

using namespace teserra;
using namespace teserra::scene;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kEpsilon = 1e-4F;
constexpr Vec3 kZ{0.0F, 0.0F, 1.0F};

void checkNear(const Vec3& actual, const Vec3& expected) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, kEpsilon));
    CHECK_THAT(actual.y, WithinAbs(expected.y, kEpsilon));
    CHECK_THAT(actual.z, WithinAbs(expected.z, kEpsilon));
}

Quat turn(f32 degrees) {
    return math::angleAxis(math::radians(degrees), kZ);
}

// A body under an armature that lifts it by 1, and an arm 2 to the right of the body.
assets::GltfModel puppet() {
    assets::GltfModel model;
    assets::GltfJoint body;
    body.name = "body";
    body.parentOffset = math::compose({0.0F, 1.0F, 0.0F}, Quat{1.0F, 0.0F, 0.0F, 0.0F}, Vec3(1.0F));
    assets::GltfJoint arm;
    arm.name = "arm";
    arm.parent = 0;
    arm.translation = {2.0F, 0.0F, 0.0F};
    model.joints = {body, arm};
    return model;
}

// A hero at (10, 0) at twice the size with the puppet's skeleton, a sword one unit along its arm and a spark
// one unit above the sword, as the sword's child.
struct Armed {
    Armed() {
        model = registry.load<assets::GltfModel>("game://puppet",
                                                 [] { return Result<assets::GltfModel>(puppet()); });
        hero = scene.spawn();
        scene.add<Transform>(hero, Transform{.position = {10.0F, 0.0F, 0.0F}, .scale = Vec3(2.0F)});
        scene.add<Skeleton>(hero, Skeleton{.model = model});
        sword = child(hero, Transform{});
        scene.add<BoneAttachment>(
            sword, BoneAttachment{.bone = "arm", .offset = Transform{.position = {1.0F, 0.0F, 0.0F}}});
        spark = child(sword, Transform{.position = {0.0F, 1.0F, 0.0F}});
    }

    ecs::Entity child(ecs::Entity parent, Transform transform) {
        const ecs::Entity entity = scene.spawn();
        scene.add<Transform>(entity, transform);
        setParent(scene.world(), entity, parent);
        return entity;
    }

    Vec3 where(ecs::Entity entity) { return scene.world().get<GlobalTransform>(entity).translation(); }
    Transform& transform(ecs::Entity entity) { return scene.world().get<Transform>(entity); }

    assets::AssetRegistry registry;
    assets::Asset<assets::GltfModel> model;
    Scene scene{"armed"};
    ecs::Entity hero{};
    ecs::Entity sword{};
    ecs::Entity spark{};
};

} // namespace

TEST_CASE("BoneAttachment: the entity and its children follow the joint, with the offset and the character",
          "[scene][skeleton]") {
    Armed armed;
    armed.scene.run(ecs::Phase::PostUpdate);
    // The arm's joint is at (2, 1) in the model, the sword one unit further; the hero moves and doubles it.
    checkNear(armed.transform(armed.sword).position, {3.0F, 1.0F, 0.0F});
    checkNear(armed.where(armed.sword), {16.0F, 2.0F, 0.0F});
    checkNear(armed.where(armed.spark), {16.0F, 4.0F, 0.0F});

    // The arm turns a quarter: the sword turns with it, and the spark above the sword with the sword.
    Skeleton& skeleton = armed.scene.world().get<Skeleton>(armed.hero);
    skeleton.pose[1].rotation = turn(90.0F);
    armed.scene.run(ecs::Phase::PostUpdate);
    CHECK_THAT(armed.transform(armed.sword).rotation2D(), WithinAbs(math::radians(90.0F), kEpsilon));
    checkNear(armed.where(armed.sword), {14.0F, 4.0F, 0.0F});
    checkNear(armed.where(armed.spark), {12.0F, 4.0F, 0.0F});

    // The offset turns the sword on the joint.
    armed.scene.world().get<BoneAttachment>(armed.sword).offset.setRotation2D(math::radians(-90.0F));
    armed.scene.run(ecs::Phase::PostUpdate);
    CHECK_THAT(armed.transform(armed.sword).rotation2D(), WithinAbs(0.0F, kEpsilon));
    checkNear(armed.where(armed.spark), {14.0F, 6.0F, 0.0F});

    // A steady frame allocates nothing.
    {
        const test::AllocationCounter allocations;
        armed.scene.run(ecs::Phase::PostUpdate);
        CHECK(allocations.count() == 0);
    }
}

TEST_CASE("BoneAttachment: another bone, a missing bone, a model not ready and a parent without a skeleton",
          "[scene][skeleton]") {
    Armed armed;
    armed.scene.run(ecs::Phase::PostUpdate);

    // A name the model lacks leaves the Transform where it was; naming a joint again puts it back on.
    BoneAttachment& attachment = armed.scene.world().get<BoneAttachment>(armed.sword);
    attachment.attachTo("tail");
    armed.transform(armed.sword).position = {7.0F, 7.0F, 0.0F};
    armed.scene.run(ecs::Phase::PostUpdate);
    checkNear(armed.transform(armed.sword).position, {7.0F, 7.0F, 0.0F});
    CHECK_FALSE(attachment.joint.has_value());
    attachment.attachTo("body");
    armed.scene.run(ecs::Phase::PostUpdate);
    checkNear(armed.transform(armed.sword).position, {1.0F, 1.0F, 0.0F});

    // A skeleton whose model is not ready yet, and a parent without a skeleton, leave the Transform alone.
    const ecs::Entity waiting = armed.scene.spawn();
    armed.scene.add<Transform>(waiting, Transform{});
    armed.scene.add<Skeleton>(waiting, Skeleton{});
    const ecs::Entity bare = armed.scene.spawn();
    armed.scene.add<Transform>(bare, Transform{});
    const Transform alone{.position = {5.0F, 0.0F, 0.0F}};
    const ecs::Entity hat = armed.child(waiting, alone);
    const ecs::Entity cape = armed.child(bare, alone);
    armed.scene.add<BoneAttachment>(hat, BoneAttachment{.bone = "body"});
    armed.scene.add<BoneAttachment>(cape, BoneAttachment{.bone = "body"});
    armed.scene.run(ecs::Phase::PostUpdate);
    checkNear(armed.transform(hat).position, alone.position);
    checkNear(armed.transform(cape).position, alone.position);

    // Once the model is there, the hat goes on.
    armed.scene.world().get<Skeleton>(waiting).model = armed.model;
    armed.scene.run(ecs::Phase::PostUpdate);
    checkNear(armed.transform(hat).position, {0.0F, 1.0F, 0.0F});
}

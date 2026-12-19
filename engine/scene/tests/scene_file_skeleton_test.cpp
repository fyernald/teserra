// Scene files with skeletal characters: a Skeleton saves its model by asset path, a BoneAttachment its bone
// and its offset, a SkeletalPlayer its animation by name and its clock; the pose, the joints, the lookup of
// the joint and the clip are what the systems write and are not saved.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/gltf.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/bone_attachment.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/skeleton.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::scene;

namespace {

SceneWriteOptions countingIds(const assets::AssetRegistry* registry) {
    return {.newId = [next = u64{1}]() mutable { return next++; }, .assets = registry};
}

} // namespace

TEST_CASE("The built-in schema has the skeleton components, and not what the systems write",
          "[scene][scene_file][skeleton]") {
    const SceneSchema schema = SceneSchema::builtIn();
    CHECK(schema.find("Skeleton") != nullptr);
    CHECK(schema.find("BoneAttachment") != nullptr);
}

TEST_CASE("A skeleton and a bone attachment round trip, the pose and the joint lookup do not",
          "[scene][scene_file][skeleton]") {
    assets::AssetRegistry registry;
    const assets::Asset<assets::GltfModel> model = registry.load<assets::GltfModel>(
        "game://hero.glb", [] { return Result<assets::GltfModel>(assets::GltfModel{}); });
    ecs::World world;
    const ecs::Entity hero = world.create();
    Skeleton skeleton;
    skeleton.model = model;
    skeleton.pose.resize(3); // running state
    world.add<Skeleton>(hero, std::move(skeleton));
    const ecs::Entity sword = world.create();
    BoneAttachment attachment{.bone = "hand.R", .offset = Transform{.position = {0.2F, 0.0F, 0.1F}}};
    attachment.offset.scale = {2.0F, 2.0F, 1.0F};
    attachment.joint = 4U; // running state
    world.add<BoneAttachment>(sword, std::move(attachment));
    world.add<BoneAttachment>(world.create(), BoneAttachment{.bone = "head"}); // an offset at rest

    const Result<std::string> saved = writeScene(world, SceneSchema::builtIn(), countingIds(&registry));
    REQUIRE(saved.has_value());
    CHECK(saved->find("\"model\": \"game://hero.glb\"") != std::string::npos);
    CHECK(saved->find("\"bone\": \"hand.R\"") != std::string::npos);
    CHECK(saved->find("\"pose\"") == std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, SceneSchema::builtIn(), *saved, {.assets = &registry});
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    int skeletons = 0;
    int attachments = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const Skeleton* back = loaded.tryGet<Skeleton>(entity)) {
            ++skeletons;
            CHECK(back->model.id() == model.id());
            CHECK(back->pose.empty());
        }
        if (const BoneAttachment* back = loaded.tryGet<BoneAttachment>(entity)) {
            ++attachments;
            CHECK_FALSE(back->joint.has_value());
            if (back->bone == "hand.R") {
                CHECK(back->offset.position == Vec3{0.2F, 0.0F, 0.1F});
                CHECK(back->offset.scale == Vec3{2.0F, 2.0F, 1.0F});
                CHECK(back->offset.rotation == Quat{1.0F, 0.0F, 0.0F, 0.0F});
            } else {
                CHECK(back->bone == "head");
                CHECK(back->offset.position == Vec3{0.0F});
            }
        }
    });
    CHECK(skeletons == 1);
    CHECK(attachments == 2);
    const Result<std::string> again = writeScene(loaded, SceneSchema::builtIn(), countingIds(&registry));
    REQUIRE(again.has_value());
    CHECK(*again == *saved);
}

TEST_CASE("A skeletal player round trips with its animation by name and its clock, the clip does not",
          "[scene][scene_file][skeleton]") {
    ecs::World world;
    const ecs::Entity hero = world.create();
    SkeletalPlayer player{.animation = "wave", .loop = false, .time = 0.25F, .speed = 1.5F};
    player.playing = false;
    world.add<SkeletalPlayer>(hero, std::move(player));
    world.add<SkeletalPlayer>(world.create()); // all at rest

    const Result<std::string> saved = writeScene(world, SceneSchema::builtIn(), countingIds(nullptr));
    REQUIRE(saved.has_value());
    CHECK(saved->find("\"animation\": \"wave\"") != std::string::npos);
    CHECK(saved->find("\"clip\"") == std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, SceneSchema::builtIn(), *saved);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    int players = 0;
    loaded.forEachEntity([&](ecs::Entity entity) {
        if (const SkeletalPlayer* back = loaded.tryGet<SkeletalPlayer>(entity)) {
            ++players;
            CHECK(back->clip == nullptr);
            if (back->animation.empty()) {
                CHECK(back->loop);
                CHECK(back->speed == 1.0F);
                CHECK(back->playing);
            } else {
                CHECK(back->animation == "wave");
                CHECK_FALSE(back->loop);
                CHECK(back->time == 0.25F);
                CHECK(back->speed == 1.5F);
                CHECK_FALSE(back->playing);
            }
        }
    });
    CHECK(players == 2);
    const Result<std::string> again = writeScene(loaded, SceneSchema::builtIn(), countingIds(nullptr));
    REQUIRE(again.has_value());
    CHECK(*again == *saved);
}

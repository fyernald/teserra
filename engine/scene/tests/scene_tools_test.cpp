// What tools need of the built-in components (#1026): every member is a field or named by its codec, and a
// scene that is only shown is laid out and drawn while nothing that a file holds changes.

#include <teserra/assets/json.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/sprite_animation.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/tween.hpp>
#include <teserra/scene/ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>

using namespace teserra;
using namespace teserra::scene;

TEST_CASE("Scene schema: tools see every member of the built-in components", "[scene][scene_file][editor]") {
    const SceneSchema schema = SceneSchema::builtIn();
    const Result<assets::JsonDocument> null = assets::JsonDocument::parse(std::string_view("null"));
    REQUIRE(null.has_value());
    const std::unordered_map<u64, ecs::Entity> entities;
    const SceneReadContext context(entities, nullptr);
    ecs::World world;
    for (const SceneSchema::Entry& entry : schema.entries()) {
        INFO(entry.name);
        if (entry.meta->tag) {
            continue;
        }
        CHECK((entry.readExtra == nullptr) == entry.members.empty());
        CHECK_FALSE((entry.meta->fields.empty() && entry.members.empty()));
        const ecs::Entity entity = world.create();
        void* component = entry.add(world, entity);
        for (const SceneMemberInfo& member : entry.members) {
            INFO(member.name);
            CHECK(std::ranges::find(entry.meta->fields, member.name, &ecs::FieldDescriptor::name) ==
                  entry.meta->fields.end());
            const SceneMember read = entry.readExtra(member.name, null->root(), component, context);
            CHECK(read != SceneMember::Unknown);
            if (!member.files.empty()) {
                CHECK(read == SceneMember::Read); // null takes an asset away
            }
        }
    }
}

TEST_CASE("Scene: a scene that is only shown is laid out, and its file stays the same", "[scene][editor]") {
    const SceneSchema schema = SceneSchema::builtIn();
    Scene scene("shown");
    ecs::World& world = scene.world();
    const ecs::Entity ball = scene.spawn();
    scene.add<Transform>(ball, Transform{.position = {2.0F, 3.0F, 0.0F}});
    scene.add<RigidBody2D>(ball);
    scene.add<Collider2D>(ball);
    scene.add<SpriteRenderer>(ball);
    scene.add<SpriteAnimation>(ball, SpriteAnimation{.frames = {0, 1, 2}});
    const ecs::Entity camera = scene.spawn();
    scene.add<Transform>(camera);
    scene.add<Camera>(camera);
    scene.add<CameraFollow>(camera, CameraFollow{.target = ball});
    const ecs::Entity label = scene.spawn();
    scene.add<UiRect>(label);
    scene.add<Text>(label, Text{.text = "Score"});

    const Result<std::string> before = writeScene(world, schema);
    REQUIRE(before.has_value());
    scene.systems().setDisplayOnly(true);
    world.resource<RenderExtraction>().targetSize = {320, 180};
    for (int frame = 0; frame < 5; ++frame) {
        scene.time().advance(0.1F, 0.1F);
        for (const ecs::Phase phase :
             {ecs::Phase::Startup, ecs::Phase::PreUpdate, ecs::Phase::FixedUpdate, ecs::Phase::Update,
              ecs::Phase::PostUpdate, ecs::Phase::Extract, ecs::Phase::Last}) {
            scene.run(phase);
        }
    }
    CHECK(writeScene(world, schema).value_or("") == *before);
    CHECK(world.get<GlobalTransform>(ball).translation() == Vec3{2.0F, 3.0F, 0.0F});
    CHECK(world.resource<RenderExtraction>().packet.views.size() == 1);

    // The same scene falls and follows once it runs.
    scene.systems().setDisplayOnly(false);
    scene.time().advance(0.1F, 0.1F);
    scene.run(ecs::Phase::FixedUpdate);
    scene.run(ecs::Phase::PostUpdate);
    CHECK(writeScene(world, schema).value_or("") != *before);
}

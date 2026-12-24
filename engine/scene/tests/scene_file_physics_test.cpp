// Bodies and colliders in scene files (#974).

#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace teserra;
using namespace teserra::scene;

TEST_CASE("Scene files keep bodies and colliders with their points", "[scene][scene_file][physics]") {
    const SceneSchema schema = SceneSchema::builtIn();
    ecs::World world;
    const ecs::Entity lift = world.create();
    world.add<Transform>(lift);
    world.add<RigidBody2D>(lift, RigidBody2D{.type = physics::BodyType::Kinematic,
                                             .linearVelocity = {0.0F, 1.5F},
                                             .angularVelocity = -0.25F,
                                             .gravityScale = 0.5F,
                                             .fixedRotation = true});
    world.add<Collider2D>(lift, Collider2D{.shape = ColliderShape::Chain,
                                           .offset = {0.5F, 0.0F},
                                           .points = {{2.0F, 0.0F}, {0.25F, 0.5F}, {-2.0F, 0.0F}},
                                           .friction = 0.25F,
                                           .layer = 4,
                                           .mask = 0xF0U,
                                           .sensor = true,
                                           .reportHits = true});
    const Result<std::string> text = writeScene(world, schema);
    REQUIRE(text.has_value());
    CHECK(text->find("\"Kinematic\"") != std::string::npos); // by name

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, schema, *text);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    REQUIRE(load->entities.size() == 1);
    const RigidBody2D& body = loaded.get<RigidBody2D>(load->entities[0]);
    CHECK(body.type == physics::BodyType::Kinematic);
    CHECK(body.linearVelocity == Vec2{0.0F, 1.5F});
    CHECK(body.angularVelocity == -0.25F);
    CHECK(body.gravityScale == 0.5F);
    CHECK(body.fixedRotation);
    CHECK(loaded.get<Collider2D>(load->entities[0]) == world.get<Collider2D>(lift));
}

TEST_CASE("Scene files keep joints and the entity they hold on to", "[scene][scene_file][physics]") {
    const SceneSchema schema = SceneSchema::builtIn();
    ecs::World world;
    const ecs::Entity door = world.create();
    const ecs::Entity frame = world.create();
    world.add<Transform>(frame);
    world.add<Joint2D>(door, Joint2D{.type = physics::JointType::Revolute,
                                     .other = frame,
                                     .anchor = {-0.5F, 0.0F},
                                     .limited = true,
                                     .lower = -1.5F,
                                     .upper = 0.25F,
                                     .breakForce = 80.0F,
                                     .broken = true});
    const Result<std::string> text = writeScene(world, schema);
    REQUIRE(text.has_value());
    CHECK(text->find("\"Revolute\"") != std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, schema, *text);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    REQUIRE(load->entities.size() == 2);
    const bool doorFirst = loaded.has<Joint2D>(load->entities[0]);
    const Joint2D& joint = loaded.get<Joint2D>(load->entities[doorFirst ? 0 : 1]);
    CHECK(joint.type == physics::JointType::Revolute);
    CHECK(joint.other == load->entities[doorFirst ? 1 : 0]);
    CHECK(joint.anchor == Vec2{-0.5F, 0.0F});
    CHECK(joint.limited);
    CHECK(joint.lower == -1.5F);
    CHECK(joint.upper == 0.25F);
    CHECK(joint.breakForce == 80.0F);
    CHECK(joint.broken);
}

TEST_CASE("Scene files keep which tiles are ground", "[scene][scene_file][physics]") {
    const SceneSchema schema = SceneSchema::builtIn();
    ecs::World world;
    const ecs::Entity map = world.create();
    world.add<TilemapCollider2D>(
        map,
        TilemapCollider2D{
            .tileLayer = "walls",
            .tiles = {{.solid = true}, {}, {.solid = true, .shape = TileShape::SlopeLow, .oneWay = true}},
            .friction = 0.25F,
            .mask = 3});
    const Result<std::string> text = writeScene(world, schema);
    REQUIRE(text.has_value());
    CHECK(text->find("\"one-way slope-low\"") != std::string::npos);

    ecs::World loaded;
    const Result<SceneLoad> load = readScene(loaded, schema, *text);
    REQUIRE(load.has_value());
    CHECK(load->skippedMembers == 0);
    REQUIRE(load->entities.size() == 1);
    CHECK(loaded.get<TilemapCollider2D>(load->entities[0]) == world.get<TilemapCollider2D>(map));

    // A shape that does not exist is skipped, not guessed.
    std::string wrong = *text;
    wrong.replace(wrong.find("slope-low"), 9, "slope-lob");
    ecs::World other;
    const Result<SceneLoad> skipped = readScene(other, schema, wrong);
    REQUIRE(skipped.has_value());
    CHECK(skipped->skippedMembers == 1);
}

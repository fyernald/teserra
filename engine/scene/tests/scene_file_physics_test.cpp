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

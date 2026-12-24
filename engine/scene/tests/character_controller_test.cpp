// A hero among the bodies of a scene (#980). How it moves is tested in engine/physics.

#include <teserra/scene/character_controller.hpp>

#include <teserra/scene/collision.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;
using physics::BodyType;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;

void run(Scene& scene, u32 frames) {
    for (u32 frame = 0; frame < frames; ++frame) {
        scene.world().resource<Time>().advance(kStep, kStep);
        scene.run(ecs::Phase::PreUpdate);
        scene.run(ecs::Phase::FixedUpdate);
        scene.run(ecs::Phase::Update);
        scene.run(ecs::Phase::PostUpdate);
    }
}

ecs::Entity spawnAt(Scene& scene, Vec2 position) {
    const ecs::Entity entity = scene.spawn();
    scene.add<Transform>(entity, Transform{.position = {position, 0.0F}});
    return entity;
}

ecs::Entity addBox(Scene& scene, Vec2 position, Vec2 size) {
    const ecs::Entity box = spawnAt(scene, position);
    scene.add<Collider2D>(box, Collider2D{.size = size});
    return box;
}

ecs::Entity addHero(Scene& scene, Vec2 position) {
    const ecs::Entity hero = spawnAt(scene, position);
    scene.add<RigidBody2D>(hero, RigidBody2D{.type = BodyType::Kinematic});
    scene.add<Collider2D>(hero, Collider2D{.shape = ColliderShape::Capsule, .size = {0.6F, 1.0F}});
    scene.add<CharacterController2D>(hero);
    return hero;
}

Vec2 positionOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<Transform>(entity).position2D();
}

} // namespace

TEST_CASE("CharacterController2D: stands, walks and jumps in a scene", "[scene][physics][character]") {
    Scene scene("level");
    const ecs::Entity floor = addBox(scene, {0.0F, -0.5F}, {40.0F, 1.0F});
    const ecs::Entity hero = addHero(scene, {0.0F, 2.0F});
    auto& character = scene.world().get<CharacterController2D>(hero);
    run(scene, 1);
    CHECK_FALSE(character.grounded);
    CHECK(character.ground.isNull());
    run(scene, 60);
    CHECK(character.grounded);
    CHECK(character.ground == floor);
    CHECK(positionOf(scene, hero).y == Approx(0.505F).margin(0.002));

    character.velocity.x = 3.0F;
    run(scene, 60);
    CHECK(positionOf(scene, hero).x == Approx(3.0F).margin(0.01));
    CHECK(character.velocity == Vec2{3.0F, 0.0F});
    CHECK(scene.world().get<RigidBody2D>(hero).linearVelocity.x == Approx(3.0F).margin(0.001));
    character.velocity.y = 5.0F;
    run(scene, 10);
    CHECK_FALSE(character.grounded);
    CHECK(positionOf(scene, hero).y > 1.0F);
    run(scene, 60);
    CHECK(character.grounded);

    // Without its kinematic body it stays where it is, and the log says why.
    character.velocity.x = 0.0F;
    run(scene, 1);
    scene.world().get<RigidBody2D>(hero).type = BodyType::Dynamic;
    character.velocity.x = 3.0F;
    const f32 before = positionOf(scene, hero).x;
    run(scene, 10);
    CHECK(positionOf(scene, hero).x == Approx(before).margin(0.05));
}

TEST_CASE("CharacterController2D: goes over tiles as moveAgainstTiles() does",
          "[scene][physics][character][tiles]") {
    constexpr TileId kFull = 1;
    constexpr TileId kSlope = 2;
    const auto collides = [](TileId tile) {
        return TileCollision{.solid = true,
                             .shape = tileIndex(tile) == kSlope ? TileShape::Slope : TileShape::Full};
    };
    Scene scene("level");
    const ecs::Entity map = spawnAt(scene, {0.0F, 0.0F});
    TilemapLayer& layer = scene.add<Tilemap>(map, Tilemap{.tileSize = {1.0F, 1.0F}}).addLayer("ground");
    scene.add<TilemapCollider2D>(map, TilemapCollider2D{.tiles = {collides(kFull), collides(kSlope)}});
    for (i32 x = -5; x < 40; ++x) {
        layer.setTile({x, -1}, kFull);
    }
    // A hill of 2 meters: up, a top and down again; then a wall.
    layer.setTile({4, 0}, kSlope);
    layer.setTile({5, 0}, kFull);
    layer.setTile({5, 1}, kSlope);
    for (i32 x = 6; x < 10; ++x) {
        layer.setTile({x, 0}, kFull);
        layer.setTile({x, 1}, kFull);
    }
    layer.setTile({10, 0}, kFull);
    layer.setTile({10, 1}, kSlope | kTileFlipX);
    layer.setTile({11, 0}, kSlope | kTileFlipX);
    for (i32 y = 0; y < 4; ++y) {
        layer.setTile({20, y}, kFull);
    }

    const ecs::Entity hero = addHero(scene, {0.0F, 0.505F});
    run(scene, 2);
    auto& character = scene.world().get<CharacterController2D>(hero);
    const Tilemap& tiles = scene.world().get<Tilemap>(map);
    const TilemapQuery query(tiles, Mat4{1.0F});
    Vec2 box = positionOf(scene, hero);
    for (int step = 0; step < 300; ++step) {
        character.velocity.x = 5.0F;
        run(scene, 1);
        CHECK(character.grounded);
        const Vec2 half{0.3F, 0.5F};
        const MoveResult moved = moveAgainstTiles(query, tiles.layers[0], collides,
                                                  Aabb{.min = {box - half, 0.0F}, .max = {box + half, 0.0F}},
                                                  {5.0F * kStep, -0.05F});
        box += moved.moved;
        const Vec2 now = positionOf(scene, hero);
        CHECK(now.x == Approx(box.x).margin(0.08));
        // The corner of a box goes up a slope before the round underside of the hero does.
        const bool onFlat = now.x < 3.0F || (now.x > 6.8F && now.x < 9.2F) || now.x > 13.0F;
        if (onFlat) {
            CHECK(now.y == Approx(box.y).margin(0.02));
        }
    }
    CHECK(character.wallNormal == Vec2{-1.0F, 0.0F});
    CHECK(character.velocity.x == 0.0F);
    CHECK(positionOf(scene, hero).x == Approx(19.7F).margin(0.01));
}

TEST_CASE("CharacterController2D: rides platforms and pushes crates", "[scene][physics][character]") {
    Scene scene("level");
    const ecs::Entity floor = addBox(scene, {0.0F, -0.5F}, {60.0F, 1.0F});
    const ecs::Entity lift = addBox(scene, {-10.0F, 1.0F}, {4.0F, 0.5F});
    scene.add<RigidBody2D>(lift, RigidBody2D{.type = BodyType::Kinematic, .linearVelocity = {1.0F, 2.0F}});
    const ecs::Entity rider = addHero(scene, {-10.0F, 1.755F});
    run(scene, 3);
    // The lift came up under it, and so moves back on it until the game says otherwise.
    CHECK(scene.world().get<CharacterController2D>(rider).velocity == Vec2{-1.0F, 0.0F});
    scene.world().get<CharacterController2D>(rider).velocity.x = 0.0F;
    const Vec2 offset = positionOf(scene, rider) - positionOf(scene, lift);
    run(scene, 90);
    const auto& riding = scene.world().get<CharacterController2D>(rider);
    CHECK(riding.ground == lift);
    CHECK(riding.groundVelocity == Vec2{1.0F, 2.0F});
    CHECK(riding.velocity == Vec2{0.0F});
    const Vec2 now = positionOf(scene, rider) - positionOf(scene, lift);
    CHECK(now.x == Approx(offset.x).margin(0.01));
    CHECK(now.y == Approx(offset.y).margin(0.01));

    // With the lift gone it falls.
    scene.world().destroy(lift);
    run(scene, 120);
    CHECK(riding.ground == floor);

    const ecs::Entity crate = addBox(scene, {5.0F, 0.5F}, {1.0F, 1.0F});
    scene.add<RigidBody2D>(crate);
    const ecs::Entity pusher = addHero(scene, {3.0F, 0.505F});
    for (int step = 0; step < 120; ++step) {
        scene.world().get<CharacterController2D>(pusher).velocity.x = 2.0F;
        run(scene, 1);
    }
    CHECK(positionOf(scene, crate).x > 6.5F);
    CHECK(positionOf(scene, pusher).x < positionOf(scene, crate).x - 0.79F);
}

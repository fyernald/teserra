// Rigid bodies of a scene (#974): the physics system keeps the solver's bodies in line with the components
// and writes the Transforms of what moves.

#include <teserra/scene/physics.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/ecs/disabled.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/state_hash.hpp>
#include <teserra/scene/step_motion.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;
using physics::BodyType;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;
constexpr f32 kPi = std::numbers::pi_v<f32>;

// The frames of a headless game with one fixed step each.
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

// Ground whose top is at y = 0.
ecs::Entity addGround(Scene& scene) {
    const ecs::Entity ground = spawnAt(scene, {0.0F, -0.5F});
    scene.add<Collider2D>(ground, Collider2D{.size = {40.0F, 1.0F}});
    return ground;
}

ecs::Entity addCrate(Scene& scene, Vec2 position, const RigidBody2D& body = {},
                     const Collider2D& collider = {}) {
    const ecs::Entity crate = spawnAt(scene, position);
    scene.add<RigidBody2D>(crate, body);
    scene.add<Collider2D>(crate, collider);
    return crate;
}

ecs::Entity addChild(Scene& scene, ecs::Entity parent, const Transform& transform) {
    const ecs::Entity child = scene.spawn();
    scene.add<Transform>(child, transform);
    setParent(scene.world(), child, parent);
    return child;
}

PhysicsWorld2D& bodiesOf(Scene& scene) {
    return scene.world().resource<PhysicsWorld2D>();
}

Vec2 positionOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<Transform>(entity).position2D();
}

Vec2 worldPositionOf(Scene& scene, ecs::Entity entity) {
    return Vec2{scene.world().get<GlobalTransform>(entity).translation()};
}

f32 massOf(Scene& scene, ecs::Entity entity) {
    PhysicsWorld2D& bodies = bodiesOf(scene);
    return bodies.world()->mass(bodies.body(entity));
}

} // namespace

TEST_CASE("Physics: a crate falls on the ground and its sprite follows", "[scene][physics]") {
    Scene scene("level");
    static_cast<void>(addGround(scene));
    const ecs::Entity crate = addCrate(scene, {1.0F, 5.0F});
    scene.world().get<Transform>(crate).position.z = 3.0F;
    const ecs::Entity sprite = addChild(scene, crate, Transform{.position = {0.0F, 0.25F, 1.0F}});

    run(scene, 30);
    CHECK(positionOf(scene, crate).y < 4.0F);
    CHECK(scene.world().get<RigidBody2D>(crate).linearVelocity.y < -4.0F);

    run(scene, 210);
    CHECK(positionOf(scene, crate).x == Approx(1.0F).margin(0.01));
    CHECK(positionOf(scene, crate).y == Approx(0.5F).margin(0.01));
    CHECK(scene.world().get<Transform>(crate).position.z == 3.0F);
    CHECK(scene.world().get<RigidBody2D>(crate).linearVelocity.y == Approx(0.0F).margin(0.01));
    CHECK(worldPositionOf(scene, sprite).y == Approx(0.75F).margin(0.02));
}

TEST_CASE("Physics: a scene without bodies has no world", "[scene][physics]") {
    Scene scene("menu");
    static_cast<void>(spawnAt(scene, {0.0F, 0.0F}));
    run(scene, 3);
    CHECK(bodiesOf(scene).world() == nullptr);

    // A body needs a place.
    const ecs::Entity lost = scene.spawn();
    scene.add<RigidBody2D>(lost);
    run(scene, 3);
    CHECK(bodiesOf(scene).body(lost).isNull());
}

TEST_CASE("Physics: changing a component changes the body", "[scene][physics]") {
    Scene scene("level");
    static_cast<void>(addGround(scene));
    const ecs::Entity crate = addCrate(scene, {0.0F, 5.0F}, {.gravityScale = 0.0F});
    ecs::World& world = scene.world();
    run(scene, 30);
    CHECK(positionOf(scene, crate) == Vec2{0.0F, 5.0F});

    SECTION("a velocity") {
        world.get<RigidBody2D>(crate).linearVelocity = {2.0F, 0.0F};
        world.get<RigidBody2D>(crate).angularVelocity = 1.0F;
        run(scene, 60);
        CHECK(positionOf(scene, crate).x == Approx(2.0F).margin(0.01));
        CHECK(world.get<Transform>(crate).rotation2D() == Approx(1.0F).margin(0.01));
    }
    SECTION("a setting") {
        world.get<RigidBody2D>(crate).gravityScale = 1.0F;
        run(scene, 30);
        CHECK(positionOf(scene, crate).y < 4.0F);
    }
    SECTION("the kind of body") {
        world.get<RigidBody2D>(crate).gravityScale = 1.0F;
        world.get<RigidBody2D>(crate).type = BodyType::Static;
        run(scene, 30);
        CHECK(positionOf(scene, crate).y == 5.0F);
        world.get<RigidBody2D>(crate).type = BodyType::Dynamic;
        run(scene, 240);
        CHECK(positionOf(scene, crate).y == Approx(0.5F).margin(0.01)); // its shape came along
    }
    SECTION("a shape") {
        CHECK(massOf(scene, crate) == Approx(1.0F));
        world.get<Collider2D>(crate).size = {2.0F, 3.0F};
        world.get<Collider2D>(crate).density = 0.5F;
        run(scene, 1);
        CHECK(massOf(scene, crate) == Approx(3.0F));
        world.remove<Collider2D>(crate);
        run(scene, 1);
        CHECK(bodiesOf(scene).world()->stats().shapes == 1); // the ground's
    }
    SECTION("the Transform") {
        world.get<Transform>(crate).setPosition2D({-3.0F, 2.0F});
        world.get<Transform>(crate).setRotation2D(0.5F);
        run(scene, 1);
        const physics::World2D& solver = *bodiesOf(scene).world();
        CHECK(solver.position(bodiesOf(scene).body(crate)) == Vec2{-3.0F, 2.0F});
        CHECK(solver.rotation(bodiesOf(scene).body(crate)).angle() == Approx(0.5F));
        run(scene, 10);
        CHECK(positionOf(scene, crate) == Vec2{-3.0F, 2.0F});
    }
    SECTION("the gravity of the scene") {
        world.get<RigidBody2D>(crate).gravityScale = 1.0F;
        bodiesOf(scene).setGravity({0.0F, 5.0F});
        run(scene, 30);
        CHECK(positionOf(scene, crate).y > 5.5F);
    }
}

TEST_CASE("Physics: disabled, stripped and destroyed entities have no body", "[scene][physics]") {
    Scene scene("level");
    const ecs::Entity ground = addGround(scene);
    const ecs::Entity crate = addCrate(scene, {0.0F, 0.5F});
    const ecs::Entity handle = addChild(scene, crate, Transform{.position = {1.0F, 0.0F, 0.0F}});
    scene.add<Collider2D>(handle);
    ecs::World& world = scene.world();
    run(scene, 200);
    REQUIRE(bodiesOf(scene).world()->stats().bodies == 2);
    REQUIRE(bodiesOf(scene).world()->stats().awakeBodies == 0);

    SECTION("what rested on the ground falls when it goes") {
        world.destroy(ground);
    }
    SECTION("or is switched off") {
        world.disable(ground);
    }
    SECTION("or loses its collider") {
        world.remove<Collider2D>(ground);
    }
    SECTION("or moves away") {
        world.get<Transform>(ground).position.y = -100.0F;
        run(scene, 60);
        CHECK(positionOf(scene, crate).y < -2.0F);
        return;
    }
    run(scene, 60);
    CHECK(bodiesOf(scene).world()->stats().bodies == 1);
    CHECK(bodiesOf(scene).body(ground).isNull());
    CHECK(positionOf(scene, crate).y < -2.0F);

    // The shapes of its children go with a body, and come back with it.
    world.disable(crate);
    run(scene, 10);
    CHECK(bodiesOf(scene).world()->stats().bodies == 0);
    const Vec2 off = positionOf(scene, crate);
    world.enable(crate);
    run(scene, 1);
    CHECK(positionOf(scene, crate).y < off.y);
    CHECK(massOf(scene, crate) == Approx(2.0F));
    world.destroy(crate);
    world.resource<Time>().advance(kStep, kStep);
    scene.run(ecs::Phase::FixedUpdate); // before the transform system destroys the child
    CHECK(bodiesOf(scene).world()->stats().bodies == 0);
}

TEST_CASE("Physics: the colliders of children belong to the body above them", "[scene][physics]") {
    Scene scene("level");
    static_cast<void>(addGround(scene));
    const ecs::Entity cart = spawnAt(scene, {0.0F, 3.0F});
    scene.add<RigidBody2D>(cart);
    // A group without a collider in between, and two wheels under it.
    const ecs::Entity group = addChild(scene, cart, Transform{.position = {0.0F, -0.5F, 0.0F}});
    for (const f32 x : {-1.0F, 1.0F}) {
        const ecs::Entity wheel = addChild(scene, group, Transform{.position = {x, 0.0F, 0.0F}});
        scene.add<Collider2D>(wheel, Collider2D{.shape = ColliderShape::Circle, .size = Vec2{0.5F}});
    }
    run(scene, 240);
    CHECK(bodiesOf(scene).world()->stats().bodies == 2);
    CHECK(massOf(scene, cart) == Approx(2.0F * kPi * 0.0625F));
    CHECK(positionOf(scene, cart).y == Approx(0.75F).margin(0.02));
    CHECK(scene.world().get<Transform>(cart).rotation2D() == Approx(0.0F).margin(0.01));
}

TEST_CASE("Physics: the scale applies to the shapes", "[scene][physics]") {
    Scene scene("level");
    ecs::World& world = scene.world();
    const auto massWith = [&](const Collider2D& collider, Vec2 scale) {
        const ecs::Entity entity = addCrate(scene, {0.0F, 0.0F}, {.gravityScale = 0.0F}, collider);
        world.get<Transform>(entity).setScale2D(scale);
        run(scene, 1);
        const f32 mass = massOf(scene, entity);
        world.destroy(entity);
        return mass;
    };
    CHECK(massWith({.size = {1.0F, 2.0F}}, {3.0F, 0.5F}) == Approx(3.0F));
    CHECK(massWith({.size = {1.0F, 2.0F}}, {-3.0F, 0.5F}) == Approx(3.0F)); // a mirrored sprite
    // A turned box becomes a parallelogram, with the same change of area.
    CHECK(massWith({.size = {1.0F, 2.0F}, .angle = 0.4F}, {3.0F, 0.5F}) == Approx(3.0F));
    CHECK(massWith({.shape = ColliderShape::Circle}, {2.0F, 1.0F}) == Approx(kPi));
    // Lying, upright and round: a rectangle and the circle of its ends.
    CHECK(massWith({.shape = ColliderShape::Capsule, .size = {3.0F, 1.0F}}, {1.0F, 1.0F}) ==
          Approx(2.0F + (kPi * 0.25F)));
    CHECK(massWith({.shape = ColliderShape::Capsule, .size = {1.0F, 1.0F}}, {1.0F, 3.0F}) ==
          Approx(2.0F + (kPi * 0.25F)));
    CHECK(massWith({.shape = ColliderShape::Capsule}, {1.0F, 1.0F}) == Approx(kPi * 0.25F));
    CHECK(massWith({.shape = ColliderShape::Polygon, .points = {{0.0F, 0.0F}, {2.0F, 0.0F}, {0.0F, 2.0F}}},
                   {2.0F, -1.0F}) == Approx(4.0F));

    // Growing on the ground.
    static_cast<void>(addGround(scene));
    const ecs::Entity crate = addCrate(scene, {0.0F, 0.5F});
    run(scene, 60);
    world.get<Transform>(crate).setScale2D(Vec2{2.0F});
    run(scene, 240);
    CHECK(positionOf(scene, crate).y == Approx(1.0F).margin(0.02));
    CHECK(massOf(scene, crate) == Approx(4.0F));
}

TEST_CASE("Physics: chains are ground, mirrored too, and no shape of a dynamic body", "[scene][physics]") {
    Scene scene("level");
    const ecs::Entity ground = spawnAt(scene, {0.0F, 0.0F});
    scene.add<Collider2D>(ground,
                          Collider2D{.shape = ColliderShape::Chain,
                                     .points = {{10.0F, 0.0F}, {3.0F, 0.0F}, {-3.0F, 0.0F}, {-10.0F, 0.0F}}});
    scene.world().get<Transform>(ground).scale.x = -1.0F;
    const ecs::Entity ball = addCrate(scene, {0.0F, 2.0F}, {}, Collider2D{.shape = ColliderShape::Circle});
    const ecs::Entity bad =
        addCrate(scene, {5.0F, 2.0F}, {.gravityScale = 0.0F},
                 Collider2D{.shape = ColliderShape::Chain, .points = {{1.0F, 0.0F}, {0.0F, 0.0F}}});
    run(scene, 180);
    CHECK(positionOf(scene, ball).y == Approx(0.5F).margin(0.02));
    CHECK_FALSE(bodiesOf(scene).body(bad).isNull());
    CHECK(positionOf(scene, bad) == Vec2{5.0F, 2.0F});
}

TEST_CASE("Physics: a body under a parent moves in the world", "[scene][physics]") {
    Scene scene("level");
    static_cast<void>(addGround(scene));
    Transform placed{.position = {4.0F, 6.0F, 0.0F}};
    placed.setRotation2D(kPi / 2.0F);
    SECTION("turned and scaled") {
        placed.setScale2D(Vec2{2.0F});
    }
    SECTION("mirrored") {
        placed.setScale2D({-2.0F, 2.0F});
    }
    const ecs::Entity room = scene.spawn();
    scene.add<Transform>(room, placed);
    const ecs::Entity crate = addChild(scene, room, Transform{.position = {-1.0F, 0.5F, 0.0F}});
    scene.add<RigidBody2D>(crate, RigidBody2D{.linearVelocity = {1.0F, 0.0F}, .angularVelocity = 0.5F});
    scene.add<Collider2D>(crate, Collider2D{.size = Vec2{0.5F}, .friction = 0.0F});
    updateGlobalTransforms(scene.world());
    const Vec2 start = worldPositionOf(scene, crate);

    run(scene, 30);
    const physics::World2D& solver = *bodiesOf(scene).world();
    const physics::BodyHandle body = bodiesOf(scene).body(crate);
    const Vec2 middle = worldPositionOf(scene, crate);
    CHECK(middle.x == Approx(start.x + 0.5F).margin(0.01));
    CHECK(middle.y < start.y - 1.0F);
    CHECK(solver.position(body).x == Approx(middle.x).margin(1e-4));
    CHECK(solver.position(body).y == Approx(middle.y).margin(1e-4));
    CHECK(solver.rotation(body).angle() ==
          Approx((placed.scale.x < 0.0F ? -kPi / 2.0F : kPi / 2.0F) + 0.25F).margin(0.01));
    CHECK(massOf(scene, crate) == Approx(1.0F)); // half a meter, twice as large

    // The parent takes it along.
    scene.world().get<Transform>(room).position.x += 3.0F;
    scene.world().get<RigidBody2D>(crate).linearVelocity = Vec2{0.0F};
    run(scene, 1);
    CHECK(worldPositionOf(scene, crate).x == Approx(middle.x + 3.0F).margin(0.01));
}

TEST_CASE("Physics: a body under a body is written after it", "[scene][physics]") {
    Scene scene("level");
    const ecs::Entity ship = addCrate(
        scene, {0.0F, 0.0F}, {.linearVelocity = {3.0F, 0.0F}, .angularVelocity = 1.0F, .gravityScale = 0.0F});
    const ecs::Entity drone = addChild(scene, ship, Transform{.position = {0.0F, 5.0F, 0.0F}});
    scene.add<RigidBody2D>(drone, RigidBody2D{.linearVelocity = {0.0F, 1.0F}, .gravityScale = 0.0F});
    scene.add<Collider2D>(drone);
    run(scene, 60);
    CHECK(worldPositionOf(scene, ship).x == Approx(3.0F).margin(0.01));
    CHECK(worldPositionOf(scene, drone).x == Approx(0.0F).margin(0.01)); // on its own way
    CHECK(worldPositionOf(scene, drone).y == Approx(6.0F).margin(0.01));
}

TEST_CASE("Physics: forces go through the resource", "[scene][physics]") {
    Scene scene("level");
    const ecs::Entity crate = addCrate(scene, {0.0F, 0.0F}, {.gravityScale = 0.0F});
    CHECK(bodiesOf(scene).body(crate).isNull());
    run(scene, 1);
    PhysicsWorld2D& bodies = bodiesOf(scene);
    bodies.world()->applyImpulse(bodies.body(crate), {2.0F, 0.0F});
    run(scene, 60);
    CHECK(scene.world().get<RigidBody2D>(crate).linearVelocity.x == Approx(2.0F));
    CHECK(positionOf(scene, crate).x == Approx(2.0F).margin(0.01));
}

TEST_CASE("Physics: a reset scene starts without bodies and keeps its gravity", "[scene][physics]") {
    Scene scene("level");
    bodiesOf(scene).setGravity({0.0F, -1.0F});
    static_cast<void>(addCrate(scene, {0.0F, 5.0F}));
    run(scene, 10);
    REQUIRE(bodiesOf(scene).world() != nullptr);
    scene.reset();
    CHECK(bodiesOf(scene).world() == nullptr);
    CHECK(bodiesOf(scene).gravity() == Vec2{0.0F, -1.0F});
    const ecs::Entity crate = addCrate(scene, {0.0F, 5.0F});
    run(scene, 60);
    CHECK(positionOf(scene, crate).y == Approx(4.5F).margin(0.02));
}

TEST_CASE("Physics: a body is drawn between the last two steps", "[scene][physics]") {
    Scene scene("level");
    const ecs::Entity crate = addCrate(
        scene, {0.0F, 0.0F}, {.linearVelocity = {6.0F, 0.0F}, .angularVelocity = 3.0F, .gravityScale = 0.0F});
    const ecs::Entity lamp = addChild(scene, crate, Transform{.position = {0.0F, 1.0F, 0.0F}});
    ecs::World& world = scene.world();
    const auto draw = [&](f32 fraction) {
        world.resource<Time>().setFixedStepFraction(fraction);
        scene.run(ecs::Phase::PostUpdate);
        return worldPositionOf(scene, crate);
    };
    run(scene, 1);
    // From the first step on: 0.1 m a step.
    CHECK(draw(0.0F).x == Approx(0.0F).margin(1e-5));
    CHECK(draw(0.25F).x == Approx(0.025F));
    CHECK(draw(1.0F).x == Approx(0.1F));
    run(scene, 1);
    CHECK(draw(0.5F).x == Approx(0.15F));
    CHECK(positionOf(scene, crate).x == Approx(0.2F)); // where it is did not change
    const Transform drawn = Transform::fromMatrix(world.get<GlobalTransform>(crate).matrix);
    CHECK(drawn.rotation2D() == Approx(1.5F * 3.0F * kStep).margin(1e-4));
    // What hangs on it goes with it.
    CHECK(worldPositionOf(scene, lamp).x == Approx(0.15F - std::sin(1.5F * 3.0F * kStep)).margin(1e-4));

    SECTION("it does not smear when it is put elsewhere") {
        world.get<Transform>(crate).setPosition2D({50.0F, 0.0F});
        CHECK(draw(0.5F) == Vec2{50.0F, 0.0F});
        run(scene, 1);
        CHECK(draw(0.5F).x == Approx(50.05F));
    }
    SECTION("z and scale are its own") {
        world.get<Transform>(crate).position.z = 4.0F;
        world.get<Transform>(crate).setScale2D(Vec2{2.0F});
        CHECK(draw(0.5F).x == Approx(0.15F));
        const GlobalTransform& global = world.get<GlobalTransform>(crate);
        CHECK(global.translation().z == 4.0F);
        CHECK(math::length(Vec3{global.matrix[0]}) == Approx(2.0F));
    }
    SECTION("it stays where it stopped") {
        world.get<RigidBody2D>(crate).linearVelocity = Vec2{0.0F};
        world.get<RigidBody2D>(crate).angularVelocity = 0.0F;
        run(scene, 120);
        REQUIRE(bodiesOf(scene).world()->stats().awakeBodies == 0);
        CHECK(draw(0.0F) == positionOf(scene, crate));
        CHECK(draw(0.5F) == positionOf(scene, crate));
    }
    SECTION("off, it is where the last step put it") {
        world.get<RigidBody2D>(crate).interpolate = false;
        run(scene, 1);
        CHECK_FALSE(world.has<StepMotion2D>(crate));
        CHECK(draw(0.5F) == positionOf(scene, crate));
        world.get<RigidBody2D>(crate).interpolate = true;
        run(scene, 1);
        CHECK(draw(0.5F).x == Approx(0.35F));
    }
    SECTION("without a body it is where it was left") {
        world.remove<RigidBody2D>(crate);
        run(scene, 1);
        CHECK_FALSE(world.has<StepMotion2D>(crate));
        CHECK(draw(0.5F) == positionOf(scene, crate));
    }
}

TEST_CASE("Physics: smooth drawing does not change the simulation", "[scene][physics][determinism]") {
    const auto play = [](bool interpolate) {
        Scene scene("level");
        static_cast<void>(addGround(scene));
        for (u32 index = 0; index < 20; ++index) {
            const f32 step = static_cast<f32>(index);
            static_cast<void>(addCrate(scene, {step * 0.2F, 1.0F + (step * 1.1F)},
                                       {.angularVelocity = step * 0.1F, .interpolate = interpolate}));
        }
        const StateHasher hasher = StateHasher::builtIn();
        std::vector<u64> hashes;
        for (u32 frame = 0; frame < 120; ++frame) {
            scene.world().resource<Time>().setFixedStepFraction(static_cast<f32>(frame % 5) * 0.2F);
            run(scene, 1);
            hasher.hash(scene.world(), hashes);
        }
        return hashes;
    };
    CHECK(play(true) == play(false));
}

TEST_CASE("drawnTransform: turns the shorter way", "[scene][physics]") {
    Transform from;
    from.setRotation2D(math::radians(170.0F));
    Transform to;
    to.setRotation2D(math::radians(-170.0F)); // 20 degrees further
    StepMotion2D motion{.fromRotation = from.rotation, .toRotation = to.rotation};
    CHECK(std::abs(drawnTransform(to, motion, 0.5F).rotation2D()) == Approx(kPi));
    CHECK(drawnTransform(to, motion, 0.0F).rotation2D() == Approx(math::radians(170.0F)));
    CHECK(drawnTransform(to, motion, 1.0F).rotation == to.rotation);
    motion.toRotation = from.rotation; // it was turned since
    CHECK(drawnTransform(to, motion, 0.5F).rotation == to.rotation);
}

namespace {

// What the collision events of a scene said, in their order.
struct Heard {
    std::vector<std::pair<ecs::Entity, ecs::Entity>> started;
    std::vector<std::pair<ecs::Entity, ecs::Entity>> ended;
    std::vector<CollisionHit> hits;
};

void listen(Scene& scene, Heard& heard) {
    scene.systems()
        .add(ecs::Phase::Update, "listen",
             [&heard](ecs::SystemContext& context) {
                 context.readEvents<CollisionStarted>(
                     [&](const CollisionStarted& event) { heard.started.emplace_back(event.a, event.b); });
                 context.readEvents<CollisionEnded>(
                     [&](const CollisionEnded& event) { heard.ended.emplace_back(event.a, event.b); });
                 context.readEvents<CollisionHit>(
                     [&](const CollisionHit& event) { heard.hits.push_back(event); });
             })
        .readsEvents<CollisionStarted>()
        .readsEvents<CollisionEnded>()
        .readsEvents<CollisionHit>();
}

} // namespace

TEST_CASE("Physics: a bullet that hits an enemy sends one CollisionStarted", "[scene][physics]") {
    Scene scene("level");
    Heard heard;
    listen(scene, heard);
    const ecs::Entity enemy = addCrate(scene, {5.0F, 0.0F}, {.gravityScale = 0.0F});
    const ecs::Entity bullet =
        addCrate(scene, {0.0F, 0.0F}, {.linearVelocity = {30.0F, 0.0F}, .gravityScale = 0.0F, .bullet = true},
                 {.shape = ColliderShape::Circle, .size = Vec2{0.2F}, .reportHits = true});
    run(scene, 60);
    REQUIRE(heard.started.size() == 1);
    CHECK(heard.started[0] == std::pair(enemy, bullet)); // the lower id first
    REQUIRE(heard.hits.size() == 1);
    CHECK(heard.hits[0].a == enemy);
    CHECK(heard.hits[0].other(enemy) == bullet);
    CHECK(heard.hits[0].normal.x == Approx(-1.0F).margin(1e-3)); // from the enemy to the bullet
    CHECK(heard.hits[0].point.x == Approx(4.5F).margin(0.2));
    CHECK(heard.hits[0].speed == Approx(30.0F).margin(0.5));
}

TEST_CASE("Physics: what stops touching sends one CollisionEnded", "[scene][physics]") {
    Scene scene("level");
    Heard heard;
    listen(scene, heard);
    // Ground of two lines, both under the crate.
    const ecs::Entity ground = spawnAt(scene, {0.0F, 0.0F});
    scene.add<Collider2D>(ground, Collider2D{.shape = ColliderShape::Chain,
                                             .points = {{20.0F, 0.0F}, {0.0F, 0.0F}, {-20.0F, 0.0F}}});
    const ecs::Entity crate = addCrate(scene, {0.0F, 0.6F});
    run(scene, 60);
    REQUIRE(heard.started == std::vector{std::pair(ground, crate)});
    REQUIRE(heard.ended.empty());
    ecs::World& world = scene.world();

    SECTION("when it dies") {
        world.destroy(crate);
    }
    SECTION("when both die") {
        world.destroy(crate);
        world.destroy(ground);
    }
    SECTION("when it is disabled") {
        world.disable(crate);
    }
    SECTION("when it loses its collider") {
        world.remove<Collider2D>(crate);
    }
    SECTION("when it is put elsewhere") {
        world.get<Transform>(crate).setPosition2D({0.0F, 30.0F});
    }
    run(scene, 3);
    CHECK(heard.ended == std::vector{std::pair(ground, crate)});
    CHECK(heard.started.size() == 1);
}

TEST_CASE("Physics: a collider that changes while it touches sends nothing", "[scene][physics]") {
    Scene scene("level");
    Heard heard;
    listen(scene, heard);
    static_cast<void>(addGround(scene));
    const ecs::Entity crate = addCrate(scene, {0.0F, 0.5F});
    JobSystem jobs(JobSystemConfig{.workerThreads = 1});
    run(scene, 30);
    REQUIRE(heard.started.size() == 1);

    SECTION("in form") {
        for (u32 frame = 0; frame < 10; ++frame) {
            scene.world().get<Collider2D>(crate).size.x += 0.1F;
            run(scene, 1);
        }
    }
    SECTION("with the world") {
        scene.systems().setJobSystem(&jobs); // which makes it again
        run(scene, 10);
        scene.world().destroy(crate);
        run(scene, 2);
        CHECK(heard.ended.size() == 1);
        heard.ended.clear();
        scene.systems().setJobSystem(nullptr);
    }
    CHECK(heard.started.size() == 1);
    CHECK(heard.ended.empty());
}

TEST_CASE("Physics: a sensor tells what is in it", "[scene][physics]") {
    Scene scene("level");
    Heard heard;
    listen(scene, heard);
    static_cast<void>(addGround(scene));
    const ecs::Entity coin = spawnAt(scene, {3.0F, 0.5F});
    scene.add<Collider2D>(coin, Collider2D{.mask = 2, .sensor = true});
    const ecs::Entity hero =
        addCrate(scene, {0.0F, 0.5F}, {.linearVelocity = {4.0F, 0.0F}, .fixedRotation = true},
                 {.friction = 0.0F, .layer = 2});
    run(scene, 120);
    CHECK(positionOf(scene, hero).x == Approx(8.0F).margin(0.1)); // straight through
    CHECK(std::ranges::count(heard.started, std::pair(coin, hero)) == 1);
    CHECK(std::ranges::count(heard.ended, std::pair(coin, hero)) == 1);
}

TEST_CASE("Physics: events come in the same order on any number of workers",
          "[scene][physics][determinism]") {
    const auto play = [](JobSystem* jobs) {
        Scene scene("pit");
        scene.systems().setJobSystem(jobs);
        Heard heard;
        listen(scene, heard);
        static_cast<void>(addGround(scene));
        for (u32 index = 0; index < 400; ++index) {
            const u32 column = index % 20;
            const u32 row = index / 20;
            static_cast<void>(addCrate(
                scene, {(static_cast<f32>(column) * 1.1F) - 11.0F, 1.0F + (static_cast<f32>(row) * 1.1F)},
                {.angularVelocity = static_cast<f32>(index % 7) * 0.3F}, {.reportHits = index % 2 == 0}));
        }
        run(scene, 90);
        return heard;
    };
    const Heard alone = play(nullptr);
    CHECK(alone.started.size() > 400);
    CHECK(alone.ended.size() > 10);
    CHECK(alone.hits.size() > 100);
    JobSystem jobs(JobSystemConfig{.workerThreads = 3});
    const Heard shared = play(&jobs);
    CHECK(shared.started == alone.started);
    CHECK(shared.ended == alone.ended);
    CHECK(std::ranges::equal(shared.hits, alone.hits, [](const CollisionHit& x, const CollisionHit& y) {
        return x.a == y.a && x.b == y.b && x.point == y.point && x.normal == y.normal && x.speed == y.speed;
    }));
}

TEST_CASE("Physics: queries give entities", "[scene][physics]") {
    Scene scene("level");
    PhysicsWorld2D& bodies = bodiesOf(scene);
    std::vector<ecs::Entity> found;
    std::vector<PhysicsHit> hits;
    CHECK_FALSE(bodies.raycast({0.0F, 5.0F}, {0.0F, -10.0F}).has_value()); // no body yet
    CHECK_FALSE(bodies.shapeCast(physics::Circle{}, {0.0F, 5.0F}, {0.0F, -10.0F}).has_value());
    bodies.overlap(physics::Circle{}, {0.0F, 0.0F}, found);
    bodies.raycastAll({0.0F, 5.0F}, {0.0F, -10.0F}, hits);
    CHECK((found.empty() && hits.empty()));

    const ecs::Entity ground = addGround(scene);
    const ecs::Entity hero = addCrate(scene, {0.0F, 0.5F}, {.gravityScale = 0.0F});
    const ecs::Entity head = addChild(scene, hero, Transform{.position = {0.0F, 1.0F, 0.0F}});
    scene.add<Collider2D>(head, Collider2D{.shape = ColliderShape::Circle});
    const ecs::Entity area = spawnAt(scene, {0.0F, 3.0F});
    scene.add<Collider2D>(area, Collider2D{.sensor = true});
    run(scene, 1);

    const PhysicsHit hit = bodies.raycast({0.0F, 5.0F}, {0.0F, -10.0F}).value_or(PhysicsHit{});
    CHECK(hit.entity == head);
    CHECK(hit.distance == Approx(3.0F).margin(1e-3));
    CHECK(hit.normal.y == Approx(1.0F).margin(1e-3));
    const auto below = [&](const PhysicsFilter& filter) {
        return bodies.raycast({0.0F, 5.0F}, {0.0F, -10.0F}, filter).value_or(PhysicsHit{}).entity;
    };
    CHECK(below({.sensors = true}) == area);
    // The ground under the hero, whichever of its parts asks.
    CHECK(below({.ignore = hero}) == ground);
    CHECK(below({.ignore = head}) == ground);
    const PhysicsHit box = bodies.shapeCast(physics::Box{}, {0.0F, 5.0F}, {0.0F, -10.0F}, {.ignore = hero})
                               .value_or(PhysicsHit{});
    CHECK(box.entity == ground);
    CHECK(box.distance == Approx(4.5F).margin(0.02));

    bodies.raycastAll({0.0F, 5.0F}, {0.0F, -10.0F}, hits);
    REQUIRE(hits.size() == 3);
    CHECK(hits[0].entity == head);
    CHECK(hits[1].entity == hero);
    CHECK(hits[2].entity == ground);
    bodies.overlap(physics::Circle{.radius = 2.0F}, {0.0F, 0.0F}, found);
    CHECK(found == std::vector{ground, hero, head});
}

TEST_CASE("Physics: a joint holds an entity to another one", "[scene][physics][joints]") {
    Scene scene("level");
    const ecs::Entity ceiling = spawnAt(scene, {0.0F, 10.0F});
    scene.add<Collider2D>(ceiling, Collider2D{.size = {4.0F, 1.0F}});
    const ecs::Entity lamp = addCrate(scene, {1.0F, 8.0F});
    scene.add<Joint2D>(lamp, Joint2D{.other = ceiling,
                                     .anchor = {0.0F, 0.5F},
                                     .otherAnchor = {1.0F, -0.5F},
                                     .limited = true,
                                     .upper = 3.0F});
    run(scene, 240);
    CHECK(positionOf(scene, lamp).y == Approx(6.0F).margin(0.02)); // 9.5 - 3 - 0.5
    CHECK(bodiesOf(scene).world()->stats().bodies == 2);

    // A shorter rope pulls the sleeping lamp up.
    scene.world().get<Joint2D>(lamp).upper = 1.0F;
    run(scene, 240);
    CHECK(positionOf(scene, lamp).y == Approx(8.0F).margin(0.02));

    // Without its other body it holds nothing, and holds again when that is back.
    scene.world().add<ecs::Disabled>(ceiling);
    run(scene, 10);
    CHECK(positionOf(scene, lamp).y < 7.95F);
    scene.world().remove<ecs::Disabled>(ceiling);
    run(scene, 240);
    CHECK(positionOf(scene, lamp).y == Approx(8.0F).margin(0.02));

    scene.world().destroy(ceiling);
    run(scene, 60);
    CHECK(positionOf(scene, lamp).y < 6.0F);
    CHECK_FALSE(scene.world().get<Joint2D>(lamp).broken);
}

TEST_CASE("Physics: joints on children hold the body above them", "[scene][physics][joints]") {
    Scene scene("level");
    static_cast<void>(addGround(scene));
    const ecs::Entity pole = spawnAt(scene, {0.0F, 5.0F});
    scene.add<RigidBody2D>(pole, RigidBody2D{.type = BodyType::Static}); // no shape needed
    const ecs::Entity sign = addCrate(scene, {2.0F, 5.0F});
    // Turned and mirrored: the joint still sits at the left of the sign and holds it upright.
    scene.world().get<Transform>(sign).scale = {-1.0F, 1.0F, 1.0F};
    const ecs::Entity hook = addChild(
        scene, sign,
        Transform{.position = {1.0F, 0.0F, 0.0F}, .rotation = math::angleAxis(0.5F, Vec3{0.0F, 0.0F, 1.0F})});
    scene.add<Joint2D>(hook, Joint2D{.type = physics::JointType::Weld,
                                     .other = pole,
                                     .otherAnchor = {1.0F, 0.0F},
                                     .angle = -0.5F});
    run(scene, 120);
    CHECK(positionOf(scene, sign).x == Approx(2.0F).margin(0.02));
    CHECK(positionOf(scene, sign).y == Approx(5.0F).margin(0.02));
    CHECK(scene.world().get<Transform>(sign).rotation.z == Approx(0.0F).margin(0.01));
}

TEST_CASE("Physics: a broken joint sends an event and can be mended", "[scene][physics][joints]") {
    Scene scene("level");
    const ecs::Entity hook = spawnAt(scene, {0.0F, 5.0F});
    scene.add<RigidBody2D>(hook, RigidBody2D{.type = BodyType::Static});
    const ecs::Entity load = addCrate(scene, {0.0F, 4.0F});
    scene.add<Joint2D>(load, Joint2D{.other = hook, .breakForce = 50.0F});
    std::vector<JointBroken> events;
    scene.systems()
        .add(ecs::Phase::Update, "listen",
             [&](ecs::SystemContext& context) {
                 context.readEvents<JointBroken>([&](const JointBroken& event) { events.push_back(event); });
             })
        .readsEvents<JointBroken>();
    run(scene, 60);
    CHECK(events.empty());
    CHECK(positionOf(scene, load).y == Approx(4.0F).margin(0.02));

    scene.world().get<Collider2D>(load).density = 10.0F; // 98 newtons
    run(scene, 30);
    REQUIRE(events.size() == 1);
    CHECK(events[0].entity == load);
    CHECK(events[0].other == hook);
    CHECK(events[0].force > 50.0F);
    CHECK(scene.world().get<Joint2D>(load).broken);
    CHECK(positionOf(scene, load).y < 3.8F);

    Joint2D& joint = scene.world().get<Joint2D>(load);
    joint.broken = false;
    joint.breakForce = 0.0F;
    run(scene, 240);
    CHECK(events.size() == 1);
    CHECK(positionOf(scene, load).y == Approx(4.0F).margin(0.05));
}

TEST_CASE("Physics: a motor turns a wheel and the mouse drags", "[scene][physics][joints]") {
    Scene scene("level");
    static_cast<void>(addGround(scene));
    const ecs::Entity car = addCrate(scene, {0.0F, 1.2F}, {}, Collider2D{.size = {3.0F, 0.5F}});
    for (const f32 x : {-1.0F, 1.0F}) {
        const ecs::Entity wheel = addCrate(scene, {x, 0.5F}, {}, Collider2D{.shape = ColliderShape::Circle});
        scene.add<Joint2D>(wheel, Joint2D{.type = physics::JointType::Wheel,
                                          .other = car,
                                          .otherAnchor = {x, -0.7F},
                                          .motor = true,
                                          .motorSpeed = -4.0F,
                                          .spring = 4.0F});
    }
    run(scene, 120);
    CHECK(positionOf(scene, car).x > 1.5F);

    const ecs::Entity crate = addCrate(scene, {-10.0F, 0.5F});
    scene.add<Joint2D>(crate, Joint2D{.type = physics::JointType::Mouse, .otherAnchor = {-10.0F, 4.0F}});
    run(scene, 240);
    CHECK(positionOf(scene, crate).y == Approx(4.0F).margin(0.1));
    scene.world().remove<Joint2D>(crate);
    run(scene, 120);
    CHECK(positionOf(scene, crate).y < 1.0F);

    // One that joins nothing is only logged.
    scene.add<Joint2D>(crate);
    run(scene, 10);
    CHECK(positionOf(scene, crate).y == Approx(0.5F).margin(0.02));
}

namespace {

constexpr TileId kFullTile = 1;
constexpr TileId kSlopeTile = 2;
constexpr TileId kOneWayTile = 3;

// An entity with a tilemap that is ground, and its layer.
ecs::Entity addTiles(Scene& scene, Vec2 position = {0.0F, 0.0F}, Vec2 tileSize = {1.0F, 1.0F}) {
    const ecs::Entity entity = spawnAt(scene, position);
    scene.add<Tilemap>(entity, Tilemap{.tileSize = tileSize}).addLayer("ground");
    scene.add<TilemapCollider2D>(entity,
                                 TilemapCollider2D{.tiles = {{.solid = true},
                                                             {.solid = true, .shape = TileShape::Slope},
                                                             {.solid = true, .oneWay = true}}});
    return entity;
}

TilemapLayer& tilesOf(Scene& scene, ecs::Entity entity) {
    return scene.world().get<Tilemap>(entity).layers[0];
}

} // namespace

TEST_CASE("Physics: a ball rolls over a floor of tiles without a bump", "[scene][physics][tiles]") {
    Scene scene("level");
    const ecs::Entity map = addTiles(scene);
    for (i32 x = -5; x < 100; ++x) { // over the edges of four chunks
        for (i32 y = -3; y < 0; ++y) {
            tilesOf(scene, map).setTile({x, y}, kFullTile);
        }
    }
    // The same on one long box.
    Scene smooth("smooth");
    const Collider2D floor{.size = {200.0F, 1.0F}, .offset = {0.0F, -0.5F}};
    smooth.add<Collider2D>(spawnAt(smooth, {0.0F, 0.0F}), floor);
    std::array<std::array<ecs::Entity, 2>, 2> rolling{};
    for (usize i = 0; i < 2; ++i) {
        Scene& level = i == 0 ? scene : smooth;
        rolling[i][0] = addCrate(level, {0.0F, 0.25F}, {.linearVelocity = {12.0F, 0.0F}},
                                 Collider2D{.shape = ColliderShape::Circle, .size = Vec2{0.5F}});
        rolling[i][1] = addCrate(level, {3.0F, 0.25F}, {.linearVelocity = {12.0F, 0.0F}},
                                 Collider2D{.size = Vec2{0.5F}, .friction = 0.0F});
    }
    for (int frame = 0; frame < 420; ++frame) {
        run(scene, 1);
        run(smooth, 1);
        for (usize i = 0; i < 2; ++i) {
            const Vec2 tiles = positionOf(scene, rolling[0][i]);
            const Vec2 box = positionOf(smooth, rolling[1][i]);
            CHECK(tiles.y == Approx(box.y).margin(0.001));
            CHECK(tiles.x == Approx(box.x).margin(0.01));
        }
    }
    CHECK(positionOf(scene, rolling[0][0]).x > 50.0F);
    CHECK(positionOf(scene, rolling[0][1]).x > 80.0F);
}

TEST_CASE("Physics: the ground of tiles follows their changes", "[scene][physics][tiles]") {
    Scene scene("level");
    const ecs::Entity map = addTiles(scene);
    for (i32 x = 0; x < 96; ++x) {
        tilesOf(scene, map).setTile({x, -1}, kFullTile);
    }
    const ecs::Entity middle = addCrate(scene, {40.5F, 0.4F}, {}, Collider2D{.size = Vec2{0.8F}});
    const ecs::Entity edge = addCrate(scene, {63.5F, 0.4F}, {}, Collider2D{.size = Vec2{0.8F}});
    run(scene, 120);
    CHECK(positionOf(scene, middle).y == Approx(0.4F).margin(0.02));
    const physics::World2D& world = *bodiesOf(scene).world();
    REQUIRE_FALSE(world.isAwake(bodiesOf(scene).body(middle)));

    // Dug out under both, the sleeping ones too, and closed again under what fell.
    tilesOf(scene, map).setTile({40, -1}, kNoTile);
    tilesOf(scene, map).setTile({63, -1}, kNoTile);
    run(scene, 60);
    CHECK(positionOf(scene, middle).y < -2.0F);
    CHECK(positionOf(scene, edge).y < -2.0F);
    const ecs::Entity next = addCrate(scene, {40.5F, 3.0F}, {}, Collider2D{.size = Vec2{0.8F}});
    tilesOf(scene, map).setTile({40, -1}, kFullTile);
    run(scene, 120);
    CHECK(positionOf(scene, next).y == Approx(0.4F).margin(0.02));
    // A new chunk, and another layer in place of the old one.
    tilesOf(scene, map).setTile({200, -1}, kFullTile);
    run(scene, 1);
    CHECK(bodiesOf(scene).raycast({200.5F, 5.0F}, {0.0F, -10.0F}).has_value());
    TilemapLayer other("ground");
    other.setTile({200, 1}, kSlopeTile);
    tilesOf(scene, map) = other;
    run(scene, 60);
    CHECK(positionOf(scene, next).y < -2.0F);
    const PhysicsHit slope = bodiesOf(scene).raycast({200.25F, 5.0F}, {0.0F, -10.0F}).value_or(PhysicsHit{});
    CHECK(slope.entity == map);
    CHECK(slope.point.y == Approx(1.25F).margin(0.01));

    scene.world().remove<TilemapCollider2D>(map);
    run(scene, 1);
    CHECK_FALSE(bodiesOf(scene).raycast({200.25F, 5.0F}, {0.0F, -10.0F}).has_value());
}

TEST_CASE("Physics: tiles far from a change keep their ground", "[scene][physics][tiles]") {
    Scene scene("level");
    const ecs::Entity map = addTiles(scene);
    for (i32 x = 0; x < 96; ++x) {
        tilesOf(scene, map).setTile({x, 10}, kFullTile);
    }
    run(scene, 1);
    // By their shapes: a chunk that is made again gets new ones.
    const auto shapeAt = [&](f32 x) {
        const std::optional<physics::CastHit> hit =
            bodiesOf(scene).world()->raycast({x, 15.0F}, {0.0F, -10.0F});
        return hit ? hit->shape : physics::ShapeHandle{};
    };
    const physics::ShapeHandle first = shapeAt(16.5F);
    const physics::ShapeHandle second = shapeAt(48.5F);
    const physics::ShapeHandle third = shapeAt(80.5F);
    run(scene, 5);
    CHECK(shapeAt(16.5F) == first);
    tilesOf(scene, map).setTile({40, 10}, kNoTile); // in the middle of the second chunk
    run(scene, 1);
    CHECK(shapeAt(16.5F) == first);
    CHECK(shapeAt(48.5F) != second);
    CHECK(shapeAt(80.5F) == third);
    tilesOf(scene, map).setTile({64, 10}, kNoTile); // at the edge of the third one
    run(scene, 1);
    CHECK(shapeAt(16.5F) == first);
    CHECK(shapeAt(80.5F) != third);
}

TEST_CASE("Physics: tiles under a moved, scaled or mirrored entity", "[scene][physics][tiles]") {
    Scene scene("level");
    const ecs::Entity map = addTiles(scene, {10.0F, 2.0F}, {0.5F, 0.5F});
    scene.world().get<Transform>(map).scale = {-2.0F, 2.0F, 1.0F};
    for (i32 x = 0; x < 40; ++x) {
        tilesOf(scene, map).setTile({x, 0}, kFullTile);
    }
    const ecs::Entity crate = addCrate(scene, {-20.0F, 5.0F}); // over tile 30, from 10 to the left
    run(scene, 120);
    CHECK(positionOf(scene, crate).y == Approx(3.5F).margin(0.02));

    // A platform of tiles that moves, and stops nothing from below.
    const ecs::Entity lift = addTiles(scene, {30.0F, 0.0F});
    scene.add<RigidBody2D>(lift, RigidBody2D{.type = BodyType::Kinematic, .linearVelocity = {0.0F, 1.0F}});
    for (i32 x = 0; x < 4; ++x) {
        tilesOf(scene, lift).setTile({x, 0}, kOneWayTile);
    }
    const ecs::Entity rider = addCrate(scene, {32.0F, 1.6F});
    const ecs::Entity jumper = addCrate(scene, {33.2F, -2.0F}, {.linearVelocity = {0.0F, 12.0F}});
    run(scene, 180);
    const f32 top = positionOf(scene, lift).y + 1.0F;
    CHECK(top == Approx(4.0F).margin(0.02));
    CHECK(positionOf(scene, rider).y == Approx(top + 0.5F).margin(0.05));
    CHECK(positionOf(scene, jumper).y == Approx(top + 0.5F).margin(0.05));

    // Not on a dynamic body, nor of a layer that is not there: logged, and nothing else.
    scene.world().get<RigidBody2D>(lift).type = BodyType::Dynamic;
    scene.world().get<TilemapCollider2D>(map).tileLayer = "gruond";
    run(scene, 60);
    CHECK(positionOf(scene, crate).y < 3.0F);
}

TEST_CASE("Physics: the same scene repeats on any number of workers", "[scene][physics][determinism]") {
    // Enough bodies for the solver to split its work, half of them under a parent.
    const auto play = [](JobSystem* jobs, bool dropJobs) {
        Scene scene("pit");
        scene.systems().setJobSystem(jobs);
        static_cast<void>(addGround(scene));
        const ecs::Entity room = spawnAt(scene, {0.5F, 0.25F});
        for (u32 index = 0; index < 400; ++index) {
            const u32 column = index % 20;
            const u32 row = index / 20;
            const Vec2 at{(static_cast<f32>(column) * 1.1F) - 11.0F, 1.0F + (static_cast<f32>(row) * 1.1F)};
            const ecs::Entity body =
                addCrate(scene, at, {.angularVelocity = static_cast<f32>(index % 7) * 0.3F},
                         {.shape = index % 3 == 0 ? ColliderShape::Circle : ColliderShape::Box});
            if (index % 2 == 0) {
                setParent(scene.world(), body, room);
            }
        }
        const StateHasher hasher = StateHasher::builtIn();
        std::vector<u64> hashes;
        for (u32 frame = 0; frame < 60; ++frame) {
            if (dropJobs && frame == 30) {
                scene.systems().setJobSystem(nullptr);
            }
            run(scene, 1);
            hasher.hash(scene.world(), hashes);
        }
        return hashes;
    };
    const std::vector<u64> alone = play(nullptr, false);
    JobSystem jobs(JobSystemConfig{.workerThreads = 3});
    CHECK(play(&jobs, false) == alone);
    // A world is made again when the job system goes; the bodies go on from where they are.
    CHECK(play(&jobs, true).size() == alone.size());
}

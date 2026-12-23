#include <teserra/physics/world2d.hpp>

#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::physics;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;

[[nodiscard]] World2D makeWorld(const WorldDef& def = {}) {
    Result<World2D> world = World2D::create(def);
    REQUIRE(world.has_value());
    return std::move(*world);
}

ShapeHandle shape(World2D& world, BodyHandle body, const Shape& shape, const ShapeDef& def = {}) {
    const Result<ShapeHandle> added = world.addShape(body, shape, def);
    REQUIRE(added.has_value());
    return *added;
}

// A wide floor whose top is at y = 0.
BodyHandle addFloor(World2D& world, const ShapeDef& def = {}) {
    const BodyHandle floor = world.createBody({.settings = {.type = BodyType::Static}});
    shape(world, floor, Box{.size = {100.0F, 1.0F}, .center = {0.0F, -0.5F}}, def);
    return floor;
}

BodyHandle addBox(World2D& world, Vec2 position, const ShapeDef& def = {}) {
    const BodyHandle body = world.createBody({.position = position});
    shape(world, body, Box{}, def);
    return body;
}

void steps(World2D& world, int count) {
    for (int i = 0; i < count; ++i) {
        world.step(kStep);
    }
}

} // namespace

TEST_CASE("Rotation: an angle and back", "[physics]") {
    CHECK(Rotation{}.angle() == 0.0F);
    for (int i = -314; i <= 314; ++i) {
        const f32 angle = static_cast<f32>(i) * 0.01F;
        CAPTURE(angle);
        const Rotation rotation = Rotation::fromAngle(angle);
        CHECK_THAT(rotation.cos, WithinAbs(std::cos(static_cast<f64>(angle)), 1e-7));
        CHECK_THAT(rotation.sin, WithinAbs(std::sin(static_cast<f64>(angle)), 1e-7));
        CHECK_THAT(rotation.angle(), WithinAbs(angle, 1e-6));
    }
    // Counter-clockwise: a quarter turn points right to up. More than a turn is the same as the rest of it.
    CHECK(Rotation::fromAngle(std::numbers::pi_v<f32> / 2.0F).sin == 1.0F);
    CHECK_THAT(Rotation::fromAngle(20.0F).angle(), WithinAbs(20.0 - (6.0 * std::numbers::pi), 1e-6));
    // Known answers, the same bits everywhere.
    CHECK(std::bit_cast<u32>(Rotation::fromAngle(1.0F).cos) == 0x3F0A5140U);
    CHECK(std::bit_cast<u32>(Rotation::fromAngle(1.0F).sin) == 0x3F576AA4U);
}

TEST_CASE("World2D: a body falls as gravity says", "[physics]") {
    World2D world = makeWorld({.gravity = {0.0F, -10.0F}});
    const BodyHandle body = world.createBody({.position = {2.0F, 100.0F}, .user = 0xFFFF'0000'1234'5678ULL});
    shape(world, body, Circle{});
    const BodyHandle floating = world.createBody({.settings = {.gravityScale = 0.0F}});
    shape(world, floating, Circle{});
    const BodyHandle ground = addFloor(world);

    steps(world, 60);
    CHECK_THAT(world.linearVelocity(body).y, WithinAbs(-10.0, 0.01));
    CHECK_THAT(world.position(body).y, WithinAbs(95.0, 0.1));
    CHECK(world.position(body).x == 2.0F);
    CHECK(world.user(body) == 0xFFFF'0000'1234'5678ULL);
    CHECK(world.position(ground) == Vec2{0.0F});

    const auto moves = world.moves();
    const auto move = std::ranges::find(moves, body, &BodyMove::body);
    REQUIRE(move != moves.end());
    CHECK(move->user == 0xFFFF'0000'1234'5678ULL);
    CHECK(move->position == world.position(body));
    CHECK_FALSE(move->fellAsleep);
    CHECK(std::ranges::find(moves, ground, &BodyMove::body) == moves.end());

    world.step(0.0F);
    CHECK(world.moves().empty());
}

TEST_CASE("World2D: boxes stack, come to rest and wake", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle floor = addFloor(world);
    std::vector<BodyHandle> stack;
    stack.reserve(5);
    for (int i = 0; i < 5; ++i) {
        stack.push_back(addBox(world, {0.0F, 0.5F + static_cast<f32>(i)}));
    }
    CHECK(world.stats().bodies == 6);
    CHECK(world.stats().shapes == 6);

    bool slept = false;
    for (int i = 0; i < 240; ++i) {
        world.step(kStep);
        slept = slept || std::ranges::any_of(world.moves(), &BodyMove::fellAsleep);
    }
    for (int i = 0; i < 5; ++i) {
        CHECK_THAT(world.position(stack[static_cast<usize>(i)]).y, WithinAbs(0.5 + i, 0.03));
        CHECK_THAT(world.position(stack[static_cast<usize>(i)]).x, WithinAbs(0.0, 0.01));
    }
    CHECK(slept);
    CHECK(world.stats().awakeBodies == 0);
    CHECK(world.moves().empty());
    CHECK(world.stats().contacts == 5);

    world.applyImpulse(stack.back(), {0.0F, 5.0F});
    CHECK(world.isAwake(stack.back()));

    // What rested on a body falls once it is gone.
    world.destroyBody(floor);
    CHECK_FALSE(world.contains(floor));
    steps(world, 60);
    CHECK(world.position(stack.front()).y < -2.0F);
}

TEST_CASE("World2D: restitution gives the speed of a hit back", "[physics]") {
    const auto highestBounce = [](f32 restitution) {
        World2D world = makeWorld({.gravity = {0.0F, -10.0F}});
        addFloor(world);
        const BodyHandle ball = world.createBody({.position = {0.0F, 5.5F}});
        shape(world, ball, Circle{.radius = 0.5F}, {.restitution = restitution});
        steps(world, 70); // it lands after 1 second
        f32 highest = 0.0F;
        for (int i = 0; i < 90; ++i) {
            world.step(kStep);
            highest = std::max(highest, world.position(ball).y);
        }
        return highest;
    };
    CHECK(highestBounce(0.0F) < 0.6F);
    CHECK_THAT(highestBounce(1.0F), WithinAbs(5.5, 0.3));
}

TEST_CASE("World2D: friction stops what slides", "[physics]") {
    const auto slide = [](f32 friction) {
        World2D world = makeWorld();
        addFloor(world, {.friction = friction});
        const BodyHandle box = addBox(world, {0.0F, 0.5F}, {.friction = friction});
        world.setLinearVelocity(box, {5.0F, 0.0F});
        steps(world, 120);
        return world.position(box).x;
    };
    CHECK_THAT(slide(0.0F), WithinAbs(10.0, 0.2));
    CHECK(slide(0.8F) < 3.0F);
}

TEST_CASE("World2D: nothing fast passes a wall, and a bullet no moving body", "[physics]") {
    World2D world = makeWorld({.gravity = {0.0F, 0.0F}});
    const BodyHandle wall =
        world.createBody({.settings = {.type = BodyType::Static}, .position = {10.0F, 0.0F}});
    shape(world, wall, Box{.size = {0.1F, 10.0F}});
    const BodyHandle ball = world.createBody({.linearVelocity = {300.0F, 0.0F}});
    shape(world, ball, Circle{.radius = 0.1F});
    steps(world, 30);
    CHECK(world.position(ball).x < 10.0F);

    const auto hitsPlate = [](bool bullet) {
        World2D air = makeWorld({.gravity = {0.0F, 0.0F}});
        const BodyHandle plate = air.createBody({.position = {7.5F, 0.0F}});
        shape(air, plate, Box{.size = {0.1F, 4.0F}});
        const BodyHandle shot =
            air.createBody({.settings = {.bullet = bullet}, .linearVelocity = {300.0F, 0.0F}});
        shape(air, shot, Circle{.radius = 0.05F});
        steps(air, 10);
        return air.linearVelocity(plate).x > 0.0F;
    };
    CHECK(hitsPlate(true));
    CHECK_FALSE(hitsPlate(false));
}

TEST_CASE("World2D: a kinematic body carries what stands on it and is not pushed", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle lift =
        world.createBody({.settings = {.type = BodyType::Kinematic}, .linearVelocity = {0.0F, 1.0F}});
    shape(world, lift, Box{.size = {4.0F, 0.5F}});
    const BodyHandle crate = addBox(world, {0.0F, 0.75F}, {.density = 1000.0F});
    steps(world, 120);
    CHECK_THAT(world.position(lift).y, WithinAbs(2.0, 0.01));
    CHECK_THAT(world.position(crate).y, WithinAbs(2.75, 0.05));
    CHECK(world.mass(lift) == 0.0F);
}

TEST_CASE("World2D: forces, impulses and torque", "[physics]") {
    World2D world = makeWorld({.gravity = {0.0F, 0.0F}});
    const BodyHandle body = addBox(world, {0.0F, 0.0F}, {.density = 2.0F});
    CHECK_THAT(world.mass(body), WithinAbs(2.0, 1e-5));

    world.applyImpulse(body, {4.0F, 0.0F});
    CHECK_THAT(world.linearVelocity(body).x, WithinAbs(2.0, 1e-5));
    CHECK(world.angularVelocity(body) == 0.0F);

    world.applyForce(body, {0.0F, 120.0F}); // for one step: 120 N / 2 kg / 60
    steps(world, 2);
    CHECK_THAT(world.linearVelocity(body).y, WithinAbs(1.0, 1e-3));

    world.applyImpulse(body, {0.0F, 1.0F}, world.position(body) + Vec2{0.5F, 0.0F});
    CHECK(world.angularVelocity(body) > 0.0F);
    world.setAngularVelocity(body, 0.0F);
    world.applyForce(body, {0.0F, -60.0F}, world.position(body) + Vec2{0.5F, 0.0F});
    world.step(kStep);
    CHECK(world.angularVelocity(body) < 0.0F);
    world.setAngularVelocity(body, 0.0F);
    world.applyTorque(body, 10.0F);
    world.step(kStep);
    CHECK(world.angularVelocity(body) > 0.0F);
}

TEST_CASE("World2D: settings change while a body lives", "[physics]") {
    World2D world = makeWorld();
    const BodySettings first{.type = BodyType::Kinematic,
                             .linearDamping = 0.5F,
                             .angularDamping = 0.25F,
                             .gravityScale = 2.0F,
                             .fixedRotation = true,
                             .bullet = true,
                             .canSleep = false};
    const BodyHandle body = world.createBody({.settings = first, .position = {0.0F, 5.0F}});
    shape(world, body, Box{});
    CHECK(world.settings(body) == first);
    steps(world, 10);
    CHECK(world.position(body) == Vec2{0.0F, 5.0F});

    world.setSettings(body, {});
    CHECK(world.settings(body) == BodySettings{});
    CHECK(world.mass(body) > 0.0F);
    steps(world, 10);
    CHECK(world.position(body).y < 5.0F);

    world.setTransform(body, {3.0F, 4.0F}, Rotation::fromAngle(1.0F));
    CHECK(world.position(body) == Vec2{3.0F, 4.0F});
    CHECK_THAT(world.rotation(body).angle(), WithinAbs(1.0, 1e-3));
    world.setAwake(body, false);
    CHECK_FALSE(world.isAwake(body));
}

TEST_CASE("World2D: shapes collide when each one's layer is in the other's mask", "[physics]") {
    const auto falls = [](u32 layer, u32 mask) {
        World2D world = makeWorld();
        addFloor(world, {.layer = 0b01, .mask = 0b10});
        const BodyHandle box = addBox(world, {0.0F, 1.0F}, {.layer = layer, .mask = mask});
        steps(world, 60);
        return world.position(box).y < 0.0F;
    };
    CHECK_FALSE(falls(0b10, 0b01));
    CHECK(falls(0b10, 0b10));
    CHECK(falls(0b01, 0b01));
}

TEST_CASE("World2D: every shape holds a body, and a removed one no longer does", "[physics]") {
    for (const Shape& form :
         {Shape{Circle{}}, Shape{Box{}}, Shape{Capsule{}}, Shape{Capsule{.a = {}, .b = {}, .radius = 0.5F}},
          Shape{Polygon{{{-0.5F, -0.5F}, {0.0F, 0.5F}, {0.5F, -0.5F}, {0.0F, 0.0F}}}}}) {
        CAPTURE(form.index());
        World2D world = makeWorld();
        const BodyHandle floor = world.createBody({.settings = {.type = BodyType::Static}});
        const ShapeHandle ground = shape(world, floor, Box{.size = {20.0F, 1.0F}, .center = {0.0F, -0.5F}});
        const BodyHandle body = world.createBody({.position = {0.0F, 1.0F}});
        shape(world, body, form);
        CHECK(world.mass(body) > 0.0F);
        steps(world, 120);
        CHECK(world.position(body).y > 0.2F);
        CHECK(world.position(body).y < 0.6F);

        REQUIRE(world.contains(ground));
        world.removeShape(ground);
        CHECK_FALSE(world.contains(ground));
        steps(world, 60);
        CHECK(world.position(body).y < 0.0F);
    }
}

TEST_CASE("World2D: a chain holds what comes from the right of its direction", "[physics]") {
    const auto restsOn = [](const Chain& chain, Vec2 start) {
        World2D world = makeWorld();
        const BodyHandle floor = world.createBody({.settings = {.type = BodyType::Static}});
        const ShapeHandle ground = shape(world, floor, chain);
        const BodyHandle ball = world.createBody({.position = start});
        shape(world, ball, Circle{.radius = 0.25F});
        steps(world, 120);
        const bool rests = world.position(ball).y > start.y - 2.0F;
        CHECK(world.contains(ground));
        world.removeShape(ground);
        CHECK_FALSE(world.contains(ground));
        steps(world, 60);
        CHECK(world.position(ball).y < start.y - 2.0F);
        return rests;
    };
    CHECK(restsOn({.points = {{5.0F, 0.0F}, {-5.0F, 0.0F}}}, {0.0F, 1.0F}));
    CHECK(restsOn({.points = {{5.0F, 0.0F}, {-5.0F, 0.0F}}}, {4.9F, 1.0F}));
    CHECK_FALSE(restsOn({.points = {{-5.0F, 0.0F}, {5.0F, 0.0F}}}, {0.0F, 1.0F}));

    const std::vector<Vec2> outline{{-2.0F, -1.0F}, {2.0F, -1.0F}, {2.0F, 1.0F}, {-2.0F, 1.0F}};
    CHECK(restsOn({.points = outline, .closed = true}, {0.0F, 2.0F}));
    const std::vector<Vec2> room(outline.rbegin(), outline.rend());
    CHECK(restsOn({.points = room, .closed = true}, {0.0F, 0.0F}));
}

TEST_CASE("World2D: bodies slide over the joints of a chain without a bump", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle floor = world.createBody({.settings = {.type = BodyType::Static}});
    Chain ground;
    for (int i = 40; i >= 0; --i) {
        ground.points.emplace_back(static_cast<f32>(i) * 0.5F, 0.0F);
    }
    shape(world, floor, ground, {.friction = 0.0F});
    const BodyHandle box = addBox(world, {1.0F, 0.5F}, {.friction = 0.0F});
    steps(world, 30);
    world.setLinearVelocity(box, {6.0F, 0.0F});
    f32 highest = 0.0F;
    for (int i = 0; i < 150; ++i) {
        world.step(kStep);
        highest = std::max(highest, world.position(box).y);
    }
    CHECK(highest < 0.51F);
    CHECK_THAT(world.linearVelocity(box).x, WithinAbs(6.0, 0.01));
}

TEST_CASE("World2D: shapes that cannot work are errors", "[physics]") {
    constexpr f32 kNan = std::numeric_limits<f32>::quiet_NaN();
    constexpr f32 kInfinity = std::numeric_limits<f32>::infinity();
    World2D world = makeWorld();
    const BodyHandle body = world.createBody({.settings = {.type = BodyType::Static}});
    const auto refuses = [&](const Shape& shape, const ShapeDef& def = {}) {
        const Result<ShapeHandle> added = world.addShape(body, shape, def);
        return !added && added.error().code == ErrorCode::InvalidArgument &&
               added.error().module == Module::Physics;
    };
    CHECK(refuses(Circle{.radius = 0.0F}));
    CHECK(refuses(Circle{.radius = kNan}));
    CHECK(refuses(Circle{.center = {kInfinity, 0.0F}}));
    CHECK(refuses(Box{.size = {1.0F, 0.0F}}));
    CHECK(refuses(Box{.size = {-1.0F, 1.0F}}));
    CHECK(refuses(Box{.angle = kNan}));
    CHECK(refuses(Capsule{.radius = -1.0F}));
    CHECK(refuses(Capsule{.a = {kNan, 0.0F}}));
    CHECK(refuses(Polygon{}));
    CHECK(refuses(Polygon{{{0.0F, 0.0F}, {1.0F, 0.0F}}}));
    CHECK(refuses(Polygon{{{0.0F, 0.0F}, {1.0F, 0.0F}, {2.0F, 0.0F}}}));
    CHECK(refuses(Polygon{{{0.0F, 0.0F}, {0.001F, 0.0F}, {0.0F, 0.001F}}}));
    CHECK(refuses(Polygon{{{0.0F, 0.0F}, {1.0F, 0.0F}, {kNan, 1.0F}}}));
    CHECK(refuses(Polygon{std::vector<Vec2>(kMaxPolygonPoints + 1, Vec2{1.0F})}));
    CHECK(refuses(Chain{}));
    CHECK(refuses(Chain{.points = {{0.0F, 0.0F}, {0.0F, 0.0F}}}));
    CHECK(refuses(Chain{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}}, .closed = true}));
    CHECK(refuses(Chain{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F}}, .closed = true}));
    CHECK(refuses(Box{}, {.density = -1.0F}));
    CHECK(refuses(Box{}, {.friction = kNan}));
    CHECK(refuses(Box{}, {.restitution = -0.5F}));
    CHECK(world.stats().shapes == 0);

    world.setSettings(body, {.type = BodyType::Dynamic});
    CHECK(refuses(Chain{.points = {{1.0F, 0.0F}, {0.0F, 0.0F}}}));

    CHECK_FALSE(World2D::create({.gravity = {kNan, 0.0F}}).has_value());
    CHECK_FALSE(World2D::create({.subSteps = 0}).has_value());
}

TEST_CASE("World2D: handles of what is gone or elsewhere are not in the world", "[physics]") {
    World2D world = makeWorld();
    World2D other = makeWorld();
    const BodyHandle first = addBox(world, {});
    const BodyHandle foreign = addBox(other, {});
    CHECK(world.contains(first));
    CHECK_FALSE(world.contains(foreign));
    CHECK_FALSE(world.contains(BodyHandle{}));
    CHECK_FALSE(world.contains(ShapeHandle{}));
    CHECK(BodyHandle{}.isNull());

    world.destroyBody(first);
    const BodyHandle second = addBox(world, {});
    CHECK_FALSE(world.contains(first));
    CHECK(world.contains(second));
    CHECK(first != second);

    World2D moved = std::move(world);
    CHECK(moved.contains(second));
    moved = std::move(other);
    CHECK(moved.contains(foreign));
}

TEST_CASE("World2D: too many worlds are an error, and a destroyed one makes room", "[physics]") {
    std::vector<World2D> worlds;
    Result<World2D> next = World2D::create();
    while (next && worlds.size() < 1000) {
        worlds.push_back(std::move(*next));
        next = World2D::create();
    }
    REQUIRE_FALSE(next.has_value());
    CHECK(next.error().code == ErrorCode::OutOfMemory);
    CHECK(worlds.size() > 100);
    worlds.pop_back();
    CHECK(World2D::create().has_value());
}

TEST_CASE("World2D: steps of a settled size do not allocate", "[physics]") {
    World2D world = makeWorld();
    addFloor(world);
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 5; ++column) {
            addBox(world, {static_cast<f32>(column) * 1.5F, 1.0F + (static_cast<f32>(row) * 1.5F)});
        }
    }
    steps(world, 30);
    const test::AllocationCounter allocations;
    steps(world, 30);
    CHECK(allocations.count() == 0);
}

TEST_CASE("World2D: the same calls give the same bodies on every platform", "[physics]") {
    // A pyramid that a ball knocks over: contacts, friction, restitution, rotation and sleep.
    World2D world = makeWorld();
    addFloor(world);
    std::vector<BodyHandle> bodies;
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8 - row; ++column) {
            bodies.push_back(addBox(world, {static_cast<f32>(column) + static_cast<f32>(row) * 0.5F,
                                            0.5F + static_cast<f32>(row)}));
        }
    }
    const BodyHandle ball = world.createBody({.position = {-10.0F, 3.0F}, .linearVelocity = {25.0F, 2.0F}});
    shape(world, ball, Circle{.radius = 0.75F}, {.density = 5.0F, .restitution = 0.3F});
    bodies.push_back(ball);
    steps(world, 300);

    u64 hash = 0xCBF29CE484222325ULL; // FNV-1a over the bits of every body
    const auto add = [&hash](f32 value) {
        const u32 bits = std::bit_cast<u32>(value == 0.0F ? 0.0F : value);
        for (u32 shift = 0; shift < 32; shift += 8) {
            hash = (hash ^ ((bits >> shift) & 0xFFU)) * 0x100000001B3ULL;
        }
    };
    for (const BodyHandle body : bodies) {
        add(world.position(body).x);
        add(world.position(body).y);
        add(world.rotation(body).cos);
        add(world.rotation(body).sin);
        add(world.linearVelocity(body).x);
        add(world.linearVelocity(body).y);
        add(world.angularVelocity(body));
    }
    // A new version of Box2D may change it; a platform must not.
    CHECK(hash == 0x5C7DFBCC84C9DD76ULL);
}

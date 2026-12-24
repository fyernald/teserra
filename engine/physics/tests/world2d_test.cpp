#include <teserra/physics/world2d.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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

// FNV-1a over the bits of the state of every body.
u64 hashOf(const World2D& world, const std::vector<BodyHandle>& bodies) {
    u64 hash = 0xCBF29CE484222325ULL;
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
    return hash;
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
    // Three points are enough, with the longest side first or last.
    CHECK(restsOn({.points = {{-3.0F, 0.0F}, {0.0F, -2.0F}, {3.0F, 0.0F}}, .closed = true}, {0.5F, 1.0F}));
    CHECK(restsOn({.points = {{3.0F, 0.0F}, {-3.0F, 0.0F}, {0.0F, -2.0F}}, .closed = true}, {0.5F, 1.0F}));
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
    CHECK(refuses(Chain{.points = {{0.0F, 0.0F}, {1.0F, 0.0F}}, .closed = true}));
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

    // A new version of Box2D may change it; a platform must not.
    CHECK(hashOf(world, bodies) == 0x5C7DFBCC84C9DD76ULL);
}

TEST_CASE("World2D: any number of workers gives the same bodies and the same moves", "[physics][jobs]") {
    // Enough boxes and balls in a pit for steps to be shared, and a bullet through them every ten steps.
    struct Run {
        std::vector<u64> hashes;
        std::vector<u64> moved;
    };
    const auto run = [](JobSystem* jobs, u32 laterWorkers) {
        World2D world = makeWorld({.jobs = jobs});
        addFloor(world);
        const BodyHandle walls = world.createBody({.settings = {.type = BodyType::Static}});
        shape(world, walls, Box{.size = {1.0F, 100.0F}, .center = {-0.5F, 50.0F}});
        shape(world, walls, Box{.size = {1.0F, 100.0F}, .center = {26.5F, 50.0F}});
        std::vector<BodyHandle> bodies;
        for (int row = 0; row < 25; ++row) {
            for (int column = 0; column < 20; ++column) {
                const Vec2 position{1.0F + (static_cast<f32>(column) * 1.25F) +
                                        (static_cast<f32>(row % 3) * 0.25F),
                                    0.75F + (static_cast<f32>(row) * 1.25F)};
                const u64 number = bodies.size();
                bodies.push_back(world.createBody({.position = position, .user = number}));
                const bool isBall = (row + column) % 3 == 0;
                shape(world, bodies.back(), isBall ? Shape{Circle{}} : Shape{Box{}}, {.restitution = 0.25F});
            }
        }
        Run result;
        for (int i = 0; i < 120; ++i) {
            if (i == 60 && jobs != nullptr) {
                jobs->setWorkerCount(laterWorkers);
            }
            if (i % 10 == 0) {
                bodies.push_back(world.createBody({.settings = {.bullet = true},
                                                   .position = {13.0F, 60.0F},
                                                   .linearVelocity = {0.0F, -200.0F},
                                                   .user = bodies.size()}));
                shape(world, bodies.back(), Circle{.radius = 0.25F}, {.density = 10.0F});
            }
            world.step(kStep);
            result.hashes.push_back(hashOf(world, bodies));
            for (const BodyMove& move : world.moves()) {
                result.moved.push_back(move.user);
            }
        }
        return result;
    };
    const Run alone = run(nullptr, 0);
    for (const u32 workers : {0U, 1U, 3U, 7U}) {
        CAPTURE(workers);
        JobSystem jobs({.workerThreads = workers});
        const Run shared = run(&jobs, workers);
        CHECK(shared.hashes == alone.hashes);
        CHECK(shared.moved == alone.moved);
        CHECK((jobs.stats().submitted > 0) == (workers > 0));
    }
    // More workers than the world was made for, and fewer.
    for (const u32 later : {6U, 1U, 0U}) {
        CAPTURE(later);
        JobSystem jobs({.workerThreads = 3});
        CHECK(run(&jobs, later).hashes == alone.hashes);
    }
}

TEST_CASE("World2D: a few bodies are stepped without the workers, and a job can step a world",
          "[physics][jobs]") {
    JobSystem jobs({.workerThreads = 2});
    World2D world = makeWorld({.jobs = &jobs});
    addFloor(world);
    const BodyHandle box = addBox(world, {0.0F, 3.0F});
    steps(world, 30);
    CHECK(jobs.stats().submitted == 0);

    // The worker that steps a big world is one of the threads that share it.
    for (int i = 0; i < 400; ++i) {
        addBox(world, {static_cast<f32>(i % 40) * 1.5F, 6.0F + (static_cast<f32>(i % 10) * 1.5F)});
    }
    WaitGroup group;
    jobs.submit(group, [&world] { steps(world, 30); });
    jobs.wait(group);
    CHECK(jobs.stats().submitted > 30);
    CHECK_THAT(world.position(box).y, WithinAbs(0.5, 0.05));

    World2D moved = std::move(world);
    steps(moved, 5);
    CHECK(moved.contains(box));
}

TEST_CASE("World2D: a body wakes with new settings, and what rested on one that is put elsewhere falls",
          "[physics]") {
    World2D world = makeWorld();
    const BodyHandle table = world.createBody({.settings = {.type = BodyType::Static}});
    REQUIRE(world.addShape(table, Box{.size = {4.0F, 1.0F}}).has_value());
    const BodyHandle cup = world.createBody({.position = {0.0F, 1.0F}});
    // Only collides with the table's layer.
    REQUIRE(world.addShape(cup, Box{}, {.layer = 8, .mask = 1}).has_value());
    const auto rest = [&] {
        for (int step = 0; step < 300 && world.isAwake(cup); ++step) {
            world.step(1.0F / 60.0F);
        }
        REQUIRE_FALSE(world.isAwake(cup));
    };
    rest();

    BodySettings settings = world.settings(cup);
    world.setSettings(cup, settings);
    CHECK_FALSE(world.isAwake(cup)); // nothing changed
    settings.linearDamping = 0.5F;
    world.setSettings(cup, settings);
    CHECK(world.isAwake(cup));
    rest();

    world.setTransform(table, {0.0F, -10.0F}, {});
    CHECK(world.isAwake(cup));
    for (int step = 0; step < 60; ++step) {
        world.step(1.0F / 60.0F);
    }
    CHECK(world.position(cup).y < -1.0F);
}

TEST_CASE("World2D: shapes report when they begin and stop touching", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle floor = addFloor(world, {.user = 1});
    const BodyHandle ball = world.createBody({.position = {0.0F, 2.0F}});
    const ShapeHandle ballShape = shape(world, ball, Circle{}, {.user = 2});
    const auto pairs = [](std::span<const ShapeContact> contacts) {
        std::vector<std::pair<u64, u64>> result;
        for (const ShapeContact& contact : contacts) {
            result.push_back(std::minmax({contact.userA, contact.userB}));
        }
        return result;
    };
    const std::vector<std::pair<u64, u64>> theirs{{1, 2}};

    int begun = 0;
    for (int i = 0; i < 120; ++i) {
        world.step(kStep);
        if (!world.begun().empty()) {
            CHECK(pairs(world.begun()) == theirs);
            ++begun;
        }
        CHECK(world.ended().empty());
    }
    CHECK(begun == 1);

    SECTION("it leaves") {
        world.setTransform(ball, {0.0F, 5.0F}, {});
    }
    SECTION("its shape goes") {
        world.removeShape(ballShape);
    }
    SECTION("its body goes") {
        world.destroyBody(ball);
    }
    SECTION("the other body goes, and a new shape gets its place") {
        world.destroyBody(floor);
        addBox(world, {50.0F, 0.0F}, {.user = 9});
    }
    world.step(kStep);
    CHECK(pairs(world.ended()) == theirs);
    world.step(kStep);
    CHECK(world.ended().empty());
}

TEST_CASE("World2D: a sensor reports what is in it and stops nothing", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle area = world.createBody({.settings = {.type = BodyType::Static}});
    shape(world, area, Box{.size = {4.0F, 1.0F}}, {.mask = 2, .sensor = true, .user = 1});
    const BodyHandle seen = addBox(world, {-1.0F, 3.0F}, {.layer = 2, .user = 2});
    addBox(world, {1.0F, 3.0F}, {.layer = 4, .user = 3});
    CHECK(world.mass(seen) > 0.0F);
    int begun = 0;
    int ended = 0;
    for (int i = 0; i < 120; ++i) {
        world.step(kStep);
        for (const ShapeContact& contact : world.begun()) {
            CHECK(contact.userA + contact.userB == 3); // not the layer it does not look at
            ++begun;
        }
        ended += static_cast<int>(world.ended().size());
    }
    CHECK(begun == 1);
    CHECK(ended == 1);
    CHECK(world.position(seen).y < -5.0F);

    const BodyHandle light = world.createBody({});
    shape(world, light, Box{}, {.sensor = true});
    CHECK(world.mass(light) == 0.0F);
    CHECK_FALSE(world.addShape(area, Chain{.points = {{1.0F, 0.0F}, {0.0F, 0.0F}}}, {.sensor = true}));
}

TEST_CASE("World2D: hard hits have a place, a direction and a speed", "[physics]") {
    World2D world = makeWorld({.gravity = {0.0F, 0.0F}});
    const BodyHandle wall =
        world.createBody({.settings = {.type = BodyType::Static}, .position = {3.0F, 0.0F}});
    shape(world, wall, Box{}, {.user = 1});
    const bool reports = GENERATE(true, false);
    const f32 speed = GENERATE(8.0F, 0.5F);
    const BodyHandle ball = world.createBody({.linearVelocity = {speed, 0.0F}});
    shape(world, ball, Circle{}, {.reportHits = reports, .user = 2});
    std::vector<ShapeHit> hits;
    bool touched = false;
    for (int i = 0; i < 300; ++i) {
        world.step(kStep);
        hits.insert(hits.end(), world.hits().begin(), world.hits().end());
        touched = touched || !world.begun().empty();
    }
    CHECK(touched);
    if (!reports || speed < 1.0F) {
        CHECK(hits.empty());
        return;
    }
    REQUIRE(hits.size() == 1);
    CHECK_THAT(hits[0].speed, WithinAbs(8.0, 0.01));
    CHECK_THAT(hits[0].point.x, WithinAbs(2.5, 0.1));
    CHECK_THAT(hits[0].normal.x, WithinAbs(hits[0].userA == 2 ? 1.0 : -1.0, 1e-4));
}

TEST_CASE("World2D: a ray meets the nearest shape", "[physics]") {
    World2D world = makeWorld({.gravity = {0.0F, 0.0F}});
    const BodyHandle near = addBox(world, {3.0F, 0.0F}, {.user = 1});
    addBox(world, {6.0F, 0.0F}, {.layer = 2, .user = 2});
    addBox(world, {9.0F, 0.0F}, {.user = 3});
    const BodyHandle area = world.createBody({.position = {1.5F, 0.0F}});
    shape(world, area, Box{}, {.sensor = true, .user = 4});
    const auto ray = [&](const QueryFilter& filter) {
        const std::optional<CastHit> hit = world.raycast({0.0F, 0.25F}, {20.0F, 0.0F}, filter);
        return hit ? hit->user : 0;
    };

    const CastHit hit = world.raycast({0.0F, 0.25F}, {20.0F, 0.0F}).value_or(CastHit{});
    CHECK(hit.user == 1);
    CHECK(hit.body == near);
    CHECK(world.contains(hit.shape));
    CHECK_THAT(hit.distance, WithinAbs(2.5, 1e-4));
    CHECK_THAT(hit.point.x, WithinAbs(2.5, 1e-4));
    CHECK_THAT(hit.point.y, WithinAbs(0.25, 1e-4));
    CHECK_THAT(hit.normal.x, WithinAbs(-1.0, 1e-4));

    CHECK(ray({.mask = 2}) == 2);
    CHECK(ray({.sensors = true}) == 4);
    CHECK(ray({.ignore = near}) == 2);
    CHECK_FALSE(world.raycast({0.0F, 0.25F}, {2.4F, 0.0F}).has_value()); // too short
    CHECK_FALSE(world.raycast({0.0F, 5.0F}, {20.0F, 0.0F}).has_value());
    CHECK_FALSE(world.raycast({0.0F, 0.25F}, {0.0F, 0.0F}).has_value());
    // From inside the first box.
    const CastHit out = world.raycast({3.0F, 0.0F}, {20.0F, 0.0F}).value_or(CastHit{});
    CHECK(out.user == 2);

    std::vector<CastHit> all;
    world.raycastAll({12.0F, 0.0F}, {-20.0F, 0.0F}, all);
    REQUIRE(all.size() == 3);
    CHECK(all[0].user == 3);
    CHECK(all[1].user == 2);
    CHECK(all[2].user == 1);
}

TEST_CASE("World2D: a cast shape stops where it no longer fits", "[physics]") {
    World2D world = makeWorld();
    addFloor(world, {.user = 1});
    const auto down = [&](const ConvexShape& cast, Vec2 from) {
        const CastHit hit = world.shapeCast(cast, from, {0.0F, -10.0F}).value_or(CastHit{});
        CHECK(hit.user == 1);
        CHECK_THAT(hit.normal.y, WithinAbs(1.0, 1e-3));
        return hit.distance;
    };
    CHECK_THAT(down(Circle{.radius = 0.5F}, {0.0F, 3.0F}), WithinAbs(2.5, 0.01));
    CHECK_THAT(down(Box{.size = {1.0F, 2.0F}}, {0.0F, 3.0F}), WithinAbs(2.0, 0.01));
    CHECK_THAT(down(Capsule{}, {0.0F, 3.0F}), WithinAbs(2.5, 0.01));
    CHECK_THAT(down(Polygon{.points = {{-1.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, -1.0F}}}, {0.0F, 3.0F}),
               WithinAbs(2.0, 0.01));

    const CastHit inside = world.shapeCast(Circle{}, {0.0F, 0.0F}, {0.0F, -1.0F}).value_or(CastHit{});
    CHECK(inside.user == 1);
    CHECK(inside.distance == 0.0F);
    CHECK(inside.normal == Vec2{0.0F});
    CHECK_FALSE(world.shapeCast(Circle{}, {0.0F, 3.0F}, {5.0F, 0.0F}).has_value());
}

TEST_CASE("World2D: an overlap lists each shape once, in the order of their numbers", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle ground = world.createBody({.settings = {.type = BodyType::Static}});
    const ShapeHandle chain =
        shape(world, ground, Chain{.points = {{2.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}, {-1.0F, 0.0F}}},
              {.user = 7});
    // Made against the order of their numbers.
    for (u64 user = 6; user >= 1; --user) {
        addBox(world, {static_cast<f32>(user) * 0.5F, 0.5F}, {.user = user});
    }
    std::vector<OverlapHit> hits;
    hits.reserve(16);
    const auto users = [&] {
        std::vector<u64> result(hits.size());
        std::ranges::transform(hits, result.begin(), &OverlapHit::user);
        return result;
    };
    const Circle blast{.radius = 1.2F};
    {
        const test::AllocationCounter allocations;
        world.overlap(blast, {0.5F, 0.0F}, hits);
        CHECK(allocations.count() == 0);
    }
    CHECK(users() == std::vector<u64>{1, 2, 3, 4, 7});
    CHECK(hits.back().shape == chain);

    // A point, added to what is there.
    world.overlap(Circle{.radius = 0.0F}, {0.6F, 0.5F}, hits);
    CHECK(users() == std::vector<u64>{1, 2, 3, 4, 7, 1, 2});
    hits.clear();
    world.overlap(blast, {0.0F, 50.0F}, hits);
    CHECK(hits.empty());
}

TEST_CASE("World2D: queries run on many threads at once", "[physics]") {
    World2D world = makeWorld();
    addFloor(world, {.user = 1});
    for (int index = 0; index < 25; ++index) {
        addBox(world, {(static_cast<f32>(index) * 1.5F) - 20.0F, 0.5F}, {.user = 2});
    }
    steps(world, 10);
    const auto distanceAt = [&](usize index) {
        const Vec2 from{(static_cast<f32>(index) * 0.08F) - 20.0F, 10.0F};
        const std::optional<CastHit> hit = world.raycast(from, {0.0F, -20.0F});
        return hit ? hit->distance : -1.0F;
    };
    JobSystem jobs({.workerThreads = 3});
    std::vector<f32> distances(500);
    jobs.parallelFor(0, distances.size(), 8, [&](usize first, usize last) {
        for (usize index = first; index < last; ++index) {
            distances[index] = distanceAt(index);
        }
    });
    for (usize index = 0; index < distances.size(); ++index) {
        CHECK(distances[index] > 0.0F);
        CHECK(distances[index] == distanceAt(index));
    }
}

namespace {

JointHandle join(World2D& world, const JointDef& def) {
    const Result<JointHandle> joint = world.addJoint(def);
    REQUIRE(joint.has_value());
    return *joint;
}

f32 distance(Vec2 a, Vec2 b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

} // namespace

TEST_CASE("World2D: a rod keeps its length, a rope only stops at it", "[physics][joints]") {
    World2D world = makeWorld();
    const BodyHandle rod = addBox(world, {2.0F, 0.0F});
    join(world, {.b = rod, .length = 2.0F});
    const BodyHandle rope = addBox(world, {10.0F, 0.0F});
    join(world, {.b = rope, .anchorA = {10.0F, 0.5F}, .limited = true, .upper = 3.0F});
    f32 lowest = 0.0F;
    for (int step = 0; step < 240; ++step) {
        world.step(kStep);
        CHECK_THAT(distance(world.position(rod), {0.0F, 0.0F}), WithinAbs(2.0, 0.02));
        lowest = std::min(lowest, world.position(rod).y);
    }
    CHECK(lowest < -1.9F); // it swings
    CHECK_THAT(world.position(rope).y, WithinAbs(-2.5, 0.02));
    CHECK(world.stats().bodies == 2); // what holds them in the world is not one of the caller's
}

TEST_CASE("World2D: a spring gives way and comes back", "[physics][joints]") {
    World2D world = makeWorld({.gravity = {0.0F, 0.0F}});
    const BodyHandle box = addBox(world, {4.0F, 0.0F});
    join(world, {.b = box, .length = 2.0F, .spring = 2.0F, .damping = 0.2F});
    f32 nearest = 4.0F;
    for (int step = 0; step < 300; ++step) {
        world.step(kStep);
        nearest = std::min(nearest, world.position(box).x);
    }
    CHECK(nearest < 1.5F); // past its length
    CHECK_THAT(world.position(box).x, WithinAbs(2.0, 0.02));
}

TEST_CASE("World2D: a hinge holds a point, within its limits and with its motor", "[physics][joints]") {
    World2D world = makeWorld();
    const JointDef hinge{.type = JointType::Revolute, .anchorB = {-1.0F, 0.0F}};
    JointDef limited = hinge;
    limited.b = addBox(world, {1.0F, 0.0F});
    limited.limited = true;
    limited.lower = -0.5F;
    join(world, limited);
    steps(world, 240);
    CHECK_THAT(world.rotation(limited.b).angle(), WithinAbs(-0.5, 0.02));
    CHECK_THAT(distance(world.position(limited.b), {0.0F, 0.0F}), WithinAbs(1.0, 0.02));

    JointDef driven = hinge;
    driven.b = addBox(world, {21.0F, 0.0F});
    driven.anchorA = {20.0F, 0.0F};
    driven.motor = true;
    driven.motorSpeed = 2.0F;
    const JointHandle joint = join(world, driven);
    steps(world, 60);
    CHECK_THAT(world.angularVelocity(driven.b), WithinAbs(2.0, 0.02));
    driven.motorSpeed = -3.0F;
    REQUIRE(world.setJoint(joint, driven).has_value());
    steps(world, 60);
    CHECK_THAT(world.angularVelocity(driven.b), WithinAbs(-3.0, 0.02));
}

TEST_CASE("World2D: a slider moves along its axis only", "[physics][joints]") {
    World2D world = makeWorld();
    JointDef lift{.type = JointType::Prismatic,
                  .b = addBox(world, {0.0F, 0.0F}),
                  .axis = {0.0F, 2.0F}, // of any length
                  .limited = true,
                  .lower = -1.0F,
                  .upper = 3.0F};
    const JointHandle joint = join(world, lift);
    world.applyImpulse(lift.b, {3.0F, 0.0F}, {0.0F, 0.5F});
    steps(world, 120);
    CHECK_THAT(world.position(lift.b).x, WithinAbs(0.0, 0.01));
    CHECK_THAT(world.position(lift.b).y, WithinAbs(-1.0, 0.02));
    CHECK_THAT(world.rotation(lift.b).angle(), WithinAbs(0.0, 0.01));

    lift.motor = true;
    lift.motorSpeed = 1.0F;
    REQUIRE(world.setJoint(joint, lift).has_value());
    steps(world, 60);
    CHECK_THAT(world.linearVelocity(lift.b).y, WithinAbs(1.0, 0.02));
    steps(world, 240);
    CHECK_THAT(world.position(lift.b).y, WithinAbs(3.0, 0.02));
}

TEST_CASE("World2D: a weld holds bodies together, a wheel rolls on its spring", "[physics][joints]") {
    World2D world = makeWorld();
    addFloor(world);
    const BodyHandle wall =
        world.createBody({.settings = {.type = BodyType::Static}, .position = {0.0F, 5.0F}});
    const BodyHandle shelf = addBox(world, {1.0F, 5.0F});
    join(world, {.type = JointType::Weld, .a = wall, .b = shelf, .anchorA = {1.0F, 0.0F}});
    steps(world, 120);
    CHECK_THAT(world.position(shelf).y, WithinAbs(5.0, 0.02));
    CHECK_THAT(world.rotation(shelf).angle(), WithinAbs(0.0, 0.02));

    const BodyHandle car = world.createBody({.position = {10.0F, 1.2F}});
    shape(world, car, Box{.size = {3.0F, 0.5F}});
    for (const f32 x : {-1.0F, 1.0F}) {
        const BodyHandle wheel = world.createBody({.position = {10.0F + x, 0.5F}});
        shape(world, wheel, Circle{.radius = 0.5F}, {.friction = 1.0F});
        join(world, {.type = JointType::Wheel,
                     .a = car,
                     .b = wheel,
                     .anchorA = {x, -0.7F},
                     .motor = true,
                     .motorSpeed = -4.0F,
                     .spring = 4.0F});
    }
    steps(world, 180);
    CHECK(world.position(car).x > 12.0F);
    CHECK_THAT(world.linearVelocity(car).x, WithinAbs(2.0, 0.1)); // 4 radians a second on half a meter
    CHECK_THAT(world.position(car).y, WithinAbs(1.2, 0.15));
}

TEST_CASE("World2D: a mouse joint drags a point of a body", "[physics][joints]") {
    World2D world = makeWorld();
    addFloor(world);
    JointDef drag{.type = JointType::Mouse,
                  .b = addBox(world, {0.0F, 0.5F}),
                  .anchorA = {2.0F, 3.0F},
                  .anchorB = {0.0F, 0.5F},
                  .motorForce = 500.0F,
                  .damping = 1.0F};
    steps(world, 200);
    REQUIRE_FALSE(world.isAwake(drag.b));
    const JointHandle joint = join(world, drag);
    // How far the point it is held at is from where it is pulled.
    const auto away = [&] {
        const Rotation turn = world.rotation(drag.b);
        return distance(world.position(drag.b) + Vec2{-turn.sin, turn.cos} * 0.5F, drag.anchorA);
    };
    CHECK(away() > 2.0F);
    steps(world, 180);
    CHECK_THAT(away(), WithinAbs(0.0, 0.1));
    drag.anchorA = {-2.0F, 3.0F};
    REQUIRE(world.setJoint(joint, drag).has_value());
    steps(world, 180);
    CHECK_THAT(away(), WithinAbs(0.0, 0.1));
    world.removeJoint(joint);
    CHECK_FALSE(world.contains(joint));
    steps(world, 300);
    CHECK_THAT(world.position(drag.b).y, WithinAbs(0.5, 0.02));
}

TEST_CASE("World2D: a body at rest wakes for a new shape", "[physics][joints]") {
    World2D world = makeWorld();
    const BodyHandle box = addBox(world, {0.0F, -1.0F});
    join(world, {.b = box, .breakForce = 50.0F});
    steps(world, 120);
    REQUIRE_FALSE(world.isAwake(box));
    const ShapeHandle added = shape(world, box, Box{}, {.density = 10.0F});
    CHECK(world.isAwake(box));
    world.step(kStep);
    CHECK(world.broken().size() == 1); // 108 newtons
    steps(world, 1);
    world.setAwake(box, false);
    world.removeShape(added);
    CHECK(world.isAwake(box));
}

TEST_CASE("World2D: a joint breaks under too much force and goes with its body", "[physics][joints]") {
    World2D world = makeWorld();
    // Boxes of 1 kilogram: 9.81 newtons hang on each.
    const BodyHandle light = addBox(world, {0.0F, -1.0F});
    const BodyHandle heavy = addBox(world, {5.0F, -1.0F});
    const JointHandle holds = join(world, {.b = light, .breakForce = 15.0F, .user = 1});
    JointDef weak{.b = heavy, .anchorA = {5.0F, 0.0F}, .breakForce = 15.0F, .user = 2};
    const JointHandle breaks = join(world, weak);
    steps(world, 60);
    CHECK(world.contains(holds));
    CHECK(world.contains(breaks));
    weak.breakForce = 5.0F;
    REQUIRE(world.setJoint(breaks, weak).has_value());
    world.step(kStep);
    REQUIRE(world.broken().size() == 1);
    CHECK(world.broken()[0].user == 2);
    CHECK_THAT(world.broken()[0].force, WithinAbs(9.81, 0.5));
    CHECK_FALSE(world.contains(breaks));
    steps(world, 30);
    CHECK(world.broken().empty());
    CHECK(world.position(heavy).y < -1.5F);
    CHECK_THAT(world.position(light).y, WithinAbs(-1.0, 0.02));

    const JointHandle bent = join(world, {.type = JointType::Weld,
                                          .b = heavy,
                                          .anchorA = world.position(heavy) - Vec2{3.0F, 0.0F},
                                          .anchorB = {-3.0F, 0.0F},
                                          .breakTorque = 10.0F});
    steps(world, 10);
    CHECK_FALSE(world.contains(bent)); // 9.81 newtons on 3 meters

    world.destroyBody(light);
    CHECK_FALSE(world.contains(holds));
    steps(world, 2);
    CHECK(world.broken().empty());
}

TEST_CASE("World2D: joints with bad numbers are refused", "[physics][joints]") {
    World2D world = makeWorld();
    const BodyHandle a = addBox(world, {0.0F, 0.0F});
    const BodyHandle b = addBox(world, {2.0F, 0.0F});
    const auto refused = [&](const JointDef& def) { return !world.addJoint(def).has_value(); };
    CHECK(refused({.a = a}));
    CHECK(refused({.a = a, .b = a}));
    CHECK(refused({.type = JointType::Mouse, .a = a, .b = b}));
    CHECK(refused({.a = a, .b = b, .length = -1.0F}));
    CHECK(refused({.a = a, .b = b, .anchorA = {std::numeric_limits<f32>::quiet_NaN(), 0.0F}}));
    CHECK(refused({.a = a, .b = b, .limited = true, .lower = 2.0F, .upper = 1.0F}));
    CHECK(refused({.type = JointType::Wheel, .a = a, .b = b, .axis = {0.0F, 0.0F}}));

    const JointHandle joint = join(world, {.a = a, .b = b, .length = 2.0F});
    CHECK_FALSE(world.setJoint(joint, {.a = a, .b = b, .spring = -1.0F}).has_value());
    CHECK(world.contains(joint));
    // Joined bodies pass through each other unless told otherwise.
    const BodyHandle c = addBox(world, {0.5F, 0.0F});
    join(world, {.type = JointType::Weld, .a = a, .b = c, .anchorA = {0.5F, 0.0F}});
    steps(world, 30);
    CHECK_THAT(distance(world.position(a), world.position(c)), WithinAbs(0.5, 0.02));
}

TEST_CASE("World2D: a one-way chain is ground from above only", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle ground = world.createBody({.settings = {.type = BodyType::Static}});
    shape(world, ground, Chain{.points = {{20.0F, 0.0F}, {-20.0F, 0.0F}}}, {.oneWay = true});
    CHECK_FALSE(world.addShape(ground, Box{}, {.oneWay = true}).has_value());

    // Falling at 30 meters per second it still lands.
    const BodyHandle falls = addBox(world, {0.0F, 20.0F});
    world.setLinearVelocity(falls, {0.0F, -30.0F});
    // One jumps through and lands on it, one turns back halfway.
    const BodyHandle jumps = addBox(world, {4.0F, -2.0F});
    world.setLinearVelocity(jumps, {0.0F, 9.0F});
    const BodyHandle turnsBack = addBox(world, {8.0F, -2.0F});
    world.setLinearVelocity(turnsBack, {0.0F, 6.7F});
    f32 highest = -2.0F;
    for (int step = 0; step < 240; ++step) {
        world.step(kStep);
        highest = std::max(highest, world.position(turnsBack).y);
    }
    CHECK_THAT(world.position(falls).y, WithinAbs(0.5, 0.02));
    CHECK_THAT(world.position(jumps).y, WithinAbs(0.5, 0.02));
    CHECK(highest > 0.1F);
    CHECK(highest < 0.45F);
    CHECK(world.position(turnsBack).y < -5.0F);
}

TEST_CASE("World2D: a ball rolls from one chain to the next without a bump", "[physics]") {
    World2D world = makeWorld();
    const BodyHandle ground = world.createBody({.settings = {.type = BodyType::Static}});
    for (int part = 0; part < 10; ++part) {
        const f32 left = static_cast<f32>(part) * 2.0F;
        shape(world, ground,
              Chain{.points = {{left + 2.0F, 0.0F}, {left, 0.0F}},
                    .before = Vec2{left + 3.0F, 0.0F},
                    .after = Vec2{left - 1.0F, 0.0F}},
              {.friction = 0.0F});
    }
    const BodyHandle ball = world.createBody({.position = {1.0F, 0.25F}, .linearVelocity = {6.0F, 0.0F}});
    shape(world, ball, Circle{.radius = 0.25F}, {.friction = 0.0F});
    steps(world, 30);
    for (int step = 0; step < 100; ++step) {
        world.step(kStep);
        CHECK(std::abs(world.linearVelocity(ball).y) < 0.01F);
    }
    CHECK(world.position(ball).x > 12.0F);
    CHECK_THAT(world.linearVelocity(ball).x, WithinAbs(6.0, 0.01));
}

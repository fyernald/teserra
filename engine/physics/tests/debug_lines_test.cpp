// The world as lines (#981): the outline of every kind of shape, the switches, and the centers of mass.

#include <teserra/physics/world2d.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::physics;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;
constexpr DebugLinesDef kNothing{.shapes = false, .contacts = false, .joints = false};
constexpr DebugLinesDef kShapes{.contacts = false, .joints = false};

World2D makeWorld() {
    Result<World2D> world = World2D::create();
    REQUIRE(world.has_value());
    return std::move(*world);
}

BodyHandle add(World2D& world, BodyType type, Vec2 position, const Shape& shape) {
    const BodyHandle body = world.createBody({.settings = {.type = type}, .position = position});
    REQUIRE(world.addShape(body, shape).has_value());
    return body;
}

// The distance of a point to the segment from `a` to `b`.
f32 distanceTo(Vec2 point, Vec2 a, Vec2 b) {
    const Vec2 along = b - a;
    const f32 length = math::dot(along, along);
    const f32 share = length > 0.0F ? std::clamp(math::dot(point - a, along) / length, 0.0F, 1.0F) : 0.0F;
    return math::length(point - (a + (along * share)));
}

} // namespace

TEST_CASE("World2D: debug lines go round each kind of shape", "[physics][debug]") {
    World2D world = makeWorld();
    CHECK(world.debugLines().empty());

    SECTION("box") {
        add(world, BodyType::Dynamic, {2.0F, 3.0F}, Box{.size = {2.0F, 1.0F}});
        const std::span<const DebugLine> lines = world.debugLines(kShapes);
        REQUIRE(lines.size() == 4);
        for (const DebugLine& line : lines) {
            CHECK_THAT(std::abs(line.from.x - 2.0F), WithinAbs(1.0, 1e-5));
            CHECK_THAT(std::abs(line.from.y - 3.0F), WithinAbs(0.5, 1e-5));
            CHECK(line.from != line.to);
        }
        CHECK(lines[0].to == lines[1].from); // closed
        CHECK(lines[3].to == lines[0].from);
    }
    SECTION("circle, with a line that shows how it turns") {
        add(world, BodyType::Dynamic, {-1.0F, 0.0F}, Circle{.radius = 0.5F});
        const std::span<const DebugLine> lines = world.debugLines(kShapes);
        REQUIRE(lines.size() == 25);
        for (const DebugLine& line : lines.first(24)) {
            CHECK_THAT(math::length(line.from - Vec2{-1.0F, 0.0F}), WithinAbs(0.5, 1e-5));
        }
        CHECK(lines[24].from == Vec2{-1.0F, 0.0F});
        CHECK_THAT(lines[24].to.x, WithinAbs(-0.5, 1e-5));
    }
    SECTION("capsule") {
        const Capsule capsule{};
        add(world, BodyType::Dynamic, {0.0F, 0.0F}, capsule);
        const std::span<const DebugLine> lines = world.debugLines(kShapes);
        REQUIRE(lines.size() == 14); // two sides and two half circles of six
        for (const DebugLine& line : lines) {
            CHECK_THAT(distanceTo(line.from, capsule.a, capsule.b), WithinAbs(capsule.radius, 1e-5));
            CHECK_THAT(distanceTo(line.to, capsule.a, capsule.b), WithinAbs(capsule.radius, 1e-5));
        }
    }
    SECTION("chain") {
        add(world, BodyType::Static, {0.0F, 0.0F},
            Chain{.points = {{2.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}, {-1.0F, 0.0F}}});
        CHECK(world.debugLines(kShapes).size() >= 3);
    }
}

TEST_CASE("World2D: debug lines have a color for the state of the body", "[physics][debug]") {
    World2D world = makeWorld();
    add(world, BodyType::Static, {0.0F, 0.0F}, Box{});
    add(world, BodyType::Kinematic, {3.0F, 0.0F}, Box{});
    const BodyHandle crate = add(world, BodyType::Dynamic, {6.0F, 0.0F}, Box{});
    const auto colorAt = [&](f32 x) {
        const std::span<const DebugLine> lines = world.debugLines(kShapes);
        const auto found = std::ranges::find_if(
            lines, [&](const DebugLine& line) { return std::abs(line.from.x - x) < 1.0F; });
        REQUIRE(found != lines.end());
        return found->color;
    };
    const Color awake = colorAt(6.0F);
    CHECK(colorAt(0.0F) != colorAt(3.0F));
    CHECK(colorAt(0.0F) != awake);
    CHECK(colorAt(3.0F) != awake);
    world.setAwake(crate, false);
    CHECK(colorAt(6.0F) != awake);
}

TEST_CASE("World2D: contacts, joints and centers of mass are drawn when asked for", "[physics][debug]") {
    World2D world = makeWorld();
    add(world, BodyType::Static, {0.0F, -0.5F}, Box{.size = {20.0F, 1.0F}});
    const BodyHandle crate = add(world, BodyType::Dynamic, {0.0F, 0.5F}, Box{});
    // Joined to the world, for which the solver has a body of its own that must not show.
    REQUIRE(world.addJoint({.type = JointType::Revolute, .b = crate, .anchorA = {0.0F, 0.5F}}).has_value());
    for (int step = 0; step < 5; ++step) {
        world.step(kStep);
    }
    CHECK(world.stats().joints == 1);
    CHECK(world.stats().stepMilliseconds >= 0.0F);

    CHECK(world.debugLines(kNothing).empty());
    DebugLinesDef only = kNothing;
    only.contacts = true;
    const std::span<const DebugLine> contacts = world.debugLines(only);
    CHECK(contacts.size() == 6); // two points, each a cross and a normal
    for (const DebugLine& line : contacts) {
        CHECK_THAT(line.from.y, WithinAbs(0.0, 0.15));
    }
    only = kNothing;
    only.joints = true;
    CHECK_FALSE(world.debugLines(only).empty());

    only = kNothing;
    only.massCenters = true;
    only.pointSize = 0.25F;
    const std::span<const DebugLine> centers = world.debugLines(only);
    REQUIRE(centers.size() == 2); // the crate's two axes, and none for the ground
    CHECK_THAT(math::length(centers[0].from - world.position(crate)), WithinAbs(0.0, 1e-4));
    CHECK_THAT(math::length(centers[0].to - centers[0].from), WithinAbs(0.25, 1e-4));

    static_cast<void>(world.debugLines({.massCenters = true}));
    const test::AllocationCounter allocations;
    static_cast<void>(world.debugLines({.massCenters = true}));
    CHECK(allocations.count() == 0);
}

TEST_CASE("World2D: drawing a world does not change what it does", "[physics][debug]") {
    World2D plain = makeWorld();
    World2D drawn = makeWorld();
    std::vector<BodyHandle> bodies;
    for (World2D* world : {&plain, &drawn}) {
        add(*world, BodyType::Static, {0.0F, -0.5F}, Box{.size = {20.0F, 1.0F}});
        bodies.push_back(add(*world, BodyType::Dynamic, {0.2F, 3.0F}, Box{}));
        add(*world, BodyType::Dynamic, {0.0F, 1.0F}, Circle{});
    }
    for (int step = 0; step < 120; ++step) {
        plain.step(kStep);
        drawn.step(kStep);
        static_cast<void>(drawn.debugLines({.massCenters = true}));
    }
    CHECK(plain.position(bodies[0]) == drawn.position(bodies[1]));
    CHECK(plain.linearVelocity(bodies[0]) == drawn.linearVelocity(bodies[1]));
}

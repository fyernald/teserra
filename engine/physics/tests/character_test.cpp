#include <teserra/physics/character.hpp>

#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::physics;
using Catch::Matchers::WithinAbs;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;
// Of a character that stands: half its height, and the gap under it.
constexpr f32 kStands = 0.5F + 0.005F;

// A world with a hero of 0.6 by 1 meters.
struct Level {
    World2D world;
    BodyHandle hero;
    CharacterMove move;
    CharacterResult last;

    explicit Level(Vec2 start)
        : world(make()),
          hero(world.createBody({.settings = {.type = BodyType::Kinematic}, .position = start})) {
        add(hero, Capsule{.a = {0.0F, -0.2F}, .b = {0.0F, 0.2F}, .radius = 0.3F});
    }

    static World2D make() {
        Result<World2D> world = World2D::create({});
        REQUIRE(world.has_value());
        return std::move(*world);
    }

    void add(BodyHandle body, const Shape& shape, const ShapeDef& def = {}) {
        REQUIRE(world.addShape(body, shape, def).has_value());
    }

    BodyHandle addBody(const Shape& shape, const BodyDef& def, const ShapeDef& material = {}) {
        const BodyHandle body = world.createBody(def);
        add(body, shape, material);
        return body;
    }

    BodyHandle addGround(const Shape& shape, const ShapeDef& def = {}) {
        return addBody(shape, {.settings = {.type = BodyType::Static}}, def);
    }

    // One step in which the hero wants to go to the side at `speed`.
    void step(f32 speed) {
        move.velocity.x = speed;
        const Result<CharacterResult> result = moveCharacter(world, hero, move, kStep);
        REQUIRE(result.has_value());
        last = *result;
        move.velocity = last.velocity;
        move.grounded = last.grounded;
        move.groundNormal = last.groundNormal;
        move.ground = last.ground;
        world.step(kStep);
    }

    void steps(int count, f32 speed) {
        for (int i = 0; i < count; ++i) {
            step(speed);
        }
    }

    [[nodiscard]] Vec2 position() const { return world.position(hero); }
};

} // namespace

TEST_CASE("Character: falls, lands and stands", "[physics][character]") {
    Level level({0.0F, 3.0F});
    const BodyHandle floor =
        level.addGround(Box{.size = {40.0F, 1.0F}, .center = {0.0F, -0.5F}}, {.user = 7});
    level.step(0.0F);
    CHECK_FALSE(level.last.grounded);
    CHECK(level.last.velocity.y < 0.0F);
    level.steps(60, 0.0F);
    CHECK(level.last.grounded);
    CHECK(level.last.ground == floor);
    CHECK(level.last.groundUser == 7);
    CHECK(level.last.groundNormal.y > 0.999F);
    CHECK(level.last.velocity == Vec2{0.0F});
    CHECK_THAT(level.position().y, WithinAbs(kStands, 0.002));
    const Vec2 before = level.position();
    level.steps(120, 0.0F);
    CHECK(level.position() == before); // to the last bit

    // And jumps: up by v^2 / 2g.
    level.move.velocity.y = 6.0F;
    f32 highest = 0.0F;
    for (int i = 0; i < 90; ++i) {
        level.step(0.0F);
        CHECK(level.last.grounded == (level.position().y < kStands + 0.01F));
        highest = std::max(highest, level.position().y);
    }
    CHECK_THAT(highest - kStands, WithinAbs(36.0 / (2.0 * 9.81), 0.08));
}

TEST_CASE("Character: walks as fast up and down a slope as on the flat", "[physics][character]") {
    Level level({-3.0F, kStands});
    // Flat to 0, up at 45 degrees to 3, a top, down at 45 degrees, and flat again: from right to left.
    level.addGround(Chain{
        .points = {{20.0F, 0.0F}, {8.0F, 0.0F}, {5.0F, 3.0F}, {3.0F, 3.0F}, {0.0F, 0.0F}, {-20.0F, 0.0F}}});
    for (int i = 0; i < 200; ++i) {
        const f32 x = level.position().x;
        level.step(6.0F);
        CHECK(level.last.grounded);
        CHECK_THAT(level.position().x - x, WithinAbs(0.1, 0.004));
    }
    CHECK_THAT(level.position().x, WithinAbs(17.0, 0.1));
    CHECK_THAT(level.position().y, WithinAbs(kStands, 0.003));

    // It stands on a slope, and does not creep down.
    level.world.setTransform(level.hero, {1.5F, 1.5F + 0.6F}, {});
    level.steps(30, 0.0F);
    const Vec2 rests = level.position();
    CHECK(level.last.grounded);
    CHECK_THAT(level.last.groundNormal.x, WithinAbs(-std::numbers::sqrt2 / 2.0, 0.001));
    level.steps(120, 0.0F);
    CHECK_THAT(level.position().x, WithinAbs(rests.x, 0.001));
    CHECK_THAT(level.position().y, WithinAbs(rests.y, 0.001));
}

TEST_CASE("Character: slides down what is too steep, and cannot walk up", "[physics][character]") {
    Level level({-1.0F, kStands});
    // 63 degrees, from 0 up to (4, 8).
    level.addGround(Chain{.points = {{4.0F, 8.0F}, {0.0F, 0.0F}, {-20.0F, 0.0F}}});
    level.steps(120, 5.0F);
    CHECK(level.position().y < kStands + 0.2F);
    CHECK(level.last.wallNormal.x < -0.8F);
    CHECK(level.last.grounded);
    CHECK(level.last.velocity == Vec2{0.0F});
    level.world.setTransform(level.hero, {2.0F, 5.5F}, {});
    level.move.grounded = false;
    level.steps(30, 5.0F);
    CHECK_FALSE(level.last.grounded);
    level.steps(60, 5.0F); // in the time that it takes to fall
    CHECK(level.position().y < kStands + 0.2F);
    CHECK(level.last.grounded);
}

TEST_CASE("Character: walks up and down steps, and stops at higher ones", "[physics][character]") {
    Level level({-2.0F, kStands});
    level.addGround(Box{.size = {60.0F, 1.0F}, .center = {0.0F, -0.5F}});
    for (int i = 0; i < 4; ++i) { // stairs of 0.2 meters
        const f32 height = 0.2F * static_cast<f32>(i + 1);
        const f32 width = 6.0F - static_cast<f32>(i);
        level.addGround(Box{.size = {width, height}, .center = {3.0F, height * 0.5F}});
    }
    level.addGround(Box{.size = {1.0F, 0.6F}, .center = {10.0F, 0.3F}});
    f32 highest = 0.0F;
    for (int i = 0; i < 200; ++i) {
        level.step(4.0F);
        CHECK(level.last.grounded);
        highest = std::max(highest, level.position().y);
    }
    CHECK_THAT(highest, WithinAbs(0.8 + kStands, 0.01));
    CHECK_THAT(level.position().x, WithinAbs(9.5 - 0.305, 0.01));
    CHECK_THAT(level.position().y, WithinAbs(kStands, 0.003));
    CHECK(level.last.wallNormal.x < -0.99F);
    CHECK(level.last.velocity.x == 0.0F);
}

TEST_CASE("Character: walls and ceilings stop it, whatever its speed", "[physics][character]") {
    Level level({0.0F, kStands});
    level.addGround(Box{.size = {40.0F, 1.0F}, .center = {0.0F, -0.5F}});
    level.addGround(Box{.size = {0.05F, 6.0F}, .center = {5.0F, 3.0F}});
    level.addGround(Box{.size = {40.0F, 0.05F}, .center = {0.0F, 2.5F}});
    level.steps(3, 0.0F);
    level.steps(5, 300.0F); // 5 meters a step
    CHECK_THAT(level.position().x, WithinAbs(4.975 - 0.305, 0.003));
    level.move.velocity.y = 200.0F;
    level.step(0.0F);
    CHECK(level.last.ceiling);
    CHECK(level.last.velocity.y <= 0.0F);
    CHECK_THAT(level.position().y, WithinAbs(2.475 - 0.505, 0.003));
    level.steps(60, 5.0F); // against the wall it falls as fast as beside it
    CHECK(level.last.grounded);
}

TEST_CASE("Character: a moving platform takes it along", "[physics][character]") {
    Level level({0.0F, kStands});
    const BodyHandle lift = level.addBody(Box{.size = {4.0F, 1.0F}, .center = {0.0F, -0.5F}},
                                          {.settings = {.type = BodyType::Kinematic}});
    level.steps(5, 0.0F);
    for (const Vec2 velocity : {Vec2{3.0F, 0.0F}, Vec2{0.0F, 3.0F}, Vec2{-1.0F, -4.0F}, Vec2{2.0F, 1.0F}}) {
        level.world.setLinearVelocity(lift, velocity);
        for (int i = 0; i < 30; ++i) {
            level.step(0.0F);
            CHECK(level.last.grounded);
            CHECK(level.last.ground == lift);
            const Vec2 offset = level.position() - level.world.position(lift);
            CHECK_THAT(offset.x, WithinAbs(0.0, 0.003));
            CHECK_THAT(offset.y, WithinAbs(kStands, 0.003));
        }
    }
    // A jump from it keeps its speed.
    level.world.setLinearVelocity(lift, {4.0F, 0.0F});
    level.step(0.0F);
    level.move.velocity.y = 5.0F;
    const Result<CharacterResult> jump = moveCharacter(level.world, level.hero, level.move, kStep);
    REQUIRE(jump.has_value());
    CHECK_FALSE(jump->grounded);
    CHECK_THAT(jump->velocity.x, WithinAbs(4.0, 0.001));
}

TEST_CASE("Character: a wall that moves pushes it", "[physics][character]") {
    Level level({0.0F, kStands});
    level.addGround(Box{.size = {40.0F, 1.0F}, .center = {0.0F, -0.5F}});
    const BodyHandle wall =
        level.addBody(Box{.size = {1.0F, 2.0F}}, {.settings = {.type = BodyType::Kinematic},
                                                  .position = {-2.0F, 1.0F},
                                                  .linearVelocity = {3.0F, 0.0F}});
    for (int i = 0; i < 120; ++i) {
        level.step(0.0F);
        CHECK(level.position().x - level.world.position(wall).x > 0.5F + 0.3F - 0.001F);
        CHECK(level.last.grounded);
    }
    CHECK(level.position().x > 4.0F);
}

TEST_CASE("Character: pushes bodies as hard as it may", "[physics][character]") {
    Level level({0.0F, kStands});
    level.addGround(Box{.size = {80.0F, 1.0F}, .center = {0.0F, -0.5F}});
    const BodyHandle light = level.addBody(Box{}, {.position = {2.0F, 0.5F}});
    level.steps(120, 3.0F);
    CHECK(level.world.position(light).x > 5.0F);
    CHECK(level.world.position(light).y < 0.6F);
    CHECK(level.position().x < level.world.position(light).x - 0.79F);

    // 100 kilograms take more than the 50 newtons that it pushes with.
    const BodyHandle heavy = level.addBody(Box{}, {.position = {-3.0F, 0.5F}}, {.density = 100.0F});
    level.steps(200, -5.0F);
    CHECK_THAT(level.world.position(heavy).x, WithinAbs(-3.0, 0.02));
    CHECK_THAT(level.position().x, WithinAbs(-2.5 + 0.305, 0.02));

    // It stands on it, and what falls on its head stays off.
    level.world.setTransform(level.hero, {-3.0F, 3.0F}, {});
    level.move.grounded = false;
    level.steps(60, 0.0F);
    CHECK(level.last.ground == heavy);
    CHECK_THAT(level.position().y, WithinAbs(1.0 + kStands, 0.02));
}

TEST_CASE("Character: one-way ground", "[physics][character]") {
    Level level({0.0F, kStands});
    level.addGround(Box{.size = {40.0F, 1.0F}, .center = {0.0F, -0.5F}});
    level.addGround(Chain{.points = {{3.0F, 1.2F}, {-3.0F, 1.2F}}}, {.oneWay = true});
    level.steps(3, 0.0F);
    level.move.velocity.y = 7.0F;
    level.steps(90, 1.0F);
    CHECK(level.last.grounded);
    CHECK_THAT(level.position().y, WithinAbs(1.2 + kStands, 0.003));
    // Not caught by it halfway.
    level.move.dropThrough = true;
    level.steps(60, 0.0F);
    level.move.dropThrough = false;
    CHECK_THAT(level.position().y, WithinAbs(kStands, 0.003));
    level.move.velocity.y = 4.5F; // up by 1 meter: the feet do not get over it
    level.steps(90, 0.0F);
    CHECK_THAT(level.position().y, WithinAbs(kStands, 0.003));
    // Its end is no wall.
    level.world.setTransform(level.hero, {-5.0F, 1.2F}, {});
    level.move.grounded = false;
    level.move.gravityScale = 0.0F;
    level.move.velocity = {0.0F, 0.0F};
    level.steps(60, 5.0F);
    CHECK_THAT(level.position().x, WithinAbs(0.0, 0.01));
}

TEST_CASE("Character: needs a kinematic body with a round shape", "[physics][character]") {
    Level level({0.0F, 1.0F});
    const BodyHandle crate = level.addBody(Box{}, {});
    CHECK_FALSE(moveCharacter(level.world, crate, {}, kStep).has_value());
    const BodyHandle box = level.addBody(Box{}, {.settings = {.type = BodyType::Kinematic}});
    CHECK_FALSE(moveCharacter(level.world, box, {}, kStep).has_value());
    const BodyHandle ball =
        level.addBody(Circle{.radius = 0.3F}, {.settings = {.type = BodyType::Kinematic}});
    CHECK(moveCharacter(level.world, ball, {}, kStep).has_value());
}

TEST_CASE("Character: a move allocates nothing", "[physics][character][allocation]") {
    Level level({0.0F, kStands});
    level.addGround(Box{.size = {40.0F, 1.0F}, .center = {0.0F, -0.5F}});
    level.addGround(Box{.size = {1.0F, 0.2F}, .center = {2.0F, 0.1F}});
    level.steps(10, 3.0F);
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        for (int i = 0; i < 60; ++i) {
            static_cast<void>(moveCharacter(level.world, level.hero, level.move, kStep));
            level.world.step(kStep);
        }
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

TEST_CASE("Character: lands on a platform that comes up under it", "[physics][character]") {
    for (const f32 jump : {0.0F, 1.5F, -3.0F}) {
        CAPTURE(jump);
        Level level({0.0F, kStands + 0.02F});
        const BodyHandle lift = level.addBody(Box{.size = {10.0F, 1.0F}, .center = {0.0F, -0.5F}},
                                              {.settings = {.type = BodyType::Kinematic}});
        level.world.setLinearVelocity(lift, {1.0F, 2.0F});
        level.move.velocity.y = jump;
        level.steps(3, 0.0F);
        CHECK(level.last.grounded);
        CHECK(level.last.ground == lift);
        CHECK(level.last.groundVelocity == Vec2{1.0F, 2.0F});
        level.steps(60, 0.0F);
        CHECK(level.last.grounded);
        CHECK_THAT(level.position().y - level.world.position(lift).y, WithinAbs(kStands, 0.003));
    }
}

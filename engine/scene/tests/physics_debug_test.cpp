// Physics debug drawing (#981): off by default, and the solver's lines in the scene's debug draw when on.

#include <teserra/scene/physics_debug.hpp>

#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;

// The lines that a frame with one fixed step leaves in the debug draw.
usize frame(Scene& level) {
    auto& draw = level.world().resource<renderer::DebugDrawList>();
    draw.clear();
    level.world().resource<Time>().advance(kStep, kStep);
    level.run(ecs::Phase::FixedUpdate);
    level.run(ecs::Phase::PostUpdate);
    return draw.lineCount();
}

} // namespace

TEST_CASE("PhysicsDebug: draws the bodies of a scene while it is on", "[scene][physics][debug]") {
    Scene level("level");
    auto& debug = level.world().resource<PhysicsDebug>();
    debug.enabled = true;
    CHECK(frame(level) == 0); // no bodies, and no world for them
    CHECK(level.world().resource<PhysicsWorld2D>().world() == nullptr);
    debug.enabled = false;

    const ecs::Entity crate = level.spawn();
    level.add<Transform>(crate, Transform{.position = {2.0F, 5.0F, 0.0F}});
    level.add<RigidBody2D>(crate);
    level.add<Collider2D>(crate);
    CHECK(frame(level) == 0); // off by default

    debug.enabled = true;
    debug.z = 0.75F;
    const usize box = renderer::kDebugDrawCompiled ? 4 : 0;
    CHECK(frame(level) == box);
    const auto& draw = level.world().resource<renderer::DebugDrawList>();
    CHECK(std::ranges::all_of(draw.vertices(), [](const renderer::DebugVertex& vertex) {
        return vertex.position.z == 0.75F && std::abs(vertex.position.x - 2.0F) < 0.6F;
    }));

    debug.massCenters = true;
    CHECK(frame(level) == (renderer::kDebugDrawCompiled ? box + 2 : 0));
    debug.shapes = false;
    CHECK(frame(level) == (renderer::kDebugDrawCompiled ? 2U : 0U));
    // The debug draw as a whole can be off too.
    level.world().resource<renderer::DebugDrawList>().setEnabled(false);
    CHECK(frame(level) == 0);
}

namespace {

// The points of `lines`' vertices, as the outline drew them.
std::vector<Vec2> points(const renderer::DebugDrawList& lines) {
    std::vector<Vec2> result;
    for (const renderer::DebugVertex& vertex : lines.vertices()) {
        result.emplace_back(vertex.position.x, vertex.position.y);
    }
    return result;
}

bool near(Vec2 a, Vec2 b) {
    return std::abs(a.x - b.x) < 1e-4F && std::abs(a.y - b.y) < 1e-4F;
}

} // namespace

TEST_CASE("drawColliderOutline: each shape from its component alone, moved, turned and scaled",
          "[scene][physics][debug]") {
    if (!renderer::kDebugDrawCompiled) {
        SKIP("debug lines are compiled out");
    }
    renderer::DebugDrawList lines;
    const Color green{.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F};
    const Mat4 world = Transform{.position = {10.0F, 0.0F, 0.0F}, .scale = {2.0F, 2.0F, 1.0F}}.matrix();

    // A box of 1 x 2 at an offset: four sides, at the entity's place, twice its size.
    drawColliderOutline(Collider2D{.shape = ColliderShape::Box, .size = {1.0F, 2.0F}, .offset = {1.0F, 0.0F}},
                        world, lines, green);
    CHECK(lines.lineCount() == 4);
    const std::vector<Vec2> box = points(lines);
    CHECK(std::ranges::any_of(box, [](Vec2 point) { return near(point, {11.0F, -2.0F}); }));
    CHECK(std::ranges::any_of(box, [](Vec2 point) { return near(point, {13.0F, 2.0F}); }));

    // A circle: every point at the radius from the middle.
    lines.clear();
    drawColliderOutline(Collider2D{.shape = ColliderShape::Circle, .size = {1.0F, 0.5F}}, Mat4{1.0F}, lines,
                        green, 16);
    CHECK(lines.lineCount() == 16);
    for (const Vec2 point : points(lines)) {
        CHECK(std::abs(std::hypot(point.x, point.y) - 0.5F) < 1e-4F);
    }

    // A capsule 4 wide and 2 high: inside its box, touching its ends and its sides.
    lines.clear();
    drawColliderOutline(Collider2D{.shape = ColliderShape::Capsule, .size = {4.0F, 2.0F}}, Mat4{1.0F}, lines,
                        green, 16);
    const std::vector<Vec2> capsule = points(lines);
    CHECK(std::ranges::all_of(capsule, [](Vec2 point) {
        return std::abs(point.x) <= 2.0F + 1e-4F && std::abs(point.y) <= 1.0F + 1e-4F;
    }));
    CHECK(std::ranges::any_of(capsule, [](Vec2 point) { return near(point, {2.0F, 0.0F}); }));
    CHECK(std::ranges::any_of(capsule, [](Vec2 point) { return near(point, {-2.0F, 0.0F}); }));
    CHECK(std::ranges::any_of(
        capsule, [](Vec2 point) { return near(point, {0.0F, 1.0F}) || near(point, {1.0F, 1.0F}); }));

    // A polygon is closed, a chain only when it says so; a quarter turn of the shape.
    const std::vector<Vec2> triangle{{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}};
    lines.clear();
    drawColliderOutline(Collider2D{.shape = ColliderShape::Polygon,
                                   .angle = std::numbers::pi_v<f32> / 2.0F,
                                   .points = triangle},
                        Mat4{1.0F}, lines, green);
    CHECK(lines.lineCount() == 3);
    CHECK(std::ranges::any_of(points(lines), [](Vec2 point) { return near(point, {0.0F, 1.0F}); }));
    CHECK(std::ranges::any_of(points(lines), [](Vec2 point) { return near(point, {-1.0F, 0.0F}); }));
    lines.clear();
    drawColliderOutline(Collider2D{.shape = ColliderShape::Chain, .points = triangle}, Mat4{1.0F}, lines,
                        green);
    CHECK(lines.lineCount() == 2);
    lines.clear();
    drawColliderOutline(Collider2D{.shape = ColliderShape::Chain, .points = triangle, .closed = true},
                        Mat4{1.0F}, lines, green);
    CHECK(lines.lineCount() == 3);
}

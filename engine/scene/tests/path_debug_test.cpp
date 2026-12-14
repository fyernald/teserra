#include <teserra/scene/path_debug.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace teserra;
using scene::NavGrid;
using scene::PathFinder;
using scene::PathFollower;

TEST_CASE("drawPath: a line and a cross per waypoint, from the agent through the way ahead",
          "[scene][path]") {
    renderer::DebugDrawList draw;
    scene::drawPath(draw, Vec2{0.0F}, std::vector<Vec2>{}); // no way
    CHECK(draw.lineCount() == 0);

    const std::vector<Vec2> waypoints{{1.0F, 0.0F}, {1.0F, 1.0F}, {2.0F, 1.0F}};
    scene::drawPath(draw, Vec2{0.0F}, waypoints);
    // Three lines and three crosses of three lines each.
    CHECK(draw.lineCount() == (renderer::kDebugDrawCompiled ? 12 : 0));
    if constexpr (renderer::kDebugDrawCompiled) {
        const auto vertices = draw.vertices();
        CHECK(vertices[0].position == Vec3{0.0F, 0.0F, 0.0F}); // from the agent
        CHECK(vertices[1].position == Vec3{1.0F, 0.0F, 0.0F}); // to the first waypoint
    }

    // A follower draws only what is ahead of it.
    const NavGrid grid(10, 10);
    PathFinder finder;
    PathFollower follower;
    draw.clear();
    scene::drawPath(draw, follower, Vec2{1.5F, 1.5F}); // Idle: no way
    CHECK(draw.lineCount() == 0);
    follower.setTarget({8.5F, 1.5F});
    (void)follower.update(finder, grid, {1.5F, 1.5F}, 2.0F, 1.0F / 60.0F);
    scene::drawPath(draw, follower, Vec2{1.5F, 1.5F});
    CHECK(draw.lineCount() == (renderer::kDebugDrawCompiled ? 4 : 0)); // one straight line to the target

    draw.clear();
    draw.setEnabled(false);
    scene::drawPath(draw, Vec2{0.0F}, waypoints);
    CHECK(draw.lineCount() == 0);
}

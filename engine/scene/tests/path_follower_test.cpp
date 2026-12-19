// Path following (part of #586): a PathFollower walks an agent around walls to its target, searches again
// only when the target moved far enough, the grid changed or the agent lost sight of its way, and slows and
// stops at the end without overshooting.

#include <teserra/scene/path_follower.hpp>

#include <teserra/scene/nav_mesh.hpp>
#include <teserra/scene/nav_mesh_path_queue.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

constexpr f32 kDelta = 1.0F / 60.0F;

// A wall down the middle of a 12 x 12 grid with a gap at y = 9.
NavGrid wallWithGap() {
    NavGrid grid(12, 12);
    for (i32 y = 0; y < 12; ++y) {
        if (y != 9) {
            grid.setBlocked({6, y});
        }
    }
    return grid;
}

// Moves the agent by the follower's velocity for up to `frames` frames, until it arrives; false if it ever
// stood in a blocked cell.
bool walk(PathFollower& follower, PathFinder& finder, const NavGrid& grid, Vec2& position, f32 speed,
          usize frames) {
    for (usize frame = 0; frame < frames && follower.status() != PathStatus::Arrived; ++frame) {
        position += follower.update(finder, grid, position, speed, kDelta) * kDelta;
        if (grid.blocked(grid.cellAt(position))) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("PathFollower: walks around a wall to its target and stops on it", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathFinder finder;
    PathFollower follower;
    CHECK(follower.status() == PathStatus::Idle);
    Vec2 position{2.5F, 2.5F};
    CHECK(follower.update(finder, grid, position, 4.0F, kDelta) == Vec2{0.0F});

    follower.setTarget({9.5F, 2.5F});
    CHECK(follower.status() == PathStatus::Following);
    CHECK(walk(follower, finder, grid, position, 4.0F, 600));
    CHECK(follower.status() == PathStatus::Arrived);
    CHECK(math::length(position - Vec2{9.5F, 2.5F}) <= follower.params().arriveRadius);
    CHECK(follower.searchCount() == 1);
    CHECK(follower.remaining().empty());
    CHECK(follower.waypoints().size() >= 2); // a corner at the gap at least
    CHECK(follower.update(finder, grid, position, 4.0F, kDelta) == Vec2{0.0F});
}

TEST_CASE("PathFollower: a target that moves is searched again by distance and interval", "[scene][path]") {
    const NavGrid grid(20, 20);
    PathFinder finder;
    PathFollower follower({.repathDistance = 0.5F, .repathInterval = 0.25F});
    Vec2 position{1.5F, 1.5F};
    Vec2 target{15.5F, 10.5F};
    follower.setTarget(target);
    for (int frame = 0; frame < 60; ++frame) {
        target.y += 0.05F; // 3 units a second: past repathDistance between two intervals
        follower.setTarget(target);
        position += follower.update(finder, grid, position, 2.0F, kDelta) * kDelta;
    }
    // One second: the first search and about one every quarter second after it.
    CHECK(follower.searchCount() >= 4);
    CHECK(follower.searchCount() <= 5);
    // The way ends where the target was at the last search, at most an interval of its moves behind.
    CHECK(follower.waypoints().back().y == Approx(target.y).margin(1.0F));

    // A target that moves less than repathDistance is not searched again.
    PathFollower calm({.repathDistance = 1.0F});
    calm.setTarget({15.5F, 10.5F});
    (void)calm.update(finder, grid, position, 2.0F, kDelta);
    for (int frame = 0; frame < 60; ++frame) {
        calm.setTarget({15.5F, 10.5F + (0.01F * static_cast<f32>(frame))});
        (void)calm.update(finder, grid, position, 2.0F, kDelta);
    }
    CHECK(calm.searchCount() == 1);
}

TEST_CASE("PathFollower: a change of the grid is searched at once, and no way stops the agent",
          "[scene][path]") {
    NavGrid grid = wallWithGap();
    PathFinder finder;
    PathFollower follower;
    Vec2 position{2.5F, 2.5F};
    follower.setTarget({9.5F, 2.5F});
    (void)follower.update(finder, grid, position, 4.0F, kDelta);
    CHECK(follower.searchCount() == 1);

    grid.setBlocked({6, 9}); // the gap closes
    CHECK(follower.update(finder, grid, position, 4.0F, kDelta) == Vec2{0.0F});
    CHECK(follower.searchCount() == 2);
    CHECK(follower.status() == PathStatus::Unreachable);
    CHECK(follower.remaining().empty());

    // Unreachable waits for a change: the same grid and target search nothing.
    for (int frame = 0; frame < 30; ++frame) {
        (void)follower.update(finder, grid, position, 4.0F, kDelta);
    }
    CHECK(follower.searchCount() == 2);

    grid.setBlocked({6, 9}, false);
    CHECK(follower.update(finder, grid, position, 4.0F, kDelta) != Vec2{0.0F});
    CHECK(follower.status() == PathStatus::Following);
    CHECK(follower.searchCount() == 3);
}

TEST_CASE("PathFollower: an agent pushed out of sight of its way searches again", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathFinder finder;
    PathFollower follower({.repathInterval = 0.1F});
    follower.setTarget({9.5F, 2.5F});
    (void)follower.update(finder, grid, {2.5F, 2.5F}, 4.0F, kDelta);
    REQUIRE(follower.searchCount() == 1);

    // Pushed to the other side of the wall, its next waypoint (on this side) is out of sight: a search, once
    // the interval has passed.
    const Vec2 pushed{9.5F, 5.5F};
    (void)follower.update(finder, grid, pushed, 0.0F, kDelta);
    CHECK(follower.searchCount() == 1);
    for (int frame = 0; frame < 10; ++frame) {
        (void)follower.update(finder, grid, pushed, 0.0F, kDelta);
    }
    CHECK(follower.searchCount() == 2);
    CHECK(follower.waypoints().size() == 1); // straight down to the target now

    // Pushed elsewhere on its own side, its next waypoint is still in sight: no search.
    PathFollower moved({.repathInterval = 0.1F});
    moved.setTarget({9.5F, 2.5F});
    (void)moved.update(finder, grid, {2.5F, 2.5F}, 4.0F, kDelta);
    for (int frame = 0; frame < 20; ++frame) {
        (void)moved.update(finder, grid, {2.5F, 10.5F}, 0.0F, kDelta);
    }
    CHECK(moved.searchCount() == 1);

    // Without keepInSight it keeps its way.
    PathFollower blind({.repathInterval = 0.1F, .keepInSight = false});
    blind.setTarget({9.5F, 2.5F});
    (void)blind.update(finder, grid, {2.5F, 2.5F}, 4.0F, kDelta);
    for (int frame = 0; frame < 20; ++frame) {
        (void)blind.update(finder, grid, pushed, 0.0F, kDelta);
    }
    CHECK(blind.searchCount() == 1);
}

TEST_CASE("PathFollower: slows within slowRadius and does not overshoot the end", "[scene][path]") {
    const NavGrid grid(10, 10);
    PathFinder finder;
    PathFollower follower({.arriveRadius = 0.01F, .slowRadius = 2.0F});
    follower.setTarget({5.5F, 1.5F});
    // One unit from the end: half the speed.
    Vec2 velocity = follower.update(finder, grid, {4.5F, 1.5F}, 4.0F, kDelta);
    CHECK(velocity.x == Approx(2.0F));
    CHECK(velocity.y == Approx(0.0F).margin(1e-5));

    // A speed that would overshoot in one frame reaches the end exactly.
    PathFollower fast;
    fast.setTarget({5.5F, 1.5F});
    Vec2 position{5.0F, 1.5F};
    velocity = fast.update(finder, grid, position, 100.0F, kDelta);
    CHECK(velocity.x == Approx(0.5F / kDelta));
    position += velocity * kDelta;
    CHECK(fast.update(finder, grid, position, 100.0F, kDelta) == Vec2{0.0F});
    CHECK(fast.status() == PathStatus::Arrived);
}

TEST_CASE("PathFollower: arrived, it walks back when pushed and follows a target that moves away",
          "[scene][path]") {
    const NavGrid grid(10, 10);
    PathFinder finder;
    PathFollower follower;
    Vec2 position{1.5F, 1.5F};
    follower.setTarget({3.5F, 1.5F});
    REQUIRE(walk(follower, finder, grid, position, 4.0F, 300));
    REQUIRE(follower.status() == PathStatus::Arrived);

    // A small push inside arriveRadius + waypointRadius stays Arrived; a larger one walks back.
    CHECK(follower.update(finder, grid, position + Vec2{0.1F, 0.0F}, 4.0F, kDelta) == Vec2{0.0F});
    const Vec2 back = follower.update(finder, grid, position + Vec2{0.0F, 1.0F}, 4.0F, kDelta);
    CHECK(follower.status() == PathStatus::Following);
    CHECK(back.y < 0.0F);
    CHECK(follower.searchCount() == 1);

    // A target that moves away is searched again.
    position = {3.5F, 1.5F};
    follower.setTarget({3.5F, 6.5F});
    for (int frame = 0; frame < 30; ++frame) {
        (void)follower.update(finder, grid, position, 0.0F, kDelta);
    }
    CHECK(follower.searchCount() == 2);
    CHECK(follower.status() == PathStatus::Following);
}

TEST_CASE("PathFollower: stop() forgets the way, and a new target is searched at once", "[scene][path]") {
    const NavGrid grid(10, 10);
    PathFinder finder;
    PathFollower follower({.repathInterval = 10.0F});
    follower.setTarget({8.5F, 8.5F});
    (void)follower.update(finder, grid, {1.5F, 1.5F}, 2.0F, kDelta);
    follower.stop();
    CHECK(follower.status() == PathStatus::Idle);
    CHECK(follower.waypoints().empty());
    CHECK(follower.update(finder, grid, {1.5F, 1.5F}, 2.0F, kDelta) == Vec2{0.0F});

    follower.setTarget({1.5F, 8.5F});
    CHECK(follower.update(finder, grid, {1.5F, 1.5F}, 2.0F, kDelta).y > 0.0F);
    CHECK(follower.searchCount() == 2);

    // A blocked start finds no way.
    NavGrid walled(10, 10);
    walled.setBlocked({1, 1});
    PathFollower stuck;
    stuck.setTarget({8.5F, 8.5F});
    CHECK(stuck.update(finder, walled, {1.5F, 1.5F}, 2.0F, kDelta) == Vec2{0.0F});
    CHECK(stuck.status() == PathStatus::Unreachable);
}

namespace {

// The same wall as wallWithGap() as a mesh whose radius is as large as the follower's waypointRadius, so an
// agent that cuts a corner within that radius still stays out of the wall.
std::shared_ptr<const NavMesh> meshWithGap() {
    return std::make_shared<const NavMesh>(NavMesh::fromGrid(wallWithGap(), {.agentRadius = 0.3F}));
}

} // namespace

TEST_CASE("PathFollower: on a mesh it walks around a wall to its target and stops on it",
          "[scene][path][navmesh]") {
    const NavGrid grid = wallWithGap();
    const std::shared_ptr<const NavMesh> mesh = meshWithGap();
    NavMeshPathFinder finder;
    PathFollower follower;
    Vec2 position{2.5F, 2.5F};
    CHECK(follower.update(finder, *mesh, position, 4.0F, kDelta) == Vec2{0.0F});

    follower.setTarget({9.5F, 2.5F});
    for (usize frame = 0; frame < 600 && follower.status() != PathStatus::Arrived; ++frame) {
        position += follower.update(finder, *mesh, position, 4.0F, kDelta) * kDelta;
        REQUIRE_FALSE(grid.blocked(grid.cellAt(position)));
    }
    CHECK(follower.status() == PathStatus::Arrived);
    CHECK(math::length(position - Vec2{9.5F, 2.5F}) <= follower.params().arriveRadius);
    CHECK(follower.searchCount() == 1);
    CHECK(follower.waypoints().size() >= 2);
    CHECK(follower.update(finder, *mesh, position, 4.0F, kDelta) == Vec2{0.0F});

    // The same agent walks to a target it cannot reach: a closed wall.
    NavGrid closed = wallWithGap();
    closed.setBlocked({6, 9});
    const NavMesh closedMesh = NavMesh::fromGrid(closed);
    PathFollower stuck;
    stuck.setTarget({9.5F, 2.5F});
    CHECK(stuck.update(finder, closedMesh, {2.5F, 2.5F}, 4.0F, kDelta) == Vec2{0.0F});
    CHECK(stuck.status() == PathStatus::Unreachable);
}

TEST_CASE("PathFollower: on a mesh a target that moves, a push out of sight and repath() search again",
          "[scene][path][navmesh]") {
    const std::shared_ptr<const NavMesh> mesh = meshWithGap();
    NavMeshPathFinder finder;
    PathFollower follower({.repathInterval = 0.1F});
    follower.setTarget({9.5F, 2.5F});
    (void)follower.update(finder, *mesh, {2.5F, 2.5F}, 4.0F, kDelta);
    REQUIRE(follower.searchCount() == 1);

    // Pushed to the other side of the wall: its next waypoint is out of sight, a search once the interval has
    // passed.
    const Vec2 pushed{9.5F, 5.5F};
    for (int frame = 0; frame < 12; ++frame) {
        (void)follower.update(finder, *mesh, pushed, 0.0F, kDelta);
    }
    CHECK(follower.searchCount() == 2);
    CHECK(follower.waypoints().size() == 1);

    // Pushed elsewhere on its own side, still in sight: no search.
    PathFollower moved({.repathInterval = 0.1F});
    moved.setTarget({9.5F, 2.5F});
    (void)moved.update(finder, *mesh, {2.5F, 2.5F}, 4.0F, kDelta);
    for (int frame = 0; frame < 20; ++frame) {
        (void)moved.update(finder, *mesh, {2.5F, 10.5F}, 0.0F, kDelta);
    }
    CHECK(moved.searchCount() == 1);

    // A target that moves far enough is searched again.
    moved.setTarget({9.5F, 10.5F});
    (void)moved.update(finder, *mesh, {2.5F, 2.5F}, 0.0F, kDelta);
    CHECK(moved.searchCount() == 2);

    // A mesh has no revision: repath() is how a game says it passed another one.
    moved.repath();
    (void)moved.update(finder, *mesh, {2.5F, 2.5F}, 0.0F, kDelta);
    CHECK(moved.searchCount() == 3);
    PathFollower idle;
    idle.repath();
    CHECK(idle.status() == PathStatus::Idle);
    CHECK(idle.update(finder, *mesh, {2.5F, 2.5F}, 4.0F, kDelta) == Vec2{0.0F});
    CHECK(idle.searchCount() == 0);
}

TEST_CASE("PathFollower: on a mesh with a queue it waits for the search and then walks the way",
          "[scene][path][navmesh]") {
    const NavGrid grid = wallWithGap();
    const std::shared_ptr<const NavMesh> mesh = meshWithGap();
    NavMeshPathQueue queue;
    PathFollower follower;
    Vec2 position{2.5F, 2.5F};
    follower.setTarget({9.5F, 2.5F});

    // The first frame asks and stands still: there is no way yet.
    CHECK(follower.update(queue, *mesh, position, 4.0F, kDelta) == Vec2{0.0F});
    CHECK(follower.searching());
    queue.update(mesh, nullptr);

    for (usize frame = 0; frame < 600 && follower.status() != PathStatus::Arrived; ++frame) {
        position += follower.update(queue, *mesh, position, 4.0F, kDelta) * kDelta;
        queue.update(mesh, nullptr);
        REQUIRE_FALSE(grid.blocked(grid.cellAt(position)));
    }
    CHECK_FALSE(follower.searching());
    CHECK(follower.status() == PathStatus::Arrived);
    CHECK(math::length(position - Vec2{9.5F, 2.5F}) <= follower.params().arriveRadius);
    CHECK(follower.searchCount() == 1);
}

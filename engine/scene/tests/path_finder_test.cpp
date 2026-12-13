// Path finding (#634): A* on a NavGrid costs what the flow field says, never crosses a wall or cuts a corner,
// goes around costly cells, and smoothing keeps only the corners.

#include <teserra/scene/path_finder.hpp>

#include <teserra/core/random.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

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

// Every consecutive pair of `points`, starting at `from`, can be walked in a straight line.
bool allWalkable(const NavGrid& grid, Vec2 from, const std::vector<Vec2>& points) {
    Vec2 previous = from;
    for (const Vec2 point : points) {
        if (!lineOfSight(grid, previous, point)) {
            return false;
        }
        previous = point;
    }
    return true;
}

} // namespace

TEST_CASE("PathFinder: on an open grid a diagonal way costs a diagonal step per cell", "[scene][path]") {
    const NavGrid grid(10, 10);
    PathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(grid, {0.5F, 0.5F}, {9.5F, 9.5F}, way, {.smooth = false}));

    CHECK(way.size() == 9);
    CHECK(finder.lastCost() == 9 * FlowField::kDiagonalCost);
    CHECK(way.front() == Vec2{1.5F, 1.5F});
    CHECK(way.back() == Vec2{9.5F, 9.5F});
}

TEST_CASE("PathFinder: smoothing makes an open way one waypoint, the target itself", "[scene][path]") {
    const NavGrid grid(10, 10);
    PathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(grid, {0.2F, 0.7F}, {8.4F, 3.3F}, way));

    CHECK(way == std::vector<Vec2>{{8.4F, 3.3F}}); // not the cell's center: the point asked for
    CHECK(finder.lastCost() > 0);
}

TEST_CASE("PathFinder: a way goes through the gap of a wall, and every step is free", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(grid, {2.5F, 2.5F}, {9.5F, 2.5F}, way, {.smooth = false}));

    bool throughGap = false;
    for (const Vec2 point : way) {
        CHECK_FALSE(grid.blocked(grid.cellAt(point)));
        throughGap = throughGap || (grid.cellAt(point).x == 6 && grid.cellAt(point).y == 9);
    }
    CHECK(throughGap);
    CHECK(way.back() == Vec2{9.5F, 2.5F});
    CHECK(allWalkable(grid, {2.5F, 2.5F}, way));
}

TEST_CASE("PathFinder: smoothing keeps the corners of a way and nothing it can walk past", "[scene][path]") {
    const NavGrid grid = wallWithGap();
    PathFinder finder;
    std::vector<Vec2> raw;
    std::vector<Vec2> smooth;

    REQUIRE(finder.find(grid, {2.5F, 2.5F}, {9.5F, 2.5F}, raw, {.smooth = false}));
    const u32 rawCost = finder.lastCost();
    REQUIRE(finder.find(grid, {2.5F, 2.5F}, {9.5F, 2.5F}, smooth));

    CHECK(finder.lastCost() == rawCost); // the search paid the same
    CHECK(smooth.size() < raw.size());
    CHECK(smooth.size() >= 2);
    CHECK(smooth.back() == Vec2{9.5F, 2.5F});
    CHECK(allWalkable(grid, {2.5F, 2.5F}, smooth));
}

TEST_CASE("PathFinder: no way, a blocked start and a start in the goal's cell", "[scene][path]") {
    NavGrid grid(8, 8);
    for (i32 y = 0; y < 8; ++y) {
        grid.setBlocked({4, y}); // a wall with no gap
    }
    PathFinder finder;
    std::vector<Vec2> way{{1.0F, 1.0F}}; // find() clears it

    CHECK_FALSE(finder.find(grid, {1.5F, 1.5F}, {6.5F, 1.5F}, way));
    CHECK(way.empty());
    CHECK_FALSE(finder.find(grid, {4.5F, 1.5F}, {1.5F, 1.5F}, way));  // starts in the wall
    CHECK_FALSE(finder.find(grid, {-3.0F, 1.5F}, {1.5F, 1.5F}, way)); // starts outside the grid

    REQUIRE(finder.find(grid, {1.2F, 1.2F}, {1.8F, 1.9F}, way));
    CHECK(way == std::vector<Vec2>{{1.8F, 1.9F}});
    CHECK(finder.lastCost() == 0);
}

TEST_CASE("PathFinder: a blocked goal takes the nearest free cell", "[scene][path]") {
    NavGrid grid(8, 8);
    grid.setBlocked({5, 5});
    PathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(grid, {0.5F, 0.5F}, {5.4F, 5.4F}, way));

    const Vec2 end = way.back();
    CHECK_FALSE(grid.blocked(grid.cellAt(end)));
    CHECK(math::length(end - Vec2{5.4F, 5.4F}) < 1.6F);
    // A goal far inside solid cells has no free cell near it.
    NavGrid solid(8, 8);
    for (i32 y = 0; y < 8; ++y) {
        for (i32 x = 4; x < 8; ++x) {
            solid.setBlocked({x, y});
        }
    }
    CHECK_FALSE(finder.find(solid, {0.5F, 0.5F}, {7.0F, 4.0F}, way));
}

TEST_CASE("PathFinder: a way never cuts the corner between two walls", "[scene][path]") {
    NavGrid grid(2, 2);
    grid.setBlocked({1, 0});
    grid.setBlocked({0, 1});
    PathFinder finder;
    std::vector<Vec2> way;

    CHECK_FALSE(finder.find(grid, {0.5F, 0.5F}, {1.5F, 1.5F}, way));
    CHECK_FALSE(lineOfSight(grid, {0.5F, 0.5F}, {1.5F, 1.5F}));

    grid.setBlocked({0, 1}, false); // one side free: the diagonal still needs both
    CHECK_FALSE(lineOfSight(grid, {0.5F, 0.5F}, {1.5F, 1.5F}));
    REQUIRE(finder.find(grid, {0.5F, 0.5F}, {1.5F, 1.5F}, way, {.smooth = false}));
    CHECK(way.size() == 2); // up, then right
}

TEST_CASE("PathFinder: a costly cell is walked around when that is cheaper", "[scene][path]") {
    NavGrid grid(9, 3);
    for (i32 y = 0; y < 3; ++y) {
        grid.setExtraCost({4, y}, 200); // a stripe of mud across the whole way
    }
    grid.setExtraCost({4, 2}, 0); // but not at the top
    PathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(grid, {0.5F, 0.5F}, {8.5F, 0.5F}, way, {.smooth = false}));

    bool inMud = false;
    for (const Vec2 point : way) {
        const IVec2 cell = grid.cellAt(point);
        inMud = inMud || (cell.x == 4 && cell.y < 2);
    }
    CHECK_FALSE(inMud);
    CHECK(finder.lastCost() < 200);
}

TEST_CASE("PathFinder: line of sight follows the cells a segment touches", "[scene][path]") {
    NavGrid grid(10, 10);
    grid.setBlocked({5, 5});

    CHECK(lineOfSight(grid, {0.5F, 0.5F}, {4.5F, 4.5F}));
    CHECK_FALSE(lineOfSight(grid, {0.5F, 0.5F}, {9.5F, 9.5F}));  // through the blocked cell
    CHECK(lineOfSight(grid, {0.5F, 5.5F}, {9.5F, 4.4F}));        // under its row
    CHECK(lineOfSight(grid, {2.5F, 2.5F}, {2.5F, 2.5F}));        // a point
    CHECK_FALSE(lineOfSight(grid, {5.5F, 5.5F}, {1.5F, 1.5F}));  // from inside a wall
    CHECK_FALSE(lineOfSight(grid, {1.5F, 1.5F}, {12.5F, 1.5F})); // out of the grid
    // Both directions agree.
    CHECK(lineOfSight(grid, {4.5F, 4.5F}, {0.5F, 0.5F}));
    CHECK(lineOfSight(grid, {9.5F, 4.4F}, {0.5F, 5.5F}));
}

TEST_CASE("PathFinder: the cost matches the flow field's on random mazes", "[scene][path]") {
    PathFinder finder;
    FlowField field;
    std::vector<Vec2> way;
    int found = 0;
    int unreachable = 0;
    for (u64 seed = 1; seed <= 40; ++seed) {
        Random random{seed};
        NavGrid grid(24, 16);
        for (i32 y = 0; y < 16; ++y) {
            for (i32 x = 0; x < 24; ++x) {
                grid.setBlocked({x, y}, random.chance(0.28F));
                if (random.chance(0.2F)) {
                    grid.setExtraCost({x, y}, static_cast<u8>(random.range(1, 60)));
                }
            }
        }
        const IVec2 startCell{random.range(0, 23), random.range(0, 15)};
        const IVec2 goalCell{random.range(0, 23), random.range(0, 15)};
        if (grid.blocked(startCell) || grid.blocked(goalCell)) {
            continue;
        }
        const std::array<IVec2, 1> goals{goalCell};
        field.build(grid, goals);
        const u32 expected = field.cost(startCell);

        const bool ok =
            finder.find(grid, grid.centerOf(startCell), grid.centerOf(goalCell), way, {.smooth = false});

        CAPTURE(seed);
        if (expected == FlowField::kUnreachable) {
            CHECK_FALSE(ok);
            ++unreachable;
            continue;
        }
        REQUIRE(ok);
        CHECK(finder.lastCost() == expected);
        CHECK(allWalkable(grid, grid.centerOf(startCell), way));
        // Smoothing keeps a way that can be walked, and ends at the same place.
        std::vector<Vec2> smooth;
        REQUIRE(finder.find(grid, grid.centerOf(startCell), grid.centerOf(goalCell), smooth));
        CHECK(smooth.size() <= way.size());
        CHECK(smooth.back() == way.back());
        CHECK(allWalkable(grid, grid.centerOf(startCell), smooth));
        ++found;
    }
    CHECK(found > 10);
    CHECK(unreachable > 0);
}

TEST_CASE("PathFinder: a search that runs out of its limit fails and says how far it got", "[scene][path]") {
    const NavGrid grid(30, 30);
    PathFinder finder;
    std::vector<Vec2> way;

    CHECK_FALSE(finder.find(grid, {0.5F, 0.5F}, {29.5F, 0.5F}, way, {.maxExpanded = 5}));
    CHECK(finder.lastExpanded() == 5);
    CHECK(finder.find(grid, {0.5F, 0.5F}, {29.5F, 0.5F}, way));
    CHECK(finder.lastExpanded() > 5);
}

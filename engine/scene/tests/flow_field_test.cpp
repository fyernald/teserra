#include <teserra/scene/flow_field.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/scene/tilemap.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string_view>
#include <vector>

using namespace teserra;
using Catch::Approx;
using scene::AsyncFlowField;
using scene::FlowField;
using scene::NavGrid;

namespace {

// A grid from rows of text, the top row first: '#' blocks.
NavGrid gridOf(const std::vector<std::string_view>& rows, f32 cellSize = 1.0F) {
    NavGrid grid(static_cast<u32>(rows.front().size()), static_cast<u32>(rows.size()), cellSize);
    for (usize row = 0; row < rows.size(); ++row) {
        for (usize column = 0; column < rows[row].size(); ++column) {
            if (rows[row][column] == '#') {
                grid.setBlocked({static_cast<i32>(column), static_cast<i32>(rows.size() - 1 - row)});
            }
        }
    }
    return grid;
}

// Follows the field's directions from `cell`; true when it arrives on `goal` through free cells only.
bool walks(const FlowField& field, IVec2 cell, IVec2 goal) {
    const NavGrid& grid = field.grid();
    for (u32 step = 0; step <= grid.width() * grid.height(); ++step) {
        if (cell == goal) {
            return true;
        }
        const Vec2 way = field.direction(cell);
        const IVec2 next = cell + IVec2{way.x > 0.1F ? 1 : (way.x < -0.1F ? -1 : 0),
                                        way.y > 0.1F ? 1 : (way.y < -0.1F ? -1 : 0)};
        const bool diagonal = next.x != cell.x && next.y != cell.y;
        const u32 cost = diagonal ? FlowField::kDiagonalCost : FlowField::kStraightCost;
        // Free cells only, no corner cut, and every step on a shortest way.
        if (next == cell || grid.blocked(next) || grid.blocked({next.x, cell.y}) ||
            grid.blocked({cell.x, next.y}) || field.cost(next) + cost != field.cost(cell)) {
            return false;
        }
        cell = next;
    }
    return false;
}

std::vector<std::string_view> maze() {
    return {
        "..........", //
        ".########.", //
        ".#......#.", //
        ".#.####.#.", //
        ".#.#..#.#.", //
        ".#.#..#.#.", //
        ".#.##.#.#.", //
        ".#....#.#.", //
        ".######.#.", //
        "........#.", //
    };
}

} // namespace

TEST_CASE("FlowField: every reachable cell leads to the goal around the walls", "[scene][flow_field]") {
    const NavGrid grid = gridOf(maze());
    FlowField field;
    const IVec2 goal{4, 5};
    field.build(grid, std::vector<IVec2>{goal});

    u32 free = 0;
    for (i32 y = 0; y < 10; ++y) {
        for (i32 x = 0; x < 10; ++x) {
            if (!grid.blocked({x, y})) {
                ++free;
                REQUIRE(field.cost({x, y}) != FlowField::kUnreachable);
                CHECK(walks(field, {x, y}, goal));
            } else {
                CHECK(field.cost({x, y}) == FlowField::kUnreachable);
            }
        }
    }
    CHECK(free > 50);
    CHECK(field.cost(goal) == 0);
    CHECK(field.direction(goal) == Vec2{});
}

TEST_CASE("FlowField: walled-off cells are unreachable and have no direction", "[scene][flow_field]") {
    const NavGrid grid = gridOf({
        "..#..", //
        "..#..", //
        "..#..", //
    });
    FlowField field;
    field.build(grid, std::vector<IVec2>{{0, 0}});

    CHECK(field.cost({1, 2}) != FlowField::kUnreachable);
    CHECK(field.cost({3, 0}) == FlowField::kUnreachable);
    CHECK(field.cost({4, 2}) == FlowField::kUnreachable);
    CHECK(field.direction({4, 1}) == Vec2{});
    CHECK(field.sample(grid.centerOf({4, 1})) == Vec2{});
    CHECK(field.cost({-1, 0}) == FlowField::kUnreachable);
    CHECK(field.cost({0, 3}) == FlowField::kUnreachable);
}

TEST_CASE("FlowField: a diagonal never cuts a corner", "[scene][flow_field]") {
    // From (0, 0) to (1, 1): the diagonal passes the wall at (1, 0), so the way goes up first.
    const NavGrid grid = gridOf({
        "..", //
        ".#", //
    });
    FlowField field;
    field.build(grid, std::vector<IVec2>{{1, 1}});

    CHECK(field.cost({0, 0}) == 2 * FlowField::kStraightCost);
    CHECK(field.direction({0, 0}) == Vec2{0.0F, 1.0F});
    CHECK(field.direction({0, 1}) == Vec2{1.0F, 0.0F});

    // With the cell free, the diagonal is taken and costs less.
    NavGrid open = grid;
    open.setBlocked({1, 0}, false);
    field.build(open, std::vector<IVec2>{{1, 1}});
    CHECK(field.cost({0, 0}) == FlowField::kDiagonalCost);
    CHECK(field.direction({0, 0}).x == Approx(field.direction({0, 0}).y));
    CHECK(field.direction({0, 0}).x > 0.7F);
}

TEST_CASE("FlowField: each cell heads for its nearest goal", "[scene][flow_field]") {
    const NavGrid grid(9, 1);
    FlowField field;
    field.build(grid, std::vector<IVec2>{{0, 0}, {8, 0}, {20, 0}});

    CHECK(field.direction({2, 0}) == Vec2{-1.0F, 0.0F});
    CHECK(field.direction({6, 0}) == Vec2{1.0F, 0.0F});
    CHECK(field.cost({2, 0}) == 2 * FlowField::kStraightCost);
    CHECK(field.cost({6, 0}) == 2 * FlowField::kStraightCost);
}

TEST_CASE("FlowField: sample() blends the directions around a world position", "[scene][flow_field]") {
    NavGrid grid(4, 4, 2.0F, {10.0F, -4.0F});
    CHECK(grid.cellAt({10.5F, -3.5F}) == IVec2{0, 0});
    CHECK(grid.cellAt({9.9F, -3.5F}) == IVec2{-1, 0});
    CHECK(grid.centerOf({1, 2}) == Vec2{13.0F, 1.0F});

    FlowField field;
    CHECK(field.sample({12.0F, 0.0F}) == Vec2{}); // not built
    field.build(grid, grid.centerOf({3, 1}));

    // Along the goal's row, straight east; anywhere, a unit vector.
    const Vec2 east = field.sample(grid.centerOf({0, 1}));
    CHECK(east.x == Approx(1.0F));
    CHECK(east.y == Approx(0.0F).margin(1.0e-5F));
    const Vec2 between = field.sample(grid.centerOf({0, 1}) + Vec2{0.4F, 0.9F});
    CHECK(math::length(between) == Approx(1.0F));
    CHECK(between.x > 0.7F);
    CHECK(between.y < 0.0F);
}

TEST_CASE("FlowField: an agent pushed into a wall is led out", "[scene][flow_field]") {
    const NavGrid grid = gridOf({
        "....", //
        ".##.", //
        "....", //
    });
    FlowField field;
    field.build(grid, std::vector<IVec2>{{0, 1}});

    const Vec2 out = field.sample(grid.centerOf({1, 1}));
    CHECK(math::length(out) == Approx(1.0F));
    CHECK(out.x == Approx(-1.0F));
}

TEST_CASE("FlowField: a blocked goal moves to the free cell nearest to it", "[scene][flow_field]") {
    const NavGrid grid = gridOf({
        ".....", //
        "..#..", //
        ".....", //
    });
    FlowField field;
    field.build(grid, Vec2{2.9F, 1.5F}); // in the wall, close to its east side

    CHECK(field.cost({3, 1}) == 0);
    CHECK(field.cost({0, 1}) != FlowField::kUnreachable);
}

TEST_CASE("FlowField: the job system builds the same field", "[scene][flow_field]") {
    NavGrid grid(96, 80);
    for (i32 i = 0; i < 96 * 80; i += 7) {
        grid.setBlocked({(i * 13) % 96, (i * 29) % 80});
    }
    JobSystem jobs({.workerThreads = 3});
    FlowField alone;
    FlowField shared;
    alone.build(grid, Vec2{48.5F, 40.5F});
    shared.build(grid, Vec2{48.5F, 40.5F}, &jobs);

    bool same = true;
    for (i32 y = 0; y < 80; ++y) {
        for (i32 x = 0; x < 96; ++x) {
            same = same && alone.cost({x, y}) == shared.cost({x, y}) &&
                   alone.direction({x, y}) == shared.direction({x, y});
        }
    }
    CHECK(same);
}

TEST_CASE("NavGrid: made from a tilemap's layer", "[scene][flow_field]") {
    scene::Tilemap map{.tileSize = {2.0F, 2.0F}};
    scene::TilemapLayer& walls = map.addLayer("walls");
    walls.setTile({-1, 0}, 3);
    walls.setTile({0, 0}, 7);

    const NavGrid any = scene::navGridFromTiles(map, walls, {-2, 0}, {4, 2});
    CHECK(any.width() == 4);
    CHECK(any.cellSize() == 2.0F);
    CHECK(any.origin() == Vec2{-4.0F, 0.0F});
    CHECK_FALSE(any.blocked({0, 0}));
    CHECK(any.blocked({1, 0}));
    CHECK(any.blocked({2, 0}));
    CHECK_FALSE(any.blocked({3, 1}));

    const NavGrid some =
        scene::navGridFromTiles(map, walls, {-2, 0}, {4, 2}, [](scene::TileId tile) { return tile == 7; });
    CHECK_FALSE(some.blocked({1, 0}));
    CHECK(some.blocked({2, 0}));
}

TEST_CASE("NavGrid: its revision changes with its cells and not otherwise", "[scene][flow_field]") {
    NavGrid grid(4, 4);
    const u64 first = grid.revision();
    CHECK(NavGrid(4, 4).revision() != first);
    grid.setBlocked({1, 1}, false);
    grid.setBlocked({9, 9});
    grid.setOrigin({});
    CHECK(grid.revision() == first);
    const NavGrid copy = grid;
    CHECK(copy.revision() == first);
    grid.setBlocked({1, 1});
    CHECK(grid.revision() != first);
}

TEST_CASE("AsyncFlowField: rebuilds when the goal changes cell or the grid changes", "[scene][flow_field]") {
    NavGrid grid(16, 16);
    AsyncFlowField way;
    CHECK(way.field().empty());

    way.update(grid, {2.5F, 2.5F}, nullptr);
    CHECK(way.builds() == 1);
    CHECK(way.field().cost({2, 2}) == 0);
    way.update(grid, {2.9F, 2.1F}, nullptr); // the same cell
    CHECK(way.builds() == 1);
    way.update(grid, {3.5F, 2.5F}, nullptr);
    CHECK(way.builds() == 2);
    CHECK(way.field().cost({3, 2}) == 0);
    grid.setBlocked({8, 8});
    way.update(grid, {3.5F, 2.5F}, nullptr);
    CHECK(way.builds() == 3);
    CHECK(way.field().cost({8, 8}) == FlowField::kUnreachable);
}

TEST_CASE("AsyncFlowField: the previous field stays in use while a worker builds the next",
          "[scene][flow_field]") {
    const NavGrid grid(128, 128);
    JobSystem jobs({.workerThreads = 1});
    AsyncFlowField way;

    way.update(grid, {1.5F, 1.5F}, &jobs); // the first field is built at once
    REQUIRE(way.builds() == 1);
    CHECK_FALSE(way.building());

    way.update(grid, {100.5F, 90.5F}, &jobs);
    CHECK(way.building());
    CHECK(way.field().cost({1, 1}) == 0); // still the old one
    way.wait();
    CHECK_FALSE(way.building());
    CHECK(way.builds() == 2);
    CHECK(way.field().cost({100, 90}) == 0);

    // A build left under way is waited for by the destructor.
    way.update(grid, {5.5F, 5.5F}, &jobs);
}

// Navigation meshes (#586, ADR-0042): a mesh from a grid or from polygons covers exactly the walkable floor
// with convex polygons, a way over it stays on the floor, keeps an agent's radius from the walls and is
// nearly as short as the shortest way there is, and a search allocates nothing once warmed up.

#include <teserra/scene/nav_mesh.hpp>

#include <teserra/core/random.hpp>
#include <teserra/scene/path_finder.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

f32 cross(Vec2 a, Vec2 b) {
    return (a.x * b.y) - (a.y * b.x);
}

f32 area(std::span<const Vec2> corners) {
    f32 sum = 0.0F;
    for (usize i = 0; i < corners.size(); ++i) {
        sum += cross(corners[i], corners[(i + 1) % corners.size()]);
    }
    return sum * 0.5F;
}

f32 totalArea(const NavMesh& mesh) {
    f32 sum = 0.0F;
    for (u32 p = 0; p < mesh.polygonCount(); ++p) {
        sum += area(mesh.vertices(p));
    }
    return sum;
}

// Every polygon turns left (or goes straight) at every corner.
bool allConvex(const NavMesh& mesh) {
    for (u32 p = 0; p < mesh.polygonCount(); ++p) {
        const std::span<const Vec2> corners = mesh.vertices(p);
        for (usize i = 0; i < corners.size(); ++i) {
            const Vec2 a = corners[i];
            const Vec2 b = corners[(i + 1) % corners.size()];
            const Vec2 c = corners[(i + 2) % corners.size()];
            if (cross(b - a, c - b) < 0.0F) {
                return false;
            }
        }
    }
    return true;
}

// Every portal leads to a neighbor with a portal back over the same edge.
bool portalsPaired(const NavMesh& mesh) {
    for (u32 p = 0; p < mesh.polygonCount(); ++p) {
        for (const NavMeshPortal& portal : mesh.portals(p)) {
            const std::span<const NavMeshPortal> back = mesh.portals(portal.neighbor);
            const bool found = std::ranges::any_of(back, [&](const NavMeshPortal& other) {
                return other.neighbor == p && other.left == portal.right && other.right == portal.left;
            });
            if (!found) {
                return false;
            }
        }
    }
    return true;
}

f32 wayLength(Vec2 from, const std::vector<Vec2>& way) {
    f32 length = 0.0F;
    Vec2 previous = from;
    for (const Vec2 point : way) {
        length += math::length(point - previous);
        previous = point;
    }
    return length;
}

f32 distanceToSegment(Vec2 point, Vec2 a, Vec2 b) {
    const Vec2 edge = b - a;
    const f32 t = std::clamp(math::dot(point - a, edge) / math::dot(edge, edge), 0.0F, 1.0F);
    return math::length(point - (a + (edge * t)));
}

// Whether the segment from `a` to `b` stays more than `margin` from every blocked cell of `grid` (Liang and
// Barsky clipping against each cell grown by the margin). Both ends must be inside the grid.
bool clearOfWalls(const NavGrid& grid, Vec2 a, Vec2 b, f32 margin) {
    const auto width = static_cast<i32>(grid.width());
    const auto height = static_cast<i32>(grid.height());
    const Vec2 low{std::min(a.x, b.x), std::min(a.y, b.y)};
    const Vec2 high{std::max(a.x, b.x), std::max(a.y, b.y)};
    for (i32 y = std::max(0, static_cast<i32>(low.y) - 1);
         y <= std::min(height - 1, static_cast<i32>(high.y) + 1); ++y) {
        for (i32 x = std::max(0, static_cast<i32>(low.x) - 1);
             x <= std::min(width - 1, static_cast<i32>(high.x) + 1); ++x) {
            if (!grid.blocked({x, y})) {
                continue;
            }
            const Vec2 boxMin = Vec2{IVec2{x, y}} - Vec2{margin};
            const Vec2 boxMax = Vec2{IVec2{x + 1, y + 1}} + Vec2{margin};
            f32 enter = 0.0F;
            f32 leave = 1.0F;
            bool outside = false;
            const Vec2 d = b - a;
            for (int axis = 0; axis < 2 && !outside; ++axis) {
                if (d[axis] == 0.0F) {
                    outside = a[axis] < boxMin[axis] || a[axis] > boxMax[axis];
                    continue;
                }
                f32 t0 = (boxMin[axis] - a[axis]) / d[axis];
                f32 t1 = (boxMax[axis] - a[axis]) / d[axis];
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                enter = std::max(enter, t0);
                leave = std::min(leave, t1);
                outside = enter > leave;
            }
            if (!outside) {
                return false;
            }
        }
    }
    const auto inside = [&](Vec2 point) {
        return point.x >= margin && point.y >= margin && point.x <= static_cast<f32>(width) - margin &&
               point.y <= static_cast<f32>(height) - margin;
    };
    return inside(a) && inside(b);
}

// The way from `from` along `way` keeps more than `margin` from every wall.
bool clearWay(const NavGrid& grid, Vec2 from, const std::vector<Vec2>& way, f32 margin) {
    Vec2 previous = from;
    for (const Vec2 point : way) {
        if (!clearOfWalls(grid, previous, point, margin)) {
            return false;
        }
        previous = point;
    }
    return true;
}

// The shortest way for a point from `from` to `to` among the blocked cells of `grid`, which may touch but not
// squeeze between two cells that meet at a corner: a search over the corners of the blocked cells, moved off
// them by a hair, joined where the straight line between them passes no blocked cell. Slow and exact, for
// checking. Infinity when there is no way.
f32 shortestLength(const NavGrid& grid, Vec2 from, Vec2 to) {
    constexpr f32 kOff = 1e-3F;
    constexpr f32 kGrow = 1e-4F;
    const auto width = static_cast<i32>(grid.width());
    const auto height = static_cast<i32>(grid.height());
    const auto clear = [&](Vec2 a, Vec2 b) { return clearOfWalls(grid, a, b, kGrow); };
    std::vector<Vec2> nodes{from, to};
    for (i32 y = 0; y <= height; ++y) {
        for (i32 x = 0; x <= width; ++x) {
            // Off each corner of a blocked cell (or of the border) into each free cell around it.
            const std::array<IVec2, 4> around{{{x, y}, {x - 1, y}, {x, y - 1}, {x - 1, y - 1}}};
            const bool wall = std::ranges::any_of(around, [&](IVec2 cell) { return grid.blocked(cell); });
            if (!wall) {
                continue;
            }
            for (const IVec2 cell : around) {
                if (!grid.blocked(cell)) {
                    const Vec2 toward = (Vec2{cell} + Vec2{0.5F}) - Vec2{IVec2{x, y}};
                    nodes.push_back(Vec2{IVec2{x, y}} + (toward * (2.0F * kOff)));
                }
            }
        }
    }
    std::vector<f32> best(nodes.size(), std::numeric_limits<f32>::infinity());
    using Entry = std::pair<f32, usize>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    best[0] = 0.0F;
    open.emplace(0.0F, 0);
    while (!open.empty()) {
        const auto [length, node] = open.top();
        open.pop();
        if (length > best[node]) {
            continue;
        }
        if (node == 1) {
            return length;
        }
        for (usize next = 1; next < nodes.size(); ++next) {
            const f32 through = length + math::length(nodes[next] - nodes[node]);
            if (through < best[next] && clear(nodes[node], nodes[next])) {
                best[next] = through;
                open.emplace(through, next);
            }
        }
    }
    return std::numeric_limits<f32>::infinity();
}

NavGrid randomGrid(Random& random, u32 width, u32 height, f32 fill) {
    NavGrid grid(width, height);
    for (i32 y = 0; y < static_cast<i32>(height); ++y) {
        for (i32 x = 0; x < static_cast<i32>(width); ++x) {
            if (random.nextFloat() < fill) {
                grid.setBlocked({x, y});
            }
        }
    }
    return grid;
}

Vec2 randomFreePoint(Random& random, const NavGrid& grid) {
    while (true) {
        const IVec2 cell{random.range(0, static_cast<i32>(grid.width()) - 1),
                         random.range(0, static_cast<i32>(grid.height()) - 1)};
        if (!grid.blocked(cell)) {
            return Vec2{cell} + Vec2{random.range(0.1F, 0.9F), random.range(0.1F, 0.9F)};
        }
    }
}

// A 10 x 10 square with a 4 x 4 square hole in the middle.
NavMesh squareWithHole() {
    const std::array<Vec2, 4> outline{{{0, 0}, {10, 0}, {10, 10}, {0, 10}}};
    const std::vector<std::vector<Vec2>> holes{{{3, 3}, {3, 7}, {7, 7}, {7, 3}}};
    Result<NavMesh> mesh = NavMesh::fromPolygons(outline, holes);
    REQUIRE(mesh);
    return std::move(*mesh);
}

} // namespace

TEST_CASE("NavMesh: an open grid is one rectangle with no portals", "[scene][path][navmesh]") {
    const NavMesh mesh = NavMesh::fromGrid(NavGrid(8, 5, 2.0F, {10.0F, 20.0F}));

    REQUIRE(mesh.polygonCount() == 1);
    CHECK(mesh.portals(0).empty());
    CHECK(mesh.min() == Vec2{10.0F, 20.0F});
    CHECK(mesh.max() == Vec2{26.0F, 30.0F});
    CHECK(totalArea(mesh) == Approx(160.0F));
    CHECK(mesh.polygonAt({11.0F, 21.0F}) == 0U);
    CHECK_FALSE(mesh.polygonAt({9.0F, 21.0F}).has_value());
}

TEST_CASE("NavMesh: a grid's free cells become convex polygons that cover them exactly",
          "[scene][path][navmesh]") {
    Random random{7};
    for (int round = 0; round < 50; ++round) {
        const NavGrid grid = randomGrid(random, 20, 14, 0.3F);
        const NavMesh mesh = NavMesh::fromGrid(grid);

        f32 freeCells = 0.0F;
        for (i32 y = 0; y < 14; ++y) {
            for (i32 x = 0; x < 20; ++x) {
                const Vec2 center = Vec2{IVec2{x, y}} + Vec2{0.5F};
                const std::optional<u32> polygon = mesh.polygonAt(center);
                if (grid.blocked({x, y})) {
                    CHECK_FALSE(polygon.has_value());
                } else {
                    freeCells += 1.0F;
                    CHECK(polygon.has_value());
                }
            }
        }
        CHECK(totalArea(mesh) == Approx(freeCells));
        CHECK(allConvex(mesh));
        CHECK(portalsPaired(mesh));
        CHECK(mesh.polygonCount() < static_cast<u32>(freeCells));
    }
}

TEST_CASE("NavMesh: an agent's radius grows a grid's walls and border", "[scene][path][navmesh]") {
    NavGrid grid(10, 10);
    grid.setBlocked({5, 5});
    const NavMesh mesh = NavMesh::fromGrid(grid, {.agentRadius = 0.25F});

    // The floor less a quarter cell along the border and around the blocked cell, as a square.
    CHECK(totalArea(mesh) == Approx((9.5F * 9.5F) - (1.5F * 1.5F)));
    CHECK(allConvex(mesh));
    CHECK(portalsPaired(mesh));
    CHECK_FALSE(mesh.polygonAt({5.5F, 4.8F}).has_value());
    CHECK(mesh.polygonAt({5.5F, 4.7F}).has_value());
    CHECK_FALSE(mesh.polygonAt({4.8F, 4.8F}).has_value()); // off the corner, within the square
    CHECK_FALSE(mesh.polygonAt({0.2F, 3.0F}).has_value());
    CHECK(mesh.polygonAt({0.3F, 3.0F}).has_value());
    CHECK(mesh.min() == Vec2{0.25F, 0.25F});
    CHECK(mesh.max() == Vec2{9.75F, 9.75F});

    // Two blocked cells that meet at a corner leave no way between them, with or without a radius.
    NavGrid diagonal(4, 4);
    diagonal.setBlocked({1, 1});
    diagonal.setBlocked({2, 2});
    for (const f32 radius : {0.0F, 0.2F}) {
        const NavMesh around = NavMesh::fromGrid(diagonal, {.agentRadius = radius});
        NavMeshPathFinder finder;
        std::vector<Vec2> way;
        REQUIRE(finder.find(around, {1.5F, 2.5F}, {2.5F, 1.5F}, way));
        CHECK(wayLength({1.5F, 2.5F}, way) > 2.0F);
    }
}

TEST_CASE("NavMeshPathFinder: on random grids a way stays on the floor and is nearly the shortest",
          "[scene][path][navmesh]") {
    Random random{2024};
    NavMeshPathFinder finder;
    PathFinder gridFinder;
    std::vector<Vec2> way;
    std::vector<Vec2> gridWay;
    f32 worst = 1.0F;
    int ways = 0;
    for (int round = 0; round < 300; ++round) {
        const NavGrid grid = randomGrid(random, 16, 12, 0.3F);
        const NavMesh mesh = NavMesh::fromGrid(grid);
        const Vec2 from = randomFreePoint(random, grid);
        const Vec2 to = randomFreePoint(random, grid);

        const bool found = finder.find(mesh, from, to, way);
        // The same places are reachable as on the grid.
        REQUIRE(found == gridFinder.find(grid, from, to, gridWay));
        if (!found) {
            CHECK(way.empty());
            continue;
        }
        ++ways;
        REQUIRE(way.back() == to);
        const f32 shortest = shortestLength(grid, from, to);
        const f32 length = wayLength(from, way);
        CHECK(length >= shortest - 1e-2F);
        worst = std::max(worst, length / shortest);

        // A point's way may touch the walls.
        CHECK(clearWay(grid, from, way, -1e-3F));
    }
    CHECK(ways > 150);
    // Measured on these maps: the search through the points where a straight line crosses the portals
    // sometimes takes a slightly longer corridor; the worst was about 1.2x longer than the shortest way.
    CHECK(worst < 1.3F);
    WARN("worst " << worst);
}

TEST_CASE("NavMeshPathFinder: on random grids a way for a radius keeps that far from every wall",
          "[scene][path][navmesh]") {
    Random random{99};
    NavMeshPathFinder finder;
    std::vector<Vec2> way;
    int ways = 0;
    for (int round = 0; round < 200; ++round) {
        const NavGrid grid = randomGrid(random, 16, 12, 0.25F);
        const f32 radius = random.range(0.05F, 0.45F);
        const NavMesh mesh = NavMesh::fromGrid(grid, {.agentRadius = radius});
        const std::optional<NavMeshPoint> from = mesh.nearest(randomFreePoint(random, grid));
        const std::optional<NavMeshPoint> to = mesh.nearest(randomFreePoint(random, grid));
        if (!from || !to || !finder.find(mesh, from->position, to->position, way)) {
            continue;
        }
        ++ways;
        CHECK(clearWay(grid, from->position, way, radius - 1e-3F));
    }
    CHECK(ways > 100);
}

TEST_CASE("NavMeshPathFinder: a way around a wall turns only at its corner", "[scene][path][navmesh]") {
    // A wall from (5, 0) up to (6, 8) in a 12 x 10 grid: from the left side to the right the way turns at
    // the wall's top corners.
    NavGrid grid(12, 10);
    for (i32 y = 0; y < 8; ++y) {
        grid.setBlocked({5, y});
    }
    const NavMesh mesh = NavMesh::fromGrid(grid);
    NavMeshPathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(mesh, {1.0F, 1.0F}, {10.0F, 1.0F}, way));
    REQUIRE(way.size() == 3);
    CHECK(way[0] == Vec2{5.0F, 8.0F});
    CHECK(way[1] == Vec2{6.0F, 8.0F});
    CHECK(way[2] == Vec2{10.0F, 1.0F});
    CHECK(mesh.polygonAt({1.0F, 1.0F}) == finder.corridor().front());
    CHECK(mesh.polygonAt({10.0F, 1.0F}) == finder.corridor().back());

    const NavMesh wide = NavMesh::fromGrid(grid, {.agentRadius = 0.5F});
    REQUIRE(finder.find(wide, {1.0F, 1.0F}, {10.0F, 1.0F}, way));
    REQUIRE(way.size() == 3);
    CHECK(way[0] == Vec2{4.5F, 8.5F});
    CHECK(way[1] == Vec2{6.5F, 8.5F});
}

TEST_CASE("NavMeshPathFinder: an agent too wide for a gap finds no way", "[scene][path][navmesh]") {
    // A wall across a 10 x 10 grid at y = 5 with a gap one cell wide at x = 2.
    NavGrid grid(10, 10);
    for (i32 x = 0; x < 10; ++x) {
        if (x != 2) {
            grid.setBlocked({x, 5});
        }
    }
    NavMeshPathFinder finder;
    std::vector<Vec2> way;

    CHECK(finder.find(NavMesh::fromGrid(grid, {.agentRadius = 0.45F}), {5.0F, 2.0F}, {5.0F, 8.0F}, way));
    CHECK_FALSE(
        finder.find(NavMesh::fromGrid(grid, {.agentRadius = 0.55F}), {5.0F, 2.0F}, {5.0F, 8.0F}, way));
    CHECK(way.empty());
}

TEST_CASE("NavMeshPathFinder: points off the mesh walk from and to its nearest point",
          "[scene][path][navmesh]") {
    NavGrid grid(6, 6);
    grid.setBlocked({3, 3});
    const NavMesh mesh = NavMesh::fromGrid(grid);
    NavMeshPathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(mesh, {1.0F, 1.0F}, {3.5F, 3.5F}, way));
    // The middle of the blocked cell is half a cell from each side: the way ends on one of them.
    const std::optional<NavMeshPoint> end = mesh.nearest({3.5F, 3.5F});
    REQUIRE(end.has_value());
    const Vec2 nearest = end.value_or(NavMeshPoint{}).position;
    CHECK(way.back() == nearest);
    CHECK(math::length(nearest - Vec2{3.5F, 3.5F}) == Approx(0.5F));

    REQUIRE(finder.find(mesh, {-2.0F, 1.0F}, {1.0F, 1.0F}, way));
    CHECK(way == std::vector<Vec2>{{1.0F, 1.0F}});

    CHECK_FALSE(NavMesh{}.nearest({0.0F, 0.0F}).has_value());
    CHECK_FALSE(finder.find(NavMesh{}, {0.0F, 0.0F}, {1.0F, 1.0F}, way));
}

TEST_CASE("NavMeshPathFinder: maxExpanded gives up a long search", "[scene][path][navmesh]") {
    // A comb: walls from alternate sides make one long winding corridor.
    NavGrid grid(21, 10);
    for (i32 x = 1; x < 21; x += 2) {
        const bool fromBottom = (x / 2) % 2 == 0;
        for (i32 y = 0; y < 9; ++y) {
            grid.setBlocked({x, fromBottom ? y : y + 1});
        }
    }
    const NavMesh mesh = NavMesh::fromGrid(grid);
    NavMeshPathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(mesh, {0.5F, 0.5F}, {20.5F, 0.5F}, way));
    CHECK(finder.lastExpanded() > 5);
    CHECK_FALSE(finder.find(mesh, {0.5F, 0.5F}, {20.5F, 0.5F}, way, {.maxExpanded = 5}));
    CHECK(way.empty());
}

TEST_CASE("NavMeshPathFinder: once warmed up, a search allocates nothing", "[scene][path][navmesh]") {
    Random random{11};
    const NavGrid grid = randomGrid(random, 32, 32, 0.25F);
    const NavMesh mesh = NavMesh::fromGrid(grid);
    NavMeshPathFinder finder;
    std::vector<Vec2> way;
    std::vector<std::pair<Vec2, Vec2>> trips;
    trips.reserve(64);
    for (int i = 0; i < 64; ++i) {
        trips.emplace_back(randomFreePoint(random, grid), randomFreePoint(random, grid));
    }
    for (const auto& [from, to] : trips) {
        static_cast<void>(finder.find(mesh, from, to, way));
    }

    const test::AllocationCounter counter;
    for (const auto& [from, to] : trips) {
        static_cast<void>(finder.find(mesh, from, to, way));
    }
    CHECK(counter.count() == 0);
}

TEST_CASE("NavMesh: polygons with a hole become convex pieces around it", "[scene][path][navmesh]") {
    const NavMesh mesh = squareWithHole();

    CHECK(totalArea(mesh) == Approx(100.0F - 16.0F));
    CHECK(allConvex(mesh));
    CHECK(portalsPaired(mesh));
    CHECK(mesh.polygonCount() <= 8);
    CHECK(mesh.polygonAt({1.0F, 1.0F}).has_value());
    CHECK(mesh.polygonAt({9.0F, 5.0F}).has_value());
    CHECK_FALSE(mesh.polygonAt({5.0F, 5.0F}).has_value());
    CHECK_FALSE(mesh.polygonAt({11.0F, 5.0F}).has_value());
}

TEST_CASE("NavMeshPathFinder: a way around a hole touches its corners", "[scene][path][navmesh]") {
    const NavMesh mesh = squareWithHole();
    NavMeshPathFinder finder;
    std::vector<Vec2> way;

    REQUIRE(finder.find(mesh, {5.0F, 1.0F}, {5.0F, 9.0F}, way));
    REQUIRE(way.size() == 3);
    // Around the left or the right side: both are as short.
    CHECK(std::abs(way[0].x - 5.0F) == Approx(2.0F));
    CHECK(way[0].y == Approx(3.0F));
    CHECK(way[1].y == Approx(7.0F));
    CHECK(wayLength({5.0F, 1.0F}, way) == Approx((2.0F * std::sqrt(8.0F)) + 4.0F));

    const std::array<Vec2, 4> outline{{{0, 0}, {10, 0}, {10, 10}, {0, 10}}};
    const std::vector<std::vector<Vec2>> holes{{{3, 3}, {3, 7}, {7, 7}, {7, 3}}};
    const Result<NavMesh> wide = NavMesh::fromPolygons(outline, holes, {.agentRadius = 0.5F});
    REQUIRE(wide);
    CHECK(totalArea(*wide) == Approx((9.0F * 9.0F) - (5.0F * 5.0F)));
    REQUIRE(finder.find(*wide, {5.0F, 1.0F}, {5.0F, 9.0F}, way));
    REQUIRE(way.size() == 3);
    CHECK(std::abs(way[0].x - 5.0F) == Approx(2.5F));
    CHECK(way[0].y == Approx(2.5F));
    CHECK(way[1].y == Approx(7.5F));
}

TEST_CASE("NavMesh: polygons of several holes and either winding", "[scene][path][navmesh]") {
    // Clockwise outline, counterclockwise holes, three of them side by side.
    const std::array<Vec2, 4> outline{{{0, 0}, {0, 6}, {20, 6}, {20, 0}}};
    std::vector<std::vector<Vec2>> holes;
    for (const f32 x : {3.0F, 9.0F, 15.0F}) {
        holes.push_back({{x, 2}, {x + 2, 2}, {x + 2, 4}, {x, 4}});
    }
    const Result<NavMesh> mesh = NavMesh::fromPolygons(outline, holes);
    REQUIRE(mesh);

    CHECK(totalArea(*mesh) == Approx(120.0F - 12.0F));
    CHECK(allConvex(*mesh));
    CHECK(portalsPaired(*mesh));
    NavMeshPathFinder finder;
    std::vector<Vec2> way;
    REQUIRE(finder.find(*mesh, {1.0F, 3.0F}, {19.0F, 3.0F}, way));
    // Each hole is passed above or below: the way stays out of them.
    for (const std::vector<Vec2>& hole : holes) {
        const Vec2 low = hole[0];
        const Vec2 high = hole[2];
        Vec2 previous{1.0F, 3.0F};
        for (const Vec2 point : way) {
            for (int step = 1; step < 64; ++step) {
                const Vec2 sample = previous + ((point - previous) * (static_cast<f32>(step) / 64.0F));
                CHECK_FALSE((sample.x > low.x + 1e-3F && sample.x < high.x - 1e-3F &&
                             sample.y > low.y + 1e-3F && sample.y < high.y - 1e-3F));
            }
            previous = point;
        }
    }
}

TEST_CASE("NavMesh: an L-shaped outline", "[scene][path][navmesh]") {
    const std::array<Vec2, 6> outline{{{0, 0}, {8, 0}, {8, 2}, {2, 2}, {2, 8}, {0, 8}}};
    const Result<NavMesh> mesh = NavMesh::fromPolygons(outline);
    REQUIRE(mesh);
    CHECK(totalArea(*mesh) == Approx(28.0F));
    CHECK(allConvex(*mesh));

    NavMeshPathFinder finder;
    std::vector<Vec2> way;
    REQUIRE(finder.find(*mesh, {7.0F, 1.0F}, {1.0F, 7.0F}, way));
    REQUIRE(way.size() == 2);
    CHECK(way[0] == Vec2{2.0F, 2.0F});
    CHECK(distanceToSegment(Vec2{2.0F, 2.0F}, {7.0F, 1.0F}, way[0]) == Approx(0.0F));
}

TEST_CASE("NavMesh: fromPolygons refuses shapes it cannot cut", "[scene][path][navmesh]") {
    const std::array<Vec2, 2> line{{{0, 0}, {1, 1}}};
    CHECK_FALSE(NavMesh::fromPolygons(line));
    const std::array<Vec2, 3> flat{{{0, 0}, {1, 1}, {2, 2}}};
    CHECK_FALSE(NavMesh::fromPolygons(flat));
    const std::array<Vec2, 4> square{{{0, 0}, {4, 0}, {4, 4}, {0, 4}}};
    const std::vector<std::vector<Vec2>> outsideHole{{{10, 10}, {11, 10}, {11, 11}, {10, 11}}};
    CHECK_FALSE(NavMesh::fromPolygons(square, outsideHole));
    const std::array<Vec2, 4> crossed{{{0, 0}, {4, 4}, {4, 0}, {0, 4}}};
    CHECK_FALSE(NavMesh::fromPolygons(crossed));

    // A radius that closes a passage: a strip one wide, and a hole one away from the outline.
    const std::array<Vec2, 4> strip{{{0, 0}, {4, 0}, {4, 1}, {0, 1}}};
    CHECK(NavMesh::fromPolygons(strip, {}, {.agentRadius = 0.4F}));
    CHECK_FALSE(NavMesh::fromPolygons(strip, {}, {.agentRadius = 0.6F}));
    const std::vector<std::vector<Vec2>> nearHole{{{1, 1}, {2, 1}, {2, 2}, {1, 2}}};
    CHECK(NavMesh::fromPolygons(square, nearHole, {.agentRadius = 0.4F}));
    CHECK_FALSE(NavMesh::fromPolygons(square, nearHole, {.agentRadius = 0.6F}));
}

TEST_CASE("lineOfSight: a line on a mesh passes portals and stops at walls and the mesh's edge",
          "[scene][path][navmesh]") {
    NavGrid grid(12, 12);
    for (i32 y = 0; y < 12; ++y) {
        if (y != 9) {
            grid.setBlocked({6, y});
        }
    }
    const NavMesh mesh = NavMesh::fromGrid(grid);
    REQUIRE(mesh.polygonCount() > 1);

    // In one polygon, across several, and through the gap.
    CHECK(lineOfSight(mesh, {2.5F, 2.5F}, {3.5F, 3.5F}));
    CHECK(lineOfSight(mesh, {2.5F, 1.5F}, {2.5F, 10.5F}));
    CHECK(lineOfSight(mesh, {2.5F, 9.5F}, {9.5F, 9.5F}));
    CHECK(lineOfSight(mesh, {9.5F, 9.5F}, {2.5F, 9.5F}));
    CHECK(lineOfSight(mesh, {2.5F, 2.5F}, {2.5F, 2.5F}));

    // Through the wall, in either direction, and diagonally across it.
    CHECK_FALSE(lineOfSight(mesh, {2.5F, 2.5F}, {9.5F, 2.5F}));
    CHECK_FALSE(lineOfSight(mesh, {9.5F, 2.5F}, {2.5F, 2.5F}));
    CHECK_FALSE(lineOfSight(mesh, {2.5F, 5.5F}, {9.5F, 7.5F}));

    // From or to a point off the mesh: in the wall, or outside the grid.
    CHECK_FALSE(lineOfSight(mesh, {6.5F, 2.5F}, {2.5F, 2.5F}));
    CHECK_FALSE(lineOfSight(mesh, {2.5F, 2.5F}, {6.5F, 2.5F}));
    CHECK_FALSE(lineOfSight(mesh, {-3.0F, 2.5F}, {2.5F, 2.5F}));
    CHECK_FALSE(lineOfSight(mesh, {2.5F, 2.5F}, {20.0F, 2.5F}));
    CHECK_FALSE(lineOfSight(NavMesh{}, {1.0F, 1.0F}, {2.0F, 2.0F}));
}

TEST_CASE("lineOfSight: on random grids a clear line crosses no wall", "[scene][path][navmesh]") {
    Random random(77);
    int clear = 0;
    for (int round = 0; round < 6; ++round) {
        const NavGrid grid = randomGrid(random, 16, 12, 0.2F);
        const NavMesh mesh = NavMesh::fromGrid(grid);
        for (int pair = 0; pair < 200; ++pair) {
            const Vec2 from{(random.nextFloat() * 16.0F), (random.nextFloat() * 12.0F)};
            const Vec2 to{(random.nextFloat() * 16.0F), (random.nextFloat() * 12.0F)};
            if (lineOfSight(mesh, from, to)) {
                // A line the mesh calls clear crosses no blocked cell, and every point of it is on the mesh.
                ++clear;
                CHECK(lineOfSight(grid, from, to));
                for (int step = 0; step <= 20; ++step) {
                    CHECK(mesh.polygonAt(from + ((to - from) * (static_cast<f32>(step) / 20.0F))));
                }
            }
        }
    }
    CHECK(clear > 100);
}

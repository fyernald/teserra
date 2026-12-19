// Navigation meshes (#586): building a mesh from a 128 x 128 grid of scattered obstacles, and 100 searches
// from corner to corner on it against the same searches on the grid. Run the Release build:
// `teserra_scene_bench "[navmesh]"`.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>
#include <teserra/scene/nav_mesh.hpp>
#include <teserra/scene/path_finder.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr u32 kSize = 128;
constexpr f32 kRadius = 0.3F;

// A grid with scattered 3 x 3 obstacles, about an eighth of the cells, as in the flow field benchmark.
NavGrid arena() {
    NavGrid grid(kSize, kSize);
    u32 random = 0x2545F491U;
    const auto next = [&random](u32 below) {
        random ^= random << 13U;
        random ^= random >> 17U;
        random ^= random << 5U;
        return static_cast<i32>(random % below);
    };
    for (u32 i = 0; i < (kSize * kSize) / 72; ++i) {
        const IVec2 at{next(kSize), next(kSize)};
        for (i32 y = 0; y < 3; ++y) {
            for (i32 x = 0; x < 3; ++x) {
                grid.setBlocked(at + IVec2{x, y});
            }
        }
    }
    return grid;
}

// 100 pairs of free cells' centers, each from near one corner of the grid to near the opposite one.
std::vector<std::pair<Vec2, Vec2>> crossings(const NavGrid& grid) {
    std::vector<std::pair<Vec2, Vec2>> pairs;
    const auto freeNear = [&](IVec2 cell) {
        while (grid.blocked(cell)) {
            cell += IVec2{1, 0};
        }
        return grid.centerOf(cell);
    };
    for (i32 i = 0; i < 100; ++i) {
        const i32 shift = i % 10;
        const i32 row = i / 10;
        const i32 far = static_cast<i32>(kSize) - 12;
        pairs.emplace_back(freeNear({1 + shift, 1 + row}), freeNear({far + shift, far - row}));
    }
    return pairs;
}

} // namespace

TEST_CASE("Navigation mesh: building and searching", "[scene][navmesh][!benchmark]") {
    const NavGrid grid = arena();
    const std::vector<std::pair<Vec2, Vec2>> pairs = crossings(grid);
    const NavMesh mesh = NavMesh::fromGrid(grid, {.agentRadius = kRadius});
    std::vector<Vec2> way;

    BENCHMARK("Build from the 128 x 128 grid") {
        return NavMesh::fromGrid(grid, {.agentRadius = kRadius}).polygonCount();
    };
    NavMeshPathFinder meshFinder;
    BENCHMARK("100 searches on the mesh") {
        usize found = 0;
        for (const auto& [from, to] : pairs) {
            found += meshFinder.find(mesh, from, to, way) ? 1U : 0U;
        }
        return found;
    };
    PathFinder gridFinder;
    BENCHMARK("100 searches on the grid") {
        usize found = 0;
        for (const auto& [from, to] : pairs) {
            found += gridFinder.find(grid, from, to, way) ? 1U : 0U;
        }
        return found;
    };
}

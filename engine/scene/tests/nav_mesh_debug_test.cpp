// Navigation mesh debug drawing (#842, part of #586): the outline of each polygon, one line over each portal
// and a cross on each center, only for the polygons in view.

#include <teserra/scene/nav_mesh_debug.hpp>

#include <teserra/scene/flow_field.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace teserra;
using scene::NavGrid;
using scene::NavMesh;

namespace {

// A 6 x 3 grid with a wall at x = 3 over the lower two rows: three polygons (the left block, the gap of the
// top row's middle... its exact split is the mesh's, so the tests count what the mesh reports).
NavMesh wallMesh() {
    NavGrid grid(6, 3);
    grid.setBlocked({3, 0});
    grid.setBlocked({3, 1});
    return NavMesh::fromGrid(grid);
}

usize portalsOf(const NavMesh& mesh) {
    usize count = 0;
    for (u32 index = 0; index < mesh.polygonCount(); ++index) {
        for (const scene::NavMeshPortal& portal : mesh.portals(index)) {
            count += portal.neighbor > index ? 1U : 0U;
        }
    }
    return count;
}

usize cornersOf(const NavMesh& mesh) {
    usize count = 0;
    for (u32 index = 0; index < mesh.polygonCount(); ++index) {
        count += mesh.vertices(index).size();
    }
    return count;
}

} // namespace

TEST_CASE("drawNavMesh: an outline per polygon, a line per portal and a cross per center",
          "[scene][path][navmesh]") {
    const NavMesh mesh = wallMesh();
    REQUIRE(mesh.polygonCount() > 1);
    REQUIRE(portalsOf(mesh) > 0);
    renderer::DebugDrawList draw;
    scene::drawNavMesh(draw, mesh);
    // A cross is three lines.
    const usize expected = cornersOf(mesh) + portalsOf(mesh) + (usize{3} * mesh.polygonCount());
    CHECK(draw.lineCount() == (renderer::kDebugDrawCompiled ? expected : 0));

    // No crosses with a size of 0.
    draw.clear();
    scene::drawNavMesh(draw, mesh, {.centerSize = 0.0F});
    CHECK(draw.lineCount() == (renderer::kDebugDrawCompiled ? cornersOf(mesh) + portalsOf(mesh) : 0));

    // A disabled list draws nothing.
    draw.clear();
    draw.setEnabled(false);
    scene::drawNavMesh(draw, mesh);
    CHECK(draw.lineCount() == 0);
}

TEST_CASE("drawNavMesh: only the polygons that touch the rectangle", "[scene][path][navmesh]") {
    const NavMesh mesh = wallMesh();
    renderer::DebugDrawList draw;
    scene::drawNavMesh(draw, mesh, {100.0F, 100.0F}, {101.0F, 101.0F}); // far from the mesh
    CHECK(draw.lineCount() == 0);

    scene::drawNavMesh(draw, mesh, {0.1F, 0.1F}, {0.9F, 0.9F}); // inside the first cell
    if constexpr (renderer::kDebugDrawCompiled) {
        CHECK(draw.lineCount() > 0);
        CHECK(draw.lineCount() < cornersOf(mesh) + portalsOf(mesh) + (usize{3} * mesh.polygonCount()));
    }
}

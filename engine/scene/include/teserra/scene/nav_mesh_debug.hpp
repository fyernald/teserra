#pragma once

// Navigation mesh debug drawing (docs/architecture/ecs.md#navigation-meshes, part of #586): the outline of
// every polygon, the portals between them and a cross on each polygon's center, into a
// renderer::DebugDrawList.
//
//   drawNavMesh(ctx.resource<renderer::DebugDrawList>(), mesh);

#include <teserra/core/math.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/nav_mesh.hpp>

namespace teserra::scene {

/// The colors and sizes of drawNavMesh().
struct NavMeshDebugStyle {
    /// The outline of each polygon.
    Color outline{.r = 0.25F, .g = 0.6F, .b = 1.0F, .a = 1.0F};
    /// The portals: the stretch of edge two polygons share, where a way crosses from one to the other.
    Color portal{.r = 1.0F, .g = 0.85F, .b = 0.2F, .a = 1.0F};
    /// The cross on each polygon's center.
    Color center{.r = 0.6F, .g = 0.6F, .b = 0.65F, .a = 1.0F};
    /// The size of that cross in world units; 0 draws none.
    f32 centerSize = 0.1F;
    /// The height the mesh is drawn at.
    f32 z = 0.0F;
};

/// Draws every polygon of `mesh`: its outline, a line over each portal (once, not from both sides) and a
/// cross on its center. Nothing while the list is disabled.
void drawNavMesh(renderer::DebugDrawList& draw, const NavMesh& mesh, const NavMeshDebugStyle& style = {});
/// The same for the polygons whose boxes touch the world rectangle [min, max] (the camera's view, say): a
/// large mesh costs what shows.
void drawNavMesh(renderer::DebugDrawList& draw, const NavMesh& mesh, Vec2 min, Vec2 max,
                 const NavMeshDebugStyle& style = {});

} // namespace teserra::scene

#include <teserra/scene/nav_mesh_debug.hpp>

namespace teserra::scene {

void drawNavMesh(renderer::DebugDrawList& draw, const NavMesh& mesh, const NavMeshDebugStyle& style) {
    drawNavMesh(draw, mesh, mesh.min(), mesh.max(), style);
}

void drawNavMesh(renderer::DebugDrawList& draw, const NavMesh& mesh, Vec2 min, Vec2 max,
                 const NavMeshDebugStyle& style) {
    if (!draw.isEnabled()) {
        return;
    }
    for (u32 index = 0; index < mesh.polygonCount(); ++index) {
        const NavMeshPolygon& polygon = mesh.polygon(index);
        if (polygon.max.x < min.x || polygon.min.x > max.x || polygon.max.y < min.y ||
            polygon.min.y > max.y) {
            continue;
        }
        const std::span<const Vec2> corners = mesh.vertices(index);
        for (usize corner = 0; corner < corners.size(); ++corner) {
            const Vec2 from = corners[corner];
            const Vec2 to = corners[(corner + 1) % corners.size()];
            draw.line({from, style.z}, {to, style.z}, style.outline);
        }
        // A portal joins two polygons and is listed by both: draw it from the lower one.
        for (const NavMeshPortal& portal : mesh.portals(index)) {
            if (portal.neighbor > index) {
                draw.line({portal.left, style.z}, {portal.right, style.z}, style.portal);
            }
        }
        if (style.centerSize > 0.0F) {
            draw.cross({polygon.center, style.z}, style.centerSize, style.center);
        }
    }
}

} // namespace teserra::scene

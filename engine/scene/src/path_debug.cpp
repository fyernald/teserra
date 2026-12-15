#include <teserra/scene/path_debug.hpp>

namespace teserra::scene {

void drawPath(renderer::DebugDrawList& draw, Vec2 from, std::span<const Vec2> waypoints,
              const PathDebugStyle& style) {
    if (!draw.isEnabled() || waypoints.empty()) {
        return;
    }
    Vec2 previous = from;
    for (const Vec2 waypoint : waypoints.first(waypoints.size() - 1)) {
        draw.line({previous, style.z}, {waypoint, style.z}, style.way);
        draw.cross({waypoint, style.z}, style.crossSize, style.way);
        previous = waypoint;
    }
    draw.line({previous, style.z}, {waypoints.back(), style.z}, style.way);
    draw.cross({waypoints.back(), style.z}, style.crossSize * 2.0F, style.end);
}

void drawPath(renderer::DebugDrawList& draw, const PathFollower& follower, Vec2 position,
              const PathDebugStyle& style) {
    drawPath(draw, position, follower.remaining(), style);
}

} // namespace teserra::scene

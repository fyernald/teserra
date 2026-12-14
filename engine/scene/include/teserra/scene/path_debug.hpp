#pragma once

// Path debug drawing (docs/architecture/ecs.md#path-following, part of #586): the way an agent still has
// ahead, as lines from the agent through its waypoints with a cross on each, into a renderer::DebugDrawList.
//
//   drawPath(ctx.resource<renderer::DebugDrawList>(), follower, position);

#include <teserra/core/math.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/path_follower.hpp>

#include <span>

namespace teserra::scene {

/// The colors and sizes of drawPath().
struct PathDebugStyle {
    /// The lines of the way, and the crosses on its waypoints.
    Color way{.r = 1.0F, .g = 0.85F, .b = 0.2F, .a = 1.0F};
    /// The cross on the end of the way.
    Color end{.r = 0.2F, .g = 1.0F, .b = 0.4F, .a = 1.0F};
    /// The size of a waypoint's cross in world units.
    f32 crossSize = 0.2F;
    /// The height the way is drawn at.
    f32 z = 0.0F;
};

/// Draws a line from `from` through `waypoints`, a cross on each waypoint and a larger one on the last.
/// Nothing for no waypoints or while the list is disabled.
void drawPath(renderer::DebugDrawList& draw, Vec2 from, std::span<const Vec2> waypoints,
              const PathDebugStyle& style = {});
/// Draws the way `follower` still has ahead of an agent at `position`.
void drawPath(renderer::DebugDrawList& draw, const PathFollower& follower, Vec2 position,
              const PathDebugStyle& style = {});

} // namespace teserra::scene

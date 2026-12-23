#pragma once

// Crowd debug drawing (docs/architecture/ecs.md#crowds): every occupied cell of a CrowdGrid outlined, colored
// by how many bodies stand in it, into a renderer::DebugDrawList.
//
//   drawCrowdDensity(ctx.resource<renderer::DebugDrawList>(), crowd);

#include <teserra/core/math.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/crowd.hpp>

namespace teserra::scene {

/// How drawCrowdDensity() colors the cells.
struct CrowdDebugStyle {
    /// The color of a cell with one body, and of one with `crowded` or more; those between in between.
    Color sparse{.r = 0.3F, .g = 0.8F, .b = 1.0F, .a = 1.0F};
    /// The color of a cell with `crowded` bodies or more.
    Color dense{.r = 1.0F, .g = 0.2F, .b = 0.1F, .a = 1.0F};
    /// How many bodies make a cell as dense as it gets.
    u32 crowded = 8;
    /// The z the cells are drawn at.
    f32 z = 0.0F;
};

/// Draws the cells of `crowd`'s last build() that hold bodies. Nothing while the list is disabled.
void drawCrowdDensity(renderer::DebugDrawList& draw, const CrowdGrid& crowd,
                      const CrowdDebugStyle& style = {});

} // namespace teserra::scene

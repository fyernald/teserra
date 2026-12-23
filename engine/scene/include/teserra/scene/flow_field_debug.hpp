#pragma once

// Flow field debug drawing (docs/architecture/ecs.md#flow-fields): each cell's direction as an arrow, colored
// by how far its way is, into a renderer::DebugDrawList.
//
//   drawFlowField(ctx.resource<renderer::DebugDrawList>(), way.field());

#include <teserra/core/math.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/flow_field.hpp>

namespace teserra::scene {

/// How drawFlowField() colors the field.
struct FlowFieldDebugStyle {
    /// Arrows near a goal, and at the farthest cell; the others in between.
    Color near{.r = 0.2F, .g = 1.0F, .b = 0.4F, .a = 1.0F};
    /// The color of the arrow at the farthest cell.
    Color far{.r = 1.0F, .g = 0.25F, .b = 0.15F, .a = 1.0F};
    /// Blocked cells, outlined.
    Color blocked{.r = 0.6F, .g = 0.6F, .b = 0.65F, .a = 1.0F};
    /// The z the arrows are drawn at.
    f32 z = 0.0F;
};

/// Draws `field`: an arrow per reachable cell (a cross on a goal) and an outline per blocked cell, over the
/// world rectangle [min, max] (the camera's view, say) or the whole grid. Nothing while the list is disabled.
void drawFlowField(renderer::DebugDrawList& draw, const FlowField& field,
                   const FlowFieldDebugStyle& style = {});
/// The same over the world rectangle from `min` to `max` only.
void drawFlowField(renderer::DebugDrawList& draw, const FlowField& field, Vec2 min, Vec2 max,
                   const FlowFieldDebugStyle& style = {});

} // namespace teserra::scene

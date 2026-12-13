#pragma once

// Screen and world through the views of a frame (docs/architecture/ecs.md#game-feel): which camera a screen
// pixel belongs to and what world point it shows, with several cameras on one screen (split-screen, a
// minimap inset), and where a world point is on the screen. They read the views of the last Extract.
//
//   if (const auto hit = viewPointToWorld(scene.world().resource<RenderExtraction>(), mousePixel)) {
//       aimAt(hit->world);   // hit->camera is the camera whose view the mouse is over
//   }

#include <teserra/core/math.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/scene/render_extraction.hpp>

#include <optional>

namespace teserra::scene {

/// A point of the screen seen through a view.
struct ViewPoint {
    /// The camera of the view.
    ecs::Entity camera{};
    /// Where the point is in the world, on the z = 0 plane.
    Vec2 world{0.0F};
    /// The pixel in the view's own area, from its top-left corner.
    Vec2 viewPixel{0.0F};
};

/// The view that shows the pixel `pixel` of the main scene target (the size of `extraction.targetSize`,
/// from its top-left corner) and the world point there on the z = 0 plane. Where views overlap (an inset on
/// top of a full view) the one that renders last wins: the highest `order`, and of equal orders the later
/// one. Views that render into a target of their own are left out, and nothing is found where no view
/// covers the pixel, before the first Extract, or where the view's ray does not meet the plane.
[[nodiscard]] std::optional<ViewPoint> viewPointToWorld(const RenderExtraction& extraction, Vec2 pixel);

/// The pixel of the main scene target at which the world point `world` (z = 0) appears in the view of
/// `camera`, whether or not it is inside the view; nothing if the camera has no view this frame or renders
/// into a target of its own.
[[nodiscard]] std::optional<Vec2> worldToViewPoint(const RenderExtraction& extraction, ecs::Entity camera,
                                                   Vec2 world);

} // namespace teserra::scene

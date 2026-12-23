#pragma once

// Simple polygons in 2D (part of #591): their area and their triangles, shared by the navigation mesh and
// the polygon renderer.
//
//   std::vector<u32> triangles;
//   if (scene::triangulatePolygon(outline, triangles)) {
//       // three indices into `outline` per triangle, counterclockwise
//   }

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <span>
#include <vector>

namespace teserra::scene {

/// Twice the signed area of the polygon `points`: positive when they go counterclockwise (+Y up).
[[nodiscard]] f32 doubleSignedArea(std::span<const Vec2> points) noexcept;

/// Cuts the counterclockwise ring `ring`, indices into `points`, into triangles by ear clipping and appends
/// three indices into `points` per triangle to `triangles`, each counterclockwise. A ring may visit a point
/// twice, as one joined to a hole does. False, with `triangles` as it was, for a ring without area and for
/// one where no ear is left to cut.
[[nodiscard]] bool triangulateRing(std::span<const Vec2> points, std::vector<u32> ring,
                                   std::vector<u32>& triangles);

/// Cuts the simple polygon `outline`, in either winding, into triangles and appends three indices into
/// `outline` per triangle to `triangles`, each counterclockwise (see triangulateRing()).
[[nodiscard]] bool triangulatePolygon(std::span<const Vec2> outline, std::vector<u32>& triangles);

} // namespace teserra::scene

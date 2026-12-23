#pragma once

// 2D light shadows (ADR-0047, docs/architecture/renderer.md#shadows): the part of a light's square that its
// light reaches past the occluders' edges, as triangles, which render extraction draws in place of the
// square. Pure geometry: no renderer, no world.
//
//   std::vector<Vec2> triangles;
//   LightVisibilityScratch scratch;
//   lightVisibility(torch, {.center = torch, .radius = 5.0F}, edges, triangles, scratch);

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <span>
#include <utility>
#include <vector>

namespace teserra::scene {

/// An edge that blocks light from both sides, in world units.
struct OccluderEdge {
    /// One end.
    Vec2 a{0.0F};
    /// The other end.
    Vec2 b{0.0F};
};

/// The square a light covers: its center and its radius, half the square's side.
struct LightSquare {
    /// The light's center, in world units.
    Vec2 center{0.0F};
    /// Half the side of the square, in world units.
    f32 radius = 0.0F;
};

/// The memory lightVisibility() works in, kept between calls so that a steady frame allocates nothing.
struct LightVisibilityScratch {
    /// The edges clipped to the square, with the square's own sides.
    std::vector<OccluderEdge> edges;
    /// The rays' directions, as angles, with the point each one reaches.
    std::vector<std::pair<f32, Vec2>> rays;
};

/// Appends to `triangles` (three points each, counterclockwise, in world units) the part of `square` that a
/// ray from `origin` reaches without crossing one of `edges`: the whole square when no edge is in the way,
/// nothing when `origin` is outside the square. `origin` is the light's center for a hard shadow, or a point
/// of its source for one sample of a soft one. Edges outside the square cost almost nothing; each edge inside
/// adds up to six rays, each tested against every edge inside.
void lightVisibility(Vec2 origin, const LightSquare& square, std::span<const OccluderEdge> edges,
                     std::vector<Vec2>& triangles, LightVisibilityScratch& scratch);

/// Where sample `index` of `count` traces a soft light from: spread evenly over the disk of `softness`
/// around the light's center (a sunflower pattern), the center itself for a single sample.
[[nodiscard]] Vec2 shadowSamplePoint(Vec2 center, f32 softness, u32 index, u32 count) noexcept;

} // namespace teserra::scene

#pragma once

// The outlines of a tilemap's solid tiles (docs/architecture/physics.md#tilemaps, #979): lines round whole
// areas of tiles instead of a box for each, so nothing catches on the seams between them. TilemapCollider2D
// makes the ground of a physics world from them.

#include <teserra/core/math.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/tilemap.hpp>

#include <functional>
#include <optional>
#include <vector>

namespace teserra::scene {

/// A line along the edge of solid tiles, in tiles: tile (x, y) covers [x, x + 1) x [y, y + 1). The tiles are
/// on its left, so an area is gone round counter-clockwise and a hole in it clockwise.
struct TileOutlineLine {
    /// Its corners; points in the middle of a straight side are left out.
    std::vector<Vec2> points;
    /// Whether the last point joins the first one.
    bool closed = false;
    /// The tops of one-way tiles, which are never closed.
    bool oneWay = false;
    /// The point before the first one, where the line goes on in a neighbouring chunk; nothing where it
    /// begins.
    std::optional<Vec2> before{};
    /// The point after the last one in the same way.
    std::optional<Vec2> after{};
};

/// Adds the lines along the solid tiles of the chunk `chunk` of `layer` to `out`, for an orthogonal tilemap.
/// `collides` gives a tile's TileCollision, as for moveAgainstTiles(); its shape is turned by the flip flags.
/// Where solid tiles touch there is no line, also between two chunks, and tiles that touch only at a corner
/// are gone round one by one. The lines of a chunk depend on it and on the tiles up to 2 away from it. The
/// order is always the same.
void tileOutlines(const TilemapLayer& layer, IVec2 chunk,
                  const std::function<TileCollision(TileId)>& collides, std::vector<TileOutlineLine>& out);

} // namespace teserra::scene

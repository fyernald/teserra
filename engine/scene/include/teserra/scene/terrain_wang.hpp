#pragma once

// Tiled Wang sets as terrains (docs/architecture/renderer.md#terrains, #729, part of #588): an artist's
// autotiling rule becomes a Terrain without being redone as a table of tile ids.
//
//   const Result<Terrain> grass = terrainFromWangSet(tileset, tileset.wangSets[0], /*color=*/1);
//   paintTerrain(layer, *grass, {4, 2});
//
// Needs the assets module (the Tiled types).

#include <teserra/assets/tiled.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/terrain.hpp>

namespace teserra::scene {

/// The Terrain of `color` (from 1) in `set`, whose tiles are `tileset`'s: an "edge" set gives an edges
/// terrain from the four sides of each tile's `wangid`, a "mixed" set a blob terrain from all eight
/// positions, each tile counting the positions that hold `color` as the neighbors it wants, and a "corner"
/// set a corners terrain from the four corners, each tile counting the corners that hold `color` as the
/// corners of the cell that are the terrain (the tile with none may be missing: the cell is then left empty).
/// The terrain holds global tile ids (the tileset's `firstGid` plus the tile's id). Errors: a color the set
/// does not have, and a set that has no tile for some combination, naming it. A tile that uses other colors
/// as well is not part of this color's terrain.
[[nodiscard]] Result<Terrain> terrainFromWangSet(const assets::TiledTileset& tileset,
                                                 const assets::TiledWangSet& set, u32 color = 1);

} // namespace teserra::scene

#pragma once

// Terrains (docs/architecture/renderer.md#terrains, #587): autotiling. A terrain picks the tile of a cell
// from which of its neighbors are the same terrain, so painting a grass area places the edge and corner tiles
// by itself. Portable: it needs only the tilemap, not the renderer.
//
//   const Terrain grass = Terrain::edges({ ...16 tile ids, indexed by the neighbor mask... });
//   paintTerrain(layer, grass, {4, 2});            // the cell and its neighbors take the right tiles
//   eraseTerrain(layer, grass, {4, 2});            // and the neighbors close their edges again
//
// A cell belongs to a terrain when its tile is one of the terrain's tiles, so a layer holds no extra data.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/tilemap.hpp>

#include <array>
#include <span>
#include <vector>

namespace teserra::scene {

/// The neighbors of a cell, as bits (y is up, so north is +y). The edges terrain uses the first four; the
/// blob terrain all eight.
namespace neighbor {
/// The neighbor above.
inline constexpr u8 kNorth = 1U << 0U;
/// The neighbor above and to the right.
inline constexpr u8 kNorthEast = 1U << 1U;
/// The neighbor to the right.
inline constexpr u8 kEast = 1U << 2U;
/// The neighbor below and to the right.
inline constexpr u8 kSouthEast = 1U << 3U;
/// The neighbor below.
inline constexpr u8 kSouth = 1U << 4U;
/// The neighbor below and to the left.
inline constexpr u8 kSouthWest = 1U << 5U;
/// The neighbor to the left.
inline constexpr u8 kWest = 1U << 6U;
/// The neighbor above and to the left.
inline constexpr u8 kNorthWest = 1U << 7U;
} // namespace neighbor

/// The number of tiles of an edges terrain (every combination of the four sides) and of a blob terrain (every
/// combination of the eight neighbors, where a corner counts only if both its sides are there).
inline constexpr usize kEdgeTileCount = 16;
/// The number of tiles of a blob terrain.
inline constexpr usize kBlobTileCount = 47;

/// The tiles of an autotiling terrain, chosen by which neighbors of a cell are the same terrain.
class Terrain {
public:
    /// 16 tiles indexed by the four sides: bit 0 north, bit 1 east, bit 2 south, bit 3 west (so 0 is a lone
    /// cell, 15 is surrounded). Tile ids count from 1.
    [[nodiscard]] static Terrain edges(const std::array<TileId, kEdgeTileCount>& tiles);
    /// 47 tiles, the blob set, in the order of their canonical masks from the smallest up (blobMasks()): the
    /// first is the lone cell, the last the one surrounded on all eight sides.
    [[nodiscard]] static Terrain blob(const std::array<TileId, kBlobTileCount>& tiles);

    /// The tile for a mask of neighbors (for an edges terrain only the four side bits count; for a blob a
    /// corner counts only when both its sides are set).
    [[nodiscard]] TileId tileFor(u8 neighbors) const noexcept;
    /// Whether `tile` is one of this terrain's tiles.
    [[nodiscard]] bool contains(TileId tile) const noexcept;
    /// Whether this is a blob terrain, not an edges one.
    [[nodiscard]] bool isBlob() const noexcept { return m_blob; }

private:
    bool m_blob = false;
    std::array<TileId, 256> m_byMask{};
    std::vector<TileId> m_tiles;
};

/// The 47 masks of a blob terrain, ascending: the masks whose corners are all backed by both of their sides.
[[nodiscard]] const std::array<u8, kBlobTileCount>& blobMasks() noexcept;
/// The mask with the corners that lack a side removed: the canonical form that tiles are chosen by.
[[nodiscard]] u8 canonicalBlobMask(u8 neighbors) noexcept;

/// Which neighbors of `cell` are tiles of `terrain` in `layer`, as `neighbor::` bits.
[[nodiscard]] u8 terrainNeighbors(const TilemapLayer& layer, const Terrain& terrain, IVec2 cell) noexcept;

/// Gives `cell` the right tile of `terrain` for its neighbors, if it is a tile of the terrain; nothing
/// otherwise.
void retileTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell);
/// Makes `cell` terrain and retiles it and its eight neighbors.
void paintTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell);
/// Empties `cell` (if it is terrain) and retiles its eight neighbors, which close their edges.
void eraseTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell);
/// Retiles every cell of the rectangle `min` to `max` (inclusive) that is terrain, after tiles were set in
/// bulk.
void retileTerrainArea(TilemapLayer& layer, const Terrain& terrain, IVec2 min, IVec2 max);

} // namespace teserra::scene

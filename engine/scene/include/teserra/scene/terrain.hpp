#pragma once

// Terrains (docs/architecture/renderer.md#terrains, #587): autotiling. A terrain picks the tile of a cell
// from which of its neighbors are the same terrain, so painting a grass area places the edge and corner tiles
// by itself. Portable: it needs only the tilemap, not the renderer.
//
//   const Terrain grass = Terrain::edges({ ...16 tile ids, indexed by the neighbor mask... });
//   paintTerrain(layer, grass, {4, 2});            // the cell and its neighbors take the right tiles
//   eraseTerrain(layer, grass, {4, 2});            // and the neighbors close their edges again
//
// A cell belongs to a terrain when its tile is one of the terrain's tiles, so a layer holds no extra data. A
// corners terrain (ADR-0036) is painted on the corners of cells instead: each tile shows which of its four
// corners are the terrain, and a corner is the terrain when a tile round it says so.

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
/// The number of tiles of a corners terrain: every combination of the four corners, the first being none.
inline constexpr usize kCornerTileCount = 16;

/// What a terrain's tiles are chosen by.
enum class TerrainKind : u8 {
    /// The four sides of a cell (16 tiles).
    Edges,
    /// The eight neighbors of a cell, a corner counting only with both its sides (47 tiles).
    Blob,
    /// The four corners of a cell, which are painted themselves (16 tiles; a Tiled corner set).
    Corners,
};

/// The tiles of an autotiling terrain, chosen by which neighbors of a cell are the same terrain.
class Terrain {
public:
    /// 16 tiles indexed by the four sides: bit 0 north, bit 1 east, bit 2 south, bit 3 west (so 0 is a lone
    /// cell, 15 is surrounded). Tile ids count from 1.
    [[nodiscard]] static Terrain edges(const std::array<TileId, kEdgeTileCount>& tiles);
    /// 47 tiles, the blob set, in the order of their canonical masks from the smallest up (blobMasks()): the
    /// first is the lone cell, the last the one surrounded on all eight sides.
    [[nodiscard]] static Terrain blob(const std::array<TileId, kBlobTileCount>& tiles);
    /// 16 tiles indexed by the corners that are the terrain: bit 0 top right, bit 1 bottom right, bit 2
    /// bottom left, bit 3 top left (the order of a Tiled corner set), so 15 is a whole cell of it. The first,
    /// with no corner, is usually kNoTile: a cell with no corner of the terrain is empty.
    [[nodiscard]] static Terrain corners(const std::array<TileId, kCornerTileCount>& tiles);

    /// The tile for a mask of neighbors (for an edges terrain only the four side bits count; for a blob a
    /// corner counts only when both its sides are set; for a corners terrain only the four corner bits count,
    /// as the corners of the cell that are the terrain).
    [[nodiscard]] TileId tileFor(u8 neighbors) const noexcept;
    /// Whether `tile` is one of this terrain's tiles. kNoTile never is.
    [[nodiscard]] bool contains(TileId tile) const noexcept;
    /// The corners of a corners terrain's `tile` that are the terrain, as the corner bits of `neighbor::`; 0
    /// for a tile that is not one of its own, and for any tile of another kind of terrain.
    [[nodiscard]] u8 cornersOf(TileId tile) const noexcept;
    /// What the tiles are chosen by.
    [[nodiscard]] TerrainKind kind() const noexcept { return m_kind; }
    /// Whether this is a blob terrain.
    [[nodiscard]] bool isBlob() const noexcept { return m_kind == TerrainKind::Blob; }
    /// The tiles it was made from, in the order of its kind's table (terrainSlot()).
    [[nodiscard]] std::span<const TileId> tiles() const noexcept { return m_tiles; }

private:
    TerrainKind m_kind = TerrainKind::Edges;
    std::array<TileId, 256> m_byMask{};
    std::vector<TileId> m_tiles;
};

/// The 47 masks of a blob terrain, ascending: the masks whose corners are all backed by both of their sides.
[[nodiscard]] const std::array<u8, kBlobTileCount>& blobMasks() noexcept;
/// The mask with the corners that lack a side removed: the canonical form that tiles are chosen by.
[[nodiscard]] u8 canonicalBlobMask(u8 neighbors) noexcept;

/// How many tiles a terrain of `kind` has: kEdgeTileCount, kBlobTileCount or kCornerTileCount.
[[nodiscard]] usize terrainTileCount(TerrainKind kind) noexcept;
/// Where the tile for the neighbors (or, for a corners terrain, the corners) `neighbors` is in the table of a
/// terrain of `kind`, as Terrain::edges(), blob() and corners() take it: what a tool that assigns a tile to
/// the neighbors it is drawn for writes. Bits the kind ignores do not count.
[[nodiscard]] usize terrainSlot(TerrainKind kind, u8 neighbors) noexcept;
/// The neighbors (or corners) of slot `slot` of the table of a terrain of `kind`, as `neighbor::` bits: the
/// smallest mask whose terrainSlot() it is. Asserts that the slot is below terrainTileCount().
[[nodiscard]] u8 terrainSlotMask(TerrainKind kind, usize slot);
/// The terrain of `kind` with `tiles`, in the order of its table: terrainTileCount() of them (asserted).
[[nodiscard]] Terrain makeTerrain(TerrainKind kind, std::span<const TileId> tiles);

/// Which neighbors of `cell` are tiles of `terrain` in `layer`, as `neighbor::` bits.
[[nodiscard]] u8 terrainNeighbors(const TilemapLayer& layer, const Terrain& terrain, IVec2 cell) noexcept;

/// Which corners of `cell` are the corners terrain `terrain`, as the corner bits of `neighbor::`: a corner is
/// when any of the four cells round it has a tile of the terrain with that corner.
[[nodiscard]] u8 terrainCorners(const TilemapLayer& layer, const Terrain& terrain, IVec2 cell) noexcept;

/// Gives `cell` the right tile of `terrain` for its neighbors, if it is a tile of the terrain; nothing
/// otherwise. For a corners terrain, an empty cell takes the tile of the corners round it as well, so the
/// cells next to tiles set in bulk get their edges.
void retileTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell);
/// Makes `cell` terrain and retiles it and its eight neighbors (for a corners terrain: makes its four corners
/// terrain).
void paintTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell);
/// Empties `cell` (if it is terrain) and retiles its eight neighbors, which close their edges (for a corners
/// terrain: its four corners stop being terrain, in the neighbors too).
void eraseTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell);
/// Makes the corner `corner` of a corners terrain terrain: the bottom-left corner of the cell of the same
/// coordinates, shared by the four cells round it, which take their tiles. Cells with a tile of something
/// else keep it. Asserts that the terrain is a corners one.
void paintTerrainCorner(TilemapLayer& layer, const Terrain& terrain, IVec2 corner);
/// Makes the corner `corner` of a corners terrain stop being terrain, as paintTerrainCorner() makes it so.
void eraseTerrainCorner(TilemapLayer& layer, const Terrain& terrain, IVec2 corner);
/// Retiles every cell of the rectangle `min` to `max` (inclusive) that is terrain, after tiles were set in
/// bulk. For a corners terrain, include the ring of cells round what was set: they take its edges.
void retileTerrainArea(TilemapLayer& layer, const Terrain& terrain, IVec2 min, IVec2 max);

/// What a cell is painted with: a tile, a terrain, or nothing.
struct TileBrush {
    /// The tile, with its flip flags; kNoTile erases.
    TileId tile = kNoTile;
    /// The terrain painted in place of `tile`, if not null.
    const Terrain* terrain = nullptr;
};

/// Paints `cell` with `brush`, whatever it holds. `terrains` are those the layer may hold, such as all of its
/// tileset: one that is painted over or erased closes its edges round the cell. A corners terrain stays whole
/// beside a tile painted over it, as it ends in the middle of its tiles, and closes only when it is erased.
void paintTile(TilemapLayer& layer, IVec2 cell, const TileBrush& brush,
               std::span<const Terrain> terrains = {});

} // namespace teserra::scene

#pragma once

// Tilemaps (docs/architecture/renderer.md#tilemaps): layers of tile ids stored in 32x32 chunks, so an edit
// touches one chunk and the renderer rebuilds only the chunks that changed. Chunks without tiles are never
// allocated, so sparse maps are cheap. This header is portable: it does not need the renderer.
//
//   Tilemap& map = level.add<Tilemap>(entity, Tilemap{.tileSize = {1.0F, 1.0F}});
//   TilemapLayer& ground = map.addLayer("ground");
//   ground.setTile({-3, 0}, 5);          // tile 4 of the tileset (ids count from 1)
//   const TileId id = ground.tile({-3, 0});
//
// The cells are squares by default; a TileGrid lays them out as diamonds or hexagons instead (ADR-0041):
//
//   Tilemap iso{.tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Isometric}};
//   const IVec2 picked = iso.tileCoordAt(cursorInMap);

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/type_key.hpp>

#include <array>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace teserra::scene {

/// A tile of a tileset: 0 (kNoTile) is no tile, n >= 1 is tile n - 1 of the tileset (Tiled's convention). The
/// top three bits are flip flags (kTileFlipX and the others, #750): the tile's art mirrored or turned, as
/// Tiled stores it. `tileIndex()` is the tile without them; the tileset's contains(), uv() and properties()
/// read it that way, so a flipped tile is solid or not as its tile is. Compare tiles with `tileIndex(a) ==
/// tileIndex(b)` when the flags do not matter.
using TileId = u32;
/// The tile id of an empty cell.
inline constexpr TileId kNoTile = 0;
/// The tile's art mirrored left to right.
inline constexpr TileId kTileFlipX = 0x80000000U;
/// The tile's art mirrored top to bottom.
inline constexpr TileId kTileFlipY = 0x40000000U;
/// The tile's art turned over its diagonal from the top-left corner to the bottom-right one, before the
/// mirrors (a quarter turn clockwise is kTileFlipDiagonal | kTileFlipX).
inline constexpr TileId kTileFlipDiagonal = 0x20000000U;
/// The flags of a TileId.
inline constexpr TileId kTileFlagMask = kTileFlipX | kTileFlipY | kTileFlipDiagonal;

/// The tile of `tile` without its flip flags.
[[nodiscard]] constexpr TileId tileIndex(TileId tile) noexcept {
    return tile & ~kTileFlagMask;
}

/// Where the corner `corner` of a drawn tile is in the tile's art: both in the unit square with the origin at
/// the top-left corner, y down. The flags turn the art, so the corner of the screen shows another point of
/// it.
[[nodiscard]] constexpr Vec2 tileArtCorner(TileId tile, Vec2 corner) noexcept {
    if ((tile & kTileFlipY) != 0) {
        corner.y = 1.0F - corner.y;
    }
    if ((tile & kTileFlipX) != 0) {
        corner.x = 1.0F - corner.x;
    }
    if ((tile & kTileFlipDiagonal) != 0) {
        corner = {corner.y, corner.x};
    }
    return corner;
}

/// How the cells of a tilemap are laid out (ADR-0041). Every cell has a box of the map's tile size; the
/// orientation places the boxes, and the cell is the rectangle, diamond or hexagon inside its box.
enum class TileOrientation : u8 {
    /// Squares: cell (x, y) is the box from (x, y) to (x + 1, y + 1) times the tile size.
    Orthogonal,
    /// Diamonds: x runs down to the right and y up to the right, so the map is a diamond. Cell (x, y) has its
    /// box at ((x + y) / 2, (y - x) / 2) times the tile size.
    Isometric,
    /// Diamonds in rows (or columns) that overlap by half a tile, every other one moved by half a tile: a
    /// rectangular map of diamonds. A hexagonal grid whose hexagons have no side along the stagger axis.
    Staggered,
    /// Hexagons in rows (or columns), every other one moved by half a tile, with sides of
    /// TileGrid::hexSideLength along the stagger axis.
    Hexagonal,
};

/// The axis of a staggered or hexagonal grid: whether its rows (Y, moved to the right) or its columns (X,
/// moved up) are staggered.
enum class StaggerAxis : u8 {
    X,
    Y
};

/// Which rows (or columns) of a staggered or hexagonal grid are the moved ones: the odd or the even ones,
/// counting from 0 (row -1 is odd).
enum class StaggerIndex : u8 {
    Odd,
    Even
};

/// The layout of a tilemap's cells (ADR-0041).
struct TileGrid {
    /// Squares, diamonds or hexagons, and how they are placed.
    TileOrientation orientation = TileOrientation::Orthogonal;
    /// Staggered and hexagonal grids: the rows or the columns are moved.
    StaggerAxis staggerAxis = StaggerAxis::Y;
    /// Staggered and hexagonal grids: which of them are moved.
    StaggerIndex staggerIndex = StaggerIndex::Odd;
    /// Hexagonal grids: the length of a hexagon's side along the stagger axis (vertical sides for
    /// StaggerAxis::Y), in world units, from 0 to less than the tile size on that axis.
    f32 hexSideLength = 0.0F;

    /// Whether the row (or column) of `cell` is one that a staggered or hexagonal grid moves by half a cell;
    /// false for the other grids.
    [[nodiscard]] bool isMoved(IVec2 cell) const noexcept;

    /// Whether the two grids lay their cells out the same way.
    friend bool operator==(const TileGrid&, const TileGrid&) = default;
};

/// A box in a tilemap's local space, from its min corner to its max corner.
struct TileBox {
    /// The bottom-left corner.
    Vec2 min{0.0F};
    /// The top-right corner.
    Vec2 max{0.0F};

    /// Whether the two boxes have the same corners.
    friend bool operator==(const TileBox&, const TileBox&) = default;
};

/// Width and height of a chunk, in tiles.
inline constexpr i32 kTilemapChunkSize = 32;

/// 32 x 32 tiles of a layer. Tile (x, y) of the chunk is tiles[y * kTilemapChunkSize + x]; row 0 is at the
/// bottom (+Y up, ADR-0024).
struct TilemapChunk {
    /// The tiles, row by row from the bottom.
    std::array<TileId, static_cast<usize>(kTilemapChunkSize) * kTilemapChunkSize> tiles{};
    /// Tiles that are not kNoTile.
    u32 tileCount = 0;
    /// Changed since the renderer last built it.
    bool dirty = true;
    /// A new number with every change of a tile, which no other chunk gets: two chunks with the same one have
    /// the same tiles.
    u64 revision = 0;
};

/// The chunk that holds `tile`, by floor division: tile (-1, 0) is in chunk (-1, 0), tile (32, 0) in (1, 0).
[[nodiscard]] IVec2 chunkOf(IVec2 tile) noexcept;

/// One layer of a tilemap: a sparse grid of tile ids on integer coordinates, which may be negative.
// clang-tidy flags the implicit move constructor because MSVC's unordered_map allocates when it is moved;
// like the rest of the engine, the layer does not handle allocation failure.
/// One layer of a Tilemap: tiles in 32x32 chunks, allocated only where there are tiles.
class TilemapLayer { // NOLINT(bugprone-exception-escape)
public:
    /// An empty layer called `name`.
    explicit TilemapLayer(std::string name);

    /// The layer's name, as given to Tilemap::addLayer().
    [[nodiscard]] std::string_view name() const noexcept { return m_name; }

    /// The tile at `coord`; kNoTile outside allocated chunks.
    [[nodiscard]] TileId tile(IVec2 coord) const noexcept;

    /// Sets the tile at `coord`. The first tile of a chunk allocates it; kNoTile never allocates. The chunk
    /// is marked dirty when the value changes. A chunk whose tiles are all removed stays allocated (dirty,
    /// with tileCount 0), so the renderer sees the change.
    void setTile(IVec2 coord, TileId tile);

    /// The chunk at chunk coordinate `chunkCoord` (see chunkOf()), or nullptr if it was never allocated.
    [[nodiscard]] const TilemapChunk* chunk(IVec2 chunkCoord) const noexcept;

    /// Calls f(IVec2 chunkCoord, const TilemapChunk&) for every allocated chunk, in no particular order.
    template <typename F>
    void forEachChunk(F&& f) const {
        for (const auto& [key, entry] : m_chunks) {
            f(entry.coord, entry.chunk);
        }
    }

    /// The revision of the chunk that changed last, 0 for a layer that never had a tile: while it stays the
    /// same, so do the tiles. For who keeps something made from them.
    [[nodiscard]] u64 revision() const noexcept { return m_revision; }

    /// The number of allocated chunks.
    [[nodiscard]] usize chunkCount() const noexcept { return m_chunks.size(); }
    /// How many allocated chunks changed since the renderer built them.
    [[nodiscard]] usize dirtyChunkCount() const noexcept;

    /// Marks the chunk at `chunkCoord` as built; the renderer calls it after rebuilding the chunk. Does
    /// nothing for a chunk that is not allocated.
    void clearDirty(IVec2 chunkCoord) noexcept;

private:
    struct Entry {
        IVec2 coord{0};
        TilemapChunk chunk;
    };

    std::string m_name;
    std::unordered_map<u64, Entry> m_chunks;
    u64 m_revision = 0;
};

/// A grid of tiles on an entity. In the default orthogonal grid, tile (x, y) covers [x, x + 1) x [y, y + 1)
/// times tileSize in the entity's local space; `grid` lays the cells out as diamonds or hexagons instead. The
/// entity's transform places the map in the world.
struct Tilemap {
    /// Width and height of a cell's box, in world units.
    Vec2 tileSize{1.0F};
    /// How the cells are laid out (ADR-0041).
    TileGrid grid{};
    /// Width and height of a tile's art, in world units, drawn with its bottom-left corner on the bottom-left
    /// corner of its cell's box (Tiled's alignment), so taller art reaches over the cells behind it. A
    /// component of 0 takes the box's: the art fills the box.
    Vec2 artSize{0.0F};
    /// Moves every tile's art, in world units (Tiled's tile offset).
    Vec2 artOffset{0.0F};
    /// Drawn in order: later layers on top.
    std::vector<TilemapLayer> layers{};

    /// The box of cell `coord`: the cell is the rectangle, diamond or hexagon that fills it.
    [[nodiscard]] TileBox tileBox(IVec2 coord) const noexcept;
    /// The center of cell `coord`, which is its box's.
    [[nodiscard]] Vec2 tileCenter(IVec2 coord) const noexcept;
    /// The box the art of cell `coord` is drawn in: artSize from the bottom-left corner of tileBox(), moved
    /// by artOffset.
    [[nodiscard]] TileBox tileArtBox(IVec2 coord) const noexcept;
    /// The cell that holds `local`, a point in the map's local space: the box it is in for an orthogonal grid
    /// ([x, x + 1) x [y, y + 1) times the tile size), the diamond for an isometric or staggered one, and the
    /// nearest center for a hexagonal one (as Tiled picks). Coordinates far outside any map are clamped.
    [[nodiscard]] IVec2 tileCoordAt(Vec2 local) const noexcept;

    /// Adds a layer on top of the others. The reference is valid until the next addLayer().
    TilemapLayer& addLayer(std::string name);

    /// The first layer named `name`, or nullptr.
    [[nodiscard]] TilemapLayer* findLayer(std::string_view name) noexcept;
    /// The first layer named `name`, for reading, or nullptr.
    [[nodiscard]] const TilemapLayer* findLayer(std::string_view name) const noexcept;
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Tilemap, "Tilemap");

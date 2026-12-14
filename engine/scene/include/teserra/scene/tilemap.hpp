#pragma once

// Tilemaps (docs/architecture/renderer.md#tilemaps): layers of tile ids stored in 32x32 chunks, so an edit
// touches one chunk and the renderer rebuilds only the chunks that changed. Chunks without tiles are never
// allocated, so sparse maps are cheap. This header is portable: it does not need the renderer.
//
//   Tilemap& map = level.add<Tilemap>(entity, Tilemap{.tileSize = {1.0F, 1.0F}});
//   TilemapLayer& ground = map.addLayer("ground");
//   ground.setTile({-3, 0}, 5);          // tile 4 of the tileset (ids count from 1)
//   const TileId id = ground.tile({-3, 0});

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

/// Width and height of a chunk, in tiles.
inline constexpr i32 kTilemapChunkSize = 32;

/// 32 x 32 tiles of a layer. Tile (x, y) of the chunk is tiles[y * kTilemapChunkSize + x]; row 0 is at the
/// bottom (+Y up, ADR-0024).
struct TilemapChunk {
    std::array<TileId, static_cast<usize>(kTilemapChunkSize) * kTilemapChunkSize> tiles{};
    /// Tiles that are not kNoTile.
    u32 tileCount = 0;
    /// Changed since the renderer last built it.
    bool dirty = true;
};

/// The chunk that holds `tile`, by floor division: tile (-1, 0) is in chunk (-1, 0), tile (32, 0) in (1, 0).
[[nodiscard]] IVec2 chunkOf(IVec2 tile) noexcept;

/// One layer of a tilemap: a sparse grid of tile ids on integer coordinates, which may be negative.
// clang-tidy flags the implicit move constructor because MSVC's unordered_map allocates when it is moved;
// like the rest of the engine, the layer does not handle allocation failure.
/// One layer of a Tilemap: tiles in 32x32 chunks, allocated only where there are tiles.
class TilemapLayer { // NOLINT(bugprone-exception-escape)
public:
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

    /// The number of allocated chunks.
    [[nodiscard]] usize chunkCount() const noexcept { return m_chunks.size(); }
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
};

/// A grid of tiles on an entity. Tile (x, y) covers [x, x + 1) x [y, y + 1) times tileSize, in the entity's
/// local space; the entity's transform places the map in the world.
struct Tilemap {
    /// Width and height of a tile, in world units.
    Vec2 tileSize{1.0F};
    /// Drawn in order: later layers on top.
    std::vector<TilemapLayer> layers{};

    /// Adds a layer on top of the others. The reference is valid until the next addLayer().
    TilemapLayer& addLayer(std::string name);

    /// The first layer named `name`, or nullptr.
    [[nodiscard]] TilemapLayer* findLayer(std::string_view name) noexcept;
    [[nodiscard]] const TilemapLayer* findLayer(std::string_view name) const noexcept;
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Tilemap, "Tilemap");

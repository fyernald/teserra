#include <teserra/scene/terrain.hpp>

#include <teserra/core/assert.hpp>

#include <algorithm>

namespace teserra::scene {

namespace {

constexpr u8 kSides = neighbor::kNorth | neighbor::kEast | neighbor::kSouth | neighbor::kWest;

// The corner bits in the order of a corners terrain's index: top right, bottom right, bottom left, top left.
constexpr std::array<u8, 4> kCornerBits{neighbor::kNorthEast, neighbor::kSouthEast, neighbor::kSouthWest,
                                        neighbor::kNorthWest};

// The corners of a mask as the four-bit index of a corners terrain.
u32 cornerIndex(u8 mask) noexcept {
    u32 index = 0;
    for (usize bit = 0; bit < kCornerBits.size(); ++bit) {
        if ((mask & kCornerBits[bit]) != 0U) {
            index |= 1U << bit;
        }
    }
    return index;
}

// The cells that share a corner, each with the bit the corner is for it. A corner (x, y) is the bottom-left
// corner of the cell (x, y); y is up.
struct CornerCell {
    IVec2 offset;
    u8 bit;
};
constexpr std::array<CornerCell, 4> kCellsRoundCorner{{
    {{0, 0}, neighbor::kSouthWest},
    {{-1, 0}, neighbor::kSouthEast},
    {{-1, -1}, neighbor::kNorthEast},
    {{0, -1}, neighbor::kNorthWest},
}};

// The corners of a cell, each with its bit: the corner of the same coordinates is its bottom left.
constexpr std::array<CornerCell, 4> kCornersOfCell{{
    {{0, 0}, neighbor::kSouthWest},
    {{1, 0}, neighbor::kSouthEast},
    {{1, 1}, neighbor::kNorthEast},
    {{0, 1}, neighbor::kNorthWest},
}};

// The 47 canonical masks, ascending, found once.
std::array<u8, kBlobTileCount> computeBlobMasks() noexcept {
    std::array<u8, kBlobTileCount> masks{};
    usize count = 0;
    for (u32 mask = 0; mask < 256U; ++mask) {
        if (canonicalBlobMask(static_cast<u8>(mask)) == mask) {
            masks[count++] = static_cast<u8>(mask);
        }
    }
    return masks;
}

} // namespace

u8 canonicalBlobMask(u8 neighbors) noexcept {
    u8 mask = neighbors & kSides;
    if (((neighbors & neighbor::kNorthEast) != 0U) && ((neighbors & neighbor::kNorth) != 0U) &&
        ((neighbors & neighbor::kEast) != 0U)) {
        mask |= neighbor::kNorthEast;
    }
    if (((neighbors & neighbor::kSouthEast) != 0U) && ((neighbors & neighbor::kSouth) != 0U) &&
        ((neighbors & neighbor::kEast) != 0U)) {
        mask |= neighbor::kSouthEast;
    }
    if (((neighbors & neighbor::kSouthWest) != 0U) && ((neighbors & neighbor::kSouth) != 0U) &&
        ((neighbors & neighbor::kWest) != 0U)) {
        mask |= neighbor::kSouthWest;
    }
    if (((neighbors & neighbor::kNorthWest) != 0U) && ((neighbors & neighbor::kNorth) != 0U) &&
        ((neighbors & neighbor::kWest) != 0U)) {
        mask |= neighbor::kNorthWest;
    }
    return mask;
}

const std::array<u8, kBlobTileCount>& blobMasks() noexcept {
    static const std::array<u8, kBlobTileCount> kMasks = computeBlobMasks();
    return kMasks;
}

usize terrainTileCount(TerrainKind kind) noexcept {
    switch (kind) {
        case TerrainKind::Edges:
            return kEdgeTileCount;
        case TerrainKind::Blob:
            return kBlobTileCount;
        case TerrainKind::Corners:
            return kCornerTileCount;
    }
    return kEdgeTileCount;
}

usize terrainSlot(TerrainKind kind, u8 neighbors) noexcept {
    switch (kind) {
        case TerrainKind::Edges:
            return ((neighbors & neighbor::kNorth) != 0U ? 1U : 0U) |
                   ((neighbors & neighbor::kEast) != 0U ? 2U : 0U) |
                   ((neighbors & neighbor::kSouth) != 0U ? 4U : 0U) |
                   ((neighbors & neighbor::kWest) != 0U ? 8U : 0U);
        case TerrainKind::Blob: {
            const std::array<u8, kBlobTileCount>& masks = blobMasks();
            const auto found = std::ranges::find(masks, canonicalBlobMask(neighbors));
            return static_cast<usize>(found - masks.begin());
        }
        case TerrainKind::Corners:
            return cornerIndex(neighbors);
    }
    return 0;
}

u8 terrainSlotMask(TerrainKind kind, usize slot) {
    TESERRA_ASSERT(slot < terrainTileCount(kind), "Slot {} of a terrain of {} tiles", slot,
                   terrainTileCount(kind));
    for (u32 mask = 0; mask < 256U; ++mask) {
        if (terrainSlot(kind, static_cast<u8>(mask)) == slot) {
            return static_cast<u8>(mask);
        }
    }
    return 0;
}

Terrain makeTerrain(TerrainKind kind, std::span<const TileId> tiles) {
    TESERRA_ASSERT(tiles.size() == terrainTileCount(kind), "A terrain of {} tiles got {}",
                   terrainTileCount(kind), tiles.size());
    switch (kind) {
        case TerrainKind::Edges: {
            std::array<TileId, kEdgeTileCount> table{};
            std::ranges::copy(tiles, table.begin());
            return Terrain::edges(table);
        }
        case TerrainKind::Blob: {
            std::array<TileId, kBlobTileCount> table{};
            std::ranges::copy(tiles, table.begin());
            return Terrain::blob(table);
        }
        case TerrainKind::Corners: {
            std::array<TileId, kCornerTileCount> table{};
            std::ranges::copy(tiles, table.begin());
            return Terrain::corners(table);
        }
    }
    return Terrain::edges({});
}

Terrain Terrain::edges(const std::array<TileId, kEdgeTileCount>& tiles) {
    Terrain terrain;
    terrain.m_kind = TerrainKind::Edges;
    for (u32 mask = 0; mask < 256U; ++mask) {
        // The four side bits as the index 0 to 15: north, east, south, west.
        const u32 index =
            ((mask & neighbor::kNorth) != 0U ? 1U : 0U) | ((mask & neighbor::kEast) != 0U ? 2U : 0U) |
            ((mask & neighbor::kSouth) != 0U ? 4U : 0U) | ((mask & neighbor::kWest) != 0U ? 8U : 0U);
        terrain.m_byMask[mask] = tiles[index];
    }
    terrain.m_tiles.assign(tiles.begin(), tiles.end());
    return terrain;
}

Terrain Terrain::blob(const std::array<TileId, kBlobTileCount>& tiles) {
    Terrain terrain;
    terrain.m_kind = TerrainKind::Blob;
    const std::array<u8, kBlobTileCount>& masks = blobMasks();
    for (u32 mask = 0; mask < 256U; ++mask) {
        const u8 canonical = canonicalBlobMask(static_cast<u8>(mask));
        const auto found = std::ranges::find(masks, canonical);
        terrain.m_byMask[mask] = tiles[static_cast<usize>(found - masks.begin())];
    }
    terrain.m_tiles.assign(tiles.begin(), tiles.end());
    return terrain;
}

Terrain Terrain::corners(const std::array<TileId, kCornerTileCount>& tiles) {
    Terrain terrain;
    terrain.m_kind = TerrainKind::Corners;
    for (u32 mask = 0; mask < 256U; ++mask) {
        terrain.m_byMask[mask] = tiles[cornerIndex(static_cast<u8>(mask))];
    }
    terrain.m_tiles.assign(tiles.begin(), tiles.end());
    return terrain;
}

TileId Terrain::tileFor(u8 neighbors) const noexcept {
    return m_byMask[neighbors];
}

bool Terrain::contains(TileId tile) const noexcept {
    return tile != kNoTile && std::ranges::find(m_tiles, tile) != m_tiles.end();
}

u8 Terrain::cornersOf(TileId tile) const noexcept {
    if (m_kind != TerrainKind::Corners || tile == kNoTile) {
        return 0;
    }
    const auto found = std::ranges::find(m_tiles, tile);
    if (found == m_tiles.end()) {
        return 0;
    }
    const auto index = static_cast<u32>(found - m_tiles.begin());
    u8 mask = 0;
    for (usize bit = 0; bit < kCornerBits.size(); ++bit) {
        if ((index & (1U << bit)) != 0U) {
            mask |= kCornerBits[bit];
        }
    }
    return mask;
}

u8 terrainNeighbors(const TilemapLayer& layer, const Terrain& terrain, IVec2 cell) noexcept {
    struct Offset {
        IVec2 delta;
        u8 bit;
    };
    static constexpr std::array<Offset, 8> kOffsets{{
        {{0, 1}, neighbor::kNorth},
        {{1, 1}, neighbor::kNorthEast},
        {{1, 0}, neighbor::kEast},
        {{1, -1}, neighbor::kSouthEast},
        {{0, -1}, neighbor::kSouth},
        {{-1, -1}, neighbor::kSouthWest},
        {{-1, 0}, neighbor::kWest},
        {{-1, 1}, neighbor::kNorthWest},
    }};
    u8 mask = 0;
    for (const Offset& offset : kOffsets) {
        if (terrain.contains(layer.tile(cell + offset.delta))) {
            mask |= offset.bit;
        }
    }
    return mask;
}

u8 terrainCorners(const TilemapLayer& layer, const Terrain& terrain, IVec2 cell) noexcept {
    u8 mask = 0;
    for (const CornerCell& corner : kCornersOfCell) {
        for (const CornerCell& round : kCellsRoundCorner) {
            if ((terrain.cornersOf(layer.tile(cell + corner.offset + round.offset)) & round.bit) != 0U) {
                mask |= corner.bit;
                break;
            }
        }
    }
    return mask;
}

void retileTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    const TileId current = layer.tile(cell);
    const bool corners = terrain.kind() == TerrainKind::Corners;
    // A corners terrain's empty cells take the corners round them too; any other tile is never replaced.
    if (!terrain.contains(current) && !(corners && current == kNoTile)) {
        return;
    }
    const u8 mask = corners ? terrainCorners(layer, terrain, cell) : terrainNeighbors(layer, terrain, cell);
    if (current == kNoTile && mask == 0) {
        return; // an empty cell with no corner round it stays empty, even when the terrain has a tile for
                // none
    }
    const TileId tile = terrain.tileFor(mask);
    if (tile != current) {
        layer.setTile(cell, tile);
    }
}

namespace {

// Sets or clears the corner in each cell round it that is empty or the terrain's.
void setCorner(TilemapLayer& layer, const Terrain& terrain, IVec2 corner, bool on) {
    TESERRA_ASSERT(terrain.kind() == TerrainKind::Corners, "corners are painted only on a corners terrain");
    for (const CornerCell& round : kCellsRoundCorner) {
        const IVec2 cell = corner + round.offset;
        const TileId current = layer.tile(cell);
        if (current != kNoTile && !terrain.contains(current)) {
            continue;
        }
        const u8 had = terrain.cornersOf(current);
        const u8 mask = on ? static_cast<u8>(had | round.bit) : static_cast<u8>(had & ~round.bit);
        if (current == kNoTile && mask == 0) {
            continue;
        }
        const TileId tile = terrain.tileFor(mask);
        if (tile != current) {
            layer.setTile(cell, tile);
        }
    }
}

void setCellCorners(TilemapLayer& layer, const Terrain& terrain, IVec2 cell, bool on) {
    for (const CornerCell& corner : kCornersOfCell) {
        setCorner(layer, terrain, cell + corner.offset, on);
    }
}

void retileAround(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    for (i32 dy = -1; dy <= 1; ++dy) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            retileTerrain(layer, terrain, cell + IVec2{dx, dy});
        }
    }
}

} // namespace

void paintTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    if (terrain.kind() == TerrainKind::Corners) {
        if (!terrain.contains(layer.tile(cell))) {
            layer.setTile(cell, kNoTile); // painting replaces what the cell held, as for the other kinds
        }
        setCellCorners(layer, terrain, cell, true);
        return;
    }
    if (!terrain.contains(layer.tile(cell))) {
        layer.setTile(cell, terrain.tileFor(0)); // any tile of the terrain: retiling picks the right one
    }
    retileAround(layer, terrain, cell);
}

void eraseTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    if (terrain.kind() == TerrainKind::Corners) {
        setCellCorners(layer, terrain, cell, false);
        return;
    }
    if (terrain.contains(layer.tile(cell))) {
        layer.setTile(cell, kNoTile);
    }
    retileAround(layer, terrain, cell);
}

void paintTerrainCorner(TilemapLayer& layer, const Terrain& terrain, IVec2 corner) {
    setCorner(layer, terrain, corner, true);
}

void eraseTerrainCorner(TilemapLayer& layer, const Terrain& terrain, IVec2 corner) {
    setCorner(layer, terrain, corner, false);
}

void retileTerrainArea(TilemapLayer& layer, const Terrain& terrain, IVec2 min, IVec2 max) {
    // A neighbor's tile does not change what the cell's neighbors *are* (terrain or not), so one pass is
    // enough. For corners, retiling only gives a cell corners that a cell round them already has, so which
    // corners are terrain does not change either.
    for (i32 y = min.y; y <= max.y; ++y) {
        for (i32 x = min.x; x <= max.x; ++x) {
            retileTerrain(layer, terrain, {x, y});
        }
    }
}

void paintTile(TilemapLayer& layer, IVec2 cell, const TileBrush& brush, std::span<const Terrain> terrains) {
    const TileId current = layer.tile(cell);
    const bool keeps = brush.terrain != nullptr ? brush.terrain->contains(current) : brush.tile == current;
    const auto replaced = std::ranges::find_if(
        terrains, [current](const Terrain& terrain) { return terrain.contains(current); });
    if (!keeps && replaced != terrains.end() && !replaced->contains(brush.tile)) {
        const bool erases = brush.terrain == nullptr && brush.tile == kNoTile;
        if (erases || replaced->kind() != TerrainKind::Corners) {
            eraseTerrain(layer, *replaced, cell);
        }
    }
    if (brush.terrain != nullptr) {
        paintTerrain(layer, *brush.terrain, cell);
    } else {
        layer.setTile(cell, brush.tile);
    }
}

} // namespace teserra::scene

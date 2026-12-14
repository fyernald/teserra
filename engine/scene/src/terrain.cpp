#include <teserra/scene/terrain.hpp>

#include <algorithm>

namespace teserra::scene {

namespace {

constexpr u8 kSides = neighbor::kNorth | neighbor::kEast | neighbor::kSouth | neighbor::kWest;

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

Terrain Terrain::edges(const std::array<TileId, kEdgeTileCount>& tiles) {
    Terrain terrain;
    terrain.m_blob = false;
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
    terrain.m_blob = true;
    const std::array<u8, kBlobTileCount>& masks = blobMasks();
    for (u32 mask = 0; mask < 256U; ++mask) {
        const u8 canonical = canonicalBlobMask(static_cast<u8>(mask));
        const auto found = std::ranges::find(masks, canonical);
        terrain.m_byMask[mask] = tiles[static_cast<usize>(found - masks.begin())];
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

void retileTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    if (!terrain.contains(layer.tile(cell))) {
        return;
    }
    const TileId tile = terrain.tileFor(terrainNeighbors(layer, terrain, cell));
    if (tile != layer.tile(cell)) {
        layer.setTile(cell, tile);
    }
}

namespace {

void retileAround(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    for (i32 dy = -1; dy <= 1; ++dy) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            retileTerrain(layer, terrain, cell + IVec2{dx, dy});
        }
    }
}

} // namespace

void paintTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    if (!terrain.contains(layer.tile(cell))) {
        layer.setTile(cell, terrain.tileFor(0)); // any tile of the terrain: retiling picks the right one
    }
    retileAround(layer, terrain, cell);
}

void eraseTerrain(TilemapLayer& layer, const Terrain& terrain, IVec2 cell) {
    if (terrain.contains(layer.tile(cell))) {
        layer.setTile(cell, kNoTile);
    }
    retileAround(layer, terrain, cell);
}

void retileTerrainArea(TilemapLayer& layer, const Terrain& terrain, IVec2 min, IVec2 max) {
    // A neighbor's tile does not change what the cell's neighbors *are* (terrain or not), so one pass is
    // enough.
    for (i32 y = min.y; y <= max.y; ++y) {
        for (i32 x = min.x; x <= max.x; ++x) {
            retileTerrain(layer, terrain, {x, y});
        }
    }
}

} // namespace teserra::scene

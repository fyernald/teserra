#include <teserra/scene/terrain_wang.hpp>

#include <array>
#include <format>
#include <optional>

namespace teserra::scene {

namespace {

// The neighbor bit of each position of a wangid, going round from the top.
constexpr std::array<u8, 8> kPositionBits{neighbor::kNorth,     neighbor::kNorthEast, neighbor::kEast,
                                          neighbor::kSouthEast, neighbor::kSouth,     neighbor::kSouthWest,
                                          neighbor::kWest,      neighbor::kNorthWest};

// The sides of a mask as the four-bit index of an edges terrain: bit 0 north, 1 east, 2 south, 3 west.
u32 sideIndex(u8 mask) {
    return ((mask & neighbor::kNorth) != 0U ? 1U : 0U) | ((mask & neighbor::kEast) != 0U ? 2U : 0U) |
           ((mask & neighbor::kSouth) != 0U ? 4U : 0U) | ((mask & neighbor::kWest) != 0U ? 8U : 0U);
}

std::string describeMask(u8 mask) {
    std::string text;
    constexpr std::array<const char*, 8> kNames{"top",    "top right",   "right", "bottom right",
                                                "bottom", "bottom left", "left",  "top left"};
    for (usize position = 0; position < kNames.size(); ++position) {
        if ((mask & kPositionBits[position]) != 0U) {
            text += text.empty() ? "" : ", ";
            text += kNames[position];
        }
    }
    return text.empty() ? "no neighbor" : text;
}

} // namespace

Result<Terrain> terrainFromWangSet(const assets::TiledTileset& tileset, const assets::TiledWangSet& set,
                                   u32 color) {
    const std::string where = std::format("Wang set '{}' of tileset '{}'", set.name, tileset.name);
    if (color == 0 || color > set.colorCount) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: the set has {} colors, not a color {}", where,
                    set.colorCount, color);
    }
    const bool edges = set.type == "edge";
    const bool corners = set.type == "corner";
    constexpr u8 kCorners =
        neighbor::kNorthEast | neighbor::kSouthEast | neighbor::kSouthWest | neighbor::kNorthWest;
    // The tile for each neighbor mask: the mask of the positions that hold the color, for tiles that use no
    // other.
    std::array<std::optional<TileId>, 256> byMask{};
    for (const assets::TiledWangTile& tile : set.tiles) {
        u8 mask = 0;
        bool onlyThisColor = true;
        for (usize position = 0; position < tile.wangId.size(); ++position) {
            const u8 held = tile.wangId[position];
            if (held == color) {
                mask |= kPositionBits[position];
            } else if (held != 0U) {
                onlyThisColor = false;
            }
        }
        if (!onlyThisColor) {
            continue;
        }
        const u8 key = edges ? static_cast<u8>(mask & (neighbor::kNorth | neighbor::kEast | neighbor::kSouth |
                                                       neighbor::kWest))
                       : corners ? static_cast<u8>(mask & kCorners)
                                 : canonicalBlobMask(mask);
        if (!byMask[key]) {
            byMask[key] = static_cast<TileId>(tileset.firstGid + tile.tileId);
        }
    }
    if (edges) {
        std::array<TileId, kEdgeTileCount> tiles{};
        for (u32 index = 0; index < kEdgeTileCount; ++index) {
            u8 mask = 0;
            mask |= (index & 1U) != 0U ? neighbor::kNorth : u8{0};
            mask |= (index & 2U) != 0U ? neighbor::kEast : u8{0};
            mask |= (index & 4U) != 0U ? neighbor::kSouth : u8{0};
            mask |= (index & 8U) != 0U ? neighbor::kWest : u8{0};
            const std::optional<TileId>& found = byMask[mask];
            if (!found.has_value()) {
                return fail(ErrorCode::NotFound, Module::Scene, "{}: no tile with color {} at: {}", where,
                            color, describeMask(mask));
            }
            tiles[sideIndex(mask)] = found.value();
        }
        return Terrain::edges(tiles);
    }
    if (corners) {
        // The tile with no corner of the color may be missing: such a cell is empty.
        std::array<TileId, kCornerTileCount> tiles{};
        for (u32 index = 1; index < kCornerTileCount; ++index) {
            u8 mask = 0;
            mask |= (index & 1U) != 0U ? neighbor::kNorthEast : u8{0};
            mask |= (index & 2U) != 0U ? neighbor::kSouthEast : u8{0};
            mask |= (index & 4U) != 0U ? neighbor::kSouthWest : u8{0};
            mask |= (index & 8U) != 0U ? neighbor::kNorthWest : u8{0};
            const std::optional<TileId>& found = byMask[mask];
            if (!found.has_value()) {
                return fail(ErrorCode::NotFound, Module::Scene, "{}: no tile with color {} at: {}", where,
                            color, describeMask(mask));
            }
            tiles[index] = found.value();
        }
        tiles[0] = byMask[0].value_or(kNoTile);
        return Terrain::corners(tiles);
    }
    std::array<TileId, kBlobTileCount> tiles{};
    const std::array<u8, kBlobTileCount>& masks = blobMasks();
    for (usize index = 0; index < masks.size(); ++index) {
        const std::optional<TileId>& found = byMask[masks[index]];
        if (!found.has_value()) {
            return fail(ErrorCode::NotFound, Module::Scene, "{}: no tile with color {} at: {}", where, color,
                        describeMask(masks[index]));
        }
        tiles[index] = found.value();
    }
    return Terrain::blob(tiles);
}

} // namespace teserra::scene

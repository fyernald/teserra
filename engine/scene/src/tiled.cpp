#include <teserra/scene/tiled.hpp>

#include <teserra/renderer/assets.hpp>

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::scene {

Result<Tilemap> tilemapFromTiled(const assets::TiledMap& map, usize tilesetIndex, f32 pixelsPerUnit) {
    if (tilesetIndex >= map.tilesets.size()) {
        return fail(ErrorCode::InvalidArgument, Module::Scene, "The map has {} tilesets, not one at index {}",
                    map.tilesets.size(), tilesetIndex);
    }
    if (!(pixelsPerUnit > 0.0F)) {
        return fail(ErrorCode::InvalidArgument, Module::Scene, "pixelsPerUnit must be positive, not {}",
                    pixelsPerUnit);
    }
    const assets::TiledTileset& tileset = map.tilesets[tilesetIndex];

    Tilemap tilemap{.tileSize = Vec2{map.tileSize} / pixelsPerUnit};
    tilemap.layers.reserve(map.tileLayers.size());
    for (const assets::TiledTileLayer& source : map.tileLayers) {
        TilemapLayer& layer = tilemap.layers.emplace_back(source.name);
        for (u32 row = 0; row < source.size.y; ++row) {
            for (u32 column = 0; column < source.size.x; ++column) {
                const u32 gid = source.gid(column, row);
                if ((gid & assets::kTiledGidIndexMask) == 0) {
                    continue;
                }
                if (!tileset.contains(gid)) {
                    const assets::TiledTileset* other = map.tilesetOf(gid);
                    return fail(ErrorCode::Unsupported, Module::Scene,
                                "Layer '{}': tile ({}, {}) is from tileset '{}', but a tilemap uses one "
                                "tileset ('{}')",
                                source.name, column, row, other != nullptr ? other->name : "?", tileset.name);
                }
                const IVec2 coord{static_cast<i32>(column), static_cast<i32>(source.size.y - 1 - row)};
                // The flip flags are the same bits in a gid and in a TileId.
                static_assert(assets::kTiledGidFlipX == kTileFlipX && assets::kTiledGidFlipY == kTileFlipY &&
                              assets::kTiledGidFlipDiagonal == kTileFlipDiagonal);
                layer.setTile(coord, ((gid & assets::kTiledGidIndexMask) - tileset.firstGid + 1) |
                                         (gid & assets::kTiledGidFlagMask));
            }
        }
    }
    return tilemap;
}

namespace {

// The properties Tiled gives `tile`; nothing when it sets none of them and has no animation.
Result<std::optional<TileProperties>> tilePropertiesOf(const assets::TiledTileset& tileset,
                                                       const assets::TiledTile& tile) {
    const std::optional<bool> solid = tile.properties.getBool("solid");
    const std::optional<std::string_view> shapeName = tile.properties.getString("shape");
    const std::optional<bool> oneWay = tile.properties.getBool("one_way");
    if (!solid && !shapeName && !oneWay && tile.animation.empty()) {
        return std::optional<TileProperties>{};
    }
    TileProperties properties{.solid = solid.value_or(false), .oneWay = oneWay.value_or(false)};
    for (const assets::TiledFrame& frame : tile.animation) {
        // A frame names a tile by its index in the set, from 0; a TileId counts from 1.
        properties.animation.push_back({.tile = frame.tileId + 1, .seconds = frame.seconds});
    }
    if (shapeName) {
        const std::optional<TileShape> shape = tileShapeNamed(*shapeName);
        if (!shape) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "Tileset '{}', tile {}: no tile shape is called '{}' (full, half-bottom, half-top, "
                        "half-left, half-right, slope, slope-low, slope-high)",
                        tileset.name, tile.id, *shapeName);
        }
        properties.shape = *shape;
    }
    return std::optional<TileProperties>{properties};
}

} // namespace

Result<Tileset> tilesetFromTiled(const assets::TiledTileset& tileset, assets::AssetRegistry& registry,
                                 f32 pixelsPerUnit) {
    std::vector<TileProperties> properties;
    for (const assets::TiledTile& tile : tileset.tiles) {
        TESERRA_TRY_ASSIGN(const std::optional<TileProperties> read, tilePropertiesOf(tileset, tile));
        if (!read) {
            continue;
        }
        if (properties.size() <= tile.id) {
            properties.resize(static_cast<usize>(tile.id) + 1);
        }
        properties[tile.id] = *read;
    }
    return Tileset::grid(registry.load<renderer::Texture>(tileset.image),
                         {.cellSize = tileset.tileSize,
                          .margin = UVec2{tileset.margin},
                          .spacing = UVec2{tileset.spacing},
                          .count = tileset.tileCount},
                         std::move(properties), pixelsPerUnit);
}

Aabb tiledObjectBounds(const assets::TiledMap& map, const assets::TiledObject& object,
                       f32 pixelsPerUnit) noexcept {
    const f32 mapHeight = static_cast<f32>(map.size.y) * static_cast<f32>(map.tileSize.y);
    const Vec2 min{object.position.x, mapHeight - object.position.y - object.size.y};
    const Vec2 max = min + object.size;
    return {.min = Vec3{min / pixelsPerUnit, 0.0F}, .max = Vec3{max / pixelsPerUnit, 0.0F}};
}

} // namespace teserra::scene

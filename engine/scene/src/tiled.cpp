#include <teserra/scene/tiled.hpp>

#include <teserra/renderer/assets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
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
                // Tiled's tile coordinate, down from the top; in i64, as the start of an infinite map's layer
                // can be negative and its size is the map's.
                const i64 tiledColumn = i64{source.start.x} + column;
                const i64 tiledRow = i64{source.start.y} + row;
                if (!tileset.contains(gid)) {
                    const assets::TiledTileset* other = map.tilesetOf(gid);
                    return fail(ErrorCode::Unsupported, Module::Scene,
                                "Layer '{}': tile ({}, {}) is from tileset '{}', but a tilemap uses one "
                                "tileset ('{}')",
                                source.name, tiledColumn, tiledRow, other != nullptr ? other->name : "?",
                                tileset.name);
                }
                const i64 y = i64{map.size.y} - 1 - tiledRow;
                if (y < std::numeric_limits<i32>::min() || y > std::numeric_limits<i32>::max()) {
                    return fail(ErrorCode::Unsupported, Module::Scene,
                                "Layer '{}': tile ({}, {}) is further from the map's bottom row than a "
                                "tilemap reaches",
                                source.name, tiledColumn, tiledRow);
                }
                const IVec2 coord{static_cast<i32>(tiledColumn), static_cast<i32>(y)};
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

// The outline of a tile shape as Tiled's collision editor draws it: its corners in the tile's own units, from
// 0 to 1 with y down.
struct ShapeOutline {
    TileShape shape = TileShape::Full;
    usize count = 0;
    std::array<Vec2, 4> corners{};
};

constexpr std::array<ShapeOutline, 8> kShapeOutlines{{
    {TileShape::Full, 4, {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}}}},
    {TileShape::HalfBottom, 4, {{{0.0F, 0.5F}, {1.0F, 0.5F}, {1.0F, 1.0F}, {0.0F, 1.0F}}}},
    {TileShape::HalfTop, 4, {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 0.5F}, {0.0F, 0.5F}}}},
    {TileShape::HalfLeft, 4, {{{0.0F, 0.0F}, {0.5F, 0.0F}, {0.5F, 1.0F}, {0.0F, 1.0F}}}},
    {TileShape::HalfRight, 4, {{{0.5F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.5F, 1.0F}}}},
    {TileShape::Slope, 3, {{{0.0F, 1.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}}}},
    {TileShape::SlopeLow, 3, {{{0.0F, 1.0F}, {1.0F, 0.5F}, {1.0F, 1.0F}}}},
    {TileShape::SlopeHigh, 4, {{{0.0F, 0.5F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}}}},
}};

// The tile shape whose outline `collision` draws: one unrotated rectangle or polygon whose corners are those
// of the shape, to within half a pixel, in any order. Nothing for any other collision.
std::optional<TileShape> shapeOfCollision(const std::vector<assets::TiledObject>& collision, UVec2 tileSize) {
    if (collision.size() != 1 || collision[0].rotation != 0.0F) {
        return std::nullopt;
    }
    const assets::TiledObject& object = collision[0];
    std::vector<Vec2> corners;
    if (object.shape == assets::TiledObjectShape::Rectangle) {
        corners = {object.position, object.position + Vec2{object.size.x, 0.0F},
                   object.position + object.size, object.position + Vec2{0.0F, object.size.y}};
    } else if (object.shape == assets::TiledObjectShape::Polygon) {
        for (const Vec2 point : object.points) {
            corners.push_back(object.position + point);
        }
    } else {
        return std::nullopt;
    }
    const Vec2 size{tileSize};
    const Vec2 tolerance = Vec2{0.5F} / size;
    const auto matches = [&](const ShapeOutline& outline) {
        if (corners.size() != outline.count) {
            return false;
        }
        return std::ranges::all_of(std::span(outline.corners).first(outline.count), [&](Vec2 corner) {
            return std::ranges::any_of(corners, [&](Vec2 at) {
                const Vec2 offset = at / size - corner;
                return std::abs(offset.x) <= tolerance.x && std::abs(offset.y) <= tolerance.y;
            });
        });
    };
    const auto it = std::ranges::find_if(kShapeOutlines, matches);
    return it != kShapeOutlines.end() ? std::optional<TileShape>(it->shape) : std::nullopt;
}

// The properties Tiled gives `tile`; nothing when it sets none of them and has no animation and no collision.
// The properties "solid" and "shape" win over what its collision shapes say.
Result<std::optional<TileProperties>> tilePropertiesOf(const assets::TiledTileset& tileset,
                                                       const assets::TiledTile& tile) {
    const std::optional<bool> solid = tile.properties.getBool("solid");
    const std::optional<std::string_view> shapeName = tile.properties.getString("shape");
    const std::optional<bool> oneWay = tile.properties.getBool("one_way");
    if (!solid && !shapeName && !oneWay && tile.animation.empty() && tile.collision.empty()) {
        return std::optional<TileProperties>{};
    }
    TileProperties properties{.solid = solid.value_or(!tile.collision.empty()),
                              .oneWay = oneWay.value_or(false)};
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
    } else if (properties.solid && !tile.collision.empty()) {
        const std::optional<TileShape> shape = shapeOfCollision(tile.collision, tileset.tileSize);
        if (!shape) {
            return fail(ErrorCode::Unsupported, Module::Scene,
                        "Tileset '{}', tile {}: its collision is not the outline of a tile shape; draw one "
                        "rectangle or polygon on the outline of a whole tile, a half tile or a slope, or set "
                        "the tile's 'shape' property (or 'solid' to false)",
                        tileset.name, tile.id);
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
    // The box in Tiled's pixels, y down, then turned y up.
    Vec2 low = object.position;
    Vec2 high = object.position + object.size;
    switch (object.shape) {
        case assets::TiledObjectShape::Tile:
            low.y -= object.size.y; // placed by its bottom-left corner
            high.y -= object.size.y;
            break;
        case assets::TiledObjectShape::Polygon:
        case assets::TiledObjectShape::Polyline:
            // The box around the points; at the position for a shape without points.
            high = low;
            for (usize i = 0; i < object.points.size(); ++i) {
                const Vec2 at = object.position + object.points[i];
                low = i == 0 ? at : Vec2{std::min(low.x, at.x), std::min(low.y, at.y)};
                high = i == 0 ? at : Vec2{std::max(high.x, at.x), std::max(high.y, at.y)};
            }
            break;
        case assets::TiledObjectShape::Point:
            high = low;
            break;
        case assets::TiledObjectShape::Rectangle:
        case assets::TiledObjectShape::Ellipse:
        case assets::TiledObjectShape::Text:
            break;
    }
    const Vec2 min = tiledPointInMap(map, {low.x, high.y}, pixelsPerUnit);
    const Vec2 max = tiledPointInMap(map, {high.x, low.y}, pixelsPerUnit);
    return {.min = Vec3{min, 0.0F}, .max = Vec3{max, 0.0F}};
}

Vec2 tiledPointInMap(const assets::TiledMap& map, Vec2 pixels, f32 pixelsPerUnit) noexcept {
    const f32 mapHeight = static_cast<f32>(map.size.y) * static_cast<f32>(map.tileSize.y);
    return Vec2{pixels.x, mapHeight - pixels.y} / pixelsPerUnit;
}

} // namespace teserra::scene

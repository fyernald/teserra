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

namespace {

TileOrientation orientationOf(assets::TiledOrientation orientation) noexcept {
    switch (orientation) {
        case assets::TiledOrientation::Orthogonal:
            return TileOrientation::Orthogonal;
        case assets::TiledOrientation::Isometric:
            return TileOrientation::Isometric;
        case assets::TiledOrientation::Staggered:
            return TileOrientation::Staggered;
        case assets::TiledOrientation::Hexagonal:
            return TileOrientation::Hexagonal;
    }
    return TileOrientation::Orthogonal;
}

// The map's grid. Tiled moves its staggered rows right, as Teserra does, but counts them down from the top:
// row r is tile row height - 1 - r, of the other parity when the height is even. It moves its staggered
// columns down where Teserra moves them up, so the other columns are the moved ones. Square and diamond grids
// keep the defaults, which they do not use, so grids that lay their cells out alike compare equal.
TileGrid gridOf(const assets::TiledMap& map, f32 pixelsPerUnit) noexcept {
    const TileOrientation orientation = orientationOf(map.orientation);
    if (orientation != TileOrientation::Staggered && orientation != TileOrientation::Hexagonal) {
        return {.orientation = orientation};
    }
    const bool tiledOdd = map.staggerIndex == assets::TiledStaggerIndex::Odd;
    const bool sameParity = (map.size.y % 2U) == 1U;
    const bool odd = map.staggerAxis == assets::TiledStaggerAxis::Y ? tiledOdd == sameParity : !tiledOdd;
    return {.orientation = orientation,
            .staggerAxis = map.staggerAxis == assets::TiledStaggerAxis::Y ? StaggerAxis::Y : StaggerAxis::X,
            .staggerIndex = odd ? StaggerIndex::Odd : StaggerIndex::Even,
            .hexSideLength = static_cast<f32>(map.hexSideLength) / pixelsPerUnit};
}

// The height of the map in Tiled's pixels, which y down counts from: the rows of a staggered or hexagonal
// map overlap, and its staggered columns reach half a tile lower.
f32 pixelHeight(const assets::TiledMap& map) noexcept {
    const f32 rows = static_cast<f32>(map.size.y);
    const f32 tileHeight = static_cast<f32>(map.tileSize.y);
    if (map.orientation != assets::TiledOrientation::Staggered &&
        map.orientation != assets::TiledOrientation::Hexagonal) {
        return rows * tileHeight;
    }
    if (map.staggerAxis == assets::TiledStaggerAxis::X) {
        return (rows * tileHeight) + (tileHeight / 2.0F);
    }
    const f32 side =
        map.orientation == assets::TiledOrientation::Hexagonal ? static_cast<f32>(map.hexSideLength) : 0.0F;
    const f32 rowHeight = (tileHeight + side) / 2.0F;
    return (rows * rowHeight) + (tileHeight - rowHeight);
}

} // namespace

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

    Tilemap tilemap{
        .tileSize = Vec2{map.tileSize} / pixelsPerUnit,
        .grid = gridOf(map, pixelsPerUnit),
        // Art of the map's tile size fills the box, which the default says exactly.
        .artSize = tileset.tileSize == map.tileSize ? Vec2{0.0F} : Vec2{tileset.tileSize} / pixelsPerUnit,
        .artOffset = Vec2{static_cast<f32>(tileset.tileOffset.x), -static_cast<f32>(tileset.tileOffset.y)} /
                     pixelsPerUnit};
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
                // A hexagonal map's diagonal flag turns the tile by 60 degrees, which a tilemap does not.
                if (map.orientation == assets::TiledOrientation::Hexagonal &&
                    (gid & assets::kTiledGidFlipDiagonal) != 0) {
                    return fail(
                        ErrorCode::Unsupported, Module::Scene,
                        "Layer '{}': tile ({}, {}) is turned by 60 degrees, and a hexagonal tilemap's "
                        "tiles are only mirrored",
                        source.name, tiledColumn, tiledRow);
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
    if (object.shape == assets::TiledObjectShape::Tile &&
        map.orientation == assets::TiledOrientation::Isometric) {
        // An isometric map draws a tile object upright, with the middle of its bottom edge at its position.
        const Vec2 at = tiledPointInMap(map, object.position, pixelsPerUnit);
        const Vec2 size = object.size / pixelsPerUnit;
        return {.min = Vec3{at.x - (size.x / 2.0F), at.y, 0.0F},
                .max = Vec3{at.x + (size.x / 2.0F), at.y + size.y, 0.0F}};
    }
    // The outline's points in Tiled's pixels, each placed in the map: placing is affine, so the box around
    // the placed points is the box around the placed shape.
    Vec2 min{std::numeric_limits<f32>::max()};
    Vec2 max{std::numeric_limits<f32>::lowest()};
    const auto include = [&](Vec2 pixels) {
        const Vec2 at = tiledPointInMap(map, pixels, pixelsPerUnit);
        min = {std::min(min.x, at.x), std::min(min.y, at.y)};
        max = {std::max(max.x, at.x), std::max(max.y, at.y)};
    };
    const Vec2 low = object.position;
    switch (object.shape) {
        case assets::TiledObjectShape::Polygon:
        case assets::TiledObjectShape::Polyline:
            // The points; the position for a shape without points.
            if (object.points.empty()) {
                include(low);
            }
            for (const Vec2 point : object.points) {
                include(low + point);
            }
            break;
        case assets::TiledObjectShape::Point:
            include(low);
            break;
        case assets::TiledObjectShape::Tile:
        case assets::TiledObjectShape::Rectangle:
        case assets::TiledObjectShape::Ellipse:
        case assets::TiledObjectShape::Text: {
            // A tile object is placed by its bottom-left corner, the others by their top-left one.
            const Vec2 corner =
                object.shape == assets::TiledObjectShape::Tile ? low - Vec2{0.0F, object.size.y} : low;
            include(corner);
            include(corner + Vec2{object.size.x, 0.0F});
            include(corner + Vec2{0.0F, object.size.y});
            include(corner + object.size);
            break;
        }
    }
    return {.min = Vec3{min, 0.0F}, .max = Vec3{max, 0.0F}};
}

Vec2 tiledPointInMap(const assets::TiledMap& map, Vec2 pixels, f32 pixelsPerUnit) noexcept {
    if (map.orientation == assets::TiledOrientation::Isometric) {
        // Tiled measures an isometric map's object positions in tile heights along both of its axes: column
        // and row, down from the top, which the grid's diamonds then place.
        const Vec2 tileSize = Vec2{map.tileSize} / pixelsPerUnit;
        const f32 column = pixels.x / static_cast<f32>(map.tileSize.y);
        const f32 up = static_cast<f32>(map.size.y) - (pixels.y / static_cast<f32>(map.tileSize.y));
        return Vec2{(column + up) * tileSize.x, (up - column + 1.0F) * tileSize.y} / 2.0F;
    }
    return Vec2{pixels.x, pixelHeight(map) - pixels.y} / pixelsPerUnit;
}

} // namespace teserra::scene

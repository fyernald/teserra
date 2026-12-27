#pragma once

// Tilesets (docs/architecture/renderer.md#tilemaps): the art and properties of the tiles a Tilemap's ids
// name. Tile id n >= 1 is region n - 1 of a sprite sheet.
//
//   Asset<Texture> texture = assets.load<Texture>("assets://tiles/terrain.png");
//   Tileset tileset = *Tileset::grid(texture, {.cellSize = {16, 16}}, {{}, {.solid = true}});
//   tileset.isSolid(2);           // true: tile 2 is the grid's second cell
//
//   // In a system: move the hero's box against the solid tiles of the map's "walls" layer.
//   const MoveResult moved = moveInTilemap(ctx, level.map, "walls", colliderBounds(collider, position),
//   delta);

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// A frame of an animated tile (#757): the tile of the set that shows, and for how long.
struct TileFrame {
    /// The tile of the same tileset that shows (1 or more, as TileId).
    TileId tile = kNoTile;
    /// Seconds it shows.
    f32 seconds = 0.1F;

    /// Whether two frames show the same tile for the same time.
    friend bool operator==(const TileFrame&, const TileFrame&) = default;
};

/// What gameplay knows about a tile. More properties come with Tiled custom properties (#90).
struct TileProperties {
    /// Blocks movement (tile queries and collision).
    bool solid = false;
    /// The part of a solid tile that collides, as drawn (ADR-0036): the tile's flip flags turn it.
    TileShape shape = TileShape::Full;
    /// A solid tile blocks only boxes that come down onto it from above (TileCollision::oneWay).
    bool oneWay = false;
    /// The frames the tile cycles through while the game runs (water, a torch), from the first again after
    /// the last; empty for a tile that stays as it is. The tile draws as the frame of the scene's game time;
    /// the tile in a layer, its solidity and its other properties stay those of the tile itself.
    std::vector<TileFrame> animation{};

    /// Whether every property is equal.
    friend bool operator==(const TileProperties&, const TileProperties&) = default;
};

/// The tiles of a tilemap: tile id n >= 1 shows region n - 1 of the sheet and has properties[n - 1]. Tiles
/// without properties have the defaults. The tileset holds its sheet, and so its texture.
class Tileset {
public:
    /// A tileset of the regions of `sheet`. `properties` has at most one entry per region; the rest of the
    /// tiles get the defaults.
    explicit Tileset(renderer::SpriteSheet sheet, std::vector<TileProperties> properties = {});

    /// A tileset of the cells of `grid` (see renderer::SpriteSheet::grid() for the errors).
    [[nodiscard]] static Result<Tileset> grid(assets::Asset<renderer::Texture> texture,
                                              const renderer::SpriteGrid& grid,
                                              std::vector<TileProperties> properties = {},
                                              f32 pixelsPerUnit = renderer::kDefaultPixelsPerUnit);

    /// The tiles' art: region n - 1 is tile n.
    [[nodiscard]] const renderer::SpriteSheet& sheet() const noexcept { return m_sheet; }

    /// Number of tiles: valid ids are 1 to tileCount().
    [[nodiscard]] usize tileCount() const noexcept { return m_sheet.regions().size(); }

    /// Whether `tile` names a tile of this set (kNoTile does not); the flip flags do not count.
    [[nodiscard]] bool contains(TileId tile) const noexcept {
        tile = tileIndex(tile);
        return tile != kNoTile && tile <= tileCount();
    }

    /// The UVs of `tile` (without a flip: see tileArtCorner()), top-left origin; asserts that the tileset
    /// contains it.
    [[nodiscard]] renderer::UvRect uv(TileId tile) const;

    /// The properties of `tile` (its flip flags do not count); the defaults for kNoTile, unknown tiles and
    /// tiles without properties.
    [[nodiscard]] const TileProperties& properties(TileId tile) const noexcept;

    /// Whether `tile` blocks movement.
    [[nodiscard]] bool isSolid(TileId tile) const noexcept { return properties(tile).solid; }

    /// How `tile` meets moving boxes: the callback that moveAgainstTiles() and pushOutOfTiles() take. Its
    /// shape is the drawn one; the sweep turns it by the flip flags of `tile`.
    [[nodiscard]] TileCollision collision(TileId tile) const noexcept {
        const TileProperties& tileProperties = properties(tile);
        return {
            .solid = tileProperties.solid, .shape = tileProperties.shape, .oneWay = tileProperties.oneWay};
    }
    /// Whether any tile of the set is animated.
    [[nodiscard]] bool hasAnimations() const noexcept { return m_animated; }
    /// Whether `tile` is an animated tile of this set (its flip flags do not count).
    [[nodiscard]] bool isAnimated(TileId tile) const noexcept;
    /// The tile to draw for `tile` at game time `seconds`: the frame of its animation, with the flip flags of
    /// `tile`; `tile` itself when it does not move.
    [[nodiscard]] TileId shown(TileId tile, f64 seconds) const noexcept;
    /// A number that changes whenever any animated tile of the set shows another frame, and that is 0 for a
    /// set without animations: what a mesh built at `seconds` was made from.
    [[nodiscard]] u64 animationPhase(f64 seconds) const noexcept;

    /// The terrains painted with the set's tiles (#1033): what a tilemap tool offers and what the tile edits
    /// keep the edges of. A tileset file holds them; one made in code has none until it is given them.
    [[nodiscard]] std::span<const Terrain> terrains() const noexcept { return m_terrains; }
    /// The name of terrains()[index], which tools show.
    [[nodiscard]] std::string_view terrainName(usize index) const;
    /// Gives the set the terrains `terrains`, named `names` (as many, asserted).
    void setTerrains(std::vector<Terrain> terrains, std::vector<std::string> names);

private:
    renderer::SpriteSheet m_sheet;
    std::vector<TileProperties> m_properties;
    std::vector<Terrain> m_terrains;
    std::vector<std::string> m_terrainNames;
    bool m_animated = false;
};

/// Whether the tile of `layer` at `worldPos` is solid in `tileset`.
[[nodiscard]] inline bool isSolidAt(const TilemapQuery& query, const TilemapLayer& layer,
                                    const Tileset& tileset, Vec3 worldPos) noexcept {
    return tileset.isSolid(query.tileAt(layer, worldPos));
}

/// Whether `worldBox` overlaps a solid tile of `layer` (see TilemapQuery::tileRange() for what overlaps): by
/// whole tiles, whatever their shapes.
[[nodiscard]] inline bool overlapsSolid(const TilemapQuery& query, const TilemapLayer& layer,
                                        const Tileset& tileset, const Aabb& worldBox) {
    return query.anyOverlapping(layer, worldBox, [&](TileId tile) { return tileset.isSolid(tile); });
}

/// Moves `box` by `delta` against the solid tiles of `tileset` in the layer named `layerName` of the Tilemap
/// on `map`, placed by the map's GlobalTransform: moveAgainstTiles() with the query, the layer and the tiles'
/// shapes (Tileset::collision()), in one call. If `map` is not alive or has no Tilemap or GlobalTransform (a
/// level being torn down), the box moves freely: the whole delta, no hits. A map without a layer of that name
/// asserts, since a misspelled name would otherwise let everything walk through walls. The system needs
/// reads<Tilemap>() and reads<GlobalTransform>().
[[nodiscard]] MoveResult moveInTilemap(ecs::SystemContext& context, ecs::Entity map,
                                       std::string_view layerName, const Tileset& tileset, const Aabb& box,
                                       Vec2 delta);

/// Like moveInTilemap() with a tileset, using the tileset of the map's TilemapRenderer: the art and the
/// collision come from the same tiles. A map without a TilemapRenderer or without a tileset asserts. The
/// system also needs reads<TilemapRenderer>().
[[nodiscard]] MoveResult moveInTilemap(ecs::SystemContext& context, ecs::Entity map,
                                       std::string_view layerName, const Aabb& box, Vec2 delta);

} // namespace teserra::scene

#include <teserra/scene/tileset.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/transform.hpp>

#include <utility>

namespace teserra::scene {

namespace {

const TileProperties kDefaultProperties{};

} // namespace

Tileset::Tileset(renderer::SpriteSheet sheet, std::vector<TileProperties> properties)
    : m_sheet(std::move(sheet)), m_properties(std::move(properties)) {
    TESERRA_ASSERT(m_properties.size() <= tileCount(), "A tileset of {} tiles got properties for {}",
                   tileCount(), m_properties.size());
}

Result<Tileset> Tileset::grid(assets::Asset<renderer::Texture> texture, const renderer::SpriteGrid& grid,
                              std::vector<TileProperties> properties, f32 pixelsPerUnit) {
    TESERRA_TRY_ASSIGN(renderer::SpriteSheet sheet,
                       renderer::SpriteSheet::grid(std::move(texture), grid, pixelsPerUnit));
    if (properties.size() > sheet.regions().size()) {
        return fail(ErrorCode::InvalidArgument, Module::Scene, "A tileset of {} tiles got properties for {}",
                    sheet.regions().size(), properties.size());
    }
    return Tileset(std::move(sheet), std::move(properties));
}

renderer::UvRect Tileset::uv(TileId tile) const {
    TESERRA_ASSERT(contains(tile), "Tile {} is not in a tileset of {} tiles", tile, tileCount());
    return m_sheet.uv(tileIndex(tile) - 1);
}

const TileProperties& Tileset::properties(TileId tile) const noexcept {
    tile = tileIndex(tile);
    if (tile == kNoTile || tile > m_properties.size()) {
        return kDefaultProperties;
    }
    return m_properties[tile - 1];
}

MoveResult moveInTilemap(ecs::SystemContext& context, ecs::Entity map, std::string_view layerName,
                         const Tileset& tileset, const Aabb& box, Vec2 delta) {
    const Tilemap* const tilemap = context.tryGet<const Tilemap>(map);
    const GlobalTransform* const global = context.tryGet<const GlobalTransform>(map);
    if (tilemap == nullptr || global == nullptr) {
        return {.moved = delta};
    }
    const TilemapLayer* const layer = tilemap->findLayer(layerName);
    TESERRA_ASSERT(layer != nullptr, "moveInTilemap: the tilemap of entity {} has no layer '{}'", map,
                   layerName);
    if (layer == nullptr) {
        return {.moved = delta};
    }
    return moveAgainstTiles(
        TilemapQuery(*tilemap, global->matrix), *layer, [&](TileId tile) { return tileset.collision(tile); },
        box, delta);
}

MoveResult moveInTilemap(ecs::SystemContext& context, ecs::Entity map, std::string_view layerName,
                         const Aabb& box, Vec2 delta) {
    if (!context.isAlive(map) || !context.has<Tilemap>(map)) {
        return {.moved = delta};
    }
    const TilemapRenderer* const renderer = context.tryGet<const TilemapRenderer>(map);
    TESERRA_ASSERT(renderer != nullptr && renderer->tileset.isReady(),
                   "moveInTilemap: entity {} has no TilemapRenderer with a tileset; pass the tileset", map);
    if (renderer == nullptr || !renderer->tileset.isReady()) {
        return {.moved = delta};
    }
    return moveInTilemap(context, map, layerName, renderer->tileset.get(), box, delta);
}

} // namespace teserra::scene

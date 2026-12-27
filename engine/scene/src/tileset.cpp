#include <teserra/scene/tileset.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace teserra::scene {

namespace {

const TileProperties kDefaultProperties{};

} // namespace

Tileset::Tileset(renderer::SpriteSheet sheet, std::vector<TileProperties> properties)
    : m_sheet(std::move(sheet)), m_properties(std::move(properties)) {
    TESERRA_ASSERT(m_properties.size() <= tileCount(), "A tileset of {} tiles got properties for {}",
                   tileCount(), m_properties.size());
    // A frame of a tile that is not in the set, or of no time, is left out, so shown() never needs to check.
    for (TileProperties& tile : m_properties) {
        std::erase_if(tile.animation, [&](const TileFrame& frame) {
            return !(frame.seconds > 0.0F) || !contains(frame.tile);
        });
        m_animated = m_animated || !tile.animation.empty();
    }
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

std::string_view Tileset::terrainName(usize index) const {
    TESERRA_ASSERT(index < m_terrainNames.size(), "Terrain {} of a tileset of {}", index,
                   m_terrainNames.size());
    return m_terrainNames[index];
}

void Tileset::setTerrains(std::vector<Terrain> terrains, std::vector<std::string> names) {
    TESERRA_ASSERT(terrains.size() == names.size(), "{} terrains got {} names", terrains.size(),
                   names.size());
    m_terrains = std::move(terrains);
    m_terrainNames = std::move(names);
}

renderer::UvRect Tileset::uv(TileId tile) const {
    TESERRA_ASSERT(contains(tile), "Tile {} is not in a tileset of {} tiles", tile, tileCount());
    return m_sheet.uv(tileIndex(tile) - 1);
}

namespace {

f32 durationOf(const std::vector<TileFrame>& frames) noexcept {
    f32 total = 0.0F;
    for (const TileFrame& frame : frames) {
        total += frame.seconds;
    }
    return total;
}

// The index of the frame showing `seconds` into the animation of `frames`.
usize frameAt(const std::vector<TileFrame>& frames, f64 seconds) noexcept {
    const f64 total = durationOf(frames);
    f64 left = std::fmod(std::max(seconds, 0.0), total);
    for (usize i = 0; i < frames.size(); ++i) {
        left -= frames[i].seconds;
        if (left < 0.0) {
            return i;
        }
    }
    return frames.size() - 1;
}

} // namespace

bool Tileset::isAnimated(TileId tile) const noexcept {
    return m_animated && !properties(tile).animation.empty();
}

TileId Tileset::shown(TileId tile, f64 seconds) const noexcept {
    if (!isAnimated(tile)) {
        return tile;
    }
    const std::vector<TileFrame>& frames = properties(tile).animation;
    return frames[frameAt(frames, seconds)].tile | (tile & kTileFlagMask);
}

u64 Tileset::animationPhase(f64 seconds) const noexcept {
    if (!m_animated) {
        return 0;
    }
    u64 phase = 0x9E3779B97F4A7C15ULL;
    for (usize i = 0; i < m_properties.size(); ++i) {
        if (!m_properties[i].animation.empty()) {
            phase = (phase * 0x100000001B3ULL) ^
                    ((static_cast<u64>(i) << 20U) | frameAt(m_properties[i].animation, seconds));
        }
    }
    return phase;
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

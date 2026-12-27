#include <teserra/editor/tile_edits.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <utility>

namespace teserra::editor {

namespace {

// The terrain of `target` that `tile` belongs to, or nullptr.
const scene::Terrain* terrainOf(const TileTarget& target, scene::TileId tile) {
    const auto found = std::ranges::find_if(
        target.terrains, [tile](const scene::Terrain& terrain) { return terrain.contains(tile); });
    return found != target.terrains.end() ? &*found : nullptr;
}

std::string paintLabel(const scene::TileBrush& brush) {
    return brush.terrain == nullptr && brush.tile == scene::kNoTile ? "Erase tiles" : "Paint tiles";
}

// Changes the layer of `target` with `paint`, which gets the map as it is and the layer to change: one edit
// of the map's entity, or none if every tile stays what it is.
Result<void> editLayer(Document& document, const TileTarget& target, std::string label, u64 gesture,
                       const std::function<void(const scene::Tilemap&, scene::TilemapLayer&)>& paint) {
    ecs::World& world = document.world();
    const scene::Tilemap* map =
        world.isAlive(target.map) ? world.tryGet<scene::Tilemap>(target.map) : nullptr;
    if (map == nullptr) {
        return fail(ErrorCode::NotFound, Module::Editor, "The entity to paint on has no Tilemap");
    }
    if (target.layer >= map->layers.size()) {
        return fail(ErrorCode::NotFound, Module::Editor, "The tilemap has {} layers, so none to paint at {}",
                    map->layers.size(), target.layer);
    }
    const scene::TilemapLayer& layer = map->layers[target.layer];
    scene::TilemapLayer painted = layer;
    paint(*map, painted);
    if (painted.revision() == layer.revision()) {
        return {};
    }
    const std::array touched{target.map};
    return document.change(
        std::move(label), touched,
        [&](ecs::World& entities) -> Result<void> {
            entities.get<scene::Tilemap>(target.map).layers[target.layer] = std::move(painted);
            return {};
        },
        ChangeOptions{.mergeKey = gesture});
}

} // namespace

Result<ecs::Entity> newTilemap(Document& document, std::string name, std::string_view tilesetPath) {
    assets::Asset<scene::Tileset> tileset;
    if (!tilesetPath.empty()) {
        assets::AssetRegistry* registry = document.options().assets;
        if (registry == nullptr) {
            return fail(ErrorCode::InvalidArgument, Module::Editor,
                        "Cannot give a tilemap the tileset '{}': the document has no asset registry",
                        tilesetPath);
        }
        tileset = registry->load<scene::Tileset>(tilesetPath);
    }
    ecs::Entity made{};
    const Result<void> changed = document.change(
        "New tilemap", {},
        [&](ecs::World& entities) -> Result<void> {
            made = entities.create();
            entities.add<scene::Transform>(made);
            entities.add<scene::Name>(made, scene::Name{.value = std::move(name)});
            scene::Tilemap map;
            map.addLayer("Ground");
            entities.add<scene::Tilemap>(made, std::move(map));
            entities.add<scene::TilemapRenderer>(made, scene::TilemapRenderer{.tileset = std::move(tileset)});
            return {};
        },
        ChangeOptions{.select = SelectAfter::Made});
    if (!changed) {
        return Unexpected(changed.error());
    }
    return made;
}

Result<void> addTileLayer(Document& document, ecs::Entity map, std::string name) {
    ecs::World& world = document.world();
    if (!world.isAlive(map) || !world.has<scene::Tilemap>(map)) {
        return fail(ErrorCode::NotFound, Module::Editor, "The entity has no Tilemap to add a layer to");
    }
    const std::array touched{map};
    return document.change("Add tile layer", touched, [&](ecs::World& entities) -> Result<void> {
        entities.get<scene::Tilemap>(map).addLayer(std::move(name));
        return {};
    });
}

Result<void> paintTiles(Document& document, const TileTarget& target, IVec2 from, IVec2 to,
                        const scene::TileBrush& brush, u64 gesture) {
    return editLayer(document, target, paintLabel(brush), gesture,
                     [&](const scene::Tilemap& map, scene::TilemapLayer& layer) {
                         for (const IVec2 cell : scene::tilesOnLine(map, from, to)) {
                             scene::paintTile(layer, cell, brush, target.terrains);
                         }
                     });
}

Result<void> paintTileRect(Document& document, const TileTarget& target, const scene::TileRect& area,
                           const scene::TileBrush& brush) {
    return editLayer(document, target, paintLabel(brush), 0,
                     [&](const scene::Tilemap&, scene::TilemapLayer& layer) {
                         for (i32 y = area.min.y; y <= area.max.y; ++y) {
                             for (i32 x = area.min.x; x <= area.max.x; ++x) {
                                 scene::paintTile(layer, {x, y}, brush, target.terrains);
                             }
                         }
                     });
}

Result<void> fillTiles(Document& document, const TileTarget& target, IVec2 start,
                       const scene::TileRect& within, const scene::TileBrush& brush) {
    return editLayer(document, target, "Fill tiles", 0,
                     [&](const scene::Tilemap& map, scene::TilemapLayer& layer) {
                         const scene::TileId first = layer.tile(start);
                         const scene::Terrain* terrain = terrainOf(target, first);
                         const auto same = [&](IVec2 cell) {
                             const scene::TileId tile = layer.tile(cell);
                             return terrain != nullptr ? terrain->contains(tile)
                                                       : scene::tileIndex(tile) == scene::tileIndex(first);
                         };
                         // The whole area first: painting changes what the cells hold.
                         for (const IVec2 cell : scene::connectedTiles(map, start, within, same)) {
                             scene::paintTile(layer, cell, brush, target.terrains);
                         }
                     });
}

Result<void> paintLayout(Document& document, const TileTarget& target, const scene::TileLayout& layout,
                         std::span<const scene::TileBrush> brushes) {
    return editLayer(document, target, "Generate tiles", 0,
                     [&](const scene::Tilemap&, scene::TilemapLayer& layer) {
                         scene::paintTileLayout(layer, layout, brushes, target.terrains);
                     });
}

} // namespace teserra::editor

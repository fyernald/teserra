#include <teserra/editor/tile_edits.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <utility>
#include <vector>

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

// Paints the cells that `cells` gives for the map and the layer as they are: one edit of the map's entity, or
// none if every tile stays what it is.
Result<void> paintCells(
    Document& document, const TileTarget& target, const scene::TileBrush& brush, std::string label,
    u64 gesture,
    const std::function<std::vector<IVec2>(const scene::Tilemap&, const scene::TilemapLayer&)>& cells) {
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
    for (const IVec2 cell : cells(*map, layer)) {
        scene::paintTile(painted, cell, brush, target.terrains);
    }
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
    return paintCells(document, target, brush, paintLabel(brush), gesture,
                      [&](const scene::Tilemap& map, const scene::TilemapLayer&) {
                          return scene::tilesOnLine(map, from, to);
                      });
}

Result<void> paintTileRect(Document& document, const TileTarget& target, const scene::TileRect& area,
                           const scene::TileBrush& brush) {
    return paintCells(document, target, brush, paintLabel(brush), 0,
                      [&](const scene::Tilemap&, const scene::TilemapLayer&) {
                          std::vector<IVec2> cells;
                          for (i32 y = area.min.y; y <= area.max.y; ++y) {
                              for (i32 x = area.min.x; x <= area.max.x; ++x) {
                                  cells.emplace_back(x, y);
                              }
                          }
                          return cells;
                      });
}

Result<void> fillTiles(Document& document, const TileTarget& target, IVec2 start,
                       const scene::TileRect& within, const scene::TileBrush& brush) {
    return paintCells(document, target, brush, "Fill tiles", 0,
                      [&](const scene::Tilemap& map, const scene::TilemapLayer& layer) {
                          const scene::TileId first = layer.tile(start);
                          const scene::Terrain* terrain = terrainOf(target, first);
                          return scene::connectedTiles(map, start, within, [&](IVec2 cell) {
                              const scene::TileId tile = layer.tile(cell);
                              return terrain != nullptr ? terrain->contains(tile)
                                                        : scene::tileIndex(tile) == scene::tileIndex(first);
                          });
                      });
}

} // namespace teserra::editor

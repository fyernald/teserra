#pragma once

// The edits of a tilemap tool (docs/architecture/editor.md#edits, #1033): painting and erasing along a
// stroke, in a rectangle and in a connected area, with a tile or with a terrain that picks each tile from its
// neighbors, and painting an area made from rules. Each is one step of the document's history, and one that
// changes no tile is none.
//
//   const TileTarget ground{.map = level, .layer = 0, .terrains = tilesetTerrains};
//   paintTiles(document, ground, lastCell, cell, scene::TileBrush{.terrain = &tilesetTerrains[0]}, dragId);
//   fillTiles(document, ground, cell, visibleCells, scene::TileBrush{.tile = 12});

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/scene/terrain.hpp>
#include <teserra/scene/tile_generation.hpp>
#include <teserra/scene/tile_regions.hpp>
#include <teserra/scene/tilemap.hpp>

#include <span>
#include <string>
#include <string_view>

namespace teserra::editor {

/// The layer that a tilemap tool paints on.
struct TileTarget {
    /// The entity with the Tilemap.
    ecs::Entity map{};
    /// Which of its layers, from the bottom.
    usize layer = 0;
    /// The terrains of the map's tileset. The edits keep their edges right where they are painted over or
    /// erased, and fill an area of one of them as a whole though its tiles differ. The brush's terrain need
    /// not be one of them.
    std::span<const scene::Terrain> terrains{};
};

/// Makes a tilemap at the origin: an entity called `name` with a Tilemap of one empty layer, "Ground", and a
/// TilemapRenderer with the tileset of the file `tilesetPath` (none for an empty path), selected. Fails
/// without an asset registry when a tileset is named.
Result<ecs::Entity> newTilemap(Document& document, std::string name, std::string_view tilesetPath = {});
/// Adds an empty layer called `name` on top of the Tilemap of `map`.
Result<void> addTileLayer(Document& document, ecs::Entity map, std::string name);

/// Paints the cells on the line from `from` to `to`, both included: what the brush covers between two
/// positions of the mouse. Calls with the same `gesture`, not 0, are one step of the history until
/// Document::closeGesture(), so a stroke undoes in one go.
Result<void> paintTiles(Document& document, const TileTarget& target, IVec2 from, IVec2 to,
                        const scene::TileBrush& brush, u64 gesture = 0);

/// Paints every cell of `area`.
Result<void> paintTileRect(Document& document, const TileTarget& target, const scene::TileRect& area,
                           const scene::TileBrush& brush);

/// Paints the area round `start` that holds the same: the cells connected to it through their sides with the
/// same tile (however it is flipped), with a tile of the same terrain, or none. It ends at the edge of
/// `within`, such as the cells in view, as the empty cells of a map go on without end.
Result<void> fillTiles(Document& document, const TileTarget& target, IVec2 start,
                       const scene::TileRect& within, const scene::TileBrush& brush);

/// Paints an area that rules and a seed made (scene::noiseLayout(), scene::roomLayout()): each cell of
/// `layout` with the brush of its kind. A kind without a brush leaves the cells as they are.
Result<void> paintLayout(Document& document, const TileTarget& target, const scene::TileLayout& layout,
                         std::span<const scene::TileBrush> brushes);

} // namespace teserra::editor

#pragma once

// Sets of cells of a tilemap (docs/architecture/renderer.md#tile-regions, #1033): the cells on a line, and
// the ones connected to a cell, for whatever paints, digs or floods a map. They follow the map's grid: a
// hexagon has six neighbors, a square four. Portable like the tilemap.
//
//   for (const IVec2 cell : tilesOnLine(map, lastCell, cell)) { layer.setTile(cell, kDug); }
//   const std::vector<IVec2> cave = connectedTiles(map, start, *tileBounds(layer),
//       [&](IVec2 cell) { return layer.tile(cell) == kNoTile; });

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/tilemap.hpp>

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace teserra::scene {

/// Cells from the corner `min` to the corner `max`, both included; empty when `max` is below `min` on an
/// axis.
struct TileRect {
    /// The cell with the smallest coordinates.
    IVec2 min{0};
    /// The cell with the largest coordinates.
    IVec2 max{-1};

    /// The smallest rectangle with both cells, whichever corners they are.
    [[nodiscard]] static TileRect between(IVec2 a, IVec2 b) noexcept;
    /// Whether `cell` is in it.
    [[nodiscard]] constexpr bool contains(IVec2 cell) const noexcept {
        return cell.x >= min.x && cell.y >= min.y && cell.x <= max.x && cell.y <= max.y;
    }

    /// Whether the two rectangles have the same corners.
    friend bool operator==(const TileRect&, const TileRect&) = default;
};

/// The cells that share a side with a cell: up to six, for a hexagon.
class TileNeighbors {
public:
    /// Adds `cell`.
    void add(IVec2 cell) noexcept { m_cells[m_count++] = cell; }
    /// The first one.
    [[nodiscard]] const IVec2* begin() const noexcept { return m_cells.data(); }
    /// Past the last one.
    [[nodiscard]] const IVec2* end() const noexcept { return m_cells.data() + m_count; }

private:
    std::array<IVec2, 6> m_cells{};
    usize m_count = 0;
};

/// The cells that share a side with `cell` in `grid`: four for squares and diamonds, six for hexagons.
[[nodiscard]] TileNeighbors tileNeighbors(const TileGrid& grid, IVec2 cell) noexcept;

/// The smallest rectangle with every tile of `layer`; nullopt for a layer without tiles.
[[nodiscard]] std::optional<TileRect> tileBounds(const TilemapLayer& layer) noexcept;

/// The cells of `map` on the line from the center of `from` to the center of `to`, both included, each once
/// and in order, with no gap: each touches the one before it. What a brush covers between two positions of
/// the mouse.
[[nodiscard]] std::vector<IVec2> tilesOnLine(const Tilemap& map, IVec2 from, IVec2 to);

/// The cells for which `belongs` is true that are connected to `start` through sides of cells for which it is
/// true too, `start` first and near ones before far ones. Only cells in `within` count, as empty cells of a
/// map go on without end; it is asked once for each. Empty when `start` is outside or does not belong.
[[nodiscard]] std::vector<IVec2> connectedTiles(const Tilemap& map, IVec2 start, const TileRect& within,
                                                const std::function<bool(IVec2)>& belongs);

} // namespace teserra::scene

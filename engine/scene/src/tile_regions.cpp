#include <teserra/scene/tile_regions.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace teserra::scene {

namespace {

// `part` of `whole` steps of a line that is `length` long, rounded to the nearest cell, halves away from 0,
// so a line and its mirror image are the same.
i32 along(i64 length, i64 part, i64 whole) noexcept {
    const i64 twice = 2 * length * part;
    return static_cast<i32>((twice + (length < 0 ? -whole : whole)) / (2 * whole));
}

} // namespace

TileRect TileRect::between(IVec2 a, IVec2 b) noexcept {
    return {.min = {std::min(a.x, b.x), std::min(a.y, b.y)}, .max = {std::max(a.x, b.x), std::max(a.y, b.y)}};
}

TileNeighbors tileNeighbors(const TileGrid& grid, IVec2 cell) noexcept {
    TileNeighbors neighbors;
    const bool hexagons = grid.orientation == TileOrientation::Hexagonal;
    if (!hexagons && grid.orientation != TileOrientation::Staggered) {
        for (const IVec2 side : {IVec2{0, 1}, IVec2{1, 0}, IVec2{0, -1}, IVec2{-1, 0}}) {
            neighbors.add(cell + side);
        }
        return neighbors;
    }
    // Two cells in the row (column) on either side, of which the moved ones are half a cell further, and for
    // hexagons the two in the cell's own.
    const bool rows = grid.staggerAxis == StaggerAxis::Y;
    const i32 far = grid.isMoved(cell) ? 1 : 0;
    for (const i32 across : {1, -1}) {
        for (const i32 next : {far, far - 1}) {
            neighbors.add(cell + (rows ? IVec2{next, across} : IVec2{across, next}));
        }
    }
    if (hexagons) {
        neighbors.add(cell + (rows ? IVec2{1, 0} : IVec2{0, 1}));
        neighbors.add(cell - (rows ? IVec2{1, 0} : IVec2{0, 1}));
    }
    return neighbors;
}

std::optional<TileRect> tileBounds(const TilemapLayer& layer) noexcept {
    constexpr i32 kLowest = std::numeric_limits<i32>::lowest();
    constexpr i32 kHighest = std::numeric_limits<i32>::max();
    TileRect bounds{.min = IVec2{kHighest}, .max = IVec2{kLowest}};
    layer.forEachChunk([&](IVec2 coord, const TilemapChunk& chunk) {
        if (chunk.tileCount == 0) {
            return;
        }
        const IVec2 origin = coord * kTilemapChunkSize;
        for (i32 y = 0; y < kTilemapChunkSize; ++y) {
            for (i32 x = 0; x < kTilemapChunkSize; ++x) {
                if (chunk.tiles[(static_cast<usize>(y) * kTilemapChunkSize) + static_cast<usize>(x)] ==
                    kNoTile) {
                    continue;
                }
                const IVec2 cell = origin + IVec2{x, y};
                bounds.min = {std::min(bounds.min.x, cell.x), std::min(bounds.min.y, cell.y)};
                bounds.max = {std::max(bounds.max.x, cell.x), std::max(bounds.max.y, cell.y)};
            }
        }
    });
    return bounds.max.x >= bounds.min.x ? std::optional(bounds) : std::nullopt;
}

std::vector<IVec2> tilesOnLine(const Tilemap& map, IVec2 from, IVec2 to) {
    std::vector<IVec2> cells{from};
    if (from == to) {
        return cells;
    }
    const bool staggered = map.grid.orientation == TileOrientation::Staggered ||
                           map.grid.orientation == TileOrientation::Hexagonal;
    if (!staggered) {
        // Straight in cells, which a diamond grid only turns.
        const i64 dx = static_cast<i64>(to.x) - from.x;
        const i64 dy = static_cast<i64>(to.y) - from.y;
        const i64 steps = std::max(std::abs(dx), std::abs(dy));
        cells.reserve(static_cast<usize>(steps) + 1);
        for (i64 step = 1; step <= steps; ++step) {
            cells.push_back(from + IVec2{along(dx, step, steps), along(dy, step, steps)});
        }
        return cells;
    }
    // The rows are moved against each other, so the line is walked in the map's space, in steps too short to
    // jump over a cell's neighbor.
    const Vec2 start = map.tileCenter(from);
    const Vec2 way = map.tileCenter(to) - start;
    const f32 stride = std::min(map.tileSize.x, map.tileSize.y) / 4.0F;
    const auto steps = static_cast<i32>(std::ceil(math::length(way) / stride));
    for (i32 step = 1; step <= steps; ++step) {
        const Vec2 point = start + way * (static_cast<f32>(step) / static_cast<f32>(steps));
        const IVec2 cell = step == steps ? to : map.tileCoordAt(point);
        // Along the side of two cells, rounding may go from one to the other and back.
        if (std::find(cells.rbegin(), cells.rend(), cell) == cells.rend()) {
            cells.push_back(cell);
        }
    }
    return cells;
}

std::vector<IVec2> connectedTiles(const Tilemap& map, IVec2 start, const TileRect& within,
                                  const std::function<bool(IVec2)>& belongs) {
    if (!within.contains(start) || !belongs(start)) {
        return {};
    }
    const usize width = static_cast<usize>(static_cast<i64>(within.max.x) - within.min.x) + 1;
    const usize height = static_cast<usize>(static_cast<i64>(within.max.y) - within.min.y) + 1;
    std::vector<bool> asked(width * height);
    const auto firstTime = [&](IVec2 cell) {
        const usize index = (static_cast<usize>(static_cast<i64>(cell.y) - within.min.y) * width) +
                            static_cast<usize>(static_cast<i64>(cell.x) - within.min.x);
        const bool first = !asked[index];
        asked[index] = true;
        return first;
    };
    static_cast<void>(firstTime(start));
    std::vector<IVec2> cells{start};
    for (usize next = 0; next < cells.size(); ++next) {
        for (const IVec2 cell : tileNeighbors(map.grid, cells[next])) {
            if (within.contains(cell) && firstTime(cell) && belongs(cell)) {
                cells.push_back(cell);
            }
        }
    }
    return cells;
}

} // namespace teserra::scene

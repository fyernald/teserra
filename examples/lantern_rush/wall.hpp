#pragma once

// The trail wall (#496, #497): a line drawn on the ground becomes a wall the goblins go round. Here its
// numbers, which cells a drawn line takes and whether it stands between two points, as plain functions tested
// on their own (wall_test.cpp); walls.cpp draws, raises and crumbles it. World cells are one unit.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace lantern {

namespace balance {

/// The most cells one wall takes, and the fewest worth raising.
inline constexpr teserra::usize kWallCells = 12;
inline constexpr teserra::usize kWallLeast = 2;
/// How long it stands, and how long until the next one may be drawn, from when it rose.
inline constexpr teserra::f32 kWallSeconds = 8.0F;
inline constexpr teserra::f32 kWallCooldown = 120.0F;
/// Its pieces rise and crumble this far apart, in the order drawn, each taking kWallRise.
inline constexpr teserra::f32 kWallStagger = 0.06F;
inline constexpr teserra::f32 kWallRise = 0.2F;

} // namespace balance

/// The cells a drawn line takes: the cell under each of its points and under the ground between them, in the
/// order drawn, each once, joined side to side (a diagonal step takes the corner the line passes nearer), at
/// most `most`.
[[nodiscard]] inline std::vector<teserra::IVec2> wallCells(std::span<const teserra::Vec2> line,
                                                           teserra::usize most) {
    using teserra::IVec2;
    using teserra::Vec2;
    std::vector<IVec2> cells;
    if (line.empty() || most == 0) {
        return cells;
    }
    const auto cellOf = [](Vec2 point) {
        return IVec2{static_cast<int>(std::floor(point.x)), static_cast<int>(std::floor(point.y))};
    };
    const auto add = [&](IVec2 cell) {
        if (cells.size() < most && std::ranges::find(cells, cell) == cells.end()) {
            cells.push_back(cell);
        }
    };
    const auto offCenter = [](IVec2 cell, Vec2 point) {
        const teserra::f32 x = (static_cast<teserra::f32>(cell.x) + 0.5F) - point.x;
        const teserra::f32 y = (static_cast<teserra::f32>(cell.y) + 0.5F) - point.y;
        return (x * x) + (y * y);
    };
    IVec2 last = cellOf(line.front());
    add(last);
    for (teserra::usize i = 1; i < line.size(); ++i) {
        const Vec2 from = line[i - 1];
        const Vec2 way = line[i] - from;
        const int steps = static_cast<int>(std::ceil(std::hypot(way.x, way.y) / 0.1F));
        for (int step = 1; step <= steps; ++step) {
            const Vec2 point =
                from + (way * (static_cast<teserra::f32>(step) / static_cast<teserra::f32>(steps)));
            const IVec2 cell = cellOf(point);
            if (cell == last) {
                continue;
            }
            // Full: nothing past the last cell kept would join to it.
            if (cells.size() >= most) {
                return cells;
            }
            if (cell.x != last.x && cell.y != last.y) {
                const IVec2 across{cell.x, last.y};
                const IVec2 along{last.x, cell.y};
                add(offCenter(across, point) <= offCenter(along, point) ? across : along);
            }
            add(cell);
            last = cell;
        }
    }
    return cells;
}

/// Whether the straight way from `from` to `to` passes through one of the cells, each grown by `pad`.
[[nodiscard]] inline bool crossesCells(teserra::Vec2 from, teserra::Vec2 to,
                                       std::span<const teserra::IVec2> cells, teserra::f32 pad) {
    const teserra::Vec2 way = to - from;
    return std::ranges::any_of(cells, [&](teserra::IVec2 cell) {
        // The slab test, on the stretch of the segment from 0 to 1.
        teserra::f32 enter = 0.0F;
        teserra::f32 leave = 1.0F;
        for (int axis = 0; axis < 2; ++axis) {
            const teserra::f32 low = static_cast<teserra::f32>(cell[axis]) - pad;
            const teserra::f32 high = static_cast<teserra::f32>(cell[axis]) + 1.0F + pad;
            if (std::abs(way[axis]) < 1.0e-5F) {
                if (from[axis] < low || from[axis] > high) {
                    return false;
                }
                continue;
            }
            const teserra::f32 a = (low - from[axis]) / way[axis];
            const teserra::f32 b = (high - from[axis]) / way[axis];
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
        }
        return enter <= leave;
    });
}

} // namespace lantern

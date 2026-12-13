#include <teserra/scene/path_finder.hpp>

#include <teserra/core/profile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace teserra::scene {

namespace {

// The eight neighbors; the odd ones are diagonal (as in the flow field).
constexpr std::array<IVec2, 8> kSteps{
    IVec2{1, 0},  IVec2{1, 1},   IVec2{0, 1},  IVec2{-1, 1},
    IVec2{-1, 0}, IVec2{-1, -1}, IVec2{0, -1}, IVec2{1, -1},
};
// How far find() looks for a free cell around a blocked goal.
constexpr i32 kGoalSearch = 2;

u32 stepCost(usize direction) noexcept {
    return (direction % 2) == 0 ? FlowField::kStraightCost : FlowField::kDiagonalCost;
}

// Whether the step `direction` from `from` stays on free cells: a diagonal one needs both cells beside it.
bool canStep(const NavGrid& grid, IVec2 from, usize direction) noexcept {
    const IVec2 step = kSteps[direction];
    if (grid.blocked(from + step)) {
        return false;
    }
    return (direction % 2) == 0 ||
           (!grid.blocked(from + IVec2{step.x, 0}) && !grid.blocked(from + IVec2{0, step.y}));
}

// The guess to the goal: the cost of the way with no walls and no extra costs (an octile distance).
u32 guessTo(IVec2 cell, IVec2 goal) noexcept {
    const u32 dx = static_cast<u32>(std::abs(cell.x - goal.x));
    const u32 dy = static_cast<u32>(std::abs(cell.y - goal.y));
    return (FlowField::kStraightCost * std::max(dx, dy)) +
           ((FlowField::kDiagonalCost - FlowField::kStraightCost) * std::min(dx, dy));
}

// The goal cell: the one of `to`, or the free one nearest to it within two cells. -1 x if there is none.
IVec2 freeGoalCell(const NavGrid& grid, Vec2 to) noexcept {
    const IVec2 cell = grid.cellAt(to);
    if (!grid.blocked(cell)) {
        return cell;
    }
    IVec2 best{-1, -1};
    f32 bestDistance = 0.0F;
    bool found = false;
    for (i32 ring = 1; ring <= kGoalSearch && !found; ++ring) {
        for (i32 y = -ring; y <= ring; ++y) {
            for (i32 x = -ring; x <= ring; ++x) {
                const IVec2 candidate = cell + IVec2{x, y};
                if (grid.blocked(candidate)) {
                    continue;
                }
                const Vec2 offset = grid.centerOf(candidate) - to;
                const f32 distance = math::dot(offset, offset);
                if (!found || distance < bestDistance) {
                    best = candidate;
                    bestDistance = distance;
                    found = true;
                }
            }
        }
    }
    return best;
}

constexpr auto kLater = [](const auto& a, const auto& b) {
    // A heap keeps its greatest first, so "later" means a larger estimate, or at equal estimates a larger
    // guess.
    return a.estimate != b.estimate ? a.estimate > b.estimate : a.guess > b.guess;
};

} // namespace

bool lineOfSight(const NavGrid& grid, Vec2 from, Vec2 to) {
    const f32 cell = grid.cellSize();
    // In cells: the segment from `start` to `end`, cell (x, y) covering [x, x + 1) x [y, y + 1).
    const Vec2 start = (from - grid.origin()) / cell;
    const Vec2 end = (to - grid.origin()) / cell;
    IVec2 at{static_cast<i32>(std::floor(start.x)), static_cast<i32>(std::floor(start.y))};
    const IVec2 last{static_cast<i32>(std::floor(end.x)), static_cast<i32>(std::floor(end.y))};
    if (grid.blocked(at) || grid.blocked(last)) {
        return false;
    }
    const Vec2 delta = end - start;
    const IVec2 step{delta.x > 0.0F ? 1 : -1, delta.y > 0.0F ? 1 : -1};
    constexpr f32 kInfinity = std::numeric_limits<f32>::infinity();
    // How far along the segment (0 to 1) the next vertical and horizontal cell edges are, and how much each
    // further edge adds.
    f32 nextX = delta.x == 0.0F ? kInfinity
                                : (delta.x > 0.0F ? (static_cast<f32>(at.x + 1) - start.x)
                                                  : (start.x - static_cast<f32>(at.x))) /
                                      std::abs(delta.x);
    f32 nextY = delta.y == 0.0F ? kInfinity
                                : (delta.y > 0.0F ? (static_cast<f32>(at.y + 1) - start.y)
                                                  : (start.y - static_cast<f32>(at.y))) /
                                      std::abs(delta.y);
    const f32 eachX = delta.x == 0.0F ? kInfinity : 1.0F / std::abs(delta.x);
    const f32 eachY = delta.y == 0.0F ? kInfinity : 1.0F / std::abs(delta.y);
    // A segment crosses at most this many cells.
    const usize limit =
        static_cast<usize>(std::abs(last.x - at.x)) + static_cast<usize>(std::abs(last.y - at.y)) + 2;
    for (usize steps = 0; at != last && steps < limit; ++steps) {
        if (nextX < nextY) {
            at.x += step.x;
            nextX += eachX;
        } else if (nextY < nextX) {
            at.y += step.y;
            nextY += eachY;
        } else {
            // Through the corner between four cells: both cells beside the way must be free.
            if (grid.blocked({at.x + step.x, at.y}) || grid.blocked({at.x, at.y + step.y})) {
                return false;
            }
            at += step;
            nextX += eachX;
            nextY += eachY;
        }
        if (grid.blocked(at)) {
            return false;
        }
    }
    return at == last;
}

void PathFinder::prepare(usize cellCount) {
    if (m_cost.size() != cellCount) {
        m_cost.assign(cellCount, 0);
        m_parent.assign(cellCount, 0);
        m_seen.assign(cellCount, 0);
        m_closed.assign(cellCount, 0);
        m_search = 0;
    }
    if (++m_search == 0) { // the stamp wrapped around: forget every cell
        std::ranges::fill(m_seen, 0U);
        std::ranges::fill(m_closed, 0U);
        m_search = 1;
    }
    m_open.clear();
}

bool PathFinder::find(const NavGrid& grid, Vec2 from, Vec2 to, std::vector<Vec2>& waypoints,
                      const PathOptions& options) {
    TESERRA_PROFILE_FUNCTION();
    waypoints.clear();
    m_lastCost = 0;
    m_lastExpanded = 0;
    const IVec2 startCell = grid.cellAt(from);
    if (grid.blocked(startCell)) {
        return false;
    }
    const IVec2 goalCell = freeGoalCell(grid, to);
    if (goalCell.x < 0) {
        return false;
    }
    // The last waypoint is `to` itself when its cell is free, else the center of the cell the search ended
    // in.
    const Vec2 goalPoint = grid.cellAt(to) == goalCell ? to : grid.centerOf(goalCell);
    if (startCell == goalCell) {
        waypoints.push_back(goalPoint);
        return true;
    }

    const u32 width = grid.width();
    const auto indexOf = [width](IVec2 cell) {
        return (static_cast<u32>(cell.y) * width) + static_cast<u32>(cell.x);
    };
    prepare(static_cast<usize>(width) * grid.height());
    const u32 start = indexOf(startCell);
    const u32 goal = indexOf(goalCell);
    m_cost[start] = 0;
    m_parent[start] = start;
    m_seen[start] = m_search;
    m_open.push_back(
        {.estimate = guessTo(startCell, goalCell), .guess = guessTo(startCell, goalCell), .cell = start});

    bool reached = false;
    while (!m_open.empty()) {
        std::ranges::pop_heap(m_open, kLater);
        const OpenCell current = m_open.back();
        m_open.pop_back();
        if (m_closed[current.cell] == m_search) {
            continue; // a cheaper way to it was found and expanded since this entry was queued
        }
        m_closed[current.cell] = m_search;
        if (current.cell == goal) {
            reached = true;
            break;
        }
        if (options.maxExpanded != 0 && m_lastExpanded >= options.maxExpanded) {
            return false;
        }
        ++m_lastExpanded;
        const IVec2 cell{static_cast<i32>(current.cell % width), static_cast<i32>(current.cell / width)};
        for (usize direction = 0; direction < kSteps.size(); ++direction) {
            if (!canStep(grid, cell, direction)) {
                continue;
            }
            const IVec2 nextCell = cell + kSteps[direction];
            const u32 next = indexOf(nextCell);
            if (m_closed[next] == m_search) {
                continue;
            }
            const u32 cost = m_cost[current.cell] + stepCost(direction) + grid.extraCost(nextCell);
            if (m_seen[next] == m_search && cost >= m_cost[next]) {
                continue;
            }
            m_seen[next] = m_search;
            m_cost[next] = cost;
            m_parent[next] = current.cell;
            const u32 guess = guessTo(nextCell, goalCell);
            m_open.push_back({.estimate = cost + guess, .guess = guess, .cell = next});
            std::ranges::push_heap(m_open, kLater);
        }
    }
    if (!reached) {
        return false;
    }
    m_lastCost = m_cost[goal];

    // The way back from the goal to the start, then forward as waypoints.
    m_cells.clear();
    for (u32 at = goal; at != start; at = m_parent[at]) {
        m_cells.emplace_back(static_cast<i32>(at % width), static_cast<i32>(at / width));
    }
    std::ranges::reverse(m_cells);
    for (usize index = 0; index + 1 < m_cells.size(); ++index) {
        waypoints.push_back(grid.centerOf(m_cells[index]));
    }
    waypoints.push_back(goalPoint);

    if (options.smooth && waypoints.size() > 1) {
        // Keep a waypoint only where the straight line from the last kept point to the next one is blocked.
        usize kept = 0;
        Vec2 anchor = from;
        for (usize index = 0; index < waypoints.size(); ++index) {
            const bool last = index + 1 == waypoints.size();
            if (last || !lineOfSight(grid, anchor, waypoints[index + 1])) {
                waypoints[kept++] = waypoints[index];
                anchor = waypoints[index];
            }
        }
        waypoints.resize(kept);
    }
    return true;
}

} // namespace teserra::scene

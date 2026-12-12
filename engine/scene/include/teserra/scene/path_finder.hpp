#pragma once

// Paths for one agent (docs/architecture/ecs.md#path-finding, #586): an A* search of a NavGrid, with the
// costs the flow field uses, so a path costs what FlowField::cost() says, and a smoothing that keeps only the
// corners the agent must turn at. Flow fields suit many agents with one goal; this suits one agent with its
// own.
//
//   PathFinder finder;                                  // one per system or thread: it keeps its buffers
//   std::vector<Vec2> way;
//   if (finder.find(grid, position, target, way)) {
//       // walk to way[0], then way[1], ...; the last one is the target
//   }

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>

#include <vector>

namespace teserra::scene {

/// Whether a point can walk the straight line from `from` to `to` through free cells only: every cell the
/// segment touches is free, and a segment through the corner between four cells needs the two cells beside
/// the way free, as a diagonal step does. False if either end is blocked or outside the grid.
[[nodiscard]] bool lineOfSight(const NavGrid& grid, Vec2 from, Vec2 to);

/// What PathFinder::find() may do.
struct PathOptions {
    /// Drops the waypoints the agent can walk past on a straight line (lineOfSight()), so the way has corners
    /// only where a wall makes them. Off gives the cell centers of the grid's own steps.
    bool smooth = true;
    /// Gives up after expanding this many cells, for a search that would take too long; 0 is no limit.
    usize maxExpanded = 0;
};

/// An A* search that reuses its memory: after the first search on a grid, a search on one of the same size
/// allocates nothing (the waypoints vector aside, which keeps its capacity too). Not thread safe; use one per
/// thread.
class PathFinder {
public:
    /// Searches the cheapest way over `grid` from the cell of `from` to the cell of `to`, and writes the
    /// waypoints to `waypoints` (cleared first): the world positions to walk to, in order, without the start
    /// and ending at `to` itself, or at the center of the nearest free cell within two cells when the goal is
    /// blocked. A step costs what the flow field says (10 straight, 14 diagonal, plus the extra cost of the
    /// cell entered), and no way cuts a corner. Returns false, with no waypoints, when the start is blocked
    /// or outside the grid, no way exists, or `options.maxExpanded` ran out. A start in the goal's cell gives
    /// the goal alone.
    bool find(const NavGrid& grid, Vec2 from, Vec2 to, std::vector<Vec2>& waypoints,
              const PathOptions& options = {});

    /// The cost of the last way found, in the flow field's units, before smoothing (smoothing only drops
    /// waypoints, it does not change what the search paid).
    [[nodiscard]] u32 lastCost() const noexcept { return m_lastCost; }
    /// How many cells the last search expanded.
    [[nodiscard]] usize lastExpanded() const noexcept { return m_lastExpanded; }

private:
    struct OpenCell {
        u32 estimate = 0; // cost so far plus the guess to the goal
        u32 guess = 0;    // the guess alone: of equal estimates, the one nearer the goal goes first
        u32 cell = 0;
    };

    void prepare(usize cellCount);

    std::vector<u32> m_cost;   // cost so far of a cell, valid when its stamp is the current search's
    std::vector<u32> m_parent; // the cell it was reached from
    std::vector<u32> m_seen;   // the search that last reached the cell
    std::vector<u32> m_closed; // the search that last expanded it
    std::vector<OpenCell> m_open;
    std::vector<IVec2> m_cells; // the way as cells, reused
    u32 m_search = 0;
    u32 m_lastCost = 0;
    usize m_lastExpanded = 0;
};

} // namespace teserra::scene

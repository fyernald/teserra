#pragma once

// Flow fields (docs/architecture/ecs.md#flow-fields): one search of a grid from the goal gives every cell the
// direction of its shortest way there, so thousands of agents chase one target around obstacles by sampling
// it.
//
//   // Every tile of the "walls" layer blocks; the map's tiles (0, 0) to (95, 63).
//   NavGrid grid = navGridFromTiles(map, *map.findLayer("walls"), {0, 0}, {96, 64});
//   AsyncFlowField way;                            // one per goal, in a resource
//
//   // In a system, each frame: rebuilds on a worker once the goal has left its cell.
//   way.update(grid, target, ctx.jobs());
//   const Vec2 step = way.field().sample(position) * speed; // zero where there is no way

#include <teserra/core/assert.hpp>
#include <teserra/core/job_system.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/tilemap.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace teserra::scene {

/// Which cells of a rectangle can be walked: width x height square cells of cellSize() world units, cell
/// (x, y) covering [x, x + 1) x [y, y + 1) times it from origin().
class NavGrid {
public:
    /// No cells: everything is blocked.
    NavGrid() = default;
    /// `width` x `height` free cells. `cellSize` must be positive.
    NavGrid(u32 width, u32 height, f32 cellSize = 1.0F, Vec2 origin = {});

    /// How many cells wide the grid is.
    [[nodiscard]] u32 width() const noexcept { return m_width; }
    /// How many cells high the grid is.
    [[nodiscard]] u32 height() const noexcept { return m_height; }
    /// The side of a cell, in world units.
    [[nodiscard]] f32 cellSize() const noexcept { return m_cellSize; }
    /// The world position of the lower-left corner of cell (0, 0).
    [[nodiscard]] Vec2 origin() const noexcept { return m_origin; }
    /// Moves the grid, e.g. to where the entity of a tilemap stands.
    void setOrigin(Vec2 origin) noexcept;

    /// Whether `cell` is inside the grid.
    [[nodiscard]] bool contains(IVec2 cell) const noexcept {
        return cell.x >= 0 && cell.y >= 0 && static_cast<u32>(cell.x) < m_width &&
               static_cast<u32>(cell.y) < m_height;
    }
    /// The cell that holds `world`; it may be outside the grid.
    [[nodiscard]] IVec2 cellAt(Vec2 world) const noexcept;
    /// The world position of the center of `cell`.
    [[nodiscard]] Vec2 centerOf(IVec2 cell) const noexcept;
    /// Cells outside the grid are blocked.
    [[nodiscard]] bool blocked(IVec2 cell) const noexcept {
        return !contains(cell) || m_blocked[index(cell)] != 0;
    }
    /// Blocks or frees `cell`; cells outside the grid are ignored.
    void setBlocked(IVec2 cell, bool blocked = true) noexcept;
    /// What entering `cell` costs beyond a free one, in FlowField's units (a straight step is 10): 0 unless
    /// set. Ways lead around costly cells where that is cheaper, as around a crowd
    /// (CrowdGrid::applyCongestion()) or through mud. Cells outside the grid are ignored.
    void setExtraCost(IVec2 cell, u8 cost) noexcept;
    /// All of them at once, row by row; `costs` holds one per cell.
    void setExtraCosts(std::span<const u8> costs) noexcept;
    /// The extra cost of walking through `cell`; 0 outside the grid.
    [[nodiscard]] u8 extraCost(IVec2 cell) const noexcept {
        return contains(cell) ? m_extra[index(cell)] : u8{0};
    }
    /// Changes with every change of the grid, and differs between grids made or changed separately (copies
    /// share it): what AsyncFlowField watches to rebuild.
    [[nodiscard]] u64 revision() const noexcept { return m_revision; }

private:
    friend class FlowField; // reads the costs of cells it knows to be inside

    [[nodiscard]] usize index(IVec2 cell) const noexcept {
        return (static_cast<usize>(cell.y) * m_width) + static_cast<usize>(cell.x);
    }

    u32 m_width = 0;
    u32 m_height = 0;
    f32 m_cellSize = 1.0F;
    Vec2 m_origin{};
    u64 m_revision = 0;
    std::vector<u8> m_blocked{};
    std::vector<u8> m_extra{};
};

/// navGridFromTiles()'s default: any tile blocks, for a layer that only holds the walls.
struct AnyTileBlocks {
    /// Whether `tile` blocks: any tile does.
    [[nodiscard]] bool operator()(TileId tile) const noexcept { return tile != kNoTile; }
};

/// The tiles [first, first + size) of `layer` of `map` as a NavGrid in the map's local space (move it with
/// setOrigin() for a map that is not at the world's origin): a cell is blocked where isBlocked(TileId) holds
/// for its tile, kNoTile included. For a tileset's solid tiles:
/// `navGridFromTiles(map, layer, first, size, [&](TileId t) { return tileset.isSolid(t); })`. The map's tiles
/// must be square, on an orthogonal grid (ADR-0041).
template <typename Blocked = AnyTileBlocks>
[[nodiscard]] NavGrid navGridFromTiles(const Tilemap& map, const TilemapLayer& layer, IVec2 first, IVec2 size,
                                       Blocked isBlocked = {}) {
    TESERRA_ASSERT(map.grid.orientation == TileOrientation::Orthogonal, "a NavGrid needs an orthogonal map");
    TESERRA_ASSERT(map.tileSize.x == map.tileSize.y, "a NavGrid needs square tiles");
    const f32 cell = map.tileSize.x;
    NavGrid grid(static_cast<u32>(std::max(size.x, 0)), static_cast<u32>(std::max(size.y, 0)), cell,
                 Vec2{static_cast<f32>(first.x), static_cast<f32>(first.y)} * cell);
    for (i32 y = 0; y < size.y; ++y) {
        for (i32 x = 0; x < size.x; ++x) {
            if (isBlocked(layer.tile(first + IVec2{x, y}))) {
                grid.setBlocked({x, y});
            }
        }
    }
    return grid;
}

/// The way to the nearest goal from every cell of a grid. The search costs 10 a straight step and 14 a
/// diagonal one, plus the extra cost of the cell stepped into, and never cuts a corner: a diagonal step needs
/// both cells beside it free.
class FlowField {
public:
    /// The cost of a cell no goal can be reached from, blocked cells included.
    static constexpr u32 kUnreachable = ~0U;
    /// The cost of a step along a row or a column.
    static constexpr u32 kStraightCost = 10;
    /// The cost of a diagonal step.
    static constexpr u32 kDiagonalCost = 14;

    /// Searches `grid` (which it copies) from the goal cells; goals outside it or blocked are ignored. With
    /// `jobs`, the directions are computed on the workers. Reuses its memory: rebuilding on a grid of the
    /// same size allocates nothing.
    void build(const NavGrid& grid, std::span<const IVec2> goals, JobSystem* jobs = nullptr);
    /// The same toward the cell of `goal`, or the nearest free cell within two cells of it.
    void build(const NavGrid& grid, Vec2 goal, JobSystem* jobs = nullptr);

    /// The grid it was built on.
    [[nodiscard]] const NavGrid& grid() const noexcept { return m_grid; }
    /// Not built yet.
    [[nodiscard]] bool empty() const noexcept { return m_costs.empty(); }
    /// The cost of the shortest way from `cell` to a goal, or kUnreachable.
    [[nodiscard]] u32 cost(IVec2 cell) const noexcept;
    /// The unit step from `cell` toward its goal; zero on a goal and where there is no way. A blocked cell
    /// points to the free neighbor nearest a goal, so an agent pushed into a wall leaves it.
    [[nodiscard]] Vec2 direction(IVec2 cell) const noexcept;
    /// The direction at `world`, blended between the four nearest cells: a unit vector, or zero on a goal's
    /// center and where there is no way. Safe to call from many threads.
    [[nodiscard]] Vec2 sample(Vec2 world) const noexcept;

private:
    void integrate(std::span<const IVec2> goals);
    void direct(usize firstRow, usize lastRow) noexcept;

    NavGrid m_grid{};
    std::vector<u32> m_costs{};
    // An index into the eight directions, or 8 for none.
    std::vector<u8> m_directions{};
    // The search's queue: cells by cost modulo the largest step (a diagonal into the costliest cell of the
    // grid) plus one. It only grows.
    std::vector<std::vector<u32>> m_buckets{};
    std::vector<IVec2> m_goals{};
};

/// A FlowField that follows a moving goal without stalling the frame: update() starts a rebuild on a worker
/// when the goal leaves its cell or the grid changes, and field() keeps the previous one until that is done.
/// Not movable: keep it behind a pointer in a resource.
class AsyncFlowField {
public:
    AsyncFlowField() = default;
    /// Waits for a rebuild under way.
    ~AsyncFlowField();
    AsyncFlowField(const AsyncFlowField&) = delete;
    AsyncFlowField& operator=(const AsyncFlowField&) = delete;
    AsyncFlowField(AsyncFlowField&&) = delete;
    AsyncFlowField& operator=(AsyncFlowField&&) = delete;

    /// Takes a finished rebuild, then starts one if `goal` is in another cell than the field leads to or
    /// `grid` has changed, and none is under way. The first field, and every one without `jobs`, is built
    /// before it returns. Call it from one thread; `jobs` must outlive the object or have finished its work.
    void update(const NavGrid& grid, Vec2 goal, JobSystem* jobs);
    /// Finishes a rebuild under way and takes it.
    void wait();

    /// The newest finished field; empty before the first update().
    [[nodiscard]] const FlowField& field() const noexcept { return m_fields[m_front]; }
    /// Whether a field is being built on the workers now.
    [[nodiscard]] bool building() const noexcept { return m_building; }
    /// Fields built so far.
    [[nodiscard]] u64 builds() const noexcept { return m_builds; }

private:
    void take() noexcept;

    std::array<FlowField, 2> m_fields{};
    usize m_front = 0;
    // What the rebuild under way reads: not written while it runs.
    NavGrid m_buildGrid{};
    Vec2 m_buildGoal{};
    JobSystem* m_jobs = nullptr;
    WaitGroup m_group;
    // The cell and grid of the newest field asked for.
    IVec2 m_cell{};
    u64 m_revision = 0;
    u64 m_builds = 0;
    bool m_building = false;
};

} // namespace teserra::scene

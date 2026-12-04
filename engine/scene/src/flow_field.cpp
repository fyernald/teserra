#include <teserra/scene/flow_field.hpp>

#include <teserra/core/profile.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

namespace teserra::scene {

namespace {

// The eight neighbors, counterclockwise from +x; the odd ones are diagonal.
constexpr std::array<IVec2, 8> kSteps{
    IVec2{1, 0},  IVec2{1, 1},   IVec2{0, 1},  IVec2{-1, 1},
    IVec2{-1, 0}, IVec2{-1, -1}, IVec2{0, -1}, IVec2{1, -1},
};
constexpr u8 kNoDirection = 8;
constexpr f32 kDiagonal = 1.0F / std::numbers::sqrt2_v<f32>;
constexpr std::array<Vec2, 9> kVectors{
    Vec2{1.0F, 0.0F},  Vec2{kDiagonal, kDiagonal},   Vec2{0.0F, 1.0F},  Vec2{-kDiagonal, kDiagonal},
    Vec2{-1.0F, 0.0F}, Vec2{-kDiagonal, -kDiagonal}, Vec2{0.0F, -1.0F}, Vec2{kDiagonal, -kDiagonal},
    Vec2{0.0F, 0.0F},
};
// How far build() looks for a free cell around a blocked goal.
constexpr i32 kGoalSearch = 2;
// Rows of directions in one job.
constexpr usize kRowsPerJob = 16;

u64 nextRevision() noexcept {
    static std::atomic<u64> revision{0};
    return revision.fetch_add(1, std::memory_order_relaxed) + 1;
}

u32 stepCost(usize direction) noexcept {
    return (direction % 2) == 0 ? FlowField::kStraightCost : FlowField::kDiagonalCost;
}

// Whether the step `direction` from `from` stays on free cells: a diagonal one needs both cells beside it,
// so no way cuts a corner.
bool canStep(const NavGrid& grid, IVec2 from, usize direction) noexcept {
    const IVec2 step = kSteps[direction];
    if (grid.blocked(from + step)) {
        return false;
    }
    return (direction % 2) == 0 ||
           (!grid.blocked(from + IVec2{step.x, 0}) && !grid.blocked(from + IVec2{0, step.y}));
}

} // namespace

NavGrid::NavGrid(u32 width, u32 height, f32 cellSize, Vec2 origin)
    : m_width(width),
      m_height(height),
      m_cellSize(cellSize),
      m_origin(origin),
      m_revision(nextRevision()),
      m_blocked(usize{width} * height, 0),
      m_extra(usize{width} * height, 0) {
    TESERRA_ASSERT(cellSize > 0.0F, "a NavGrid's cells need a size");
}

void NavGrid::setOrigin(Vec2 origin) noexcept {
    if (origin != m_origin) {
        m_origin = origin;
        m_revision = nextRevision();
    }
}

IVec2 NavGrid::cellAt(Vec2 world) const noexcept {
    const Vec2 local = (world - m_origin) / m_cellSize;
    return {static_cast<i32>(std::floor(local.x)), static_cast<i32>(std::floor(local.y))};
}

Vec2 NavGrid::centerOf(IVec2 cell) const noexcept {
    return m_origin + ((Vec2{static_cast<f32>(cell.x), static_cast<f32>(cell.y)} + 0.5F) * m_cellSize);
}

void NavGrid::setBlocked(IVec2 cell, bool blocked) noexcept {
    if (contains(cell) && (m_blocked[index(cell)] != 0) != blocked) {
        m_blocked[index(cell)] = blocked ? 1 : 0;
        m_revision = nextRevision();
    }
}

void NavGrid::setExtraCost(IVec2 cell, u8 cost) noexcept {
    if (contains(cell) && m_extra[index(cell)] != cost) {
        m_extra[index(cell)] = cost;
        m_revision = nextRevision();
    }
}

void NavGrid::setExtraCosts(std::span<const u8> costs) noexcept {
    TESERRA_ASSERT(costs.size() == m_extra.size(), "a NavGrid takes one extra cost per cell");
    if (costs.size() == m_extra.size() && !std::ranges::equal(costs, m_extra)) {
        std::ranges::copy(costs, m_extra.begin());
        m_revision = nextRevision();
    }
}

void FlowField::build(const NavGrid& grid, std::span<const IVec2> goals, JobSystem* jobs) {
    TESERRA_PROFILE_FUNCTION();
    m_grid = grid;
    const usize cells = usize{grid.width()} * grid.height();
    m_costs.assign(cells, kUnreachable);
    m_directions.assign(cells, kNoDirection);
    integrate(goals);
    const usize rows = grid.height();
    if (jobs != nullptr && rows > kRowsPerJob) {
        jobs->parallelFor(0, rows, kRowsPerJob, [this](usize first, usize last) { direct(first, last); });
    } else {
        direct(0, rows);
    }
}

void FlowField::build(const NavGrid& grid, Vec2 goal, JobSystem* jobs) {
    // The goal's cell, or the free one nearest to the goal around it.
    const IVec2 cell = grid.cellAt(goal);
    m_goals.clear();
    if (!grid.blocked(cell)) {
        m_goals.push_back(cell);
    }
    for (i32 ring = 1; ring <= kGoalSearch && m_goals.empty(); ++ring) {
        f32 best = 0.0F;
        for (i32 y = -ring; y <= ring; ++y) {
            for (i32 x = -ring; x <= ring; ++x) {
                const IVec2 candidate = cell + IVec2{x, y};
                if (grid.blocked(candidate)) {
                    continue;
                }
                const Vec2 offset = grid.centerOf(candidate) - goal;
                const f32 distance = math::dot(offset, offset);
                if (m_goals.empty() || distance < best) {
                    m_goals.assign(1, candidate);
                    best = distance;
                }
            }
        }
    }
    build(grid, std::span<const IVec2>(m_goals), jobs);
}

// Dijkstra with a bucket per cost (Dial's algorithm): a step costs at least 10 and at most 14 plus the
// largest extra cost, so the open cells' costs span less than the number of buckets and each bucket holds one
// cost at a time.
void FlowField::integrate(std::span<const IVec2> goals) {
    // Without extra costs this is the largest step plus one.
    const u32 highest = m_grid.m_extra.empty() ? 0U : u32{*std::ranges::max_element(m_grid.m_extra)};
    const u32 span = kDiagonalCost + highest + 1;
    if (m_buckets.size() < span) {
        m_buckets.resize(span);
    }
    for (std::vector<u32>& bucket : m_buckets) {
        bucket.clear();
    }
    const u32 width = m_grid.width();
    const auto indexOf = [width](IVec2 cell) {
        return (static_cast<u32>(cell.y) * width) + static_cast<u32>(cell.x);
    };
    usize open = 0;
    for (const IVec2 goal : goals) {
        if (!m_grid.blocked(goal) && m_costs[indexOf(goal)] != 0) {
            m_costs[indexOf(goal)] = 0;
            m_buckets[0].push_back(indexOf(goal));
            ++open;
        }
    }
    for (u32 cost = 0, slot = 0; open > 0; ++cost, slot = slot + 1 == span ? 0 : slot + 1) {
        std::vector<u32>& bucket = m_buckets[slot]; // of cost: slot is cost modulo span
        // Steps cost at least 10 and less than the span, so nothing is added to this bucket now.
        for (const u32 at : bucket) {
            --open;
            if (m_costs[at] != cost) {
                continue; // reached more cheaply since it was queued
            }
            const IVec2 cell{static_cast<i32>(at % width), static_cast<i32>(at / width)};
            // The way from a neighbor steps into this cell, and pays for it.
            const u32 entering = cost + m_grid.m_extra[at];
            for (usize direction = 0; direction < kSteps.size(); ++direction) {
                if (!canStep(m_grid, cell, direction)) {
                    continue;
                }
                const u32 next = indexOf(cell + kSteps[direction]);
                const u32 reached = entering + stepCost(direction);
                if (reached < m_costs[next]) {
                    m_costs[next] = reached;
                    const u32 to = slot + (reached - cost); // less than a span ahead
                    m_buckets[to >= span ? to - span : to].push_back(next);
                    ++open;
                }
            }
        }
        bucket.clear();
    }
}

// Each cell's direction: toward the neighbor on its shortest way. Reads only the costs, so rows can run on
// any thread.
void FlowField::direct(usize firstRow, usize lastRow) noexcept {
    const u32 width = m_grid.width();
    for (usize row = firstRow; row < lastRow; ++row) {
        for (u32 column = 0; column < width; ++column) {
            const IVec2 cell{static_cast<i32>(column), static_cast<i32>(row)};
            const usize at = (row * width) + column;
            const bool blocked = m_grid.blocked(cell);
            const u32 here = blocked ? kUnreachable : m_costs[at];
            if (here == 0 || (!blocked && here == kUnreachable)) {
                continue; // a goal, or walled off
            }
            // The step of the shortest way: the one whose cost plus the neighbor's is least. Of equal ones,
            // the one that gets nearest at once, so a diagonal leg comes before a straight one.
            u32 best = kUnreachable;
            u32 bestCost = kUnreachable;
            u8 chosen = kNoDirection;
            for (usize direction = 0; direction < kSteps.size(); ++direction) {
                // Out of a wall: to any free neighbor. Otherwise: only steps the search could take.
                const IVec2 next = cell + kSteps[direction];
                if (blocked ? m_grid.blocked(next) : !canStep(m_grid, cell, direction)) {
                    continue;
                }
                const usize there = (static_cast<usize>(next.y) * width) + static_cast<usize>(next.x);
                const u32 cost = m_costs[there];
                if (cost >= here) {
                    continue; // not nearer a goal, or walled off
                }
                if (const u32 total = cost + stepCost(direction) + m_grid.m_extra[there];
                    total < best || (total == best && cost < bestCost)) {
                    best = total;
                    bestCost = cost;
                    chosen = static_cast<u8>(direction);
                }
            }
            m_directions[at] = chosen;
        }
    }
}

u32 FlowField::cost(IVec2 cell) const noexcept {
    if (empty() || !m_grid.contains(cell)) {
        return kUnreachable;
    }
    return m_costs[(static_cast<usize>(cell.y) * m_grid.width()) + static_cast<usize>(cell.x)];
}

Vec2 FlowField::direction(IVec2 cell) const noexcept {
    if (empty() || !m_grid.contains(cell)) {
        return {};
    }
    return kVectors[m_directions[(static_cast<usize>(cell.y) * m_grid.width()) + static_cast<usize>(cell.x)]];
}

Vec2 FlowField::sample(Vec2 world) const noexcept {
    if (empty()) {
        return {};
    }
    const IVec2 own = m_grid.cellAt(world);
    // The four cell centers around the point, weighted by closeness. Walls and walled-off cells have no say.
    const Vec2 local = ((world - m_grid.origin()) / m_grid.cellSize()) - 0.5F;
    const IVec2 low{static_cast<i32>(std::floor(local.x)), static_cast<i32>(std::floor(local.y))};
    const Vec2 part = local - Vec2{static_cast<f32>(low.x), static_cast<f32>(low.y)};
    Vec2 sum{};
    for (i32 y = 0; y < 2; ++y) {
        for (i32 x = 0; x < 2; ++x) {
            const IVec2 cell = low + IVec2{x, y};
            if (m_grid.blocked(cell) || cost(cell) == kUnreachable) {
                continue;
            }
            const f32 weight = (x == 0 ? 1.0F - part.x : part.x) * (y == 0 ? 1.0F - part.y : part.y);
            sum += direction(cell) * weight;
        }
    }
    // In a wall the point's own cell leads out; where the neighbors cancel, it decides.
    if (m_grid.blocked(own) || math::dot(sum, sum) < 1.0e-4F) {
        return direction(own);
    }
    return math::normalize(sum);
}

AsyncFlowField::~AsyncFlowField() {
    // A job system that is gone has run every job it had, so the group is done and it is not touched.
    if (!m_group.isDone()) {
        m_jobs->wait(m_group);
    }
}

void AsyncFlowField::take() noexcept {
    m_front = 1 - m_front;
    m_building = false;
    ++m_builds;
}

void AsyncFlowField::wait() {
    if (m_building) {
        if (!m_group.isDone()) {
            m_jobs->wait(m_group);
        }
        take();
    }
}

void AsyncFlowField::update(const NavGrid& grid, Vec2 goal, JobSystem* jobs) {
    if (m_building) {
        if (!m_group.isDone()) {
            return; // the field in use stays until the rebuild is done
        }
        take();
    }
    const IVec2 cell = grid.cellAt(goal);
    if (m_builds > 0 && cell == m_cell && grid.revision() == m_revision) {
        return;
    }
    m_cell = cell;
    m_revision = grid.revision();
    if (m_builds == 0 || jobs == nullptr || jobs->workerCount() == 0) {
        // Nothing to show meanwhile, or no one to build it elsewhere.
        m_fields[1 - m_front].build(grid, goal, jobs);
        take();
        return;
    }
    // The grid's copy keeps its memory from the rebuild before.
    m_buildGrid = grid;
    m_buildGoal = goal;
    m_jobs = jobs;
    m_building = true;
    jobs->submit(m_group, [this] { m_fields[1 - m_front].build(m_buildGrid, m_buildGoal, m_jobs); });
}

} // namespace teserra::scene

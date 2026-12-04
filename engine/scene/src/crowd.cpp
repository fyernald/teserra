#include <teserra/scene/crowd.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/profile.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace teserra::scene {

namespace {

// A grid may have this many cells, or four per body if that is more, before its cells grow.
constexpr u64 kFreeCells = 4096;
// Positions further out than this are treated as on it, so a body gone astray cannot overflow the grid.
constexpr f32 kFarthest = 1.0e7F;

Vec2 finite(Vec2 position) noexcept {
    const auto within = [](f32 value) {
        return std::isfinite(value) ? std::clamp(value, -kFarthest, kFarthest) : 0.0F;
    };
    return {within(position.x), within(position.y)};
}

// Which way two bodies on one spot part: each its own way, whichever of them asks.
Vec2 apartFrom(u32 index, u32 other) noexcept {
    return Vec2{index < other ? 1.0F : -1.0F, 0.0F};
}

} // namespace

void CrowdGrid::clear() noexcept {
    m_bodies.clear();
    m_order.clear();
    m_positions.clear();
}

u32 CrowdGrid::add(const CrowdBody& body) {
    const auto index = static_cast<u32>(m_bodies.size());
    m_bodies.push_back(body);
    m_bodies.back().position = finite(body.position);
    return index;
}

void CrowdGrid::build(f32 cellSize) {
    TESERRA_PROFILE_FUNCTION();
    TESERRA_ASSERT(cellSize > 0.0F, "a crowd's cells need a size");
    m_cellSize = cellSize > 0.0F ? cellSize : 1.0F;
    m_order.resize(m_bodies.size());
    m_positions.resize(m_bodies.size());
    if (m_bodies.empty()) {
        m_width = 0;
        m_height = 0;
        m_largest = 0.0F;
        return;
    }
    Vec2 low = m_bodies.front().position;
    Vec2 high = low;
    m_largest = 0.0F;
    for (const CrowdBody& body : m_bodies) {
        low = {std::min(low.x, body.position.x), std::min(low.y, body.position.y)};
        high = {std::max(high.x, body.position.x), std::max(high.y, body.position.y)};
        m_largest = std::max(m_largest, body.radius);
    }
    const u64 most = std::max<u64>(kFreeCells, u64{m_bodies.size()} * 4);
    const auto cellsAlong = [this](f32 length) { return static_cast<u64>(length / m_cellSize) + 1; };
    while (cellsAlong(high.x - low.x) * cellsAlong(high.y - low.y) > most) {
        m_cellSize *= 2.0F;
    }
    m_origin = low;
    m_width = static_cast<u32>(cellsAlong(high.x - low.x));
    m_height = static_cast<u32>(cellsAlong(high.y - low.y));

    // A counting sort: how many in each cell, where each cell starts, then the bodies in their places.
    const auto cellOf = [this](Vec2 at) {
        return (static_cast<usize>(row(at.y)) * m_width) + static_cast<usize>(column(at.x));
    };
    m_start.assign((usize{m_width} * m_height) + 1, 0);
    for (const CrowdBody& body : m_bodies) {
        ++m_start[cellOf(body.position) + 1];
    }
    for (usize cell = 1; cell < m_start.size(); ++cell) {
        m_start[cell] += m_start[cell - 1];
    }
    // Each cell's start is the cursor it is filled from, and ends as the next one's: shifted back after.
    for (u32 index = 0; index < static_cast<u32>(m_bodies.size()); ++index) {
        const u32 slot = m_start[cellOf(m_bodies[index].position)]++;
        m_order[slot] = index;
        m_positions[slot] = m_bodies[index].position;
    }
    for (usize cell = m_start.size() - 1; cell > 0; --cell) {
        m_start[cell] = m_start[cell - 1];
    }
    m_start[0] = 0;
}

Vec2 CrowdGrid::separation(u32 index, u32 most) const {
    const CrowdBody& self = m_bodies[index];
    Vec2 total{0.0F};
    forNeighbors(self.position, self.radius + m_largest, most, index, [&](u32 other, const CrowdBody& body) {
        const Vec2 apart = self.position - body.position;
        const f32 gap = math::length(apart);
        const f32 overlap = self.radius + body.radius - gap;
        if (overlap <= 0.0F) {
            return;
        }
        const Vec2 away = gap > 1.0e-4F ? apart / gap : apartFrom(index, other);
        total += away * (overlap * body.radius / (self.radius + body.radius));
    });
    return total;
}

Vec2 CrowdGrid::steer(u32 index, Vec2 desired, const CrowdSteering& steering) const {
    const CrowdBody& self = m_bodies[index];
    Vec2 away{0.0F};
    Vec2 velocity{0.0F};
    Vec2 center{0.0F};
    u32 seen = 0;
    const f32 reach = std::max(steering.sight, self.radius + m_largest + steering.spacing);
    forNeighbors(self.position, reach, steering.maxNeighbors, index, [&](u32 other, const CrowdBody& body) {
        const Vec2 apart = self.position - body.position;
        const f32 gap = math::length(apart);
        const f32 room = self.radius + body.radius + steering.spacing;
        if (gap < room) {
            // 0 at the edge of the room kept, 1 on top of one another.
            const Vec2 from = gap > 1.0e-4F ? apart / gap : apartFrom(index, other);
            away += from * ((room - gap) / room);
        }
        if (gap <= steering.sight) {
            velocity += body.velocity;
            center += body.position;
            ++seen;
        }
    });
    const auto unit = [](Vec2 vector) {
        const f32 length = math::length(vector);
        return length > 1.0e-4F ? vector / length : Vec2{0.0F};
    };
    Vec2 heading = (desired * steering.flow) + (away * steering.separation);
    if (seen > 0) {
        heading += unit(velocity) * steering.alignment;
        heading += unit((center / static_cast<f32>(seen)) - self.position) * steering.cohesion;
    }
    const f32 length = math::length(heading);
    return length > 1.0F ? heading / length : heading;
}

void CrowdGrid::applyCongestion(NavGrid& nav, const CrowdCongestion& congestion) {
    TESERRA_PROFILE_FUNCTION();
    const usize cells = usize{nav.width()} * nav.height();
    m_counts.assign(cells, 0);
    for (const CrowdBody& body : m_bodies) {
        if (const IVec2 cell = nav.cellAt(body.position); nav.contains(cell)) {
            ++m_counts[(static_cast<usize>(cell.y) * nav.width()) + static_cast<usize>(cell.x)];
        }
    }
    m_costs.assign(cells, 0);
    for (usize cell = 0; cell < cells; ++cell) {
        if (m_counts[cell] > congestion.freeBodies) {
            const u64 cost = u64{m_counts[cell] - congestion.freeBodies} * congestion.costPerBody;
            m_costs[cell] = static_cast<u8>(std::min<u64>(cost, congestion.maxCost));
        }
    }
    nav.setExtraCosts(std::span<const u8>(m_costs));
}

u32 CrowdGrid::count(IVec2 cell) const noexcept {
    if (cell.x < 0 || cell.y < 0 || static_cast<u32>(cell.x) >= m_width ||
        static_cast<u32>(cell.y) >= m_height || m_order.empty()) {
        return 0;
    }
    const usize at = (static_cast<usize>(cell.y) * m_width) + static_cast<usize>(cell.x);
    return m_start[at + 1] - m_start[at];
}

Vec2 ringTarget(Vec2 target, f32 radius, u32 index) noexcept {
    // pi * (3 - sqrt(5)): the angle that never repeats and fills the circle evenly.
    constexpr f32 kGolden = std::numbers::pi_v<f32> * (3.0F - 2.2360679775F);
    const f32 angle = static_cast<f32>(index % 4096U) * kGolden;
    return target + (Vec2{std::cos(angle), std::sin(angle)} * radius);
}

} // namespace teserra::scene

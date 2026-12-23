#pragma once

// Crowds (docs/architecture/ecs.md#crowds): bodies in a grid that is rebuilt every frame. It looks at a
// capped number of neighbors of each, so a packed horde costs no more per body than a loose one; keeps them
// out of one another; steers them like a flock; and tells a NavGrid where it is full, so the FlowField sends
// part of the crowd another way.
//
//   crowd.clear();
//   for (const Enemy& enemy : enemies) {
//       crowd.add({.position = enemy.position, .radius = 0.4F, .velocity = enemy.velocity});
//   }
//   crowd.build();
//   jobs.parallelFor(0, crowd.size(), 256, [&](usize first, usize last) {
//       for (u32 i = first; i < last; ++i) {
//           heading[i] = crowd.steer(i, way.field().sample(crowd.body(i).position), steering);
//           push[i] = crowd.separation(i);
//       }
//   });
//   crowd.applyCongestion(navGrid); // a few times a second is enough

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/flow_field.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace teserra::scene {

/// One body of a crowd: where it is, how far it reaches and how it moves (for alignment).
struct CrowdBody {
    /// Where the body is.
    Vec2 position{0.0F};
    /// How far it reaches.
    f32 radius = 0.5F;
    /// How it moves, in units a second.
    Vec2 velocity{0.0F};
};

/// What CrowdGrid::steer() weighs. Weights are relative: only their proportions matter once the heading is
/// as long as it may be.
struct CrowdSteering {
    /// Along the way asked for, such as a flow field's direction.
    f32 flow = 1.0F;
    /// Away from neighbors nearer than the radii plus `spacing`.
    f32 separation = 1.5F;
    /// Along the neighbors' average velocity.
    f32 alignment = 0.3F;
    /// Toward the neighbors' center.
    f32 cohesion = 0.15F;
    /// Room kept beyond touching, in world units.
    f32 spacing = 0.2F;
    /// How far (between centers) neighbors count for alignment and cohesion.
    f32 sight = 1.5F;
    /// The most bodies looked at.
    u32 maxNeighbors = 12;
};

/// How CrowdGrid::applyCongestion() prices full cells.
struct CrowdCongestion {
    /// Bodies a cell takes for nothing.
    u32 freeBodies = 1;
    /// What each body beyond them adds to the cost of entering the cell (a straight step is 10).
    u32 costPerBody = 6;
    /// The most a cell is ever charged.
    u8 maxCost = 120;
};

/// Bodies by where they stand. clear(), add() every body, build(), then query: the queries only read, so any
/// number of threads may run them. A grid kept from frame to frame stops allocating once it has seen its
/// largest crowd and area.
class CrowdGrid {
public:
    /// No body: what separation() and forNeighbors() skip by default.
    static constexpr u32 kNone = ~0U;

    /// Removes every body.
    void clear() noexcept;
    /// Adds a body and returns its index: the number of bodies added before it.
    u32 add(const CrowdBody& body);
    /// How many bodies were added.
    [[nodiscard]] usize size() const noexcept { return m_bodies.size(); }
    /// The body added at `index`.
    [[nodiscard]] const CrowdBody& body(u32 index) const noexcept { return m_bodies[index]; }

    /// Sorts the bodies into cells of `cellSize` world units (about the size of two bodies is a good one),
    /// over the rectangle they cover; larger cells where they are spread so far that most would be empty.
    void build(f32 cellSize = 1.0F);

    /// Calls visit(u32 index, const CrowdBody& body) for the bodies whose centers are within `reach` of `at`,
    /// the cell of `at` first, looking at `most` bodies at most; `skip` is left out. Where a cell holds more
    /// than are looked at, which of them are depends on `skip`, so a packed crowd does not all look at the
    /// same few.
    template <typename Visit>
    void forNeighbors(Vec2 at, f32 reach, u32 most, u32 skip, Visit&& visit) const;

    /// How far body `index` should move to stop overlapping its neighbors: its share of each overlap, the
    /// larger the other the larger the share. Looks at `most` bodies at most.
    [[nodiscard]] Vec2 separation(u32 index, u32 most = 8) const;

    /// Where body `index` should head: `desired` (a direction, at most 1 long) and the flocking terms of
    /// `steering`, weighted and summed; at most 1 long, and shorter where they nearly cancel.
    [[nodiscard]] Vec2 steer(u32 index, Vec2 desired, const CrowdSteering& steering = {}) const;

    /// Sets the extra cost of every cell of `nav` from the bodies standing in it, replacing what was set
    /// before, so a FlowField built from it leads around the crowd where that is cheaper than through it.
    void applyCongestion(NavGrid& nav, const CrowdCongestion& congestion = {});

    /// The grid of the last build(): `width` x `height` cells of cellSize() from origin().
    [[nodiscard]] Vec2 origin() const noexcept { return m_origin; }
    /// The side of a cell of the last build(), in world units.
    [[nodiscard]] f32 cellSize() const noexcept { return m_cellSize; }
    /// The columns of the last build()'s grid.
    [[nodiscard]] u32 width() const noexcept { return m_width; }
    /// The rows of the last build()'s grid.
    [[nodiscard]] u32 height() const noexcept { return m_height; }
    /// Bodies whose centers are in cell (x, y) of that grid; 0 outside it.
    [[nodiscard]] u32 count(IVec2 cell) const noexcept;

private:
    [[nodiscard]] i32 column(f32 x) const noexcept {
        return std::clamp(static_cast<i32>(std::floor((x - m_origin.x) / m_cellSize)), 0,
                          static_cast<i32>(m_width) - 1);
    }
    [[nodiscard]] i32 row(f32 y) const noexcept {
        return std::clamp(static_cast<i32>(std::floor((y - m_origin.y) / m_cellSize)), 0,
                          static_cast<i32>(m_height) - 1);
    }

    std::vector<CrowdBody> m_bodies;
    // The bodies' indices, cell after cell: those of cell c are m_order[m_start[c] .. m_start[c + 1]).
    std::vector<u32> m_order;
    std::vector<u32> m_start;
    // Positions in the same order, which is what the queries read first.
    std::vector<Vec2> m_positions;
    // applyCongestion()'s counts and costs, kept for their memory.
    std::vector<u32> m_counts;
    std::vector<u8> m_costs;
    Vec2 m_origin{0.0F};
    f32 m_cellSize = 1.0F;
    f32 m_largest = 0.0F;
    u32 m_width = 0;
    u32 m_height = 0;
};

/// A point of the ring of `radius` around `target` that stays the same for `index`: agents that head for
/// theirs surround the target instead of all piling onto its center. Successive indices are spread by the
/// golden angle, so any number of them cover the ring evenly.
[[nodiscard]] Vec2 ringTarget(Vec2 target, f32 radius, u32 index) noexcept;

template <typename Visit>
void CrowdGrid::forNeighbors(Vec2 at, f32 reach, u32 most, u32 skip, Visit&& visit) const {
    if (m_order.empty() || !(reach >= 0.0F)) {
        return;
    }
    const f32 reachSquared = reach * reach;
    u32 looked = 0;
    const auto look = [&](i32 x, i32 y) {
        const usize cell = (static_cast<usize>(y) * m_width) + static_cast<usize>(x);
        const u32 first = m_start[cell];
        const u32 held = m_start[cell + 1] - first;
        if (held == 0) {
            return;
        }
        u32 slot = skip == kNone ? 0 : skip % held;
        for (u32 seen = 0; seen < held && looked < most; ++seen) {
            const u32 entry = first + slot;
            slot = slot + 1 == held ? 0 : slot + 1;
            const u32 index = m_order[entry];
            if (index == skip) {
                continue;
            }
            ++looked;
            const Vec2 apart = m_positions[entry] - at;
            if (math::dot(apart, apart) <= reachSquared) {
                visit(index, m_bodies[index]);
            }
        }
    };
    const i32 ownX = column(at.x);
    const i32 ownY = row(at.y);
    look(ownX, ownY);
    const i32 lastY = row(at.y + reach);
    const i32 lastX = column(at.x + reach);
    for (i32 y = row(at.y - reach); y <= lastY && looked < most; ++y) {
        for (i32 x = column(at.x - reach); x <= lastX && looked < most; ++x) {
            if (x != ownX || y != ownY) {
                look(x, y);
            }
        }
    }
}

} // namespace teserra::scene

#pragma once

// What keeps goblins from standing in one another: the crowd by where it stands, rebuilt every frame.
//
// The engine's radius queries answer exactly, so in a packed horde each goblin gets dozens of neighbors back.
// Pushing out of a few of them is enough, and a grid of the positions alone is far cheaper to read.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace lantern {

class CrowdGrid {
public:
    using f32 = teserra::f32;
    using u32 = teserra::u32;
    using i32 = teserra::i32;
    using usize = teserra::usize;
    using Vec2 = teserra::Vec2;

    /// The side of a cell, in world units.
    static constexpr f32 kCell = 0.75F;
    /// How far past its own radius a body looks for neighbors.
    static constexpr f32 kReach = 0.6F;

    void clear() noexcept { m_bodies.clear(); }
    /// A body at `at`; its index is the number of bodies added before it.
    void add(Vec2 at, f32 radius) { m_bodies.push_back({.at = at, .radius = radius}); }
    [[nodiscard]] usize size() const noexcept { return m_bodies.size(); }

    /// Sorts the bodies into cells over [0, `area`]; those outside count into the nearest cell.
    void build(Vec2 area) {
        m_width = std::max(1, static_cast<i32>(std::ceil(area.x / kCell)));
        m_height = std::max(1, static_cast<i32>(std::ceil(area.y / kCell)));
        // A counting sort: how many in each cell, where each cell starts, then the bodies in their places.
        m_start.assign((static_cast<usize>(m_width) * static_cast<usize>(m_height)) + 1, 0);
        for (const Body& body : m_bodies) {
            ++m_start[cellOf(body.at) + 1];
        }
        for (usize cell = 1; cell < m_start.size(); ++cell) {
            m_start[cell] += m_start[cell - 1];
        }
        m_next.assign(m_start.begin(), m_start.end());
        m_sorted.resize(m_bodies.size());
        for (u32 index = 0; index < static_cast<u32>(m_bodies.size()); ++index) {
            const Body& body = m_bodies[index];
            m_sorted[m_next[cellOf(body.at)]++] = {.at = body.at, .radius = body.radius, .index = index};
        }
    }

    /// How far body `index` should move to stop overlapping its neighbors, the larger the neighbor the
    /// further. Looks at `most` neighbors at most, those in its own cell first.
    [[nodiscard]] Vec2 push(u32 index, u32 most) const {
        const Body& self = m_bodies[index];
        const Vec2 reach{self.radius + kReach};
        const i32 ownX = column(self.at.x);
        const i32 ownY = row(self.at.y);
        Vec2 total{};
        u32 seen = 0;
        const auto visit = [&](i32 x, i32 y) {
            const usize cell = (static_cast<usize>(y) * static_cast<usize>(m_width)) + static_cast<usize>(x);
            for (u32 at = m_start[cell]; at < m_start[cell + 1] && seen < most; ++at) {
                const Sorted& other = m_sorted[at];
                if (other.index == index) {
                    continue;
                }
                ++seen;
                const Vec2 apart = self.at - other.at;
                const f32 gap = teserra::math::length(apart);
                const f32 overlap = self.radius + other.radius - gap;
                if (overlap <= 0.0F) {
                    continue;
                }
                // Two on one spot part sideways, one each way.
                const Vec2 away =
                    gap > 1.0e-3F ? apart / gap : Vec2{index < other.index ? 1.0F : -1.0F, 0.0F};
                total += away * (overlap * other.radius / (self.radius + other.radius));
            }
        };
        visit(ownX, ownY);
        for (i32 y = row(self.at.y - reach.y); y <= row(self.at.y + reach.y); ++y) {
            for (i32 x = column(self.at.x - reach.x); x <= column(self.at.x + reach.x); ++x) {
                if (x != ownX || y != ownY) {
                    visit(x, y);
                }
            }
        }
        return total;
    }

private:
    struct Body {
        Vec2 at;
        f32 radius;
    };
    struct Sorted {
        Vec2 at;
        f32 radius;
        u32 index;
    };

    [[nodiscard]] i32 column(f32 x) const noexcept {
        return std::clamp(static_cast<i32>(std::floor(x / kCell)), 0, m_width - 1);
    }
    [[nodiscard]] i32 row(f32 y) const noexcept {
        return std::clamp(static_cast<i32>(std::floor(y / kCell)), 0, m_height - 1);
    }
    [[nodiscard]] usize cellOf(Vec2 at) const noexcept {
        return (static_cast<usize>(row(at.y)) * static_cast<usize>(m_width)) +
               static_cast<usize>(column(at.x));
    }

    std::vector<Body> m_bodies;
    std::vector<Sorted> m_sorted;
    std::vector<u32> m_start;
    std::vector<u32> m_next;
    i32 m_width = 1;
    i32 m_height = 1;
};

} // namespace lantern

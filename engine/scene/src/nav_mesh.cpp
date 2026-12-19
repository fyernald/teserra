#include <teserra/scene/nav_mesh.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace teserra::scene {

namespace {

constexpr u32 kNone = std::numeric_limits<u32>::max();
// The most buckets along a side of a mesh's box.
constexpr u32 kMaxBucketsPerSide = 256;

f32 cross(Vec2 a, Vec2 b) noexcept {
    return (a.x * b.y) - (a.y * b.x);
}

// The lower of each coordinate of `a` and `b`, and the higher.
Vec2 lowest(Vec2 a, Vec2 b) noexcept {
    return {std::min(a.x, b.x), std::min(a.y, b.y)};
}
Vec2 highest(Vec2 a, Vec2 b) noexcept {
    return {std::max(a.x, b.x), std::max(a.y, b.y)};
}

// Twice the signed area of `points`: positive when they go counterclockwise.
f32 doubleArea(std::span<const Vec2> points) noexcept {
    f32 sum = 0.0F;
    for (usize i = 0; i < points.size(); ++i) {
        sum += cross(points[i], points[(i + 1) % points.size()]);
    }
    return sum;
}

// Whether `point` is inside the convex counterclockwise polygon `corners` or on its edge, within `slack`.
bool insideConvex(std::span<const Vec2> corners, Vec2 point, f32 slack) noexcept {
    for (usize i = 0; i < corners.size(); ++i) {
        const Vec2 a = corners[i];
        const Vec2 edge = corners[(i + 1) % corners.size()] - a;
        if (cross(edge, point - a) < -slack * math::length(edge)) {
            return false;
        }
    }
    return true;
}

Vec2 closestOnSegment(Vec2 a, Vec2 b, Vec2 point) noexcept {
    const Vec2 edge = b - a;
    const f32 lengthSquared = math::dot(edge, edge);
    if (lengthSquared <= 0.0F) {
        return a;
    }
    return a + (edge * std::clamp(math::dot(point - a, edge) / lengthSquared, 0.0F, 1.0F));
}

// Whether segments ab and cd cross at a point inside both: touching at an end does not count.
bool crossesProperly(Vec2 a, Vec2 b, Vec2 c, Vec2 d) noexcept {
    const f32 abc = cross(b - a, c - a);
    const f32 abd = cross(b - a, d - a);
    const f32 cda = cross(d - c, a - c);
    const f32 cdb = cross(d - c, b - c);
    return ((abc > 0.0F && abd < 0.0F) || (abc < 0.0F && abd > 0.0F)) &&
           ((cda > 0.0F && cdb < 0.0F) || (cda < 0.0F && cdb > 0.0F));
}

// Whether segments ab and cd have any point in common, an end or a stretch in a line included.
bool segmentsMeet(Vec2 a, Vec2 b, Vec2 c, Vec2 d) noexcept {
    if (crossesProperly(a, b, c, d)) {
        return true;
    }
    // On a segment it is in line with.
    const auto onSegment = [](Vec2 p, Vec2 q, Vec2 point) {
        return cross(q - p, point - p) == 0.0F && point.x >= std::min(p.x, q.x) &&
               point.x <= std::max(p.x, q.x) && point.y >= std::min(p.y, q.y) &&
               point.y <= std::max(p.y, q.y);
    };
    return onSegment(a, b, c) || onSegment(a, b, d) || onSegment(c, d, a) || onSegment(c, d, b);
}

// Whether `point` is inside the closed polygon of the `count` points `pointAt(0)`, `pointAt(1)`, ...
// (even-odd rule).
template <typename PointAt>
bool insideLoop(usize count, const PointAt& pointAt, Vec2 point) noexcept {
    bool inside = false;
    for (usize i = 0, j = count - 1; i < count; j = i++) {
        const Vec2 a = pointAt(i);
        const Vec2 b = pointAt(j);
        if ((a.y > point.y) != (b.y > point.y) &&
            point.x < a.x + ((point.y - a.y) * (b.x - a.x) / (b.y - a.y))) {
            inside = !inside;
        }
    }
    return inside;
}

bool insideLoop(std::span<const Vec2> loop, Vec2 point) noexcept {
    return insideLoop(loop.size(), [&](usize i) { return loop[i]; }, point);
}

// Whether `point` is inside the closed polygon `points[ring[0]], points[ring[1]], ...`.
bool insideRing(std::span<const Vec2> points, std::span<const u32> ring, Vec2 point) noexcept {
    return insideLoop(ring.size(), [&](usize i) { return points[ring[i]]; }, point);
}

u64 edgeKey(u32 from, u32 to) noexcept {
    return (u64{from} << 32U) | to;
}

// The point where the line from `at` toward `to` crosses the portal from `a` to `b`, or the end of the
// portal nearest to where it would.
Vec2 crossing(Vec2 at, Vec2 to, Vec2 a, Vec2 b) noexcept {
    const Vec2 edge = b - a;
    const Vec2 heading = to - at;
    const f32 denominator = cross(edge, heading);
    if (denominator == 0.0F) {
        return closestOnSegment(a, b, at);
    }
    return a + (edge * std::clamp(cross(at - a, heading) / denominator, 0.0F, 1.0F));
}

// `ring`, which keeps the floor on its left, with every wall moved `radius` toward the floor: a corner where
// the floor turns in moves to where the two moved walls meet (a mitre); a corner where it wraps around a wall
// sharper than a right angle gets two, a square's corners a radius past it, so the floor does not come
// nearer to it than the radius.
std::vector<Vec2> grownWalls(std::span<const Vec2> ring, f32 radius) {
    if (radius <= 0.0F) {
        return {ring.begin(), ring.end()};
    }
    std::vector<Vec2> moved;
    moved.reserve(ring.size() * 2);
    const auto leftOf = [](Vec2 direction) { return Vec2{-direction.y, direction.x}; };
    for (usize i = 0; i < ring.size(); ++i) {
        const Vec2 before = ring[(i + ring.size() - 1) % ring.size()];
        const Vec2 corner = ring[i];
        const Vec2 after = ring[(i + 1) % ring.size()];
        const Vec2 in = math::normalize(corner - before);
        const Vec2 out = math::normalize(after - corner);
        const Vec2 sum = leftOf(in) + leftOf(out);
        const f32 cosHalf = math::length(sum) * 0.5F; // the cosine of half the turn
        const bool wrapsAWall = cross(in, out) < 0.0F;
        // A right angle (cos 45 degrees, about 0.7071) still gets a mitre, with room for rounding.
        if (cosHalf > 0.7F || (!wrapsAWall && cosHalf > 1e-6F)) {
            moved.push_back(corner + (sum * (radius / (2.0F * cosHalf * cosHalf))));
        } else {
            moved.push_back(corner + ((leftOf(in) + in) * radius));
            moved.push_back(corner + ((leftOf(out) - out) * radius));
        }
    }
    return moved;
}

// Whether `loops` (the outline, then the holes, each with the floor on its left) still go the same way round
// and keep apart once their walls have grown: no two edges meet but neighbors in a loop, and every hole is
// inside the outline and outside the other holes.
bool keepApart(std::span<const std::vector<Vec2>> loops) {
    if (doubleArea(loops[0]) <= 0.0F) {
        return false;
    }
    for (usize h = 1; h < loops.size(); ++h) {
        if (doubleArea(loops[h]) >= 0.0F) {
            return false;
        }
    }
    for (usize a = 0; a < loops.size(); ++a) {
        for (usize i = 0; i < loops[a].size(); ++i) {
            const Vec2 p = loops[a][i];
            const Vec2 q = loops[a][(i + 1) % loops[a].size()];
            for (usize b = a; b < loops.size(); ++b) {
                for (usize j = (a == b ? i + 1 : 0); j < loops[b].size(); ++j) {
                    const bool neighbors = a == b && (j == i + 1 || (i == 0 && j + 1 == loops[b].size()));
                    if (!neighbors && segmentsMeet(p, q, loops[b][j], loops[b][(j + 1) % loops[b].size()])) {
                        return false;
                    }
                }
            }
        }
    }
    // No edges cross, so one point of a hole tells where all of it is.
    for (usize h = 1; h < loops.size(); ++h) {
        if (!insideLoop(loops[0], loops[h][0])) {
            return false;
        }
        for (usize other = 1; other < loops.size(); ++other) {
            if (other != h && insideLoop(loops[other], loops[h][0])) {
                return false;
            }
        }
    }
    return true;
}

// A rectangle of a grid's pieces, for NavMesh::fromGrid().
struct PieceRectangle {
    IVec2 min;
    IVec2 max; // one past the last piece
};

// Covers the open pieces of a `size` grid (`wall[i]` 0) with rectangles, greedily: from each piece not yet
// covered, as far right as the row is open and then up while the rows above are open over the same span.
// Writes each piece's rectangle to `owner` (kNone for a wall).
std::vector<PieceRectangle> coverWithRectangles(IVec2 size, std::span<const u8> wall, std::span<u32> owner) {
    const auto piece = [&](IVec2 at) {
        return (static_cast<usize>(at.y) * static_cast<usize>(size.x)) + static_cast<usize>(at.x);
    };
    const auto uncovered = [&](IVec2 at) {
        return at.x < size.x && wall[piece(at)] == 0 && owner[piece(at)] == kNone;
    };
    std::vector<PieceRectangle> rectangles;
    for (i32 y = 0; y < size.y; ++y) {
        for (i32 x = 0; x < size.x; ++x) {
            if (!uncovered({x, y})) {
                continue;
            }
            i32 right = x;
            while (uncovered({right, y})) {
                ++right;
            }
            const auto rowFree = [&](i32 row) {
                for (i32 column = x; column < right; ++column) {
                    if (!uncovered({column, row})) {
                        return false;
                    }
                }
                return true;
            };
            i32 top = y + 1;
            while (top < size.y && rowFree(top)) {
                ++top;
            }
            const auto index = static_cast<u32>(rectangles.size());
            for (i32 row = y; row < top; ++row) {
                for (i32 column = x; column < right; ++column) {
                    owner[piece({column, row})] = index;
                }
            }
            rectangles.push_back({.min = {x, y}, .max = {right, top}});
        }
    }
    return rectangles;
}

// A shape for fromPolygons(): the points of the outline and the holes, and polygons as lists of indices into
// them, counterclockwise.
struct Shape {
    std::vector<Vec2> points;
    std::vector<std::vector<u32>> polygons;
};

// Joins hole `hole` (clockwise) into `ring` (counterclockwise) by a bridge from the hole's rightmost point to
// the nearest point of the ring that it can see, walked there and back. `others` are the holes not joined
// yet, which the bridge must not cross either.
Result<void> bridgeHole(const std::vector<Vec2>& points, std::vector<u32>& ring, std::span<const u32> hole,
                        std::span<const std::vector<u32>> others) {
    usize from = 0;
    for (usize i = 1; i < hole.size(); ++i) {
        if (points[hole[i]].x > points[hole[from]].x) {
            from = i;
        }
    }
    const Vec2 m = points[hole[from]];
    const auto blocks = [&](std::span<const u32> loop, Vec2 a, Vec2 b) {
        for (usize i = 0; i < loop.size(); ++i) {
            const Vec2 c = points[loop[i]];
            const Vec2 d = points[loop[(i + 1) % loop.size()]];
            if (crossesProperly(a, b, c, d)) {
                return true;
            }
        }
        return false;
    };
    usize best = ring.size();
    f32 bestDistance = std::numeric_limits<f32>::max();
    for (usize i = 0; i < ring.size(); ++i) {
        const Vec2 p = points[ring[i]];
        const f32 distance = math::length(p - m);
        if (distance >= bestDistance || distance <= 0.0F) {
            continue;
        }
        const Vec2 middle = (p + m) * 0.5F;
        if (!insideRing(points, ring, middle) || blocks(ring, m, p) || blocks(hole, m, p)) {
            continue;
        }
        const bool crossesAnother = std::ranges::any_of(others, [&](const std::vector<u32>& other) {
            return blocks(other, m, p) || insideRing(points, other, middle);
        });
        if (!crossesAnother) {
            best = i;
            bestDistance = distance;
        }
    }
    if (best == ring.size()) {
        return fail(
            ErrorCode::InvalidArgument, Module::Scene,
            "A hole of the navigation mesh at ({}, {}) cannot be joined to its outline: is it inside it?",
            m.x, m.y);
    }
    std::vector<u32> joined;
    joined.reserve(ring.size() + hole.size() + 2);
    joined.insert(joined.end(), ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(best) + 1);
    for (usize i = 0; i <= hole.size(); ++i) {
        joined.push_back(hole[(from + i) % hole.size()]);
    }
    joined.push_back(ring[best]);
    joined.insert(joined.end(), ring.begin() + static_cast<std::ptrdiff_t>(best) + 1, ring.end());
    ring = std::move(joined);
    return {};
}

// Cuts the counterclockwise `ring` into triangles by ear clipping.
Result<std::vector<std::vector<u32>>> clipEars(const std::vector<Vec2>& points, std::vector<u32> ring) {
    std::vector<std::vector<u32>> triangles;
    const auto at = [&](usize i) { return points[ring[i % ring.size()]]; };
    const auto isEar = [&](usize i) {
        const usize count = ring.size();
        const Vec2 a = at(i + count - 1);
        const Vec2 b = at(i);
        const Vec2 c = at(i + 1);
        if (cross(b - a, c - b) <= 0.0F) {
            return false; // reflex or flat
        }
        for (usize k = 0; k < count; ++k) {
            const Vec2 p = at(k);
            if (p == a || p == b || p == c) {
                continue;
            }
            if (cross(b - a, p - a) >= 0.0F && cross(c - b, p - b) >= 0.0F && cross(a - c, p - c) >= 0.0F) {
                return false;
            }
        }
        return true;
    };
    usize i = 0;
    usize sinceEar = 0;
    while (ring.size() > 3) {
        const usize count = ring.size();
        i %= count;
        const Vec2 a = at(i + count - 1);
        const Vec2 b = at(i);
        const Vec2 c = at(i + 1);
        if (cross(b - a, c - b) == 0.0F && math::dot(b - a, c - b) >= 0.0F) {
            // A point on a straight edge (or a repeated point): it adds nothing to the area.
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            sinceEar = 0;
            continue;
        }
        if (isEar(i)) {
            triangles.push_back({ring[(i + count - 1) % count], ring[i], ring[(i + 1) % count]});
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            sinceEar = 0;
            continue;
        }
        ++i;
        if (++sinceEar > count) {
            return fail(ErrorCode::InvalidArgument, Module::Scene,
                        "The navigation mesh's outline cannot be cut into triangles: does it cross itself?");
        }
    }
    if (cross(at(1) - at(0), at(2) - at(1)) > 0.0F) {
        triangles.push_back({ring[0], ring[1], ring[2]});
    }
    return triangles;
}

// Merges neighboring polygons of `polygons` where the result stays convex (Hertel and Mehlhorn), removing
// the merged ones. Each polygon goes counterclockwise.
void mergeConvex(const std::vector<Vec2>& points, std::vector<std::vector<u32>>& polygons) {
    std::unordered_map<u64, u32> owners; // directed edge -> polygon
    for (u32 p = 0; p < polygons.size(); ++p) {
        const std::vector<u32>& corners = polygons[p];
        for (usize i = 0; i < corners.size(); ++i) {
            owners[edgeKey(corners[i], corners[(i + 1) % corners.size()])] = p;
        }
    }
    std::vector<bool> alive(polygons.size(), true);
    for (u32 p = 0; p < polygons.size(); ++p) {
        bool merged = true;
        while (alive[p] && merged) {
            merged = false;
            std::vector<u32>& mine = polygons[p];
            for (usize i = 0; i < mine.size() && !merged; ++i) {
                const u32 a = mine[i];
                const u32 b = mine[(i + 1) % mine.size()];
                const auto found = owners.find(edgeKey(b, a));
                if (found == owners.end() || found->second == p) {
                    continue;
                }
                const u32 q = found->second;
                const std::vector<u32>& theirs = polygons[q];
                // Mine from b round to a, then theirs strictly between a and b.
                std::vector<u32> joined;
                joined.reserve(mine.size() + theirs.size() - 2);
                for (usize k = 0; k < mine.size(); ++k) {
                    joined.push_back(mine[(i + 1 + k) % mine.size()]);
                }
                const auto start = static_cast<usize>(std::ranges::find(theirs, a) - theirs.begin());
                for (usize k = 1; k + 1 < theirs.size(); ++k) {
                    joined.push_back(theirs[(start + k) % theirs.size()]);
                }
                const auto convexAt = [&](usize k) {
                    const usize n = joined.size();
                    const Vec2 before = points[joined[(k + n - 1) % n]];
                    const Vec2 corner = points[joined[k]];
                    const Vec2 after = points[joined[(k + 1) % n]];
                    const f32 turn = cross(corner - before, after - corner);
                    // A straight corner is fine; one that turns back on itself is not.
                    return turn > 0.0F || (turn == 0.0F && math::dot(corner - before, after - corner) > 0.0F);
                };
                // The corners where the two meet: a (last of mine) and b (first of mine).
                if (!convexAt(mine.size() - 1) || !convexAt(0)) {
                    continue;
                }
                owners.erase(edgeKey(a, b));
                owners.erase(edgeKey(b, a));
                for (usize k = 0; k < theirs.size(); ++k) {
                    const u64 key = edgeKey(theirs[k], theirs[(k + 1) % theirs.size()]);
                    if (const auto owner = owners.find(key); owner != owners.end()) {
                        owner->second = p;
                    }
                }
                alive[q] = false;
                mine = std::move(joined);
                merged = true;
            }
        }
    }
    usize kept = 0;
    for (usize p = 0; p < polygons.size(); ++p) {
        if (alive[p]) {
            if (kept != p) {
                polygons[kept] = std::move(polygons[p]);
            }
            ++kept;
        }
    }
    polygons.resize(kept);
}

} // namespace

std::span<const Vec2> NavMesh::vertices(u32 index) const noexcept {
    const NavMeshPolygon& polygon = m_polygons[index];
    return std::span<const Vec2>{m_vertices}.subspan(polygon.firstVertex, polygon.vertexCount);
}

std::span<const NavMeshPortal> NavMesh::portals(u32 index) const noexcept {
    const NavMeshPolygon& polygon = m_polygons[index];
    return std::span<const NavMeshPortal>{m_portals}.subspan(polygon.firstPortal, polygon.portalCount);
}

void NavMesh::addPolygon(u32 firstVertex, std::span<const u32> neighbors) {
    NavMeshPolygon polygon{.firstVertex = firstVertex,
                           .vertexCount = static_cast<u32>(m_vertices.size()) - firstVertex,
                           .firstPortal = static_cast<u32>(m_portals.size())};
    for (u32 i = 0; i < polygon.vertexCount; ++i) {
        if (neighbors[i] != kNone) {
            // Seen from inside a counterclockwise polygon looking out, the edge's end is on the left.
            m_portals.push_back({.neighbor = neighbors[i],
                                 .left = m_vertices[firstVertex + ((i + 1) % polygon.vertexCount)],
                                 .right = m_vertices[firstVertex + i]});
        }
    }
    polygon.portalCount = static_cast<u32>(m_portals.size()) - polygon.firstPortal;
    m_polygons.push_back(polygon);
}

NavMesh NavMesh::fromGrid(const NavGrid& grid, const NavMeshBuild& build) {
    // In cells. The floor is cut at every cell edge and a radius either side of it, which splits it into
    // pieces that are each wholly floor or wholly within the radius of a wall.
    const f32 radius = std::max(build.agentRadius, 0.0F) / grid.cellSize();
    const auto cuts = [&](u32 cells) {
        std::vector<f32> at;
        at.reserve((usize{cells} * 3) + 1);
        for (u32 k = 0; k <= cells; ++k) {
            const auto line = static_cast<f32>(k);
            for (const f32 cut : {line - radius, line, line + radius}) {
                at.push_back(std::clamp(cut, 0.0F, static_cast<f32>(cells)));
            }
        }
        std::ranges::sort(at);
        const auto [first, last] = std::ranges::unique(at);
        at.erase(first, last);
        return at;
    };
    const std::vector<f32> xs = cuts(grid.width());
    const std::vector<f32> ys = cuts(grid.height());
    const auto width = static_cast<i32>(xs.size()) - 1;
    const auto height = static_cast<i32>(ys.size()) - 1;
    // Whether a piece's middle is within the radius of a blocked cell (as a square) or the border.
    const auto near = [&](Vec2 point) {
        if (point.x < radius || point.y < radius || point.x > static_cast<f32>(grid.width()) - radius ||
            point.y > static_cast<f32>(grid.height()) - radius) {
            return true;
        }
        const auto cellOf = [](f32 at) { return static_cast<i32>(std::floor(at)); };
        for (i32 y = cellOf(point.y - radius - 0.5F); y <= cellOf(point.y + radius + 0.5F); ++y) {
            for (i32 x = cellOf(point.x - radius - 0.5F); x <= cellOf(point.x + radius + 0.5F); ++x) {
                const Vec2 offset = point - (Vec2{IVec2{x, y}} + Vec2{0.5F});
                if (std::abs(offset.x) < 0.5F + radius && std::abs(offset.y) < 0.5F + radius &&
                    grid.contains({x, y}) && grid.blocked({x, y})) {
                    return true;
                }
            }
        }
        return false;
    };
    // Each piece: kNone where an agent cannot be, otherwise the rectangle it went into.
    std::vector<u32> owner(static_cast<usize>(width) * static_cast<usize>(height), kNone);
    std::vector<u8> wall(owner.size(), 0);
    const auto piece = [&](IVec2 cell) {
        return (static_cast<usize>(cell.y) * static_cast<usize>(width)) + static_cast<usize>(cell.x);
    };
    for (i32 y = 0; y < height; ++y) {
        for (i32 x = 0; x < width; ++x) {
            const Vec2 middle{(xs[static_cast<usize>(x)] + xs[static_cast<usize>(x) + 1]) * 0.5F,
                              (ys[static_cast<usize>(y)] + ys[static_cast<usize>(y) + 1]) * 0.5F};
            wall[piece({x, y})] = near(middle) ? 1 : 0;
        }
    }
    const auto open = [&](IVec2 cell) {
        return cell.x >= 0 && cell.y >= 0 && cell.x < width && cell.y < height && wall[piece(cell)] == 0;
    };
    const auto ownerAt = [&](IVec2 cell) { return open(cell) ? owner[piece(cell)] : kNone; };

    const std::vector<PieceRectangle> rectangles = coverWithRectangles({width, height}, wall, owner);

    NavMesh mesh;
    const auto world = [&](IVec2 point) {
        return grid.origin() +
               (Vec2{xs[static_cast<usize>(point.x)], ys[static_cast<usize>(point.y)]} * grid.cellSize());
    };
    // A rectangle's sides counterclockwise, walked a piece at a time: a corner wherever the piece outside
    // changes owner, so each side between two corners is either wall or one portal.
    std::vector<u32> neighbors;
    mesh.m_polygons.reserve(rectangles.size());
    mesh.m_vertices.reserve(rectangles.size() * 4);
    for (const PieceRectangle& rect : rectangles) {
        const auto firstVertex = static_cast<u32>(mesh.m_vertices.size());
        neighbors.clear();
        const std::array<std::pair<IVec2, IVec2>, 4> sides{{{rect.min, {1, 0}},
                                                            {{rect.max.x, rect.min.y}, {0, 1}},
                                                            {rect.max, {-1, 0}},
                                                            {{rect.min.x, rect.max.y}, {0, -1}}}};
        for (const auto& [start, along] : sides) {
            const i32 length = along.x != 0 ? rect.max.x - rect.min.x : rect.max.y - rect.min.y;
            // The piece outside the step from `point` along the side: to its right, as the walk goes
            // counterclockwise.
            const IVec2 outside{std::min(along.x, 0) + std::min(along.y, 0),
                                std::min(-along.x, 0) + std::min(along.y, 0)};
            u32 previous = kNone;
            for (i32 step = 0; step < length; ++step) {
                const IVec2 point = start + (along * step);
                const u32 neighbor = ownerAt(point + outside);
                if (step == 0 || neighbor != previous) {
                    mesh.m_vertices.push_back(world(point));
                    neighbors.push_back(neighbor);
                }
                previous = neighbor;
            }
        }
        mesh.addPolygon(firstVertex, neighbors);
    }
    mesh.finish();
    return mesh;
}

Result<NavMesh> NavMesh::fromPolygons(std::span<const Vec2> outline, std::span<const std::vector<Vec2>> holes,
                                      const NavMeshBuild& build) {
    const f32 radius = std::max(build.agentRadius, 0.0F);
    // Each loop going round with the floor on its left (the outline counterclockwise, the holes clockwise),
    // its walls grown by the radius.
    std::vector<std::vector<Vec2>> loops;
    loops.reserve(holes.size() + 1);
    const auto add = [&](std::span<const Vec2> loop, bool counterclockwise) -> Result<void> {
        const f32 area = doubleArea(loop);
        if (loop.size() < 3 || area == 0.0F) {
            return fail(
                ErrorCode::InvalidArgument, Module::Scene,
                "A navigation mesh's outline or hole needs 3 points or more and an area, not {} points",
                loop.size());
        }
        std::vector<Vec2> turned(loop.begin(), loop.end());
        if ((area > 0.0F) != counterclockwise) {
            std::ranges::reverse(turned);
        }
        loops.push_back(grownWalls(turned, radius));
        return {};
    };
    TESERRA_TRY(add(outline, true));
    for (const std::vector<Vec2>& hole : holes) {
        TESERRA_TRY(add(hole, false));
    }
    if (!keepApart(loops)) {
        if (radius > 0.0F) {
            return fail(
                ErrorCode::InvalidArgument, Module::Scene,
                "An agent radius of {} closes the navigation mesh's shape: its walls, grown by it, cross "
                "or meet",
                radius);
        }
        return fail(
            ErrorCode::InvalidArgument, Module::Scene,
            "The navigation mesh's outline or a hole crosses itself or another, or a hole is not inside "
            "the outline");
    }
    Shape shape;
    std::vector<std::vector<u32>> rings;
    rings.reserve(loops.size());
    for (const std::vector<Vec2>& loop : loops) {
        std::vector<u32>& ring = rings.emplace_back(loop.size());
        for (u32 i = 0; i < loop.size(); ++i) {
            ring[i] = static_cast<u32>(shape.points.size());
            shape.points.push_back(loop[i]);
        }
    }

    std::vector<u32> ring = std::move(rings[0]);
    std::vector<std::vector<u32>> holeRings(std::make_move_iterator(rings.begin() + 1),
                                            std::make_move_iterator(rings.end()));
    // The hole that reaches furthest right first, so a bridge never has to cross a hole joined later.
    const auto rightmost = [&](const std::vector<u32>& loop) {
        f32 x = -std::numeric_limits<f32>::max();
        for (const u32 index : loop) {
            x = std::max(x, shape.points[index].x);
        }
        return x;
    };
    std::ranges::sort(holeRings, [&](const auto& a, const auto& b) { return rightmost(a) > rightmost(b); });
    for (usize h = 0; h < holeRings.size(); ++h) {
        TESERRA_TRY(bridgeHole(shape.points, ring, holeRings[h],
                               std::span<const std::vector<u32>>{holeRings}.subspan(h + 1)));
    }
    TESERRA_TRY_ASSIGN(shape.polygons, clipEars(shape.points, std::move(ring)));
    mergeConvex(shape.points, shape.polygons);

    NavMesh mesh;
    std::unordered_map<u64, u32> owners;
    for (u32 p = 0; p < shape.polygons.size(); ++p) {
        const std::vector<u32>& corners = shape.polygons[p];
        for (usize i = 0; i < corners.size(); ++i) {
            owners[edgeKey(corners[i], corners[(i + 1) % corners.size()])] = p;
        }
    }
    std::vector<u32> neighbors;
    for (const std::vector<u32>& corners : shape.polygons) {
        const auto firstVertex = static_cast<u32>(mesh.m_vertices.size());
        neighbors.clear();
        for (usize i = 0; i < corners.size(); ++i) {
            mesh.m_vertices.push_back(shape.points[corners[i]]);
            const auto found = owners.find(edgeKey(corners[(i + 1) % corners.size()], corners[i]));
            neighbors.push_back(found == owners.end() ? kNone : found->second);
        }
        mesh.addPolygon(firstVertex, neighbors);
    }
    mesh.finish();
    return mesh;
}

void NavMesh::finish() {
    if (m_polygons.empty()) {
        return;
    }
    m_min = Vec2{std::numeric_limits<f32>::max()};
    m_max = Vec2{-std::numeric_limits<f32>::max()};
    f32 sizes = 0.0F;
    for (u32 p = 0; p < m_polygons.size(); ++p) {
        NavMeshPolygon& polygon = m_polygons[p];
        const std::span<const Vec2> corners = vertices(p);
        polygon.min = corners[0];
        polygon.max = corners[0];
        Vec2 sum{0.0F};
        for (const Vec2 corner : corners) {
            polygon.min = lowest(polygon.min, corner);
            polygon.max = highest(polygon.max, corner);
            sum += corner;
        }
        polygon.center = sum / static_cast<f32>(corners.size());
        m_min = lowest(m_min, polygon.min);
        m_max = highest(m_max, polygon.max);
        sizes += std::max(polygon.max.x - polygon.min.x, polygon.max.y - polygon.min.y);
    }
    const Vec2 extent = m_max - m_min;
    m_bucketSize = std::max({sizes / static_cast<f32>(m_polygons.size()),
                             std::max(extent.x, extent.y) / static_cast<f32>(kMaxBucketsPerSide),
                             std::numeric_limits<f32>::min()});
    m_bucketsX = std::max(1U, static_cast<u32>(std::ceil(extent.x / m_bucketSize)));
    m_bucketsY = std::max(1U, static_cast<u32>(std::ceil(extent.y / m_bucketSize)));
    const auto bucketOf = [&](Vec2 point) {
        const Vec2 cell = (point - m_min) / m_bucketSize;
        return UVec2{std::min(static_cast<u32>(std::max(cell.x, 0.0F)), m_bucketsX - 1),
                     std::min(static_cast<u32>(std::max(cell.y, 0.0F)), m_bucketsY - 1)};
    };
    // Count, then place: a counting sort of the polygons into the buckets their boxes overlap.
    m_bucketStart.assign((usize{m_bucketsX} * m_bucketsY) + 1, 0);
    for (int pass = 0; pass < 2; ++pass) {
        for (u32 p = 0; p < m_polygons.size(); ++p) {
            const UVec2 low = bucketOf(m_polygons[p].min);
            const UVec2 high = bucketOf(m_polygons[p].max);
            for (u32 y = low.y; y <= high.y; ++y) {
                for (u32 x = low.x; x <= high.x; ++x) {
                    const usize bucket = (usize{y} * m_bucketsX) + x;
                    if (pass == 0) {
                        ++m_bucketStart[bucket + 1];
                    } else {
                        m_bucketPolygons[m_bucketStart[bucket]++] = p;
                    }
                }
            }
        }
        if (pass == 0) {
            for (usize b = 1; b < m_bucketStart.size(); ++b) {
                m_bucketStart[b] += m_bucketStart[b - 1];
            }
            m_bucketPolygons.resize(m_bucketStart.back());
        } else {
            // Placing moved every start to the next bucket's: move them back.
            for (usize b = m_bucketStart.size() - 1; b > 0; --b) {
                m_bucketStart[b] = m_bucketStart[b - 1];
            }
            m_bucketStart[0] = 0;
        }
    }
}

std::optional<u32> NavMesh::polygonAt(Vec2 point) const {
    if (m_polygons.empty() || point.x < m_min.x || point.y < m_min.y || point.x > m_max.x ||
        point.y > m_max.y) {
        return std::nullopt;
    }
    const Vec2 cell = (point - m_min) / m_bucketSize;
    const u32 x = std::min(static_cast<u32>(cell.x), m_bucketsX - 1);
    const u32 y = std::min(static_cast<u32>(cell.y), m_bucketsY - 1);
    const usize bucket = (usize{y} * m_bucketsX) + x;
    const f32 slack = m_bucketSize * 1e-5F;
    for (u32 i = m_bucketStart[bucket]; i < m_bucketStart[bucket + 1]; ++i) {
        const u32 p = m_bucketPolygons[i];
        const NavMeshPolygon& polygon = m_polygons[p];
        if (point.x >= polygon.min.x - slack && point.y >= polygon.min.y - slack &&
            point.x <= polygon.max.x + slack && point.y <= polygon.max.y + slack &&
            insideConvex(vertices(p), point, slack)) {
            return p;
        }
    }
    return std::nullopt;
}

std::optional<NavMeshPoint> NavMesh::nearest(Vec2 point) const {
    if (const std::optional<u32> inside = polygonAt(point)) {
        return NavMeshPoint{.position = point, .polygon = *inside};
    }
    std::optional<NavMeshPoint> best;
    f32 bestDistance = std::numeric_limits<f32>::max();
    for (u32 p = 0; p < m_polygons.size(); ++p) {
        const std::span<const Vec2> corners = vertices(p);
        for (usize i = 0; i < corners.size(); ++i) {
            const Vec2 on = closestOnSegment(corners[i], corners[(i + 1) % corners.size()], point);
            const f32 distance = math::dot(on - point, on - point);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = NavMeshPoint{.position = on, .polygon = p};
            }
        }
    }
    return best;
}

bool NavMeshPathFinder::find(const NavMesh& mesh, Vec2 from, Vec2 to, std::vector<Vec2>& waypoints,
                             const NavMeshPathOptions& options) {
    waypoints.clear();
    m_corridor.clear();
    m_lastExpanded = 0;
    const std::optional<NavMeshPoint> start = mesh.nearest(from);
    const std::optional<NavMeshPoint> goal = mesh.nearest(to);
    if (!start || !goal) {
        return false;
    }
    from = start->position;
    to = goal->position;
    if (start->polygon == goal->polygon) {
        m_corridor.push_back(start->polygon);
        waypoints.push_back(to);
        return true;
    }

    if (m_nodes.size() < mesh.polygonCount()) {
        m_nodes.resize(mesh.polygonCount());
    }
    if (++m_stamp == 0) { // after four billion searches: forget every stamp
        for (Node& node : m_nodes) {
            node.stamp = 0;
        }
        m_stamp = 1;
    }
    const auto later = [](const Open& a, const Open& b) { return a.estimate > b.estimate; };
    m_open.clear();
    m_nodes[start->polygon] = {.length = 0.0F, .at = from, .parent = start->polygon, .stamp = m_stamp};
    m_open.push_back({.estimate = math::length(to - from), .polygon = start->polygon, .length = 0.0F});
    bool found = false;
    while (!m_open.empty()) {
        std::ranges::pop_heap(m_open, later);
        const Open open = m_open.back();
        m_open.pop_back();
        Node& node = m_nodes[open.polygon];
        if (node.closed || open.length > node.length) {
            continue; // reached a shorter way since it was pushed
        }
        if (open.polygon == goal->polygon) {
            found = true;
            break;
        }
        node.closed = true;
        if (options.maxExpanded != 0 && m_lastExpanded == options.maxExpanded) {
            return false;
        }
        ++m_lastExpanded;
        const std::span<const NavMeshPortal> portals = mesh.portals(open.polygon);
        for (u32 k = 0; k < portals.size(); ++k) {
            const NavMeshPortal& portal = portals[k];
            Node& next = m_nodes[portal.neighbor];
            if (next.stamp != m_stamp) {
                next = {.length = std::numeric_limits<f32>::max(), .stamp = m_stamp};
            }
            if (next.closed) {
                continue;
            }
            const Vec2 through = crossing(node.at, to, portal.left, portal.right);
            const f32 length = node.length + math::length(through - node.at);
            if (length < next.length) {
                next.length = length;
                next.at = through;
                next.parent = open.polygon;
                next.parentPortal = k;
                m_open.push_back({.estimate = length + math::length(to - through),
                                  .polygon = portal.neighbor,
                                  .length = length});
                std::ranges::push_heap(m_open, later);
            }
        }
    }
    if (!found) {
        return false;
    }
    for (u32 polygon = goal->polygon; polygon != start->polygon; polygon = m_nodes[polygon].parent) {
        m_corridor.push_back(polygon);
    }
    m_corridor.push_back(start->polygon);
    std::ranges::reverse(m_corridor);
    pullTight(mesh, from, to, waypoints);
    return true;
}

void NavMeshPathFinder::pullTight(const NavMesh& mesh, Vec2 from, Vec2 to, std::vector<Vec2>& waypoints) {
    // The portals in walking order, between the start and the goal as portals of no width.
    m_funnel.clear();
    m_funnel.push_back({.left = from, .right = from});
    for (usize i = 0; i + 1 < m_corridor.size(); ++i) {
        m_funnel.push_back(mesh.portals(m_corridor[i])[m_nodes[m_corridor[i + 1]].parentPortal]);
    }
    m_funnel.push_back({.left = to, .right = to});

    // The funnel: the apex and the two sides as far as they still see each portal. A side that would cross
    // the other makes the other side's end a corner of the way, and the funnel starts again from there.
    Vec2 apex = from;
    Vec2 left = from;
    Vec2 right = from;
    usize leftIndex = 0;
    usize rightIndex = 0;
    // A side that already ends at the apex adds no new corner.
    const auto turnAt = [&](Vec2 corner) {
        if (corner != apex) {
            waypoints.push_back(corner);
        }
    };
    for (usize i = 1; i < m_funnel.size(); ++i) {
        const Vec2 nextLeft = m_funnel[i].left;
        const Vec2 nextRight = m_funnel[i].right;
        // The right side moves in when the new end is left of it (or on it).
        if (cross(right - apex, nextRight - apex) >= 0.0F) {
            if (apex == right || cross(left - apex, nextRight - apex) < 0.0F) {
                right = nextRight;
                rightIndex = i;
            } else {
                // It crossed the left side: the left side's end is a corner.
                turnAt(left);
                apex = left;
                right = apex;
                rightIndex = leftIndex;
                i = leftIndex;
                continue;
            }
        }
        // The left side moves in when the new end is right of it (or on it).
        if (cross(left - apex, nextLeft - apex) <= 0.0F) {
            if (apex == left || cross(right - apex, nextLeft - apex) > 0.0F) {
                left = nextLeft;
                leftIndex = i;
            } else {
                turnAt(right);
                apex = right;
                left = apex;
                leftIndex = rightIndex;
                i = rightIndex;
                continue;
            }
        }
    }
    if (waypoints.empty() || waypoints.back() != to) {
        waypoints.push_back(to);
    }
}

bool lineOfSight(const NavMesh& mesh, Vec2 from, Vec2 to) {
    std::optional<u32> at = mesh.polygonAt(from);
    if (!at) {
        return false;
    }
    const Vec2 extent = mesh.max() - mesh.min();
    const f32 slack = std::max(extent.x, extent.y) * 1e-5F;
    u32 before = kNone;
    // A straight line crosses each polygon at most once, so it takes no more steps than there are polygons.
    for (u32 step = 0; step < mesh.polygonCount(); ++step) {
        if (insideConvex(mesh.vertices(*at), to, slack)) {
            return true;
        }
        std::optional<u32> next;
        for (const NavMeshPortal& portal : mesh.portals(*at)) {
            if (portal.neighbor != before && segmentsMeet(from, to, portal.left, portal.right)) {
                next = portal.neighbor;
                break;
            }
        }
        if (!next) {
            return false; // the line leaves the polygon through a wall
        }
        before = *at;
        at = next;
    }
    return false;
}

} // namespace teserra::scene

#include <teserra/scene/tile_outlines.hpp>

#include <array>
#include <cmath>

namespace teserra::scene {

namespace {

// Everything is counted in half tiles from the first cell of the window: the corners of every tile shape are
// on them, so points that meet are equal and not only close.
constexpr i32 kMargin = 2;
constexpr i32 kCells = kTilemapChunkSize + (2 * kMargin);
constexpr i32 kPoints = (2 * kCells) + 1;

enum Side : u8 {
    Bottom,
    Right,
    Top,
    Left
};

struct Cell {
    std::array<IVec2, 4> corners{};
    u32 count = 0; // 0 for a tile that does not collide
    bool oneWay = false;
    // Which halves of its sides a solid tile fills: bit 2 * side for the lower or left half, the next one for
    // the other.
    u8 filled = 0;
};

struct Edge {
    IVec2 from{0};
    IVec2 to{0};
    bool inChunk = false;
    bool oneWay = false;
    i32 next = -1;
    i32 previous = -1;
    i32 otherFrom = -1; // another edge that starts at the same point
    bool used = false;
};

// The side of a tile that the edge from a to b is on, if it is on one.
std::optional<Side> sideOf(IVec2 a, IVec2 b) noexcept {
    if (a.y == b.y && (a.y == 0 || a.y == 2)) {
        return a.y == 0 ? Bottom : Top;
    }
    if (a.x == b.x && (a.x == 0 || a.x == 2)) {
        return a.x == 0 ? Left : Right;
    }
    return std::nullopt;
}

u8 halfBit(Side side, i32 half) noexcept {
    return static_cast<u8>(1U << ((2U * side) + static_cast<u32>(half)));
}

Cell cellOf(TileId tile, const TileCollision& collision) noexcept {
    Cell cell;
    if (tile == kNoTile || !collision.solid) {
        return cell;
    }
    const TileOutline outline = tileOutline(collision.shape, tile);
    cell.count = outline.count;
    cell.oneWay = collision.oneWay;
    for (u32 i = 0; i < cell.count; ++i) {
        cell.corners[i] = {std::lround(outline.corners[i].x * 2.0F),
                           std::lround(outline.corners[i].y * 2.0F)};
    }
    for (u32 i = 0; i < cell.count && !cell.oneWay; ++i) {
        const IVec2 a = cell.corners[i];
        const IVec2 b = cell.corners[(i + 1) % cell.count];
        if (const std::optional<Side> side = sideOf(a, b)) {
            const i32 axis = *side == Bottom || *side == Top ? 0 : 1;
            for (i32 half = std::min(a[axis], b[axis]); half < std::max(a[axis], b[axis]); ++half) {
                cell.filled |= halfBit(*side, half);
            }
        }
    }
    return cell;
}

// How far left `b` turns from `a`: from -2 (back, to the right) over 0 (straight on) to 2, in the order of
// the angles.
f32 leftTurn(IVec2 a, IVec2 b) noexcept {
    const auto cross = static_cast<f32>((a.x * b.y) - (a.y * b.x));
    const auto dot = static_cast<f32>((a.x * b.x) + (a.y * b.y));
    const f32 turn = 1.0F - (dot / (std::abs(dot) + std::abs(cross)));
    return cross < 0.0F ? -turn : turn;
}

bool isStraight(IVec2 a, IVec2 b, IVec2 c) noexcept {
    return leftTurn(b - a, c - b) == 0.0F;
}

class Outliner {
public:
    explicit Outliner(IVec2 chunk)
        : m_first((chunk * kTilemapChunkSize) - IVec2{kMargin}),
          m_cells(static_cast<usize>(kCells) * kCells),
          m_firstFrom(static_cast<usize>(kPoints) * kPoints, -1) {}

    void read(const TilemapLayer& layer, const std::function<TileCollision(TileId)>& collides) {
        for (i32 y = 0; y < kCells; ++y) {
            for (i32 x = 0; x < kCells; ++x) {
                const TileId tile = layer.tile(m_first + IVec2{x, y});
                cell({x, y}) = tile == kNoTile ? Cell{} : cellOf(tile, collides(tile));
            }
        }
        // The outermost cells only cover their neighbours.
        for (i32 y = 1; y < kCells - 1; ++y) {
            for (i32 x = 1; x < kCells - 1; ++x) {
                addEdges({x, y});
            }
        }
    }

    void trace(std::vector<TileOutlineLine>& out) {
        for (usize i = 0; i < m_edges.size(); ++i) {
            link(static_cast<i32>(i));
        }
        // Lines that come in from another chunk or begin here, then what is left: closed ones.
        for (const bool closed : {false, true}) {
            for (usize i = 0; i < m_edges.size(); ++i) {
                const Edge& edge = m_edges[i];
                const bool begins = edge.previous < 0 || !at(edge.previous).inChunk;
                if (edge.inChunk && !edge.used && (closed || begins)) {
                    out.push_back(follow(static_cast<i32>(i), closed));
                }
            }
        }
    }

private:
    [[nodiscard]] Cell& cell(IVec2 at) {
        return m_cells[(static_cast<usize>(at.y) * kCells) + static_cast<usize>(at.x)];
    }
    [[nodiscard]] Edge& at(i32 edge) { return m_edges[static_cast<usize>(edge)]; }
    [[nodiscard]] i32& firstFrom(IVec2 point) {
        return m_firstFrom[(static_cast<usize>(point.y) * kPoints) + static_cast<usize>(point.x)];
    }
    [[nodiscard]] Vec2 inTiles(IVec2 point) const { return Vec2{m_first} + (Vec2{point} * 0.5F); }

    void addEdges(IVec2 where) {
        const Cell& own = cell(where);
        const bool inChunk = where.x >= kMargin && where.y >= kMargin && where.x < kCells - kMargin &&
                             where.y < kCells - kMargin;
        const auto add = [&](IVec2 from, IVec2 to) {
            const IVec2 start = (where * 2) + from;
            i32& first = firstFrom(start);
            m_edges.push_back({.from = start,
                               .to = (where * 2) + to,
                               .inChunk = inChunk,
                               .oneWay = own.oneWay,
                               .otherFrom = first});
            first = static_cast<i32>(m_edges.size() - 1);
        };
        for (u32 i = 0; i < own.count; ++i) {
            const IVec2 a = own.corners[i];
            const IVec2 b = own.corners[(i + 1) % own.count];
            if (own.oneWay && b.x >= a.x) {
                continue; // the tiles are on the left, so a top goes from right to left
            }
            const std::optional<Side> side = sideOf(a, b);
            if (!side) {
                add(a, b);
                continue;
            }
            // By halves, less those that the tile on the other side fills.
            constexpr std::array<IVec2, 4> kNeighbours{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
            constexpr std::array<Side, 4> kOpposite{Top, Left, Bottom, Right};
            const u8 filled = cell(where + kNeighbours[*side]).filled;
            const i32 axis = *side == Bottom || *side == Top ? 0 : 1;
            const IVec2 step = (b - a) / std::max(std::abs(b.x - a.x), std::abs(b.y - a.y));
            for (IVec2 from = a; from != b; from += step) {
                if ((filled & halfBit(kOpposite[*side], std::min(from[axis], from[axis] + step[axis]))) ==
                    0) {
                    add(from, from + step);
                }
            }
        }
    }

    // The edge that goes on where `index` ends: the leftmost, which stays on the same tiles where two areas
    // touch at a corner.
    void link(i32 index) {
        Edge& edge = at(index);
        f32 best = -2.0F;
        for (i32 i = firstFrom(edge.to); i >= 0; i = at(i).otherFrom) {
            const Edge& next = at(i);
            const f32 turn = leftTurn(edge.to - edge.from, next.to - next.from);
            if (next.oneWay == edge.oneWay && next.previous < 0 && turn > best) {
                best = turn;
                edge.next = i;
            }
        }
        if (edge.next >= 0) {
            at(edge.next).previous = index;
        }
    }

    TileOutlineLine follow(i32 first, bool closed) {
        TileOutlineLine line{.points = {}, .closed = closed, .oneWay = at(first).oneWay};
        if (const i32 previous = at(first).previous; !closed && previous >= 0) {
            line.before = inTiles(at(previous).from);
        }
        m_corners.clear();
        i32 last = first;
        for (i32 i = first; i >= 0 && at(i).inChunk && !at(i).used; i = at(i).next) {
            at(i).used = true;
            m_corners.push_back(at(i).from);
            last = i;
        }
        if (!closed) {
            m_corners.push_back(at(last).to);
            if (const i32 next = at(last).next; next >= 0) {
                line.after = inTiles(at(next).to);
            }
        }
        const usize count = m_corners.size();
        for (usize i = 0; i < count; ++i) {
            const bool end = !closed && (i == 0 || i == count - 1);
            if (end ||
                !isStraight(m_corners[(i + count - 1) % count], m_corners[i], m_corners[(i + 1) % count])) {
                line.points.push_back(inTiles(m_corners[i]));
            }
        }
        return line;
    }

    IVec2 m_first;
    std::vector<Cell> m_cells;
    std::vector<i32> m_firstFrom; // the first edge that starts at each point
    std::vector<Edge> m_edges;
    std::vector<IVec2> m_corners;
};

} // namespace

void tileOutlines(const TilemapLayer& layer, IVec2 chunk,
                  const std::function<TileCollision(TileId)>& collides, std::vector<TileOutlineLine>& out) {
    Outliner outliner(chunk);
    outliner.read(layer, collides);
    outliner.trace(out);
}

} // namespace teserra::scene

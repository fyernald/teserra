// Tile shapes for the tile sweep (ADR-0036): the outline of each shape, turned by the flip flags, and the
// first contact of a moving box with such outlines, by separating axes.

#include <teserra/scene/collision.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace teserra::scene {

namespace {

struct ShapeName {
    TileShape shape;
    std::string_view name;
};

constexpr std::array kShapeNames{
    ShapeName{TileShape::Full, "full"},
    ShapeName{TileShape::HalfBottom, "half-bottom"},
    ShapeName{TileShape::HalfTop, "half-top"},
    ShapeName{TileShape::HalfLeft, "half-left"},
    ShapeName{TileShape::HalfRight, "half-right"},
    ShapeName{TileShape::Slope, "slope"},
    ShapeName{TileShape::SlopeLow, "slope-low"},
    ShapeName{TileShape::SlopeHigh, "slope-high"},
};

// The outline as drawn, counter-clockwise from the bottom-left.
TileOutline drawnOutline(TileShape shape) noexcept {
    switch (shape) {
        case TileShape::Full:
            return {.corners = {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}}}, .count = 4};
        case TileShape::HalfBottom:
            return {.corners = {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 0.5F}, {0.0F, 0.5F}}}, .count = 4};
        case TileShape::HalfTop:
            return {.corners = {{{0.0F, 0.5F}, {1.0F, 0.5F}, {1.0F, 1.0F}, {0.0F, 1.0F}}}, .count = 4};
        case TileShape::HalfLeft:
            return {.corners = {{{0.0F, 0.0F}, {0.5F, 0.0F}, {0.5F, 1.0F}, {0.0F, 1.0F}}}, .count = 4};
        case TileShape::HalfRight:
            return {.corners = {{{0.5F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.5F, 1.0F}}}, .count = 4};
        case TileShape::Slope:
            return {.corners = {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}}}, .count = 3};
        case TileShape::SlopeLow:
            return {.corners = {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 0.5F}}}, .count = 3};
        case TileShape::SlopeHigh:
            return {.corners = {{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.5F}}}, .count = 4};
    }
    return drawnOutline(TileShape::Full);
}

// The outline's corners in the world, inside `bounds`. std::lerp is exact at 0 and 1, so a full tile's
// corners are exactly its bounds.
std::array<Vec2, 4> worldCorners(const TileOutline& outline, const Aabb& bounds) noexcept {
    std::array<Vec2, 4> corners{};
    for (u32 i = 0; i < outline.count; ++i) {
        corners[i] = {std::lerp(bounds.min.x, bounds.max.x, outline.corners[i].x),
                      std::lerp(bounds.min.y, bounds.max.y, outline.corners[i].y)};
    }
    return corners;
}

std::array<Vec2, 4> boxCorners(const Aabb& box) noexcept {
    return {{{box.min.x, box.min.y}, {box.max.x, box.min.y}, {box.max.x, box.max.y}, {box.min.x, box.max.y}}};
}

// The smallest and largest of the points along `axis`.
std::pair<f32, f32> project(std::span<const Vec2> points, Vec2 axis) noexcept {
    f32 low = std::numeric_limits<f32>::max();
    f32 high = std::numeric_limits<f32>::lowest();
    for (const Vec2 point : points) {
        const f32 along = (point.x * axis.x) + (point.y * axis.y);
        low = std::min(low, along);
        high = std::max(high, along);
    }
    return {low, high};
}

// Calls f(axis, a, b) for the axes that separate a box from the outline: x, y (with a == b), and the outward
// normal of each slanted edge from a to b. The box's own sides cover the outline's straight edges.
template <typename F>
bool forEachAxis(std::span<const Vec2> corners, F&& f) {
    if (!f(Vec2{1.0F, 0.0F}, Vec2{0.0F}, Vec2{0.0F}) || !f(Vec2{0.0F, 1.0F}, Vec2{0.0F}, Vec2{0.0F})) {
        return false;
    }
    for (usize i = 0; i < corners.size(); ++i) {
        const Vec2 a = corners[i];
        const Vec2 b = corners[(i + 1) % corners.size()];
        const Vec2 edge = b - a;
        if (edge.x == 0.0F || edge.y == 0.0F) {
            continue;
        }
        if (!f(math::normalize(Vec2{edge.y, -edge.x}), a, b)) {
            return false;
        }
    }
    return true;
}

} // namespace

std::string_view tileShapeName(TileShape shape) noexcept {
    for (const ShapeName& entry : kShapeNames) {
        if (entry.shape == shape) {
            return entry.name;
        }
    }
    return "full";
}

std::optional<TileShape> tileShapeNamed(std::string_view name) noexcept {
    for (const ShapeName& entry : kShapeNames) {
        if (entry.name == name) {
            return entry.shape;
        }
    }
    return std::nullopt;
}

TileOutline tileOutline(TileShape shape, TileId tile) noexcept {
    TileOutline outline = drawnOutline(shape);
    const bool diagonal = (tile & kTileFlipDiagonal) != 0;
    const bool flipX = (tile & kTileFlipX) != 0;
    const bool flipY = (tile & kTileFlipY) != 0;
    for (u32 i = 0; i < outline.count; ++i) {
        // The flags turn the art in Tiled's frame (y down), the diagonal first: the inverse of
        // tileArtCorner().
        Vec2 corner{outline.corners[i].x, 1.0F - outline.corners[i].y};
        if (diagonal) {
            corner = {corner.y, corner.x};
        }
        if (flipX) {
            corner.x = 1.0F - corner.x;
        }
        if (flipY) {
            corner.y = 1.0F - corner.y;
        }
        outline.corners[i] = {corner.x, 1.0F - corner.y};
    }
    // Each flag mirrors, so an odd number of them turns the corners clockwise.
    if ((static_cast<u32>(diagonal) + static_cast<u32>(flipX) + static_cast<u32>(flipY)) % 2U == 1U) {
        std::reverse(outline.corners.begin(), outline.corners.begin() + outline.count);
    }
    return outline;
}

namespace detail {

TileSweep::TileSweep(const Aabb& box, Vec2 delta) noexcept
    : m_box(box), m_delta(delta) {
    // Exact for a move along one axis, so that a box stops exactly flush there.
    m_length = delta.x == 0.0F   ? std::abs(delta.y)
               : delta.y == 0.0F ? std::abs(delta.x)
                                 : math::length(delta);
    if (m_length > 0.0F) {
        m_direction = delta / m_length;
    }
    m_contact.distance = m_length;
}

Aabb TileSweep::bounds() const noexcept {
    const Vec3 by{m_delta, 0.0F};
    return math::merge(m_box, Aabb{.min = m_box.min + by, .max = m_box.max + by});
}

void TileSweep::add(const Aabb& tileBounds, TileId tile, const TileCollision& collision) noexcept {
    if (m_length == 0.0F) {
        return;
    }
    const TileOutline outline = tileOutline(collision.shape, tile);
    const std::array<Vec2, 4> cornerArray = worldCorners(outline, tileBounds);
    const std::span<const Vec2> corners(cornerArray.data(), outline.count);
    const std::array<Vec2, 4> box = boxCorners(m_box);
    // On each axis the box overlaps the outline (by more than the skin) between two distances along the move;
    // it is inside from the last of the starts to the first of the ends.
    f32 enter = -std::numeric_limits<f32>::infinity();
    f32 exit = std::numeric_limits<f32>::infinity();
    TileContact contact{.found = true};
    const bool meets = forEachAxis(corners, [&](Vec2 axis, Vec2 a, Vec2 b) {
        const auto [boxLow, boxHigh] = project(box, axis);
        const auto [low, high] = project(corners, axis);
        const f32 speed = (m_direction.x * axis.x) + (m_direction.y * axis.y);
        if (std::abs(speed) < 1e-6F) {
            return boxLow < high - kTileSkin && boxHigh > low + kTileSkin;
        }
        // How far apart along the axis the box and the outline are, ahead of the box.
        const f32 gap = speed > 0.0F ? low - boxHigh : boxLow - high;
        const f32 start = (gap + kTileSkin) / std::abs(speed);
        const f32 end = (gap + (high - low) + (boxHigh - boxLow) - kTileSkin) / std::abs(speed);
        if (start > enter) {
            enter = start;
            contact.distance = gap / std::abs(speed);
            contact.normal = speed > 0.0F ? -axis : axis;
            contact.faceStart = a;
            contact.faceEnd = b;
        }
        exit = std::min(exit, end);
        return true;
    });
    // A tile the box is already inside does not block it.
    if (!meets || !(enter < exit) || enter < 0.0F || enter >= m_length) {
        return;
    }
    if (collision.oneWay && !(contact.normal.y > 0.0F && (m_delta.y < 0.0F || isGround(contact.normal)))) {
        return;
    }
    contact.distance = std::max(contact.distance, 0.0F);
    // Of two contacts at the same distance the one met more head-on wins: a wall over a slope, a floor over a
    // slope under the box.
    constexpr f32 kSameDistance = 1e-5F;
    const f32 facing = (contact.normal.x * m_direction.x) + (contact.normal.y * m_direction.y);
    const bool first = !m_contact.found || contact.distance < m_contact.distance - kSameDistance;
    if (first || (contact.distance <= m_contact.distance + kSameDistance && facing < m_facing)) {
        contact.distance = first ? contact.distance : std::min(contact.distance, m_contact.distance);
        m_contact = contact;
        m_facing = facing;
    }
}

bool overlapsTile(const Aabb& box, const Aabb& tileBounds, TileId tile, TileShape shape) noexcept {
    const TileOutline outline = tileOutline(shape, tile);
    const std::array<Vec2, 4> cornerArray = worldCorners(outline, tileBounds);
    const std::span<const Vec2> corners(cornerArray.data(), outline.count);
    const std::array<Vec2, 4> boxArray = boxCorners(box);
    return forEachAxis(corners, [&](Vec2 axis, Vec2, Vec2) {
        const auto [boxLow, boxHigh] = project(boxArray, axis);
        const auto [low, high] = project(corners, axis);
        return boxLow < high && boxHigh > low;
    });
}

} // namespace detail

} // namespace teserra::scene

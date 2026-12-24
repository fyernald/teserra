#pragma once

// Simple collision for 2D games, without a physics engine (docs/architecture/ecs.md#collision): axis-aligned
// boxes that move against solid tiles without tunneling, on slopes and through one-way platforms (ADR-0036),
// and overlap events between entities.
//
//   const MoveResult result = moveAgainstTiles(query, ground, [&](TileId t) { return tileset.collision(t); },
//                                              colliderBounds(collider, transform.position), velocity * dt);
//   transform.position += Vec3{result.moved, 0.0F};
//   ctx.readEvents<CollisionStarted>([&](const CollisionStarted& hit) { ... });

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace teserra::scene {

/// An axis-aligned box around an entity, in world units on the XY plane: centered on the entity's world
/// position plus `offset`. Rotation and scale do not change it.
///
/// Two colliders overlap only if each one's `layer` shares a bit with the other's `mask` (#389): with
///   enum : u32 { kPlayer = 1U << 0U, kEnemy = 1U << 1U, kPlayerBullet = 1U << 2U };
/// enemies with {.layer = kEnemy, .mask = kPlayer | kPlayerBullet} collide with the player and its bullets
/// but not with each other. The defaults (layer 1, every mask bit) make every collider overlap every other
/// one.
struct Collider {
    /// The width and height of the box, in world units.
    Vec2 size{1.0F};
    /// Where the center of the box is from the entity's position.
    Vec2 offset{0.0F};
    /// The layers the collider is in: one bit per layer, usually one bit.
    u32 layer = 1;
    /// The layers it collides with.
    u32 mask = ~0U;
};

/// Whether colliders `a` and `b` may overlap: each one's layer meets the other's mask.
[[nodiscard]] constexpr bool layersCollide(const Collider& a, const Collider& b) noexcept {
    return (a.layer & b.mask) != 0 && (b.layer & a.mask) != 0;
}

/// The world box of `collider` on an entity at `position` (z keeps the position's).
[[nodiscard]] inline Aabb colliderBounds(const Collider& collider, const Vec3& position) noexcept {
    const Vec2 center = Vec2{position.x, position.y} + collider.offset;
    const Vec2 half = collider.size * 0.5F;
    return {.min = {center - half, position.z}, .max = {center + half, position.z}};
}

/// The part of a tile that collides (ADR-0036), as drawn in the tileset. The tile's flip flags (#750) mirror
/// and turn it as they do the art, so one slope tile gives every direction and an upside-down slope is a
/// ceiling.
enum class TileShape : u8 {
    /// The whole tile.
    Full,
    /// The lower half.
    HalfBottom,
    /// The upper half.
    HalfTop,
    /// The left half.
    HalfLeft,
    /// The right half.
    HalfRight,
    /// Below the diagonal from the bottom-left corner to the top-right one: ground rising 45 degrees to the
    /// right.
    Slope,
    /// The first tile of ground rising one tile over two (about 26.6 degrees): below the line from the
    /// bottom-left corner to the middle of the right side.
    SlopeLow,
    /// The second tile of that ground: below the line from the middle of the left side to the top-right
    /// corner.
    SlopeHigh,
};

/// The name of `shape` in Tiled's "shape" property: "full", "half-bottom", "half-top", "half-left",
/// "half-right", "slope", "slope-low" or "slope-high".
[[nodiscard]] std::string_view tileShapeName(TileShape shape) noexcept;

/// The shape that tileShapeName() calls `name`; nothing for another name.
[[nodiscard]] std::optional<TileShape> tileShapeNamed(std::string_view name) noexcept;

/// How a tile meets boxes that move against it: what the callback of moveAgainstTiles() and pushOutOfTiles()
/// gives for a tile.
struct TileCollision {
    /// Whether the tile collides at all.
    bool solid = false;
    /// The part of the tile that collides, as drawn: the sweep turns it by the tile's flip flags.
    TileShape shape = TileShape::Full;
    /// Blocks only a box that comes down onto its top from above, so that a box jumps up through it and
    /// lands on it.
    bool oneWay = false;

    /// Whether every field is the same.
    friend bool operator==(const TileCollision&, const TileCollision&) = default;
};

/// The outline of a tile's shape in the tile's unit square ((0, 0) at the bottom-left corner, +Y up):
/// `count` corners, counter-clockwise. Every shape is convex.
struct TileOutline {
    /// The corners, the first `count` of them used.
    std::array<Vec2, 4> corners{};
    /// How many corners the shape has: 3 or 4.
    u32 count = 0;
};

/// The outline of `shape` mirrored and turned by the flip flags of `tile` (its index does not count), as
/// the tile shows on the map.
[[nodiscard]] TileOutline tileOutline(TileShape shape, TileId tile) noexcept;

/// How far a box moved, whether a tile stopped it on an axis, and whether it ended on the ground.
struct MoveResult {
    /// How far the box moved.
    Vec2 moved{0.0F};
    /// Whether a tile stopped the box along x.
    bool hitX = false;
    /// Whether a tile stopped the box along y.
    bool hitY = false;
    /// The move down ended on a tile: a floor, the top of a one-way tile or a slope. A move with no part down
    /// is never grounded.
    bool grounded = false;
    /// The normal of that ground, out of it and of length 1: {0, 1} on a floor, {-0.71, 0.71} on ground
    /// rising 45 degrees to the right; {0, 0} when not grounded. A normal with y below about 0.7 is too steep
    /// to walk on: the box stops against it when moving along x.
    Vec2 groundNormal{0.0F};
};

namespace detail {

// Contacts closer than this count as touching, and a box must overlap a tile by more to be inside it.
inline constexpr f32 kTileSkin = 1e-4F;
// A face whose normal has at least this y is ground that a box walks on (slopes of up to 45 degrees).
inline constexpr f32 kGroundNormalY = 0.7F;
// The most pieces a move along x is split into where it follows the ground; the rest moves straight.
inline constexpr u32 kMaxGroundSteps = 16;

// Where a moving box first touches a tile: how far along the move (in world units), the normal of the face it
// touches (out of the tile, against the move) and, for a slanted face, its two ends.
struct TileContact {
    bool found = false;
    f32 distance = 0.0F;
    Vec2 normal{0.0F};
    Vec2 faceStart{0.0F};
    Vec2 faceEnd{0.0F};
};

// The first contact of a box moving by `delta` with the tiles given to add(): tiles the box is already
// inside do not count, and one-way tiles count only on their tops (see TileCollision::oneWay).
class TileSweep {
public:
    TileSweep(const Aabb& box, Vec2 delta) noexcept;

    // The box over the whole move: the tiles to give to add().
    [[nodiscard]] Aabb bounds() const noexcept;
    [[nodiscard]] f32 length() const noexcept { return m_length; }
    void add(const Aabb& tileBounds, TileId tile, const TileCollision& collision) noexcept;
    // The first contact; not found if the box moves the whole way.
    [[nodiscard]] const TileContact& contact() const noexcept { return m_contact; }

private:
    Aabb m_box;
    Vec2 m_delta;
    Vec2 m_direction{0.0F};
    f32 m_length = 0.0F;
    f32 m_facing = 0.0F;
    TileContact m_contact;
};

// Whether `box` overlaps the inside of the outline of `shape` turned by the flags of `tile`, in `tileBounds`.
[[nodiscard]] bool overlapsTile(const Aabb& box, const Aabb& tileBounds, TileId tile,
                                TileShape shape) noexcept;

// A callback of moveAgainstTiles() gives a TileCollision, or a bool for a solid full tile.
template <typename F>
inline constexpr bool kGivesTileCollision =
    std::same_as<std::remove_cvref_t<std::invoke_result_t<F&, TileId>>, TileCollision>;

template <typename F>
[[nodiscard]] TileCollision collisionOf(F& collides, TileId tile) {
    if constexpr (kGivesTileCollision<F>) {
        return collides(tile);
    } else {
        static_assert(std::convertible_to<std::invoke_result_t<F&, TileId>, bool>,
                      "The callback gives a TileCollision or a bool for a TileId");
        return {.solid = static_cast<bool>(collides(tile))};
    }
}

[[nodiscard]] inline bool isGround(Vec2 normal) noexcept {
    return normal.y >= kGroundNormalY;
}

// Moves `box` by `dx` along x on the ground under it, as moveAgainstTiles() describes, with sweep(box, by)
// giving the first contact of a move and move(by, contact) making it; whether a face too steep to walk on
// stopped it.
template <typename Sweep, typename Move>
[[nodiscard]] bool walk(const Aabb& box, f32 dx, Sweep& sweep, Move& move) {
    const f32 side = dx > 0.0F ? 1.0F : -1.0F;
    const auto groundUnder = [&] {
        const TileContact below = sweep(box, Vec2{0.0F, -2.0F * kTileSkin});
        return below.found && isGround(below.normal) ? below : TileContact{};
    };
    TileContact ground = groundUnder();
    const bool startedOnGround = ground.found;
    bool stopped = false;
    f32 left = std::abs(dx);
    for (u32 step = 0; step < kMaxGroundSteps && left > 0.0F && !stopped; ++step) {
        // Along the ground's face up to its end, or straight on flat ground and in the air.
        Vec2 along{side, 0.0F};
        f32 reach = left;
        bool toFaceEnd = false;
        bool uphill = false;
        if (ground.found && ground.normal.x != 0.0F) {
            along.y = -side * ground.normal.x / ground.normal.y;
            uphill = along.y > 0.0F;
            // The corner of the box on the face: the front one going up, the back one going down.
            const f32 corner = uphill == (side > 0.0F) ? box.max.x : box.min.x;
            const f32 faceEnd = side > 0.0F ? std::max(ground.faceStart.x, ground.faceEnd.x)
                                            : std::min(ground.faceStart.x, ground.faceEnd.x);
            const f32 toEnd = (faceEnd - corner) * side;
            if (toEnd < reach) {
                reach = std::max(toEnd, 0.0F);
                toFaceEnd = true;
            }
        }
        if (reach > 0.0F) {
            const Vec2 by = along * reach;
            const TileContact contact = sweep(box, by);
            move(by, contact);
            if (contact.found) {
                left -= reach * (contact.distance / math::length(by));
                stopped = !isGround(contact.normal);
                ground = contact;
                continue;
            }
            left -= reach;
        }
        if (toFaceEnd) {
            // Past the top of a slope the next face is met ahead; past its foot it is under the box.
            ground = uphill ? TileContact{} : groundUnder();
        }
    }
    if (left > 0.0F && !stopped) {
        const Vec2 by{side * left, 0.0F};
        const TileContact contact = sweep(box, by);
        move(by, contact);
        stopped = contact.found;
    }
    if (startedOnGround) {
        // From a floor onto a slope going down: the box stays on it. No 45-degree slope falls further than
        // the box moved along x.
        const Vec2 down{0.0F, -std::abs(dx)};
        const TileContact below = sweep(box, down);
        if (below.found && isGround(below.normal) && below.normal.x != 0.0F) {
            move(down, below);
        }
    }
    return stopped;
}

} // namespace detail

namespace detail {

// The first contact of `box` moving by `delta` in a straight line with the tiles of `layer` that `collides`
// gives as solid.
template <typename Collides>
[[nodiscard]] TileContact sweepAgainstTiles(const TilemapQuery& query, const TilemapLayer& layer,
                                            Collides& collides, const Aabb& box, Vec2 delta) {
    TileSweep tiles(box, delta);
    if (tiles.length() > 0.0F) {
        query.tilesOverlapping(layer, tiles.bounds(), [&](IVec2 coord, TileId tile) {
            const TileCollision collision = collisionOf(collides, tile);
            if (collision.solid) {
                tiles.add(query.tileBounds(coord), tile, collision);
            }
        });
    }
    return tiles.contact();
}

} // namespace detail

/// Moves `box` by `delta` against the tiles of `layer`: first along x, then along y. `collides(TileId)` gives
/// a tile's TileCollision (its shape is turned by the tile's flip flags), or a bool for a tile that is solid
/// and full, as before shapes. Each part of the move sweeps its whole path, so no speed tunnels through a
/// tile; the box stops flush against the first tile ahead. Tiles the box already overlaps do not block it, so
/// a box that starts inside a wall can leave. The map must not be rotated. Does not allocate.
///
/// With TileCollision, ground and slopes (side-view games, ADR-0036):
/// - A move that goes down (delta.y < 0, as under gravity) walks on the ground along x: up and down slopes
///   of up to 45 degrees, the bottom staying on them, so the x part of the move also changes y. A steeper
///   face stops it.
/// - A one-way tile blocks only a box that comes down onto its top, or walks on it, from above it.
/// - `grounded` and `groundNormal` say what the move down ended on.
template <typename Collides>
[[nodiscard]] MoveResult moveAgainstTiles(const TilemapQuery& query, const TilemapLayer& layer,
                                          Collides&& collides, Aabb box, Vec2 delta) {
    const auto sweep = [&](const Aabb& from, Vec2 by) {
        return detail::sweepAgainstTiles(query, layer, collides, from, by);
    };
    MoveResult result;
    // Moves the box by `by` (all of it, or up to a contact), adding to result.moved; whether it hit.
    const auto move = [&](Vec2 by, const detail::TileContact& contact) {
        Vec2 step = by;
        if (contact.found) {
            const f32 length = by.x == 0.0F   ? std::abs(by.y)
                               : by.y == 0.0F ? std::abs(by.x)
                                              : math::length(by);
            step = (by / length) * contact.distance;
        }
        box.min += Vec3{step, 0.0F};
        box.max += Vec3{step, 0.0F};
        result.moved += step;
    };
    const auto moveStraight = [&](Vec2 by) {
        const detail::TileContact contact = sweep(box, by);
        move(by, contact);
        return contact;
    };

    if (delta.x != 0.0F) {
        if constexpr (detail::kGivesTileCollision<Collides>) {
            if (delta.y < 0.0F) {
                result.hitX = detail::walk(box, delta.x, sweep, move);
            } else {
                result.hitX = moveStraight({delta.x, 0.0F}).found;
            }
        } else {
            result.hitX = moveStraight({delta.x, 0.0F}).found;
        }
    }
    if (delta.y != 0.0F) {
        const detail::TileContact contact = moveStraight({0.0F, delta.y});
        result.hitY = contact.found;
        if (contact.found && delta.y < 0.0F) {
            result.grounded = true;
            result.groundNormal = contact.normal;
        }
    }
    return result;
}

/// The shortest way to move `box` so that it overlaps no tile of `layer` that `collides(TileId)` gives as
/// solid (a TileCollision, or a bool as for moveAgainstTiles()), no longer than `reach`: {0, 0} for a box
/// that is free, and nothing if there is no such way. One-way tiles never count: a box may be inside one. For
/// tiles that appear over something (a door that closes, a wall raised at runtime), which moveAgainstTiles()
/// lets a box leave but never pushes it out of. Only straight ways past the tiles' edges are tried, and with
/// TileCollision also past their middles, where half tiles end, so a box in a slope comes out past an edge or
/// a middle rather than onto the slope. The map must not be rotated. Does not allocate.
template <typename Collides>
[[nodiscard]] std::optional<Vec2> pushOutOfTiles(const TilemapQuery& query, const TilemapLayer& layer,
                                                 Collides&& collides, const Aabb& box, f32 reach) {
    constexpr bool kShaped = detail::kGivesTileCollision<Collides>;
    const auto clear = [&](Vec2 by) {
        const Aabb moved{box.min + Vec3{by, 0.0F}, box.max + Vec3{by, 0.0F}};
        if constexpr (kShaped) {
            bool inside = false;
            query.tilesOverlapping(layer, moved, [&](IVec2 coord, TileId tile) {
                if (inside) {
                    return;
                }
                const TileCollision collision = collides(tile);
                inside = collision.solid && !collision.oneWay &&
                         detail::overlapsTile(moved, query.tileBounds(coord), tile, collision.shape);
            });
            return !inside;
        } else {
            return !query.anyOverlapping(layer, moved, collides);
        }
    };
    if (clear(Vec2{0.0F})) {
        return Vec2{0.0F};
    }
    // On each axis the shortest way out is not to move, or to come to rest just past an edge of a tile in
    // reach (or past its middle, with shapes), so only those are tried, in every pair.
    constexpr i32 kPerTile = kShaped ? 4 : 2;
    const Vec3 grow{reach, reach, 0.0F};
    const auto [first, last] = query.tileRange({box.min - grow, box.max + grow});
    constexpr f32 kSkin = 1e-4F;
    const auto offsets = [&](int axis) { return 1 + (kPerTile * (last[axis] - first[axis] + 1)); };
    const auto offset = [&](int axis, i32 index) -> f32 {
        if (index == 0) {
            return 0.0F;
        }
        IVec2 coord = first;
        coord[axis] += (index - 1) / kPerTile;
        const Aabb tile = query.tileBounds(coord);
        const f32 middle = (tile.min[axis] + tile.max[axis]) * 0.5F;
        switch ((index - 1) % kPerTile) {
            case 0:
                return tile.min[axis] - box.max[axis] - kSkin;
            case 1:
                return tile.max[axis] - box.min[axis] + kSkin;
            case 2:
                return middle - box.max[axis] - kSkin;
            default:
                return middle - box.min[axis] + kSkin;
        }
    };
    std::optional<Vec2> best;
    f32 shortest = (reach * reach) + kSkin;
    for (i32 y = 0; y < offsets(1); ++y) {
        const f32 dy = offset(1, y);
        if (dy * dy > shortest) {
            continue;
        }
        for (i32 x = 0; x < offsets(0); ++x) {
            const Vec2 by{offset(0, x), dy};
            const f32 length = (by.x * by.x) + (by.y * by.y);
            if (length < shortest && clear(by)) {
                best = by;
                shortest = length;
            }
        }
    }
    return best;
}

/// Where a box that moves in a straight line first touches a tile.
struct TileHit {
    /// How far the box moves before it touches, in world units along the move.
    f32 distance = 0.0F;
    /// The normal of the face it touches: out of the tile, against the move, of length 1. Slopes give
    /// slanted normals.
    Vec2 normal{0.0F};
};

/// Where `box` moving by `delta` in a straight line first touches a tile of `layer` that `collides(TileId)`
/// gives as solid (a TileCollision, or a bool as for moveAgainstTiles()); nothing if it moves the whole way.
/// Tiles the box already overlaps do not count, and one-way tiles count only on their tops, as for
/// moveAgainstTiles(). Unlike moveAgainstTiles() it neither splits the move into x and y nor walks on the
/// ground: for things that fly and bounce, like bullets and particles. A box of no size is a point. The map
/// must not be rotated. Does not allocate.
template <typename Collides>
[[nodiscard]] std::optional<TileHit> sweepTiles(const TilemapQuery& query, const TilemapLayer& layer,
                                                Collides&& collides, const Aabb& box, Vec2 delta) {
    const detail::TileContact contact = detail::sweepAgainstTiles(query, layer, collides, box, delta);
    if (!contact.found) {
        return std::nullopt;
    }
    return TileHit{.distance = contact.distance, .normal = contact.normal};
}

/// Sent when the colliders of two entities start to overlap; `a` is the entity with the lower id. Colliders
/// are Collider, compared once a frame, and Collider2D (<teserra/scene/physics.hpp>), which touch in a fixed
/// step; the two kinds do not see each other.
struct CollisionStarted {
    /// The entity with the lower id.
    ecs::Entity a{};
    /// The other entity.
    ecs::Entity b{};

    /// The entity `self` collided with; nothing if `self` is neither of the two.
    [[nodiscard]] std::optional<ecs::Entity> other(ecs::Entity self) const noexcept {
        return self == a ? std::optional(b) : self == b ? std::optional(a) : std::nullopt;
    }
};

/// Sent when the colliders of two entities stop overlapping, or one of them lost its collider or died.
struct CollisionEnded {
    /// The entity with the lower id.
    ecs::Entity a{};
    /// The other entity.
    ecs::Entity b{};

    /// The entity `self` stopped colliding with; nothing if `self` is neither of the two.
    [[nodiscard]] std::optional<ecs::Entity> other(ecs::Entity self) const noexcept {
        return self == a ? std::optional(b) : self == b ? std::optional(a) : std::nullopt;
    }
};

/// How the collision system works, an optional resource of a scene (the defaults without one).
struct CollisionSettings {
    /// The side of the broadphase grid's square cells, in world units: about the size of the common
    /// colliders. Colliders spanning more than kMaxCellsPerCollider cells are tested against every other one
    /// instead.
    f32 cellSize = 2.0F;
    /// The most grid cells one collider is placed in.
    static constexpr u32 kMaxCellsPerCollider = 64;
};

/// The overlapping pairs of the last collision update, the colliders and the grid they were found with, and
/// reused memory: a resource of every scene. queryBox() and queryRadius() read it.
struct CollisionState {
    /// A collider as the broadphase keeps it.
    struct Box {
        /// The collider's entity.
        ecs::Entity entity{};
        /// The collider's box in the world.
        Aabb bounds{};
        /// The layers the collider is in.
        u32 layer = 1;
        /// The layers it collides with.
        u32 mask = ~0U;
    };
    /// A collider in a grid cell: the cell's key and the collider's index in `boxes`.
    struct CellEntry {
        /// The cell's key or index.
        u64 cell = 0;
        /// The collider's index in `boxes`.
        u32 box = 0;
    };
    /// The pairs that overlap now, the entity with the lower id first.
    std::vector<std::pair<ecs::Entity, ecs::Entity>> overlapping;
    /// The pairs that overlapped in the update before.
    std::vector<std::pair<ecs::Entity, ecs::Entity>> previous;
    /// The colliders of the last update.
    std::vector<Box> boxes;
    /// Grouped by cell, by box within a cell. In a dense grid `cell` is the cell's index in the grid's
    /// rectangle and cellStart gives each cell's entries; otherwise it is a key of the cell's coordinates,
    /// sorted.
    std::vector<CellEntry> cells;
    /// Colliders too large for the grid (more than kMaxCellsPerCollider cells), by index in `boxes`.
    std::vector<u32> large;
    /// The cell size the grid was built with.
    f32 cellSize = 2.0F;
    /// The dense grid: the rectangle of cells the colliders cover, and where each cell's entries start in
    /// `cells` (one more than the cells). Empty when the colliders are spread too thin for a dense grid.
    i32 gridX = 0;
    /// The dense grid's first row, in cells.
    i32 gridY = 0;
    /// How many columns the dense grid has.
    i32 gridWidth = 0;
    /// How many rows the dense grid has.
    i32 gridHeight = 0;
    /// Where each cell's entries start in `cells`, one more than the cells.
    std::vector<u32> cellStart;
    /// Scratch memory: each box's cell range and the dense grid's counts.
    std::vector<std::array<i32, 4>> boxCells;
};

/// The name every scene's Schedule gives collisionSystem(), in PostUpdate after the transforms.
inline constexpr std::string_view kCollisionSystemName = "teserra.collisions";

/// Finds the overlapping pairs of entities with a Collider and a GlobalTransform whose layers collide
/// (layersCollide()) with a uniform grid (CollisionSettings), and sends CollisionStarted for new pairs and
/// CollisionEnded for pairs that ended. Boxes that only touch do not overlap. Reads Collider, GlobalTransform
/// and CollisionSettings; writes the CollisionState resource; sends both events. Does not allocate once warm.
void collisionSystem(ecs::SystemContext& context);

/// The entities whose colliders overlapped `box` (on the XY plane) at the last collision update and whose
/// layer meets `mask`, appended to `out` once each, in no particular order. Uses the update's grid.
void queryBox(const CollisionState& state, const Aabb& box, u32 mask, std::vector<ecs::Entity>& out);

/// Like queryBox() for the circle of `radius` around `center`: colliders whose box comes closer than
/// `radius`.
void queryRadius(const CollisionState& state, Vec2 center, f32 radius, u32 mask,
                 std::vector<ecs::Entity>& out);

/// Where a collider stops a point that moves.
struct ColliderHit {
    /// The entity whose collider the point enters.
    ecs::Entity entity{};
    /// How far the point moves before it enters, in world units along the move.
    f32 distance = 0.0F;
    /// The normal of the face it enters through: out of the box, of length 1.
    Vec2 normal{0.0F};
};

/// The first collider of the last collision update, with a layer that meets `mask`, that a point moving
/// from `from` by `delta` enters on the XY plane; nothing if it enters none. A collider the point starts
/// inside does not count, so a point can leave one, and a point that only slides along a face or grazes a
/// corner does not enter. Uses the update's grid. Does not allocate.
[[nodiscard]] std::optional<ColliderHit> castColliders(const CollisionState& state, Vec2 from, Vec2 delta,
                                                       u32 mask);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Collider, "Collider");
TESERRA_COMPONENT(teserra::scene::CollisionSettings, "CollisionSettings");

template <>
struct teserra::ecs::ComponentFields<teserra::scene::Collider> {
    static constexpr std::array<FieldDescriptor, 4> kFields{{
        {.name = "size", .offset = offsetof(teserra::scene::Collider, size), .type = FieldType::Vec2},
        {.name = "offset", .offset = offsetof(teserra::scene::Collider, offset), .type = FieldType::Vec2},
        {.name = "layer", .offset = offsetof(teserra::scene::Collider, layer), .type = FieldType::U32},
        {.name = "mask", .offset = offsetof(teserra::scene::Collider, mask), .type = FieldType::U32},
    }};
};

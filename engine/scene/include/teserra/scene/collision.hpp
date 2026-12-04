#pragma once

// Simple collision for 2D games, without a physics engine (docs/architecture/ecs.md#collision): axis-aligned
// boxes that move against solid tiles without tunneling, and overlap events between entities.
//
//   const MoveResult result = moveAgainstTiles(query, ground, [&](TileId t) { return tileset.isSolid(t); },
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
#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>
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
    Vec2 size{1.0F};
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

/// How far a box moved, and whether a solid tile stopped it on an axis.
struct MoveResult {
    Vec2 moved{0.0F};
    bool hitX = false;
    bool hitY = false;
};

/// Moves `box` by `delta` against the tiles of `layer` for which isSolid(TileId) is true: first along x,
/// then along y. Each axis sweeps the whole path, so no speed tunnels through a tile; the box stops flush
/// against the first solid tile ahead. Tiles the box already overlaps do not block it, so a box that starts
/// inside a wall can leave. The map must not be rotated. Does not allocate.
template <typename IsSolid>
[[nodiscard]] MoveResult moveAgainstTiles(const TilemapQuery& query, const TilemapLayer& layer,
                                          IsSolid&& isSolid, Aabb box, Vec2 delta) {
    MoveResult result;
    const auto sweep = [&](int axis, f32 amount) -> f32 {
        if (amount == 0.0F) {
            return 0.0F;
        }
        Aabb swept = box;
        if (amount > 0.0F) {
            swept.max[axis] += amount;
        } else {
            swept.min[axis] += amount;
        }
        f32 allowed = amount;
        query.tilesOverlapping(layer, swept, [&](IVec2 coord, TileId tile) {
            if (!isSolid(tile)) {
                return;
            }
            const Aabb bounds = query.tileBounds(coord);
            if (amount > 0.0F && bounds.min[axis] >= box.max[axis] - 1e-4F) {
                allowed = std::min(allowed, std::max(0.0F, bounds.min[axis] - box.max[axis]));
            } else if (amount < 0.0F && bounds.max[axis] <= box.min[axis] + 1e-4F) {
                allowed = std::max(allowed, std::min(0.0F, bounds.max[axis] - box.min[axis]));
            }
        });
        box.min[axis] += allowed;
        box.max[axis] += allowed;
        return allowed;
    };
    result.moved.x = sweep(0, delta.x);
    result.hitX = result.moved.x != delta.x;
    result.moved.y = sweep(1, delta.y);
    result.hitY = result.moved.y != delta.y;
    return result;
}

/// The shortest way to move `box` so that it overlaps no tile of `layer` for which isSolid(TileId) is true,
/// no longer than `reach`: {0, 0} for a box that is free, and nothing if there is no such way. For tiles that
/// appear over something (a door that closes, a wall raised at runtime), which moveAgainstTiles() lets a box
/// leave but never pushes it out of. The map must not be rotated. Does not allocate.
template <typename IsSolid>
[[nodiscard]] std::optional<Vec2> pushOutOfTiles(const TilemapQuery& query, const TilemapLayer& layer,
                                                 IsSolid&& isSolid, const Aabb& box, f32 reach) {
    const auto clear = [&](Vec2 by) {
        const Aabb moved{box.min + Vec3{by, 0.0F}, box.max + Vec3{by, 0.0F}};
        return !query.anyOverlapping(layer, moved, isSolid);
    };
    if (clear(Vec2{0.0F})) {
        return Vec2{0.0F};
    }
    // On each axis the shortest way out is not to move, or to come to rest just past an edge of a tile in
    // reach, so only those are tried, in every pair.
    const Vec3 grow{reach, reach, 0.0F};
    const auto [first, last] = query.tileRange({box.min - grow, box.max + grow});
    constexpr f32 kSkin = 1e-4F;
    const auto offsets = [&](int axis) { return 1 + (2 * (last[axis] - first[axis] + 1)); };
    const auto offset = [&](int axis, i32 index) -> f32 {
        if (index == 0) {
            return 0.0F;
        }
        IVec2 coord = first;
        coord[axis] += (index - 1) / 2;
        const Aabb tile = query.tileBounds(coord);
        return index % 2 == 1 ? tile.min[axis] - box.max[axis] - kSkin
                              : tile.max[axis] - box.min[axis] + kSkin;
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

/// Sent when the colliders of two entities start to overlap; `a` is the entity with the lower id.
struct CollisionStarted {
    ecs::Entity a{};
    ecs::Entity b{};

    /// The entity `self` collided with; nothing if `self` is neither of the two.
    [[nodiscard]] std::optional<ecs::Entity> other(ecs::Entity self) const noexcept {
        return self == a ? std::optional(b) : self == b ? std::optional(a) : std::nullopt;
    }
};

/// Sent when the colliders of two entities stop overlapping, or one of them lost its collider or died.
struct CollisionEnded {
    ecs::Entity a{};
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
    struct Box {
        ecs::Entity entity{};
        Aabb bounds{};
        u32 layer = 1;
        u32 mask = ~0U;
    };
    /// A collider in a grid cell: the cell's key and the collider's index in `boxes`.
    struct CellEntry {
        u64 cell = 0;
        u32 box = 0;
    };
    std::vector<std::pair<ecs::Entity, ecs::Entity>> overlapping;
    std::vector<std::pair<ecs::Entity, ecs::Entity>> previous;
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
    i32 gridY = 0;
    i32 gridWidth = 0;
    i32 gridHeight = 0;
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

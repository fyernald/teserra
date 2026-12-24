#include <teserra/scene/physics.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/component_pool.hpp>
#include <teserra/physics/character.hpp>
#include <teserra/scene/character_controller.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/step_motion.hpp>
#include <teserra/scene/tile_outlines.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>
#if TESERRA_HAS_RENDERER
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/tileset.hpp>
#endif

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

namespace teserra::scene {

using physics::BodyHandle;
using physics::BodySettings;
using physics::BodyType;
using physics::Rotation;
using physics::ShapeHandle;

namespace {

// ---- placements in the plane -----------------------------------------------------------------------------

// What a matrix does in the XY plane: the images of the axes and of the origin.
struct Placement {
    Vec2 x{1.0F, 0.0F};
    Vec2 y{0.0F, 1.0F};
    Vec2 origin{0.0F};

    friend bool operator==(const Placement&, const Placement&) = default;
};

Vec2 turn(const Placement& by, Vec2 v) noexcept {
    return by.x * v.x + by.y * v.y;
}

Vec2 place(const Placement& by, Vec2 point) noexcept {
    return by.origin + turn(by, point);
}

Placement operator*(const Placement& outer, const Placement& inner) noexcept {
    return {.x = turn(outer, inner.x), .y = turn(outer, inner.y), .origin = place(outer, inner.origin)};
}

f32 determinant(const Placement& p) noexcept {
    return (p.x.x * p.y.y) - (p.x.y * p.y.x);
}

f32 lengthOf(Vec2 v) noexcept {
    return std::sqrt((v.x * v.x) + (v.y * v.y));
}

// The rotation that points +X along `v`; none for a zero one.
Rotation toward(Vec2 v) noexcept {
    const f32 length = lengthOf(v);
    return length > 0.0F ? Rotation{.cos = v.x / length, .sin = v.y / length} : Rotation{};
}

Rotation inverse(Rotation r) noexcept {
    return {.cos = r.cos, .sin = -r.sin};
}

Rotation operator*(Rotation a, Rotation b) noexcept {
    return toward({(a.cos * b.cos) - (a.sin * b.sin), (a.sin * b.cos) + (a.cos * b.sin)});
}

Placement turned(Rotation r, Vec2 origin = Vec2{0.0F}) noexcept {
    return {.x = {r.cos, r.sin}, .y = {-r.sin, r.cos}, .origin = origin};
}

Placement scaled(const Vec3& scale) noexcept {
    return {.x = {scale.x, 0.0F}, .y = {0.0F, scale.y}};
}

// The turn around Z of a quaternion, without the angle: std::atan2 and std::sin differ between platforms.
Rotation rotationOf(const Quat& q) noexcept {
    return toward({1.0F - (2.0F * ((q.y * q.y) + (q.z * q.z))), 2.0F * ((q.w * q.z) + (q.x * q.y))});
}

// The quaternion around Z of a rotation, by the half-angle formulas; the larger part comes from the root.
Quat quaternionOf(Rotation r) noexcept {
    if (r.cos >= 0.0F) {
        const f32 w = std::sqrt((1.0F + r.cos) * 0.5F);
        return {w, 0.0F, 0.0F, r.sin / (2.0F * w)};
    }
    const f32 z = std::copysign(std::sqrt((1.0F - r.cos) * 0.5F), r.sin);
    return {r.sin / (2.0F * z), 0.0F, 0.0F, z};
}

Placement placementOf(const Transform& transform) noexcept {
    return turned(rotationOf(transform.rotation), transform.position2D()) * scaled(transform.scale);
}

// Equal but for the rounding that a turning parent brings into it.
bool nearlyEqual(const Placement& a, const Placement& b) noexcept {
    const auto near = [](f32 x, f32 y) {
        return std::abs(x - y) <= 1e-5F * std::max({1.0F, std::abs(x), std::abs(y)});
    };
    return near(a.x.x, b.x.x) && near(a.x.y, b.x.y) && near(a.y.x, b.y.x) && near(a.y.y, b.y.y) &&
           near(a.origin.x, b.origin.x) && near(a.origin.y, b.origin.y);
}

// ---- shapes ----------------------------------------------------------------------------------------------

// The solver's shape of `collider` on an entity that is at `entity` in the space of the body.
physics::Shape shapeOf(const Collider2D& collider, const Placement& entity) {
    const Placement at = entity * turned(Rotation::fromAngle(collider.angle), collider.offset);
    const f32 scaleX = lengthOf(at.x);
    const f32 scaleY = lengthOf(at.y);
    const Vec2 size{collider.size.x * scaleX, collider.size.y * scaleY};
    switch (collider.shape) {
        case ColliderShape::Box: {
            // A scaled parent turns the box of a turned child into a parallelogram.
            if (std::abs((at.x.x * at.y.x) + (at.x.y * at.y.y)) > 1e-4F * scaleX * scaleY) {
                const Vec2 half = collider.size * 0.5F;
                return physics::Polygon{.points = {place(at, -half), place(at, {half.x, -half.y}),
                                                   place(at, half), place(at, {-half.x, half.y})}};
            }
            return physics::Box{.size = size, .center = at.origin, .angle = toward(at.x).angle()};
        }
        case ColliderShape::Circle:
            return physics::Circle{.center = at.origin, .radius = std::max(size.x, size.y) * 0.5F};
        case ColliderShape::Capsule: {
            const bool upright = size.y >= size.x;
            const Rotation along = toward(upright ? at.y : at.x);
            const Vec2 end = Vec2{along.cos, along.sin} * (std::abs(size.y - size.x) * 0.5F);
            return physics::Capsule{
                .a = at.origin - end, .b = at.origin + end, .radius = std::min(size.x, size.y) * 0.5F};
        }
        case ColliderShape::Polygon:
        case ColliderShape::Chain:
            break;
    }
    std::vector<Vec2> points;
    points.reserve(collider.points.size());
    for (const Vec2 point : collider.points) {
        points.push_back(place(at, point));
    }
    if (collider.shape == ColliderShape::Polygon) {
        return physics::Polygon{.points = std::move(points)};
    }
    if (determinant(at) < 0.0F) {
        std::ranges::reverse(points); // mirrored: the solid side stays the same one
    }
    return physics::Chain{.points = std::move(points), .closed = collider.closed};
}

physics::ShapeDef materialOf(const Collider2D& collider) noexcept {
    return {.density = collider.density,
            .friction = collider.friction,
            .restitution = collider.restitution,
            .layer = collider.layer,
            .mask = collider.mask,
            .sensor = collider.sensor,
            .reportHits = collider.reportHits};
}

BodySettings settingsOf(const RigidBody2D* rigid) noexcept {
    if (rigid == nullptr) {
        return {.type = BodyType::Static};
    }
    return {.type = rigid->type,
            .linearDamping = std::max(rigid->linearDamping, 0.0F),
            .angularDamping = std::max(rigid->angularDamping, 0.0F),
            .gravityScale = rigid->gravityScale,
            .fixedRotation = rigid->fixedRotation,
            .bullet = rigid->bullet,
            .canSleep = rigid->canSleep};
}

u64 toUser(ecs::Entity entity) noexcept {
    return (u64{entity.generation()} << 32U) | entity.index();
}

ecs::Entity toEntity(u64 user) noexcept {
    return {static_cast<u32>(user), static_cast<u32>(user >> 32U)};
}

// ---- what the system knows of an entity ------------------------------------------------------------------

// The world has no list of what changed, so each step compares the components with these copies.

struct BodyRecord {
    BodyHandle body;
    // Of a character: what it stands on, and whether the log has what is wrong with it.
    BodyHandle ground;
    bool badCharacter = false;
    BodySettings settings;
    // As the system last saw or wrote them.
    Transform transform;
    Placement parent;
    Vec2 linearVelocity{0.0F};
    f32 angularVelocity = 0.0F;
    // The entity in the space of its body: its scale, as the solver's bodies have none.
    Placement scale;
    // Whether it has a StepMotion2D, or gets one when it moves.
    bool interpolate = false;
    u64 seen = 0; // the last step that found the components
};

struct ShapeRecord {
    BodyHandle body;
    ShapeHandle shape; // null when the collider makes none
    Collider2D collider;
    Placement placement;
    u64 seen = 0;
};

// The ground of one chunk of a tilemap.
struct ChunkGround {
    IVec2 coord{0};
    u64 revision = 0;
    // Of the tiles near its edge, which the ground of its neighbours depends on.
    u64 rim = 0;
    std::vector<ShapeHandle> lines{};
};

struct TilemapRecord {
    BodyHandle body;
    TilemapCollider2D collider;
    Placement placement;
    Vec2 tileSize{0.0F};
    // Of the tileset that the collisions are from; 0 for the component's own.
    u64 tileset = 0;
    u64 revision = 0;
    std::vector<ChunkGround> chunks{}; // in the order of before()
    u64 seen = 0;
};

// The order in which chunks get their ground: that of the layer's map depends on the platform.
bool before(IVec2 a, IVec2 b) noexcept {
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

// A hash of the tiles up to 2 away from the edge of the chunk (tileOutlines()).
u64 rimOf(const TilemapChunk& chunk) noexcept {
    u64 hash = 14695981039346656037ULL;
    for (i32 y = 0; y < kTilemapChunkSize; ++y) {
        const bool wholeRow = y < 2 || y >= kTilemapChunkSize - 2;
        for (i32 x = 0; x < kTilemapChunkSize; x += (wholeRow || x != 1 ? 1 : kTilemapChunkSize - 3)) {
            hash ^= chunk.tiles[(static_cast<usize>(y) * kTilemapChunkSize) + static_cast<usize>(x)];
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

struct JointRecord {
    physics::JointHandle joint; // null when the numbers make none
    physics::JointDef def;
    u64 seen = 0;
};

// The body that an entity is part of.
struct Mount {
    const BodyRecord* body = nullptr;
    // The body is disabled, and what is on it with it.
    bool disabled = false;
    // The entity in the space of the body, and how it is turned there.
    Placement placement;
    Rotation turn{};
};

// Two entities whose colliders touch, as their numbers, the lower one first.
struct Pair {
    u64 a = 0;
    u64 b = 0;

    friend auto operator<=>(const Pair&, const Pair&) = default;
};

Pair pairOf(u64 a, u64 b) noexcept {
    return a < b ? Pair{.a = a, .b = b} : Pair{.a = b, .b = a};
}

struct Touch {
    Pair pair;
    // How many of their shapes touch: each line of a chain is one, and two sensors report each other.
    i32 count = 0;
    // Whether CollisionStarted was sent.
    bool started = false;
};

struct TouchChange {
    Pair pair;
    i32 by = 0;
};

// Whether a game moved, turned or scaled the entity since `seen`; Z only orders the drawing.
bool sameInPlane(const Transform& a, const Transform& b) noexcept {
    return a.position2D() == b.position2D() && a.rotation == b.rotation && a.scale2D() == b.scale2D();
}

} // namespace

// ---- the resource ----------------------------------------------------------------------------------------

struct PhysicsWorld2D::State {
    Vec2 gravity{0.0F, -9.81F};
    std::unique_ptr<physics::World2D> world; // null until there is something to simulate
    JobSystem* jobs = nullptr;               // that `world` was made with
    bool failed = false;                     // the solver has no room for another world
    ecs::ComponentPool<BodyRecord> bodies;
    ecs::ComponentPool<ShapeRecord> shapes;
    ecs::ComponentPool<TilemapRecord> tilemaps;
    ecs::ComponentPool<JointRecord> joints;
    u64 step = 0;

    // A body that moved and has a parent, written after the bodies above it.
    struct ChildMove {
        u32 depth = 0;
        usize move = 0;
    };
    std::vector<ChildMove> childMoves;

    // The pairs that touch, in order, and the changes of the last step.
    std::vector<Touch> touches;
    std::vector<Touch> nextTouches;
    std::vector<TouchChange> touchChanges;
    std::vector<CollisionHit> hits;
    // The world was made again: what still touches begins again, without another CollisionStarted.
    bool recount = false;

    void clear();
    void syncBody(ecs::SystemContext& context, ecs::Entity entity, const Transform& transform,
                  const RigidBody2D* rigid);
    // Finds out where the characters go in the step of `seconds`.
    void moveCharacters(ecs::SystemContext& context, f32 seconds);
    // Up to the nearest body of this step: of a RigidBody2D, or with `orGround` also of a Collider2D alone.
    Mount mountOf(ecs::SystemContext& context, ecs::Entity entity, bool orGround);
    // The body that the shapes of `entity` are on, with the place there: that of an ancestor, or else a
    // static one of its own. Nothing while the body is disabled.
    std::optional<Mount> mountShapes(ecs::SystemContext& context, ecs::Entity entity);
    void syncShape(ecs::SystemContext& context, ecs::Entity entity, const Collider2D& collider);
    void syncTilemap(ecs::SystemContext& context, ecs::Entity entity, const TilemapCollider2D& collider,
                     const Tilemap& tilemap);
    void removeLines(ChunkGround& chunk);
    void syncJoint(ecs::SystemContext& context, ecs::Entity entity, const Joint2D& joint);
    // Removes the bodies, shapes and joints of the entities for which `gone(entity, seen)` is true.
    template <typename Predicate>
    void removeIf(Predicate&& gone);
    void sync(ecs::SystemContext& context);
    void writeMove(ecs::SystemContext& context, const physics::BodyMove& move, const Placement* parent);
    void writeMoves(ecs::SystemContext& context);
    void sendTouches(ecs::SystemContext& context);
    void sendHits(ecs::SystemContext& context);
    void sendBroken(ecs::SystemContext& context);
};

namespace {

// Where the parent of `entity` is in the world, from the Transforms: the GlobalTransforms are those of the
// last frame. Nothing when an ancestor is gone: the transform system destroys the entity this frame.
std::optional<Placement> parentPlacement(ecs::SystemContext& context, ecs::Entity entity) {
    Placement result;
    const Parent* link = context.tryGet<const Parent>(entity);
    for (u32 depth = 0; link != nullptr && depth < kMaxHierarchyDepth; ++depth) {
        if (!context.isAlive(link->entity)) {
            return std::nullopt;
        }
        if (const Transform* transform = context.tryGet<const Transform>(link->entity)) {
            result = placementOf(*transform) * result;
        }
        link = context.tryGet<const Parent>(link->entity);
    }
    return result;
}

u32 depthOf(ecs::SystemContext& context, ecs::Entity entity) {
    u32 depth = 0;
    const Parent* link = context.tryGet<const Parent>(entity);
    while (link != nullptr && depth < kMaxHierarchyDepth) {
        ++depth;
        link = context.tryGet<const Parent>(link->entity);
    }
    return depth;
}

// A mirrored parent turns its children the other way round.
Rotation throughParent(const Placement& parent, Rotation local) noexcept {
    return toward(parent.x) * (determinant(parent) < 0.0F ? inverse(local) : local);
}

} // namespace

void PhysicsWorld2D::State::clear() {
    for (usize index = joints.size(); index-- > 0;) {
        joints.remove(joints.entities()[index]);
    }
    for (usize index = tilemaps.size(); index-- > 0;) {
        tilemaps.remove(tilemaps.entities()[index]);
    }
    for (usize index = shapes.size(); index-- > 0;) {
        shapes.remove(shapes.entities()[index]);
    }
    for (usize index = bodies.size(); index-- > 0;) {
        bodies.remove(bodies.entities()[index]);
    }
    world.reset();
    failed = false;
}

void PhysicsWorld2D::State::syncBody(ecs::SystemContext& context, ecs::Entity entity,
                                     const Transform& transform, const RigidBody2D* rigid) {
    const std::optional<Placement> above = parentPlacement(context, entity);
    if (!above) {
        return;
    }
    const Placement& parent = *above;
    const BodySettings settings = settingsOf(rigid);
    const Vec2 linearVelocity = rigid != nullptr ? rigid->linearVelocity : Vec2{0.0F};
    const f32 angularVelocity = rigid != nullptr ? rigid->angularVelocity : 0.0F;

    BodyRecord* record = bodies.tryGet(entity);
    if (record != nullptr && record->settings.type != settings.type) {
        // Another kind of body takes other shapes: syncShape() makes them again on the new one.
        world->destroyBody(record->body);
        record->body = {};
    }
    const bool isNew = record == nullptr || record->body.isNull();
    if (record == nullptr) {
        record = &bodies.add(entity);
    }
    const bool moved = isNew || record->parent != parent || !sameInPlane(record->transform, transform);
    if (moved) {
        const Vec2 position = place(parent, transform.position2D());
        const Rotation rotation = throughParent(parent, rotationOf(transform.rotation));
        const bool inPlace = parent == Placement{};
        record->scale =
            inPlace ? scaled(transform.scale) : turned(inverse(rotation)) * parent * placementOf(transform);
        record->scale.origin = Vec2{0.0F};
        if (isNew) {
            record->body = world->createBody({.settings = settings,
                                              .position = position,
                                              .rotation = rotation,
                                              .linearVelocity = linearVelocity,
                                              .angularVelocity = angularVelocity,
                                              .user = toUser(entity)});
        } else {
            world->setTransform(record->body, position, rotation);
        }
        record->transform = transform;
        record->parent = parent;
    }
    if (!isNew) {
        if (record->settings != settings) {
            world->setSettings(record->body, settings);
        }
        if (record->linearVelocity != linearVelocity) {
            world->setLinearVelocity(record->body, linearVelocity);
        }
        if (record->angularVelocity != angularVelocity) {
            world->setAngularVelocity(record->body, angularVelocity);
        }
    }
    const bool interpolate = rigid != nullptr && rigid->interpolate;
    if (record->interpolate && !interpolate && context.has<StepMotion2D>(entity)) {
        context.commands().remove<StepMotion2D>(entity);
    }
    record->interpolate = interpolate;
    record->settings = settings;
    record->linearVelocity = linearVelocity;
    record->angularVelocity = angularVelocity;
    record->seen = step;
}

Mount PhysicsWorld2D::State::mountOf(ecs::SystemContext& context, ecs::Entity entity, bool orGround) {
    // With the way there as its place on the body.
    Mount mount;
    ecs::Entity at = entity;
    for (u32 depth = 0; depth < kMaxHierarchyDepth; ++depth) {
        const bool rigid = context.has<RigidBody2D>(at);
        if (rigid || orGround) {
            const BodyRecord* body = bodies.tryGet(at);
            if (body != nullptr && body->seen == step) {
                mount.body = body;
                mount.placement = body->scale * mount.placement;
                mount.turn = determinant(body->scale) < 0.0F ? inverse(mount.turn) : mount.turn;
                break;
            }
            if (rigid) {
                mount.disabled = true;
                break;
            }
        }
        const Parent* link = context.tryGet<const Parent>(at);
        if (link == nullptr) {
            break;
        }
        if (const Transform* transform = context.tryGet<const Transform>(at)) {
            const Placement local = placementOf(*transform);
            mount.placement = local * mount.placement;
            mount.turn = rotationOf(transform->rotation) *
                         (determinant(local) < 0.0F ? inverse(mount.turn) : mount.turn);
        }
        at = link->entity;
    }
    return mount;
}

std::optional<Mount> PhysicsWorld2D::State::mountShapes(ecs::SystemContext& context, ecs::Entity entity) {
    Mount mount = mountOf(context, entity, false);
    if (mount.disabled) {
        return std::nullopt;
    }
    if (mount.body == nullptr) {
        syncBody(context, entity, *context.tryGet<const Transform>(entity), nullptr);
        const BodyRecord* own = bodies.tryGet(entity);
        if (own == nullptr || own->seen != step) {
            return std::nullopt; // an ancestor is gone
        }
        mount = {.body = own, .placement = own->scale};
    }
    return mount;
}

void PhysicsWorld2D::State::syncShape(ecs::SystemContext& context, ecs::Entity entity,
                                      const Collider2D& collider) {
    const std::optional<Mount> mount = mountShapes(context, entity);
    if (!mount) {
        return;
    }
    const Placement& placement = mount->placement;
    const BodyRecord* owner = mount->body;

    ShapeRecord* record = shapes.tryGet(entity);
    if (record != nullptr && record->body == owner->body && record->collider == collider &&
        nearlyEqual(record->placement, placement)) {
        record->seen = step;
        return;
    }
    if (record == nullptr) {
        record = &shapes.add(entity);
    } else if (world->contains(record->shape)) {
        world->removeShape(record->shape);
    }
    *record = {.body = owner->body, .shape = {}, .collider = collider, .placement = placement, .seen = step};
    physics::ShapeDef def = materialOf(collider);
    def.user = toUser(entity);
    const Result<ShapeHandle> shape = world->addShape(owner->body, shapeOf(collider, placement), def);
    if (shape) {
        record->shape = *shape;
    } else {
        // Once: the record keeps it from being tried again until something changes.
        TESERRA_LOG_WARN(LogCategory::Scene, "The Collider2D of entity {} has no shape: {}", entity,
                         shape.error());
    }
}

void PhysicsWorld2D::State::removeLines(ChunkGround& chunk) {
    for (const ShapeHandle line : chunk.lines) {
        if (world->contains(line)) {
            world->removeShape(line);
        }
    }
    chunk.lines.clear();
}

void PhysicsWorld2D::State::syncTilemap(ecs::SystemContext& context, ecs::Entity entity,
                                        const TilemapCollider2D& collider, const Tilemap& tilemap) {
    const std::optional<Mount> mount = mountShapes(context, entity);
    if (!mount) {
        return;
    }
    u64 tileset = 0;
    std::function<TileCollision(TileId)> collides = [&collider](TileId tile) {
        const usize index = tileIndex(tile);
        return index <= collider.tiles.size() ? collider.tiles[index - 1] : TileCollision{};
    };
#if TESERRA_HAS_RENDERER
    if (const auto* renderer = context.tryGet<const TilemapRenderer>(entity);
        collider.tiles.empty() && renderer != nullptr && renderer->tileset.isReady()) {
        tileset = renderer->tileset.id().value ^ (u64{renderer->tileset.version()} * 0x9E3779B97F4A7C15ULL);
        collides = [&tiles = renderer->tileset.get()](TileId tile) { return tiles.collision(tile); };
    }
#endif
    const TilemapLayer* layer = nullptr;
    if (!tilemap.layers.empty()) {
        layer = collider.tileLayer.empty() ? tilemap.layers.data() : tilemap.findLayer(collider.tileLayer);
    }
    const u64 revision = layer != nullptr ? layer->revision() : 0;

    TilemapRecord* record = tilemaps.tryGet(entity);
    const bool same = record != nullptr && record->body == mount->body->body &&
                      record->collider == collider && nearlyEqual(record->placement, mount->placement) &&
                      record->tileSize == tilemap.tileSize && record->tileset == tileset;
    if (same && record->revision == revision) {
        record->seen = step;
        return;
    }
    if (record == nullptr) {
        record = &tilemaps.add(entity);
    }
    if (!same) {
        for (ChunkGround& chunk : record->chunks) {
            removeLines(chunk);
        }
        *record = {.body = mount->body->body,
                   .collider = collider,
                   .placement = mount->placement,
                   .tileSize = tilemap.tileSize,
                   .tileset = tileset};
    }
    record->revision = revision;
    record->seen = step;

    std::string_view problem;
    if (layer == nullptr) {
        problem = "the Tilemap has no such layer";
    } else if (tilemap.grid.orientation != TileOrientation::Orthogonal) {
        problem = "only an orthogonal Tilemap can be ground";
    } else if (mount->body->settings.type == BodyType::Dynamic) {
        problem = "a dynamic body cannot be made of tiles";
    }
    if (!problem.empty()) {
        // Once, like a bad shape.
        TESERRA_LOG_WARN(LogCategory::Scene, "The TilemapCollider2D of entity {} has no ground: {}", entity,
                         problem);
        return;
    }

    // The chunks that changed, with the neighbours of those that changed near their edge.
    std::vector<IVec2> changed;
    const auto withNeighbours = [&](IVec2 coord) {
        for (i32 y = -1; y <= 1; ++y) {
            for (i32 x = -1; x <= 1; ++x) {
                changed.push_back(coord + IVec2{x, y});
            }
        }
    };
    const auto groundOf = [&](IVec2 coord) {
        return std::ranges::lower_bound(record->chunks, coord, before, &ChunkGround::coord);
    };
    for (const ChunkGround& ground : record->chunks) {
        if (layer->chunk(ground.coord) == nullptr) {
            withNeighbours(ground.coord); // another layer took its place
        }
    }
    layer->forEachChunk([&](IVec2 coord, const TilemapChunk& chunk) {
        const auto ground = groundOf(coord);
        const bool known = ground != record->chunks.end() && ground->coord == coord;
        if (known && ground->revision == chunk.revision) {
            return;
        }
        if (known && ground->rim == rimOf(chunk)) {
            changed.push_back(coord);
        } else {
            withNeighbours(coord);
        }
    });
    std::ranges::sort(changed, before);
    changed.erase(std::ranges::unique(changed).begin(), changed.end());

    const physics::ShapeDef material{.friction = collider.friction,
                                     .restitution = collider.restitution,
                                     .layer = collider.layer,
                                     .mask = collider.mask,
                                     .user = toUser(entity)};
    const bool mirrored = determinant(mount->placement) < 0.0F;
    const auto onBody = [&](Vec2 tiles) { return place(mount->placement, tiles * tilemap.tileSize); };
    std::vector<TileOutlineLine> outlines;
    for (const IVec2 coord : changed) {
        auto ground = groundOf(coord);
        const bool known = ground != record->chunks.end() && ground->coord == coord;
        const TilemapChunk* chunk = layer->chunk(coord);
        if (known) {
            removeLines(*ground);
        }
        if (chunk == nullptr) {
            if (known) {
                record->chunks.erase(ground);
            }
            continue;
        }
        if (!known) {
            ground = record->chunks.insert(ground, ChunkGround{.coord = coord});
        }
        ground->revision = chunk->revision;
        ground->rim = rimOf(*chunk);

        outlines.clear();
        tileOutlines(*layer, coord, collides, outlines);
        for (const TileOutlineLine& outline : outlines) {
            physics::Chain chain{.points = {}, .closed = outline.closed};
            if (outline.before) {
                chain.before = onBody(*outline.before);
            }
            if (outline.after) {
                chain.after = onBody(*outline.after);
            }
            chain.points.reserve(outline.points.size());
            std::ranges::transform(outline.points, std::back_inserter(chain.points), onBody);
            if (mirrored) {
                std::ranges::reverse(chain.points); // the solid side stays the same one
                std::swap(chain.before, chain.after);
            }
            physics::ShapeDef def = material;
            def.oneWay = outline.oneWay;
            const Result<ShapeHandle> line = world->addShape(mount->body->body, chain, def);
            if (!line) {
                TESERRA_LOG_WARN(LogCategory::Scene,
                                 "The TilemapCollider2D of entity {} has no ground in chunk ({}, {}): {}",
                                 entity, coord.x, coord.y, line.error());
                break;
            }
            ground->lines.push_back(*line);
        }
    }
}

void PhysicsWorld2D::State::syncJoint(ecs::SystemContext& context, ecs::Entity entity, const Joint2D& joint) {
    const bool mouse = joint.type == physics::JointType::Mouse;
    if (joint.broken || (!mouse && !joint.other.isNull() && !context.isAlive(joint.other))) {
        return;
    }
    const Mount held = mountOf(context, entity, true);
    const Mount other = mouse || joint.other.isNull() ? Mount{} : mountOf(context, joint.other, true);
    if (held.body == nullptr || (other.body == nullptr && !mouse && !joint.other.isNull())) {
        return; // until both have a body
    }
    const physics::JointDef def{
        .type = joint.type,
        .a = other.body != nullptr ? other.body->body : BodyHandle{},
        .b = held.body->body,
        .anchorA = place(other.placement, joint.otherAnchor),
        .anchorB = place(held.placement, joint.anchor),
        .axis = turn(other.placement, joint.axis),
        .angle = joint.angle + other.turn.angle() - held.turn.angle(),
        .length = joint.length,
        .limited = joint.limited,
        .lower = joint.lower,
        .upper = joint.upper,
        .motor = joint.motor,
        .motorSpeed = joint.motorSpeed,
        .motorForce = joint.motorForce,
        .spring = joint.spring,
        .damping = joint.damping,
        .breakForce = joint.breakForce,
        .breakTorque = joint.breakTorque,
        .collide = joint.collide,
        .user = toUser(entity),
    };
    JointRecord* record = joints.tryGet(entity);
    if (record != nullptr && record->def == def) {
        record->seen = step;
        return;
    }
    if (record == nullptr) {
        record = &joints.add(entity);
    } else if (world->contains(record->joint)) {
        const bool same = record->def.type == def.type && record->def.a == def.a && record->def.b == def.b;
        if (same && world->setJoint(record->joint, def)) {
            record->def = def;
            record->seen = step;
            return;
        }
        world->removeJoint(record->joint);
    }
    const Result<physics::JointHandle> made =
        mouse || !joint.other.isNull()
            ? world->addJoint(def)
            : fail(ErrorCode::InvalidArgument, Module::Scene, "it has no other entity");
    *record = {.joint = made ? *made : physics::JointHandle{}, .def = def, .seen = step};
    if (!made) {
        // Once, like a bad shape.
        TESERRA_LOG_WARN(LogCategory::Scene, "The Joint2D of entity {} holds nothing: {}", entity,
                         made.error());
    }
}

template <typename Predicate>
void PhysicsWorld2D::State::removeIf(Predicate&& gone) {
    for (usize index = joints.size(); index-- > 0;) {
        const ecs::Entity entity = joints.entities()[index];
        const JointRecord& record = joints.components()[index];
        if (gone(entity, record.seen)) {
            if (world->contains(record.joint)) {
                world->removeJoint(record.joint);
            }
            joints.remove(entity);
        }
    }
    for (usize index = tilemaps.size(); index-- > 0;) {
        const ecs::Entity entity = tilemaps.entities()[index];
        if (gone(entity, tilemaps.components()[index].seen)) {
            for (ChunkGround& chunk : tilemaps.get(entity).chunks) {
                removeLines(chunk);
            }
            tilemaps.remove(entity);
        }
    }
    for (usize index = shapes.size(); index-- > 0;) {
        const ecs::Entity entity = shapes.entities()[index];
        const ShapeRecord& record = shapes.components()[index];
        if (gone(entity, record.seen)) {
            if (world->contains(record.shape)) {
                world->removeShape(record.shape);
            }
            shapes.remove(entity);
        }
    }
    for (usize index = bodies.size(); index-- > 0;) {
        const ecs::Entity entity = bodies.entities()[index];
        const BodyRecord& record = bodies.components()[index];
        if (gone(entity, record.seen)) {
            world->destroyBody(record.body);
            bodies.remove(entity);
        }
    }
}

void PhysicsWorld2D::State::sync(ecs::SystemContext& context) {
    TESERRA_PROFILE_SCOPE("Physics sync");
    ++step;
    // First, as a new entity may have the index of one that is gone.
    removeIf([&](ecs::Entity entity, u64 /*seen*/) { return !context.isAlive(entity); });
    for (const auto& [entity, transform, rigid] : context.view<const Transform, const RigidBody2D>()) {
        syncBody(context, entity, transform, &rigid);
    }
    for (const auto& [entity, transform, collider] : context.view<const Transform, const Collider2D>()) {
        syncShape(context, entity, collider);
    }
    for (const auto& [entity, transform, collider, tilemap] :
         context.view<const Transform, const TilemapCollider2D, const Tilemap>()) {
        syncTilemap(context, entity, collider, tilemap);
    }
    for (const auto& [entity, joint] : context.view<const Joint2D>()) {
        syncJoint(context, entity, joint);
    }
    // Then what is disabled or lost its components.
    for (usize index = 0; index < bodies.size(); ++index) {
        const ecs::Entity entity = bodies.entities()[index];
        const BodyRecord& record = bodies.components()[index];
        if (record.seen != step && record.interpolate && context.has<StepMotion2D>(entity)) {
            context.commands().remove<StepMotion2D>(entity);
        }
    }
    removeIf([&](ecs::Entity /*entity*/, u64 seen) { return seen != step; });
}

void PhysicsWorld2D::State::moveCharacters(ecs::SystemContext& context, f32 seconds) {
    for (const auto& [entity, character] : context.view<CharacterController2D>()) {
        BodyRecord* record = bodies.tryGet(entity);
        if (record == nullptr) {
            continue;
        }
        const Result<physics::CharacterResult> moved =
            physics::moveCharacter(*world, record->body,
                                   {.velocity = character.velocity,
                                    .grounded = character.grounded,
                                    .groundNormal = character.groundNormal,
                                    .ground = record->ground,
                                    .gravityScale = character.gravityScale,
                                    .maxSlope = character.maxSlope,
                                    .stepHeight = character.stepHeight,
                                    .pushForce = character.pushForce,
                                    .dropThrough = character.dropThrough},
                                   seconds);
        if (!moved) {
            if (!record->badCharacter) { // once
                TESERRA_LOG_WARN(LogCategory::Scene,
                                 "The CharacterController2D of entity {} does not move: {}", entity,
                                 moved.error());
                record->badCharacter = true;
            }
            continue;
        }
        record->badCharacter = false;
        record->ground = moved->ground;
        character.velocity = moved->velocity;
        character.grounded = moved->grounded;
        character.ceiling = moved->ceiling;
        character.groundNormal = moved->groundNormal;
        character.groundVelocity = moved->groundVelocity;
        character.ground = moved->grounded ? toEntity(moved->groundUser) : ecs::Entity{};
        character.wallNormal = moved->wallNormal;
    }
}

void PhysicsWorld2D::State::writeMove(ecs::SystemContext& context, const physics::BodyMove& move,
                                      const Placement* parent) {
    const ecs::Entity entity = toEntity(move.user);
    BodyRecord& record = bodies.get(entity);
    Vec2 position = move.position;
    Rotation rotation = move.rotation;
    if (parent != nullptr) {
        const f32 area = determinant(*parent);
        if (area == 0.0F) {
            return; // a parent scaled to nothing: there is no place under it
        }
        const Vec2 from = position - parent->origin;
        position = Vec2{(from.x * parent->y.y) - (from.y * parent->y.x),
                        (from.y * parent->x.x) - (from.x * parent->x.y)} /
                   area;
        rotation = inverse(toward(parent->x)) * rotation;
        rotation = area < 0.0F ? inverse(rotation) : rotation;
        record.parent = *parent;
    }
    Transform& transform = *context.tryGet<Transform>(entity);
    const Transform before = transform;
    transform.setPosition2D(position);
    transform.rotation = quaternionOf(rotation);
    record.transform = transform;
    if (record.interpolate) {
        const StepMotion2D motion{.fromPosition = before.position2D(),
                                  .fromRotation = before.rotation,
                                  .toPosition = position,
                                  .toRotation = transform.rotation};
        if (StepMotion2D* last = context.tryGet<StepMotion2D>(entity)) {
            *last = motion;
        } else {
            context.commands().add<StepMotion2D>(entity, motion);
        }
    }
    if (RigidBody2D* rigid = context.tryGet<RigidBody2D>(entity)) {
        rigid->linearVelocity = world->linearVelocity(record.body);
        rigid->angularVelocity = world->angularVelocity(record.body);
        record.linearVelocity = rigid->linearVelocity;
        record.angularVelocity = rigid->angularVelocity;
    }
}

void PhysicsWorld2D::State::writeMoves(ecs::SystemContext& context) {
    TESERRA_PROFILE_SCOPE("Physics write back");
    const std::span<const physics::BodyMove> moves = world->moves();
    childMoves.clear();
    for (usize index = 0; index < moves.size(); ++index) {
        if (const u32 depth = depthOf(context, toEntity(moves[index].user)); depth > 0) {
            childMoves.push_back({.depth = depth, .move = index});
        } else {
            writeMove(context, moves[index], nullptr);
        }
    }
    // A body under another one is written once that one is where it goes.
    std::ranges::stable_sort(childMoves, {}, &ChildMove::depth);
    for (const ChildMove& child : childMoves) {
        const physics::BodyMove& move = moves[child.move];
        if (const std::optional<Placement> parent = parentPlacement(context, toEntity(move.user))) {
            writeMove(context, move, &*parent);
        }
    }
}

void PhysicsWorld2D::State::sendTouches(ecs::SystemContext& context) {
    touchChanges.clear();
    for (const physics::ShapeContact& contact : world->begun()) {
        touchChanges.push_back({.pair = pairOf(contact.userA, contact.userB), .by = 1});
    }
    if (!recount) {
        for (const physics::ShapeContact& contact : world->ended()) {
            touchChanges.push_back({.pair = pairOf(contact.userA, contact.userB), .by = -1});
        }
    }
    if (touchChanges.empty() && !recount) {
        return;
    }
    std::ranges::sort(touchChanges, {}, &TouchChange::pair);

    // Both lists are in the order of the pairs: walk them together. A pair counts once, whatever began and
    // ended between its shapes within the step.
    nextTouches.clear();
    auto change = touchChanges.begin();
    auto old = touches.begin();
    while (change != touchChanges.end() || old != touches.end()) {
        Touch touch;
        if (change == touchChanges.end() || (old != touches.end() && old->pair <= change->pair)) {
            touch = *old++;
        } else {
            touch.pair = change->pair;
        }
        if (recount) {
            touch.count = 0;
        }
        for (; change != touchChanges.end() && change->pair == touch.pair; ++change) {
            touch.count += change->by;
        }
        const ecs::Entity a = toEntity(touch.pair.a);
        const ecs::Entity b = toEntity(touch.pair.b);
        if (touch.count > 0) {
            if (!touch.started) {
                context.sendEvent(CollisionStarted{.a = a, .b = b});
                touch.started = true;
            }
            nextTouches.push_back(touch);
        } else if (touch.started) {
            context.sendEvent(CollisionEnded{.a = a, .b = b});
        }
    }
    std::swap(touches, nextTouches);
    recount = false;
}

void PhysicsWorld2D::State::sendHits(ecs::SystemContext& context) {
    if (world->hits().empty()) {
        return;
    }
    hits.clear();
    for (const physics::ShapeHit& hit : world->hits()) {
        const Pair pair = pairOf(hit.userA, hit.userB);
        hits.push_back({.a = toEntity(pair.a),
                        .b = toEntity(pair.b),
                        .point = hit.point,
                        .normal = pair.a == hit.userA ? hit.normal : -hit.normal,
                        .speed = hit.speed});
    }
    const auto pairIn = [](const CollisionHit& hit) { return Pair{.a = toUser(hit.a), .b = toUser(hit.b)}; };
    // The hardest hit of each pair first; equal ones by place, so that the order is always the same.
    std::ranges::sort(hits, {}, [&](const CollisionHit& hit) {
        return std::tuple(pairIn(hit), -hit.speed, hit.point.x, hit.point.y);
    });
    for (usize index = 0; index < hits.size(); ++index) {
        if (index == 0 || pairIn(hits[index]) != pairIn(hits[index - 1])) {
            context.sendEvent(hits[index]);
        }
    }
}

void PhysicsWorld2D::State::sendBroken(ecs::SystemContext& context) {
    for (const physics::JointBreak& broken : world->broken()) {
        const ecs::Entity entity = toEntity(broken.user);
        Joint2D& joint = *context.tryGet<Joint2D>(entity);
        joint.broken = true;
        context.sendEvent(JointBroken{
            .entity = entity, .other = joint.other, .force = broken.force, .torque = broken.torque});
        joints.remove(entity);
    }
}

namespace {

PhysicsHit hitOf(const physics::CastHit& hit) noexcept {
    return {.entity = toEntity(hit.user), .point = hit.point, .normal = hit.normal, .distance = hit.distance};
}

std::optional<PhysicsHit> hitOf(const std::optional<physics::CastHit>& hit) noexcept {
    return hit ? std::optional(hitOf(*hit)) : std::nullopt;
}

} // namespace

PhysicsWorld2D::PhysicsWorld2D()
    : m_state(std::make_unique<State>()) {
}

PhysicsWorld2D::~PhysicsWorld2D() = default;
PhysicsWorld2D::PhysicsWorld2D(PhysicsWorld2D&& other) noexcept = default;
PhysicsWorld2D& PhysicsWorld2D::operator=(PhysicsWorld2D&& other) noexcept = default;

Vec2 PhysicsWorld2D::gravity() const noexcept {
    return m_state->gravity;
}

void PhysicsWorld2D::setGravity(Vec2 gravity) noexcept {
    if (m_state->world && m_state->gravity != gravity) {
        m_state->world->setGravity(gravity);
        for (const BodyRecord& record : m_state->bodies.components()) {
            m_state->world->setAwake(record.body, true);
        }
    }
    m_state->gravity = gravity;
}

physics::World2D* PhysicsWorld2D::world() noexcept {
    return m_state->world.get();
}

BodyHandle PhysicsWorld2D::body(ecs::Entity entity) const noexcept {
    const BodyRecord* record = std::as_const(m_state->bodies).tryGet(entity);
    return record != nullptr ? record->body : BodyHandle{};
}

physics::QueryFilter PhysicsWorld2D::filterOf(const PhysicsFilter& filter) const noexcept {
    physics::QueryFilter result{.mask = filter.mask, .sensors = filter.sensors};
    if (!filter.ignore.isNull()) {
        // The body it is part of: its own, or for the collider of a child the one its shape is on.
        result.ignore = body(filter.ignore);
        const ShapeRecord* shape = std::as_const(m_state->shapes).tryGet(filter.ignore);
        if (result.ignore.isNull() && shape != nullptr) {
            result.ignore = shape->body;
        }
    }
    return result;
}

std::optional<PhysicsHit> PhysicsWorld2D::raycast(Vec2 from, Vec2 delta, const PhysicsFilter& filter) const {
    return m_state->world ? hitOf(m_state->world->raycast(from, delta, filterOf(filter))) : std::nullopt;
}

void PhysicsWorld2D::raycastAll(Vec2 from, Vec2 delta, std::vector<PhysicsHit>& out,
                                const PhysicsFilter& filter) const {
    if (!m_state->world) {
        return;
    }
    // Kept, so that queries allocate nothing after the first ones; each thread has its own.
    thread_local std::vector<physics::CastHit> hits;
    hits.clear();
    m_state->world->raycastAll(from, delta, hits, filterOf(filter));
    for (const physics::CastHit& hit : hits) {
        out.push_back(hitOf(hit));
    }
}

std::optional<PhysicsHit> PhysicsWorld2D::shapeCast(const physics::ConvexShape& shape, Vec2 position,
                                                    Vec2 delta, const PhysicsFilter& filter) const {
    return m_state->world ? hitOf(m_state->world->shapeCast(shape, position, delta, filterOf(filter)))
                          : std::nullopt;
}

void PhysicsWorld2D::overlap(const physics::ConvexShape& shape, Vec2 position, std::vector<ecs::Entity>& out,
                             const PhysicsFilter& filter) const {
    if (!m_state->world) {
        return;
    }
    thread_local std::vector<physics::OverlapHit> hits;
    hits.clear();
    m_state->world->overlap(shape, position, hits, filterOf(filter));
    for (const physics::OverlapHit& hit : hits) {
        out.push_back(toEntity(hit.user)); // one shape each, in the order of the numbers
    }
}

void PhysicsWorld2D::clear() {
    m_state->clear();
    m_state->touches.clear();
    m_state->recount = false;
}

// ---- the system ------------------------------------------------------------------------------------------

void physicsSystem(ecs::SystemContext& context) {
    PhysicsWorld2D::State& state = *context.resource<PhysicsWorld2D>().m_state;
    if (state.world && state.jobs != context.jobs()) {
        // The solver's world keeps the job system it was made with, which may be gone.
        state.clear();
        state.recount = true;
    }
    if (!state.world) {
        const auto rigid = context.view<const RigidBody2D>();
        const auto colliders = context.view<const Collider2D>();
        const auto tilemaps = context.view<const TilemapCollider2D>();
        if (state.failed || (rigid.begin() == rigid.end() && colliders.begin() == colliders.end() &&
                             tilemaps.begin() == tilemaps.end())) {
            return;
        }
        Result<physics::World2D> world =
            physics::World2D::create({.gravity = state.gravity, .jobs = context.jobs()});
        if (!world) {
            TESERRA_LOG_ERROR(LogCategory::Scene, "The scene has no physics: {}", world.error());
            state.failed = true;
            return;
        }
        state.world = std::make_unique<physics::World2D>(std::move(*world));
        state.jobs = context.jobs();
    }
    state.sync(context);
    if (state.bodies.size() == 0 && state.touches.empty()) {
        return; // with the last body gone, one more step reports what it touched
    }
    // A body that this step does not move has arrived.
    for (auto [entity, motion] : context.view<StepMotion2D>()) {
        if (state.bodies.has(entity)) {
            motion.fromPosition = motion.toPosition;
            motion.fromRotation = motion.toRotation;
        }
    }
    const f32 seconds = context.resource<const Time>().fixedStepSeconds();
    state.moveCharacters(context, seconds);
    state.world->step(seconds);
    state.writeMoves(context);
    state.sendTouches(context);
    state.sendHits(context);
    state.sendBroken(context);
}

} // namespace teserra::scene

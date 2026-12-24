#pragma once

// Rigid bodies of a scene (docs/architecture/physics.md#in-a-scene): an entity with a Transform, a
// RigidBody2D and a Collider2D falls, collides and stacks. A Collider2D alone is ground.
//
//   const Entity ground = scene.spawn();
//   scene.add<Transform>(ground);
//   scene.add<Collider2D>(ground, Collider2D{.size = {40.0F, 1.0F}});
//
//   const Entity crate = scene.spawn();
//   scene.add<Transform>(crate, Transform{.position = {0.0F, 10.0F, 0.0F}});
//   scene.add<RigidBody2D>(crate);
//   scene.add<Collider2D>(crate);
//
// World units are meters: the solver is tuned for bodies between 0.1 and 10 of them.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/physics/world2d.hpp>

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// Makes an entity with a Transform a body: the physics system moves the Transform, in the XY plane. Setting
/// the Transform puts the body there at once, through whatever is between; to move it with collisions, set
/// `linearVelocity`. Its shapes are the Collider2D of the entity and those of its children (and theirs) that
/// have no RigidBody2D of their own.
struct RigidBody2D {
    /// What moves it: Dynamic for forces and collisions, Kinematic for its velocity only (lifts, doors),
    /// Static for nothing.
    physics::BodyType type = physics::BodyType::Dynamic;
    /// The velocity in the world, in meters per second. Each fixed step writes it; a game that sets it
    /// changes the body's.
    Vec2 linearVelocity{0.0F};
    /// The spin, in radians per second; written and set like linearVelocity.
    f32 angularVelocity = 0.0F;
    /// How fast the velocity fades, per second; 0 keeps it.
    f32 linearDamping = 0.0F;
    /// How fast the spin fades, per second; 0 keeps it.
    f32 angularDamping = 0.0F;
    /// Times the gravity of the scene: 0 floats, negative rises.
    f32 gravityScale = 1.0F;
    /// Never turns, whatever hits it: most characters.
    bool fixedRotation = false;
    /// Fast and small: also stopped by other moving bodies it would pass through within a step.
    bool bullet = false;
    /// Whether it may stop being simulated while it rests.
    bool canSleep = true;
    /// Drawn between the last two fixed steps (StepMotion2D), so it moves smoothly at any frame rate, up to a
    /// step behind its Transform. Off, it is drawn at its Transform, which only changes with each step.
    bool interpolate = true;
};

/// The form of a Collider2D.
enum class ColliderShape : u8 {
    /// A rectangle of Collider2D::size.
    Box,
    /// A circle; the larger side of `size` is its diameter.
    Circle,
    /// A rectangle of `size` whose short sides are half circles. Characters use it, as it does not catch on
    /// edges.
    Capsule,
    /// The convex outline around 3 to 8 `points`.
    Polygon,
    /// Lines through the `points`, for bodies that are not dynamic: ground without seams. They stop what
    /// comes from the right of their direction, so ground goes from right to left.
    Chain,
};

/// A shape of a body: of the entity's own RigidBody2D, or else of the nearest ancestor that has one. With
/// neither, the entity is ground: a static body. The scale of the entity applies to it, and so do turned and
/// moved children. Not to be confused with Collider, whose box only reports overlaps.
struct Collider2D {
    /// Its form.
    ColliderShape shape = ColliderShape::Box;
    /// The width and height of a box, a circle or a capsule.
    Vec2 size{1.0F};
    /// Where its center (the origin of `points`) is from the entity's position.
    Vec2 offset{0.0F};
    /// How it is turned around `offset`, in radians.
    f32 angle = 0.0F;
    /// The points of a polygon or a chain.
    std::vector<Vec2> points{};
    /// Whether the last point of a chain joins the first one.
    bool closed = false;
    /// In kilograms per square meter: the mass a dynamic body gets from it.
    f32 density = 1.0F;
    /// How much it holds what slides over it: 0 is ice, 1 is rubber.
    f32 friction = 0.6F;
    /// How much of the speed of a hit it gives back: 0 stays, 1 bounces as high as it fell.
    f32 restitution = 0.0F;
    /// The layers it is in. Two shapes collide only if each one's layer shares a bit with the other's mask.
    u32 layer = 1;
    /// The layers it collides with.
    u32 mask = ~0U;
    /// Only sends CollisionStarted and CollisionEnded for what overlaps it, and stops nothing: pick-ups and
    /// trigger areas. It weighs nothing, and something fast can pass it between two steps. Not for a chain.
    bool sensor = false;
    /// Whether its hard hits, at over 1 meter per second, send CollisionHit: for sounds and damage. One of
    /// the two colliders is enough; a chain has none of its own.
    bool reportHits = false;

    /// Whether every member is equal.
    friend bool operator==(const Collider2D&, const Collider2D&) = default;
};

/// Sent after a fixed step in which the Collider2D of two entities hit each other at over 1 meter per second,
/// when one of them has `reportHits`: once a step and pair, for its hardest hit. CollisionStarted says that
/// two touch, however gently; this says how hard.
struct CollisionHit {
    /// The entity with the lower id.
    ecs::Entity a{};
    /// The other entity.
    ecs::Entity b{};
    /// Where they hit, in the world.
    Vec2 point{0.0F};
    /// The direction of the hit, from `a` to `b`, of length 1.
    Vec2 normal{0.0F};
    /// How fast they came together, in meters per second.
    f32 speed = 0.0F;

    /// The entity `self` hit; nothing if `self` is neither of the two.
    [[nodiscard]] std::optional<ecs::Entity> other(ecs::Entity self) const noexcept {
        return self == a ? std::optional(b) : self == b ? std::optional(a) : std::nullopt;
    }
};

/// What a query of PhysicsWorld2D sees.
struct PhysicsFilter {
    /// The layers it looks at: the Collider2D whose `layer` shares a bit with it. One whose own mask is 0 is
    /// not found.
    u32 mask = ~0U;
    /// Whether it finds sensors too.
    bool sensors = false;
    /// The entity that asks: its body, with every collider of it, is not seen. Null for none.
    ecs::Entity ignore{};
};

/// The entity that a ray or a cast shape meets.
struct PhysicsHit {
    /// The entity with the Collider2D.
    ecs::Entity entity{};
    /// Where, in the world.
    Vec2 point{0.0F};
    /// The normal of the surface there, of length 1; 0 for a cast shape that starts in the collider.
    Vec2 normal{0.0F};
    /// How far the ray or the cast shape got, in meters.
    f32 distance = 0.0F;
};

/// The bodies of a scene: a resource of every scene's World. The solver's world is made with the first body,
/// so a scene without physics has none.
///
///     PhysicsWorld2D& bodies = ctx.resource<PhysicsWorld2D>();
///     if (const physics::BodyHandle body = bodies.body(hero); !body.isNull()) {
///         bodies.world()->applyImpulse(body, {0.0F, 5.0F}); // a jump
///     }
class PhysicsWorld2D {
public:
    PhysicsWorld2D();
    ~PhysicsWorld2D();
    /// Takes the bodies of `other`, which only may be destroyed or assigned to afterwards.
    PhysicsWorld2D(PhysicsWorld2D&& other) noexcept;
    /// Takes the bodies of `other` in place of its own.
    PhysicsWorld2D& operator=(PhysicsWorld2D&& other) noexcept;
    PhysicsWorld2D(const PhysicsWorld2D&) = delete;
    PhysicsWorld2D& operator=(const PhysicsWorld2D&) = delete;

    /// The gravity, in meters per second squared; 9.81 down by default.
    [[nodiscard]] Vec2 gravity() const noexcept;
    /// Changes the gravity, and wakes every body.
    void setGravity(Vec2 gravity) noexcept;

    /// The solver's world, for forces and what the components do not have; null until a fixed step finds the
    /// first body. The physics system owns its bodies and shapes: do not create or destroy any.
    [[nodiscard]] physics::World2D* world() noexcept;
    /// The body of `entity`: null before the first fixed step that sees it, and for an entity without one, as
    /// a Collider2D that belongs to an ancestor's body.
    [[nodiscard]] physics::BodyHandle body(ecs::Entity entity) const noexcept;

    /// The first entity that a ray meets on its way from `from` by `delta`: line of sight, bullets, the
    /// ground under a foot. What the ray starts in does not count. The queries see the bodies as the last
    /// fixed step left them, those of entities destroyed since included. Any number of threads may ask, as
    /// from jobs of a system that reads this resource.
    [[nodiscard]] std::optional<PhysicsHit> raycast(Vec2 from, Vec2 delta,
                                                    const PhysicsFilter& filter = {}) const;
    /// Adds every entity that the ray meets to `out`, the nearest first; a chain once for each of its lines.
    void raycastAll(Vec2 from, Vec2 delta, std::vector<PhysicsHit>& out,
                    const PhysicsFilter& filter = {}) const;
    /// The first entity that `shape`, placed at `position`, meets on its way by `delta`; at a distance of 0
    /// one that it overlaps from the start.
    [[nodiscard]] std::optional<PhysicsHit> shapeCast(const physics::ConvexShape& shape, Vec2 position,
                                                      Vec2 delta, const PhysicsFilter& filter = {}) const;
    /// Adds the entities that `shape`, placed at `position`, overlaps to `out`, each once and in the order of
    /// their ids: an explosion, or with a circle of radius 0 what is under the mouse.
    void overlap(const physics::ConvexShape& shape, Vec2 position, std::vector<ecs::Entity>& out,
                 const PhysicsFilter& filter = {}) const;

    /// Removes every body, without CollisionEnded for what touched, and keeps the gravity: Scene::reset()
    /// calls it. The next fixed step makes the bodies of the components again.
    void clear();

private:
    friend void physicsSystem(ecs::SystemContext& context);

    struct State;

    [[nodiscard]] physics::QueryFilter filterOf(const PhysicsFilter& filter) const noexcept;

    std::unique_ptr<State> m_state;
};

/// The name every scene's Schedule gives physicsSystem(), for before()/after() constraints.
inline constexpr std::string_view kPhysicsSystemName = "teserra.physics";

/// The physics system, which every Scene runs first in FixedUpdate: brings the bodies in line with the
/// components, steps the world by Time::fixedStepSeconds(), writes the Transforms and velocities of what
/// moved and sends CollisionStarted, CollisionEnded and CollisionHit for the Collider2D that touch. A game's
/// system that sets velocities for the same step adds itself `.before(kPhysicsSystemName)`. An entity that is
/// disabled or destroyed has no body. Reads Collider2D, Parent and Time; writes Transform, RigidBody2D,
/// StepMotion2D and PhysicsWorld2D.
void physicsSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::RigidBody2D, "RigidBody2D");
TESERRA_COMPONENT(teserra::scene::Collider2D, "Collider2D");
TESERRA_ENUM(teserra::physics::BodyType, Static, Kinematic, Dynamic);
TESERRA_ENUM(teserra::scene::ColliderShape, Box, Circle, Capsule, Polygon, Chain);
TESERRA_FIELDS(teserra::scene::RigidBody2D, type, linearVelocity, angularVelocity, linearDamping,
               angularDamping, gravityScale, fixedRotation, bullet, canSleep, interpolate);
// The points are not a field: the scene file has a codec for them.
TESERRA_FIELDS(teserra::scene::Collider2D, shape, size, offset, angle, closed, density, friction, restitution,
               layer, mask, sensor, reportHits);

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
#include <teserra/scene/collision.hpp>

#include <memory>
#include <optional>
#include <string>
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

/// Makes ground of the solid tiles of a Tilemap on the same entity, an orthogonal one: outlines round whole
/// areas of tiles, so nothing catches on a seam. Tiles have the shapes and one-way tops of their
/// TileCollision, and a tile that changes changes the ground in the next step. Like a Collider2D it belongs
/// to the RigidBody2D of its entity or of an ancestor, which must not be dynamic, or is a static body: a
/// kinematic one makes a moving platform of tiles.
struct TilemapCollider2D {
    /// The name of the layer of the Tilemap; the first one for an empty name.
    std::string tileLayer{};
    /// How the tiles collide: entry n - 1 is for tile n, and a tile without an entry does not. Empty takes
    /// Tileset::collision() of the entity's TilemapRenderer, once its tileset is loaded.
    std::vector<TileCollision> tiles;
    /// How much the ground holds what slides over it: 0 is ice, 1 is rubber.
    f32 friction = 0.6F;
    /// How much of the speed of a hit it gives back.
    f32 restitution = 0.0F;
    /// The layers it is in, as Collider2D::layer.
    u32 layer = 1;
    /// The layers it collides with.
    u32 mask = ~0U;

    /// Whether every member is equal.
    friend bool operator==(const TilemapCollider2D&, const TilemapCollider2D&) = default;
};

/// Joins the body of its entity to that of another one: doors, ropes, springs, wheels. Like a Collider2D it
/// belongs to the RigidBody2D of its entity or of the nearest ancestor that has one, so a body with several
/// joints has them on children. There is none while one of the two has no body, and a Collider2D without a
/// RigidBody2D is one that holds still. Lengths are in meters, whatever the scale of the entities.
///
///     // A lamp on a rope of up to 2 meters under the ceiling.
///     scene.add<Joint2D>(lamp, Joint2D{.other = ceiling, .limited = true, .upper = 2.0F});
struct Joint2D {
    /// What it holds and what it lets move.
    physics::JointType type = physics::JointType::Distance;
    /// The entity it is joined to, and measured from: the car for the Joint2D of its wheel. A Mouse joint has
    /// none.
    ecs::Entity other{};
    /// Where it holds this entity, from its position, turned and scaled with it.
    Vec2 anchor{0.0F};
    /// Where it holds the other entity, in the same way; for a Mouse joint the point of the world it pulls
    /// to.
    Vec2 otherAnchor{0.0F};
    /// The way a Prismatic and a Wheel joint let the entity move, as the other entity is turned.
    Vec2 axis{0.0F, 1.0F};
    /// The angle from the other entity that counts as 0 for a Revolute, Prismatic or Weld joint, in radians.
    f32 angle = 0.0F;
    /// The length of a Distance joint.
    f32 length = 1.0F;
    /// Whether `lower` and `upper` apply. Not for Weld and Mouse.
    bool limited = false;
    /// The least length of a Distance joint, angle of a Revolute one or way along `axis` of the others.
    f32 lower = 0.0F;
    /// The most of the same.
    f32 upper = 0.0F;
    /// Whether it drives the entity at `motorSpeed`. Not for Weld and Mouse.
    bool motor = false;
    /// In meters per second along the joint, or in radians per second for a Revolute and a Wheel joint.
    f32 motorSpeed = 0.0F;
    /// The most force of the motor, in newtons, or its torque in newton meters; for a Mouse joint the most
    /// force it pulls with.
    f32 motorForce = 100.0F;
    /// How stiff its spring is, as how often it would swing in a second. 0 is none: a Distance and a Weld
    /// joint are rigid then, and a Distance joint with limits is a rope. The spring of the others pulls back
    /// to 0. A Mouse joint takes 5 for 0.
    f32 spring = 0.0F;
    /// How fast the spring stops swinging: 0 never, 1 without swinging over.
    f32 damping = 0.7F;
    /// The force that breaks it, in newtons; 0 for none.
    f32 breakForce = 0.0F;
    /// The torque that breaks it, in newton meters; 0 for none.
    f32 breakTorque = 0.0F;
    /// Whether the two bodies collide with each other.
    bool collide = false;
    /// Holds nothing: set by the step that breaks it, with a JointBroken. Setting it back mends the joint.
    bool broken = false;
};

/// Sent after a fixed step in which the force or torque on a Joint2D was over what it bears. Not for a joint
/// that goes because one of its bodies does.
struct JointBroken {
    /// The entity with the Joint2D.
    ecs::Entity entity{};
    /// The entity it was joined to; null for a Mouse joint.
    ecs::Entity other{};
    /// The force on it, in newtons.
    f32 force = 0.0F;
    /// The torque on it, in newton meters.
    f32 torque = 0.0F;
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
    /// first body. The physics system owns its bodies, shapes and joints: do not create or
    /// destroy any.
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
/// moved and sends CollisionStarted, CollisionEnded and CollisionHit for the Collider2D that touch, and
/// JointBroken. A game's system that sets velocities for the same step adds itself
/// `.before(kPhysicsSystemName)`. An entity that is disabled or destroyed has no body. Reads Collider2D,
/// TilemapCollider2D, Tilemap, TilemapRenderer, Parent and Time; writes Transform, RigidBody2D, Joint2D,
/// CharacterController2D, StepMotion2D and PhysicsWorld2D.
void physicsSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::RigidBody2D, "RigidBody2D");
TESERRA_COMPONENT(teserra::scene::Collider2D, "Collider2D");
TESERRA_COMPONENT(teserra::scene::TilemapCollider2D, "TilemapCollider2D");
TESERRA_COMPONENT(teserra::scene::Joint2D, "Joint2D");
TESERRA_ENUM(teserra::physics::BodyType, Static, Kinematic, Dynamic);
TESERRA_ENUM(teserra::physics::JointType, Distance, Revolute, Prismatic, Weld, Wheel, Mouse);
TESERRA_ENUM(teserra::scene::ColliderShape, Box, Circle, Capsule, Polygon, Chain);
TESERRA_FIELDS(teserra::scene::RigidBody2D, type, linearVelocity, angularVelocity, linearDamping,
               angularDamping, gravityScale, fixedRotation, bullet, canSleep, interpolate);
TESERRA_FIELDS(teserra::scene::Joint2D, type, other, anchor, otherAnchor, axis, angle, length, limited, lower,
               upper, motor, motorSpeed, motorForce, spring, damping, breakForce, breakTorque, collide,
               broken);
// The tiles are not a field, nor are the points below: the scene file has codecs for them.
TESERRA_FIELDS(teserra::scene::TilemapCollider2D, tileLayer, friction, restitution, layer, mask);
TESERRA_FIELDS(teserra::scene::Collider2D, shape, size, offset, angle, closed, density, friction, restitution,
               layer, mask, sensor, reportHits);

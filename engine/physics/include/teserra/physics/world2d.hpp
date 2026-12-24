#pragma once

// 2D rigid body physics (ADR-0033, docs/architecture/physics.md): a world of bodies made of shapes that fall,
// collide, stack and bounce. The solver is Box2D v3, which no header of this module shows. The module knows
// nothing of entities and scenes, only the number a caller gives a body to find its own object again.
//
//   TESERRA_TRY_ASSIGN(physics::World2D world, physics::World2D::create());
//   const physics::BodyHandle crate = world.createBody({.position = {0.0F, 10.0F}});
//   TESERRA_TRY(world.addShape(crate, physics::Box{.size = {1.0F, 1.0F}}, {.friction = 0.4F}));
//   world.step(1.0F / 60.0F);
//   for (const physics::BodyMove& move : world.moves()) { ... }
//
// Units are meters, kilograms, seconds and radians, +Y is up and a positive angle turns counter-clockwise.
// Bodies between 0.1 and 10 meters simulate best. The same calls give the same bodies, bit for bit, on every
// platform.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace teserra {
class JobSystem;
}

namespace teserra::physics {

/// The least side or radius of a shape and distance between two points of a chain, in meters.
inline constexpr f32 kMinShapeSize = 0.005F;
/// The most corners a Polygon can have.
inline constexpr usize kMaxPolygonPoints = 8;

/// A body of a World2D. A handle of a destroyed body stays invalid: its place is reused with another value.
struct BodyHandle {
    /// The handle's bits; 0 for no body.
    u64 value = 0;

    /// Whether it names no body.
    [[nodiscard]] constexpr bool isNull() const noexcept { return value == 0; }
    /// Whether both name the same body.
    friend constexpr bool operator==(const BodyHandle&, const BodyHandle&) = default;
};

/// A shape of a body; a whole chain is one.
struct ShapeHandle {
    /// The handle's bits; 0 for no shape.
    u64 value = 0;

    /// Whether it names no shape.
    [[nodiscard]] constexpr bool isNull() const noexcept { return value == 0; }
    /// Whether both name the same shape.
    friend constexpr bool operator==(const ShapeHandle&, const ShapeHandle&) = default;
};

/// A 2D rotation as the cosine and sine of its angle, which is what the solver works with. Both functions
/// give the same bits on every platform, which std::sin and std::atan2 do not.
struct Rotation {
    /// The cosine of the angle.
    f32 cos = 1.0F;
    /// The sine of the angle.
    f32 sin = 0.0F;

    /// The rotation by `radians`.
    [[nodiscard]] static Rotation fromAngle(f32 radians) noexcept;
    /// The angle in radians, from -pi to pi.
    [[nodiscard]] f32 angle() const noexcept;
};

/// What moves a body.
enum class BodyType : u8 {
    Static,    ///< Nothing: ground and walls.
    Kinematic, ///< Its velocity, which no force or collision changes: lifts and doors.
    Dynamic,   ///< Forces, gravity and collisions.
};

/// How a body behaves; can change while it lives (World2D::setSettings()).
struct BodySettings {
    /// What moves it.
    BodyType type = BodyType::Dynamic;
    /// How fast its velocity fades, per second; 0 keeps it.
    f32 linearDamping = 0.0F;
    /// How fast its spin fades, per second; 0 keeps it.
    f32 angularDamping = 0.0F;
    /// Times the world's gravity: 0 floats, negative rises.
    f32 gravityScale = 1.0F;
    /// Never turns, whatever hits it.
    bool fixedRotation = false;
    /// Fast and small: also stopped by other moving bodies it would pass through within a step. Static bodies
    /// stop every body, so only bullets and the like need it.
    bool bullet = false;
    /// Whether it may stop being simulated while it rests; what touches it wakes it.
    bool canSleep = true;

    /// Whether every setting is equal.
    friend constexpr bool operator==(const BodySettings&, const BodySettings&) = default;
};

/// A body to create. A dynamic one needs a shape with a density to have a mass: without, no force moves it.
struct BodyDef {
    /// How it behaves.
    BodySettings settings{};
    /// Where its origin is.
    Vec2 position{0.0F};
    /// How it is turned.
    Rotation rotation{};
    /// In meters per second.
    Vec2 linearVelocity{0.0F};
    /// In radians per second.
    f32 angularVelocity = 0.0F;
    /// The caller's own number for it, given back in BodyMove and by World2D::user().
    u64 user = 0;
};

/// A circle, in the body's space like every shape.
struct Circle {
    /// Its center.
    Vec2 center{0.0F};
    /// Its radius.
    f32 radius = 0.5F;
};

/// A box.
struct Box {
    /// Its width and height.
    Vec2 size{1.0F};
    /// Its center.
    Vec2 center{0.0F};
    /// How it is turned around its center, in radians.
    f32 angle = 0.0F;
};

/// A line with a radius: two half circles and what is between them. Characters use it, as it does not catch
/// on edges. With both centers in one place it is a circle.
struct Capsule {
    /// The center of one half circle.
    Vec2 a{0.0F, -0.25F};
    /// The center of the other one.
    Vec2 b{0.0F, 0.25F};
    /// The radius of both.
    f32 radius = 0.25F;
};

/// The convex outline around 3 to kMaxPolygonPoints points, in any order. Points inside it do not count, and
/// points within 2 centimeters of another one are left out.
struct Polygon {
    /// The points.
    std::vector<Vec2> points;
};

/// Ground made of lines through its points, for bodies that are not dynamic: what slides over its joints
/// feels no bump. It stops only what comes from the right of its direction, so ground goes from right to
/// left, and an outline goes counter-clockwise to keep bodies out and clockwise to keep them in.
struct Chain {
    /// At least 2 points, 3 for a closed one.
    std::vector<Vec2> points;
    /// Whether the last point joins the first one.
    bool closed = false;
    /// Where the ground goes on before the first point of an open chain, when another chain has it: what
    /// slides from one to the other feels no bump. Without, the end is a corner, as if the ground went
    /// straight down there.
    std::optional<Vec2> before{};
    /// The same after the last point.
    std::optional<Vec2> after{};
};

/// Any shape.
using Shape = std::variant<Circle, Box, Capsule, Polygon, Chain>;

/// A shape with an inside, for World2D::shapeCast() and overlap(). A circle there can have a radius of 0: a
/// point.
using ConvexShape = std::variant<Circle, Box, Capsule, Polygon>;

/// What a shape is made of and what it collides with.
struct ShapeDef {
    /// In kilograms per square meter: the mass a dynamic body gets from it. A chain has none.
    f32 density = 1.0F;
    /// How much it holds what slides over it: 0 is ice, 1 is rubber.
    f32 friction = 0.6F;
    /// How much of the speed of a hit it gives back: 0 stays, 1 bounces as high as it fell.
    f32 restitution = 0.0F;
    /// The layers it is in. Two shapes collide only if each one's layer shares a bit with the other's mask.
    u32 layer = 1;
    /// The layers it collides with.
    u32 mask = ~0U;
    /// Only reports what overlaps it (World2D::begun() and ended()), and stops nothing: pick-ups and trigger
    /// areas. It weighs nothing, has no part in continuous collision, so something fast can pass it between
    /// two steps, and notices other sensors too. A chain cannot be one.
    bool sensor = false;
    /// Whether World2D::hits() has its hard hits. One of the two shapes is enough; a chain has none of its
    /// own.
    bool reportHits = false;
    /// Only for a chain: also lets out what came through it from behind, so a body can jump up through a
    /// platform and stand on it once it is over it. Without, a body that is half through is pushed out.
    bool oneWay = false;
    /// The caller's own number for it, given back in ShapeContact and ShapeHit.
    u64 user = 0;
};

/// Two shapes that began or stopped touching.
struct ShapeContact {
    /// The ShapeDef::user of one of them.
    u64 userA = 0;
    /// The ShapeDef::user of the other one.
    u64 userB = 0;
};

/// Two shapes that hit each other at over 1 meter per second.
struct ShapeHit {
    /// The ShapeDef::user of one of them.
    u64 userA = 0;
    /// The ShapeDef::user of the other one.
    u64 userB = 0;
    /// Where, in the world.
    Vec2 point{0.0F};
    /// The direction of the hit, from the first shape to the second one, of length 1.
    Vec2 normal{0.0F};
    /// How fast they came together along the normal, in meters per second.
    f32 speed = 0.0F;
};

/// A joint between two bodies of a World2D.
struct JointHandle {
    /// The handle's bits; 0 for no joint.
    u64 value = 0;

    /// Whether it names no joint.
    [[nodiscard]] constexpr bool isNull() const noexcept { return value == 0; }
    /// Whether both name the same joint.
    friend constexpr bool operator==(const JointHandle&, const JointHandle&) = default;
};

/// What a joint holds and what it lets move.
enum class JointType : u8 {
    Distance,  ///< Keeps two points apart by a length: a rod, with limits a rope, with a spring a spring.
    Revolute,  ///< Holds two points together and lets the bodies turn: a hinge.
    Prismatic, ///< Lets the body move along an axis and not turn: a slider, a lift.
    Weld,      ///< Holds the bodies together as they are.
    Wheel,     ///< Lets the body turn, and move along an axis with a spring: a wheel on its suspension.
    Mouse,     ///< Pulls a point of the body to a point of the world, softly: dragging.
};

/// A joint to create, or new numbers for one. What a member means depends on the type: lengths and forces for
/// a Distance and a Prismatic joint are angles and torques for a Revolute one.
struct JointDef {
    /// What it holds and what it lets move.
    JointType type = JointType::Distance;
    /// The body it is measured from. Null for the world itself, which a Mouse joint needs.
    BodyHandle a{};
    /// The body it holds.
    BodyHandle b{};
    /// Where it holds `a`, in the space of that body: in the world for a null one.
    Vec2 anchorA{0.0F};
    /// Where it holds `b`, in the space of that body.
    Vec2 anchorB{0.0F};
    /// The way a Prismatic and a Wheel joint let `b` move, in the space of `a`; of any length but 0.
    Vec2 axis{0.0F, 1.0F};
    /// The angle of `b` from `a` that counts as 0 for a Revolute, Prismatic or Weld joint, in radians.
    f32 angle = 0.0F;
    /// The length of a Distance joint.
    f32 length = 1.0F;
    /// Whether `lower` and `upper` apply. Not for Weld and Mouse.
    bool limited = false;
    /// The least length of a Distance joint, the least angle of a Revolute one (not under -0.99 pi) or how
    /// far a Prismatic or a Wheel joint lets `b` move against `axis` (as a negative number).
    f32 lower = 0.0F;
    /// The most of the same.
    f32 upper = 0.0F;
    /// Whether it drives `b` at `motorSpeed`. Not for Weld and Mouse.
    bool motor = false;
    /// In meters per second along the joint, or in radians per second for a Revolute and a Wheel joint.
    f32 motorSpeed = 0.0F;
    /// The most force of the motor, in newtons, or its torque in newton meters; for a Mouse joint the most
    /// force it pulls with.
    f32 motorForce = 100.0F;
    /// How stiff the spring is, as how often it would swing in a second. 0 is none: a Distance and a Weld
    /// joint are rigid then, and a Distance joint with limits is free between them. The spring of the others
    /// pulls back to 0. A Mouse joint, which is always soft, takes 5 for 0.
    f32 spring = 0.0F;
    /// How fast the spring stops swinging: 0 never, 1 without swinging over.
    f32 damping = 0.7F;
    /// The force that breaks it, in newtons; 0 for none.
    f32 breakForce = 0.0F;
    /// The torque that breaks it, in newton meters; 0 for none.
    f32 breakTorque = 0.0F;
    /// Whether the two bodies collide with each other.
    bool collide = false;
    /// The caller's own number for it, given back in JointBreak.
    u64 user = 0;

    /// Whether every member is equal.
    friend bool operator==(const JointDef&, const JointDef&) = default;
};

/// A joint that the last step broke. It is gone.
struct JointBreak {
    /// Its JointDef::user.
    u64 user = 0;
    /// The force on it, in newtons.
    f32 force = 0.0F;
    /// The torque on it, in newton meters.
    f32 torque = 0.0F;
};

/// A body that the last step moved.
struct BodyMove {
    /// The body.
    BodyHandle body{};
    /// Its BodyDef::user.
    u64 user = 0;
    /// Where its origin is now.
    Vec2 position{0.0F};
    /// How it is turned now.
    Rotation rotation{};
    /// Whether it came to rest: it is in no list of moves until something wakes it.
    bool fellAsleep = false;
};

/// What a query of a World2D sees.
struct QueryFilter {
    /// The layers it looks at: the shapes whose ShapeDef::layer shares a bit with it. A shape that collides
    /// with no layer is not found.
    u32 mask = ~0U;
    /// Whether it finds sensors too.
    bool sensors = false;
    /// A body it does not see: the one that asks. Null for none.
    BodyHandle ignore{};
};

/// A shape that a ray or a cast shape meets.
struct CastHit {
    /// The shape; for a line of a chain, the chain.
    ShapeHandle shape{};
    /// Its body.
    BodyHandle body{};
    /// Its ShapeDef::user.
    u64 user = 0;
    /// Where they meet, in the world.
    Vec2 point{0.0F};
    /// The normal of the surface there, of length 1; 0 for a cast shape that starts in the shape.
    Vec2 normal{0.0F};
    /// How far the ray or the cast shape got, in meters.
    f32 distance = 0.0F;
};

/// A shape that World2D::overlap() finds.
struct OverlapHit {
    /// The shape; for a line of a chain, the chain.
    ShapeHandle shape{};
    /// Its body.
    BodyHandle body{};
    /// Its ShapeDef::user.
    u64 user = 0;

    /// Whether both are the same shape.
    friend bool operator==(const OverlapHit&, const OverlapHit&) = default;
};

/// A world to create.
struct WorldDef {
    /// In meters per second squared.
    Vec2 gravity{0.0F, -9.81F};
    /// How many times a step solves the contacts: more keeps tall stacks and long ropes stiffer and costs
    /// more.
    u32 subSteps = 4;
    /// Shares the work of steps with many bodies among its workers, with the same result; null steps on the
    /// calling thread. It has to outlive the world. If it gets more workers after the world was created,
    /// steps stay on the calling thread.
    JobSystem* jobs = nullptr;
};

/// What a world holds.
struct WorldStats {
    /// Its bodies.
    u32 bodies = 0;
    /// The bodies that are simulated, not asleep.
    u32 awakeBodies = 0;
    /// Its shapes; a chain counts one for each of its lines.
    u32 shapes = 0;
    /// The pairs of shapes that are close enough to be tested for contact.
    u32 contacts = 0;
    /// Its joints.
    u32 joints = 0;
    /// How long the last step took, in milliseconds. Differs from run to run: not for what a game decides.
    f32 stepMilliseconds = 0.0F;
};

/// What World2D::debugLines() draws.
struct DebugLinesDef {
    /// The outlines of the shapes: static bodies green, kinematic ones blue, dynamic ones pink and, asleep,
    /// gray, sensors in the color of wheat, bullets turquoise.
    bool shapes = true;
    /// The points where shapes touch, and the normal there.
    bool contacts = true;
    /// The joints, with their limits.
    bool joints = true;
    /// The centers of mass of the dynamic bodies, with their x axis in red and their y axis in green.
    bool massCenters = false;
    /// The size of a point and of the axes, in meters.
    f32 pointSize = 0.1F;
};

/// A line of World2D::debugLines().
struct DebugLine {
    /// Where it starts.
    Vec2 from{0.0F};
    /// Where it ends.
    Vec2 to{0.0F};
    /// Its color, linear.
    Color color{};
};

/// A world of bodies. One thread uses it at a time, except for the queries (raycast() to overlap()), which
/// any number of threads may run while none changes it. Worlds are created and destroyed on one thread. A
/// handle given to its functions must name a live body or shape of this world (asserted), and numbers must be
/// finite (asserted).
class World2D {
public:
    /// An empty world. Fails only when too many worlds (over a hundred) exist.
    [[nodiscard]] static Result<World2D> create(const WorldDef& def = {});
    /// Destroys its bodies with it.
    ~World2D();

    /// Takes the world of `other`, which only may be destroyed or assigned to afterwards.
    World2D(World2D&& other) noexcept;
    /// Takes the world of `other`, which gets this one.
    World2D& operator=(World2D&& other) noexcept;
    World2D(const World2D&) = delete;
    World2D& operator=(const World2D&) = delete;

    /// Moves the world on by `seconds`: the same length every time, as the fixed step is, keeps it stable. 0
    /// moves nothing.
    void step(f32 seconds);
    /// The bodies the last step moved, in a fixed order; until the next step. One that was destroyed since
    /// then is still listed.
    [[nodiscard]] std::span<const BodyMove> moves() const noexcept { return m_moves; }
    /// The pairs of shapes that began to touch in the last step, sensors with what they overlap too, in a
    /// fixed order; until the next step. Each line of a chain counts for itself, and two sensors report each
    /// other twice.
    [[nodiscard]] std::span<const ShapeContact> begun() const noexcept { return m_begun; }
    /// The pairs that stopped touching since the step before the last one, also because a shape or its body
    /// was removed; listed as in begun().
    [[nodiscard]] std::span<const ShapeContact> ended() const noexcept { return m_ended; }
    /// The joints that the last step broke (JointDef::breakForce), in the order of their making.
    [[nodiscard]] std::span<const JointBreak> broken() const noexcept { return m_broken; }
    /// The hard hits of the last step, of the shapes that ask for them (ShapeDef::reportHits).
    [[nodiscard]] std::span<const ShapeHit> hits() const noexcept { return m_hits; }

    /// The gravity.
    [[nodiscard]] Vec2 gravity() const noexcept;
    /// Changes the gravity. Bodies at rest stay so until something wakes them.
    void setGravity(Vec2 gravity) noexcept;
    /// What the world holds now.
    [[nodiscard]] WorldStats stats() const noexcept;
    /// The world as lines, for debug drawing: the bodies as the last step left them. Until the next call.
    /// Costs nothing while it is not called, and allocates nothing once the list has grown.
    [[nodiscard]] std::span<const DebugLine> debugLines(const DebugLinesDef& def = {});

    /// A new body, without a shape.
    [[nodiscard]] BodyHandle createBody(const BodyDef& def);
    /// Removes a body with its shapes and joints, and wakes what rested on it.
    void destroyBody(BodyHandle body);
    /// Whether `body` is a live body of this world. Any handle may be asked for.
    [[nodiscard]] bool contains(BodyHandle body) const noexcept;

    /// Gives `body` a shape, and wakes it. Fails for a shape that is smaller than kMinShapeSize, has no area,
    /// too few or too many points or a number that is not finite, for a negative density, friction or
    /// restitution, for a chain on a dynamic body and for a one-way shape that is not a chain.
    [[nodiscard]] Result<ShapeHandle> addShape(BodyHandle body, const Shape& shape, const ShapeDef& def = {});
    /// Takes a shape away from its body, and wakes it.
    void removeShape(ShapeHandle shape);
    /// Whether `shape` is a live shape of this world. Any handle may be asked for.
    [[nodiscard]] bool contains(ShapeHandle shape) const noexcept;

    /// Joins two bodies, and wakes them. Fails without a second body, for a body with itself, a Mouse joint
    /// with a first one, and for numbers that are not finite, negative where they cannot be, limits in the
    /// wrong order or an axis of length 0.
    [[nodiscard]] Result<JointHandle> addJoint(const JointDef& def);
    /// Gives a joint new numbers and wakes its bodies, without a jerk: a motor that speeds up, the point a
    /// Mouse joint pulls to. The type and the bodies must be those it was made with (asserted). Fails like
    /// addJoint(), and changes nothing then.
    [[nodiscard]] Result<void> setJoint(JointHandle joint, const JointDef& def);
    /// Takes a joint away, and wakes its bodies.
    void removeJoint(JointHandle joint);
    /// Whether `joint` is a live joint of this world: false once it broke or one of its bodies was destroyed.
    /// Any handle may be asked for.
    [[nodiscard]] bool contains(JointHandle joint) const noexcept;

    /// The number its BodyDef gave the body.
    [[nodiscard]] u64 user(BodyHandle body) const noexcept;
    /// How the body behaves.
    [[nodiscard]] BodySettings settings(BodyHandle body) const noexcept;
    /// Changes how the body behaves, and wakes it; the same settings change nothing.
    void setSettings(BodyHandle body, const BodySettings& settings);

    /// Where the body's origin is.
    [[nodiscard]] Vec2 position(BodyHandle body) const noexcept;
    /// How the body is turned.
    [[nodiscard]] Rotation rotation(BodyHandle body) const noexcept;
    /// Puts the body elsewhere at once, through whatever is between: to move with collisions, set a velocity.
    /// Wakes it, and what it leaves and what it gets to.
    void setTransform(BodyHandle body, Vec2 position, Rotation rotation);

    /// The velocity of the body's center of mass, in meters per second.
    [[nodiscard]] Vec2 linearVelocity(BodyHandle body) const noexcept;
    /// Sets the velocity, and wakes the body unless it is 0.
    void setLinearVelocity(BodyHandle body, Vec2 velocity) noexcept;
    /// The spin, in radians per second.
    [[nodiscard]] f32 angularVelocity(BodyHandle body) const noexcept;
    /// Sets the spin, and wakes the body unless it is 0.
    void setAngularVelocity(BodyHandle body, f32 velocity) noexcept;

    /// Pushes the body's center of mass during the next step, in newtons, and wakes it.
    void applyForce(BodyHandle body, Vec2 force) noexcept;
    /// Pushes the body at `point` of the world during the next step, which also turns it, and wakes it.
    void applyForce(BodyHandle body, Vec2 force, Vec2 point) noexcept;
    /// Turns the body during the next step, in newton meters, and wakes it.
    void applyTorque(BodyHandle body, f32 torque) noexcept;
    /// Changes the velocity at once by `impulse` divided by the mass, in newton seconds, and wakes the body:
    /// a jump, a hit.
    void applyImpulse(BodyHandle body, Vec2 impulse) noexcept;
    /// The same at `point` of the world, which also turns the body.
    void applyImpulse(BodyHandle body, Vec2 impulse, Vec2 point) noexcept;

    /// The body's mass in kilograms, from its shapes; 0 unless it is dynamic.
    [[nodiscard]] f32 mass(BodyHandle body) const noexcept;
    /// Whether the body is simulated and not asleep.
    [[nodiscard]] bool isAwake(BodyHandle body) const noexcept;
    /// Wakes the body and what touches it, or puts them to sleep.
    void setAwake(BodyHandle body, bool awake) noexcept;

    /// The first shape that a ray meets on its way from `from` by `delta`; nothing if it meets none. What the
    /// ray starts in does not count, so a body can look out of itself. Queries see the bodies where they are
    /// now, between two steps.
    [[nodiscard]] std::optional<CastHit> raycast(Vec2 from, Vec2 delta, const QueryFilter& filter = {}) const;
    /// Adds every shape that the ray meets to `out`, the nearest first; a chain once for each of its lines.
    void raycastAll(Vec2 from, Vec2 delta, std::vector<CastHit>& out, const QueryFilter& filter = {}) const;
    /// The first shape that `shape`, placed at `position`, meets on its way by `delta`; at a distance of 0
    /// one that it overlaps from the start. The numbers of `shape` must be those of a shape that addShape()
    /// takes (asserted).
    [[nodiscard]] std::optional<CastHit> shapeCast(const ConvexShape& shape, Vec2 position, Vec2 delta,
                                                   const QueryFilter& filter = {}) const;
    /// Adds the shapes that `shape`, placed at `position`, overlaps or touches to `out`: each once, a chain
    /// too, in the order of their numbers (ShapeDef::user), then that of their making.
    void overlap(const ConvexShape& shape, Vec2 position, std::vector<OverlapHit>& out,
                 const QueryFilter& filter = {}) const;

private:
    struct Tasks;
    struct OneWay;

    // The number of a shape that was removed since the last step, which reports the ends of its contacts.
    struct RemovedShape {
        u64 shape = 0;
        u64 user = 0;
    };

    // A joint that a step can break.
    struct Breakable {
        JointHandle joint{};
        f32 force = 0.0F;
        f32 torque = 0.0F;
    };

    World2D(u32 world, u32 subSteps, std::unique_ptr<Tasks> tasks);

    // Notes the numbers of the shapes of `body` before they go.
    void noteRemoved(BodyHandle body);
    void readContacts();
    void breakJoints();

    u32 m_world = 0; // the solver's id; 0 after a move
    u32 m_subSteps = 4;
    std::unique_ptr<Tasks> m_tasks;   // null without workers; the solver points at it
    std::unique_ptr<OneWay> m_oneWay; // the solver points at it too
    std::vector<BodyMove> m_moves;
    std::vector<ShapeContact> m_begun;
    std::vector<ShapeContact> m_ended;
    std::vector<ShapeHit> m_hits;
    std::vector<RemovedShape> m_removed;
    std::vector<Breakable> m_breakable;
    std::vector<JointBreak> m_broken;
    std::vector<DebugLine> m_debugLines;
    BodyHandle m_ground{}; // what joints with the world hold on to; null until there is one
};

} // namespace teserra::physics

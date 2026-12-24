#include <teserra/physics/world2d.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/job_system.hpp>

#include <box2d/box2d.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace teserra::physics {

namespace {

static_assert(kMaxPolygonPoints == B2_MAX_POLYGON_VERTICES);
static_assert(sizeof(void*) == sizeof(u64), "A body's user number is kept in Box2D's user pointer");

// How far apart shapes that rest on each other can be, with room to spare.
constexpr f32 kTouching = 0.05F;

// Marks the handle of a chain, whose ids Box2D counts apart from those of shapes. An id's index is a positive
// i32 in the upper half, so its top bit is free.
constexpr u64 kChainBit = u64{1} << 63U;

[[nodiscard]] b2Vec2 toBox(Vec2 value) noexcept {
    return {value.x, value.y};
}

[[nodiscard]] Vec2 fromBox(b2Vec2 value) noexcept {
    return {value.x, value.y};
}

[[nodiscard]] b2Rot toBox(Rotation value) noexcept {
    return {value.cos, value.sin};
}

[[nodiscard]] Rotation fromBox(b2Rot value) noexcept {
    return {.cos = value.c, .sin = value.s};
}

[[nodiscard]] b2BodyType toBox(BodyType type) noexcept {
    switch (type) {
        case BodyType::Static:
            return b2_staticBody;
        case BodyType::Kinematic:
            return b2_kinematicBody;
        case BodyType::Dynamic:
            break;
    }
    return b2_dynamicBody;
}

[[nodiscard]] BodyType fromBox(b2BodyType type) noexcept {
    switch (type) {
        case b2_staticBody:
            return BodyType::Static;
        case b2_kinematicBody:
            return BodyType::Kinematic;
        default:
            return BodyType::Dynamic;
    }
}

[[nodiscard]] b2BodyId toBox(BodyHandle body) noexcept {
    return b2LoadBodyId(body.value);
}

[[nodiscard]] BodyHandle fromBox(b2BodyId body) noexcept {
    return {b2StoreBodyId(body)};
}

// The caller's number travels in the pointer Box2D keeps for each body; it is never dereferenced.
[[nodiscard]] void* toUserData(u64 user) noexcept {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(user)); // NOLINT(performance-no-int-to-ptr)
}

[[nodiscard]] u64 fromUserData(const void* data) noexcept {
    return reinterpret_cast<std::uintptr_t>(data);
}

[[nodiscard]] bool isFinite(Vec2 value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

[[nodiscard]] bool isFinite(std::span<const Vec2> points) noexcept {
    return std::ranges::all_of(points, [](Vec2 point) { return isFinite(point); });
}

// Whether a side, radius or distance is long enough; false for NaN and infinity too.
[[nodiscard]] bool isLongEnough(f32 length) noexcept {
    return std::isfinite(length) && length >= kMinShapeSize;
}

// Finite and not negative.
[[nodiscard]] bool isAmount(f32 value) noexcept {
    return std::isfinite(value) && value >= 0.0F;
}

// Only assertions ask, so a build without them does not use it.
[[nodiscard]] [[maybe_unused]] bool isValid(const BodySettings& settings) noexcept {
    return isAmount(settings.linearDamping) && isAmount(settings.angularDamping) &&
           std::isfinite(settings.gravityScale);
}

[[nodiscard]] Unexpected badShape(std::string_view what) {
    return fail(ErrorCode::InvalidArgument, Module::Physics, "{}", what);
}

[[nodiscard]] b2Filter filterOf(const ShapeDef& def) noexcept {
    b2Filter filter = b2DefaultFilter();
    filter.categoryBits = def.layer;
    filter.maskBits = def.mask;
    return filter;
}

[[nodiscard]] b2ShapeDef shapeDefOf(const ShapeDef& def) noexcept {
    b2ShapeDef box = b2DefaultShapeDef();
    box.density = def.sensor ? 0.0F : def.density;
    box.material.friction = def.friction;
    box.material.restitution = def.restitution;
    box.filter = filterOf(def);
    box.isSensor = def.sensor;
    box.enableSensorEvents = true;
    box.enableContactEvents = true;
    box.enableHitEvents = def.reportHits;
    box.userData = toUserData(def.user);
    return box;
}

// Creates each kind of shape on a body, once its numbers are checked.
struct ShapeCreator {
    b2BodyId body;
    const ShapeDef& def;

    [[nodiscard]] Result<ShapeHandle> operator()(const Circle& circle) const {
        if (!isFinite(circle.center) || !isLongEnough(circle.radius)) {
            return badShape("A circle needs a finite center and a radius of at least 5 millimeters");
        }
        const b2Circle shape{.center = toBox(circle.center), .radius = circle.radius};
        const b2ShapeDef shapeDef = shapeDefOf(def);
        return ShapeHandle{b2StoreShapeId(b2CreateCircleShape(body, &shapeDef, &shape))};
    }

    [[nodiscard]] Result<ShapeHandle> operator()(const Box& box) const {
        if (!isFinite(box.center) || !std::isfinite(box.angle) || !isLongEnough(box.size.x) ||
            !isLongEnough(box.size.y)) {
            return badShape("A box needs a finite center and angle and sides of at least 5 millimeters");
        }
        const b2Polygon shape = b2MakeOffsetBox(box.size.x * 0.5F, box.size.y * 0.5F, toBox(box.center),
                                                toBox(Rotation::fromAngle(box.angle)));
        const b2ShapeDef shapeDef = shapeDefOf(def);
        return ShapeHandle{b2StoreShapeId(b2CreatePolygonShape(body, &shapeDef, &shape))};
    }

    [[nodiscard]] Result<ShapeHandle> operator()(const Capsule& capsule) const {
        if (!isFinite(capsule.a) || !isFinite(capsule.b) || !isLongEnough(capsule.radius)) {
            return badShape("A capsule needs finite centers and a radius of at least 5 millimeters");
        }
        // Box2D makes a circle of a capsule whose centers are in one place.
        const b2Capsule shape{
            .center1 = toBox(capsule.a), .center2 = toBox(capsule.b), .radius = capsule.radius};
        const b2ShapeDef shapeDef = shapeDefOf(def);
        return ShapeHandle{b2StoreShapeId(b2CreateCapsuleShape(body, &shapeDef, &shape))};
    }

    [[nodiscard]] Result<ShapeHandle> operator()(const Polygon& polygon) const {
        const usize count = polygon.points.size();
        if (count < 3 || count > kMaxPolygonPoints || !isFinite(polygon.points)) {
            return badShape("A polygon needs 3 to 8 finite points");
        }
        std::array<b2Vec2, kMaxPolygonPoints> points{};
        std::ranges::transform(polygon.points, points.begin(), [](Vec2 point) { return toBox(point); });
        const b2Hull hull = b2ComputeHull(points.data(), static_cast<int>(count));
        if (hull.count == 0 || !b2ValidateHull(&hull)) {
            return badShape("A polygon's points are too close together or on one line");
        }
        const b2Polygon shape = b2MakePolygon(&hull, 0.0F);
        const b2ShapeDef shapeDef = shapeDefOf(def);
        return ShapeHandle{b2StoreShapeId(b2CreatePolygonShape(body, &shapeDef, &shape))};
    }

    [[nodiscard]] Result<ShapeHandle> operator()(const Chain& chain) const {
        std::vector<Vec2> points = chain.points;
        if (def.sensor) {
            return badShape("A chain cannot be a sensor");
        }
        if (b2Body_GetType(body) == b2_dynamicBody) {
            return badShape("A chain has no mass: only a static or kinematic body can have one");
        }
        if (points.size() < (chain.closed ? 3U : 2U) || !isFinite(points)) {
            return badShape("A chain needs at least 2 finite points, 3 if it is closed");
        }
        for (usize i = chain.closed ? 0 : 1; i < points.size(); ++i) {
            const Vec2 previous = i == 0 ? points.back() : points[i - 1];
            if (!isLongEnough(distance(previous, points[i]))) {
                return badShape("The points of a chain need to be at least 5 millimeters apart");
            }
        }

        if ((chain.before && !isFinite(*chain.before)) || (chain.after && !isFinite(*chain.after))) {
            return badShape("The points before and after a chain need to be finite");
        }

        if (points.size() == 3 && chain.closed) {
            // Box2D wants at least 4 points, so a triangle gets one in the middle of its longest side.
            std::ranges::rotate(points, points.begin() + longestSide(points));
            points.insert(points.begin() + 1, (points[0] + points[1]) * 0.5F);
        }

        // Box2D takes the first and last point of an open chain as the ground beside it, not as part of it.
        std::vector<b2Vec2> outline;
        outline.reserve(points.size() + 2);
        if (!chain.closed) {
            outline.push_back(toBox(chain.before.value_or(points.front() + behind(points[0], points[1]))));
        }
        std::ranges::transform(points, std::back_inserter(outline), [](Vec2 point) { return toBox(point); });
        if (!chain.closed) {
            outline.push_back(toBox(
                chain.after.value_or(points.back() + behind(points[points.size() - 2], points.back()))));
        }
        b2SurfaceMaterial material = b2DefaultSurfaceMaterial();
        material.friction = def.friction;
        material.restitution = def.restitution;
        b2ChainDef chainDef = b2DefaultChainDef();
        chainDef.points = outline.data();
        chainDef.count = static_cast<int>(outline.size());
        chainDef.materials = &material;
        chainDef.materialCount = 1;
        chainDef.filter = filterOf(def);
        chainDef.isLoop = chain.closed;
        chainDef.enableSensorEvents = true;
        chainDef.userData = toUserData(def.user);
        const b2ChainId id = b2CreateChain(body, &chainDef);
        if (def.oneWay) {
            std::vector<b2ShapeId> lines(static_cast<usize>(b2Chain_GetSegmentCount(id)));
            b2Chain_GetSegments(id, lines.data(), static_cast<int>(lines.size()));
            for (const b2ShapeId line : lines) {
                b2Shape_EnablePreSolveEvents(line, true); // OneWay::staysOn() decides
            }
        }
        return ShapeHandle{b2StoreChainId(id) | kChainBit};
    }

private:
    [[nodiscard]] static f32 distance(Vec2 a, Vec2 b) noexcept {
        const Vec2 between = b - a;
        return std::sqrt((between.x * between.x) + (between.y * between.y));
    }

    // Which point of a closed outline the longest side starts at.
    [[nodiscard]] static std::ptrdiff_t longestSide(const std::vector<Vec2>& points) noexcept {
        usize longest = 0;
        f32 length = 0.0F;
        for (usize i = 0; i < points.size(); ++i) {
            const f32 side = distance(points[i], points[(i + 1) % points.size()]);
            if (side > length) {
                length = side;
                longest = i;
            }
        }
        return static_cast<std::ptrdiff_t>(longest);
    }

    // The line from a to b turned to the side that the chain does not stop.
    [[nodiscard]] static Vec2 behind(Vec2 a, Vec2 b) noexcept { return {a.y - b.y, b.x - a.x}; }
};

// ---- queries ---------------------------------------------------------------------------------------------

[[nodiscard]] b2QueryFilter queryFilterOf(const QueryFilter& filter) noexcept {
    return {.categoryBits = ~u64{0}, .maskBits = filter.mask};
}

// Whether a query sees a shape that its layers let through.
[[nodiscard]] bool sees(const QueryFilter& filter, b2ShapeId shape) noexcept {
    return (filter.sensors || !b2Shape_IsSensor(shape)) &&
           (filter.ignore.isNull() || fromBox(b2Shape_GetBody(shape)) != filter.ignore);
}

// The handle that addShape() gave for it: a line belongs to its chain.
[[nodiscard]] ShapeHandle handleOf(b2ShapeId shape) noexcept {
    const b2ChainId chain = b2Shape_GetParentChain(shape);
    return {B2_IS_NON_NULL(chain) ? b2StoreChainId(chain) | kChainBit : b2StoreShapeId(shape)};
}

// The points and radius of `shape` at `position`, as Box2D's queries take them.
[[nodiscard]] b2ShapeProxy proxyOf(const ConvexShape& shape, Vec2 position) {
    std::array<b2Vec2, kMaxPolygonPoints> points{};
    int count = 0;
    f32 radius = 0.0F;
    if (const Circle* circle = std::get_if<Circle>(&shape)) {
        points[0] = toBox(circle->center);
        count = 1;
        radius = circle->radius;
    } else if (const Box* box = std::get_if<Box>(&shape)) {
        const b2Polygon corners = b2MakeOffsetBox(box->size.x * 0.5F, box->size.y * 0.5F, toBox(box->center),
                                                  toBox(Rotation::fromAngle(box->angle)));
        std::ranges::copy(std::span(corners.vertices).first(4), points.begin());
        count = 4;
    } else if (const Capsule* capsule = std::get_if<Capsule>(&shape)) {
        points[0] = toBox(capsule->a);
        points[1] = toBox(capsule->b);
        count = 2;
        radius = capsule->radius;
    } else if (const Polygon* polygon = std::get_if<Polygon>(&shape)) {
        TESERRA_ASSERT(polygon->points.size() >= 3 && polygon->points.size() <= kMaxPolygonPoints,
                       "A polygon of {} points in a physics query", polygon->points.size());
        std::ranges::transform(polygon->points, points.begin(), [](Vec2 point) { return toBox(point); });
        count = static_cast<int>(polygon->points.size());
    }
    TESERRA_ASSERT(isAmount(radius) && isFinite(position) &&
                       std::ranges::all_of(std::span(points).first(static_cast<usize>(count)),
                                           [](b2Vec2 point) { return isFinite(fromBox(point)); }),
                   "The numbers of a shape in a physics query are not finite or its radius is negative");
    return b2MakeOffsetProxy(points.data(), count, radius, toBox(position), b2Rot_identity);
}

// What a cast fills in: the nearest hit so far, or every one.
struct CastQuery {
    const QueryFilter& filter;
    f32 length;
    // A ray does not count what it starts in; a cast shape does.
    bool skipsStart;
    std::vector<CastHit>* all = nullptr;
    std::optional<CastHit> first{};

    static f32 found(b2ShapeId shape, b2Vec2 point, b2Vec2 normal, f32 fraction, void* context) {
        constexpr f32 kSkip = -1.0F;
        CastQuery& self = *static_cast<CastQuery*>(context);
        if (!sees(self.filter, shape) || (self.skipsStart && fraction == 0.0F)) {
            return kSkip;
        }
        const CastHit hit{.shape = handleOf(shape),
                          .body = fromBox(b2Shape_GetBody(shape)),
                          .user = fromUserData(b2Shape_GetUserData(shape)),
                          .point = fromBox(point),
                          .normal = fromBox(normal),
                          .distance = fraction * self.length};
        if (self.all != nullptr) {
            self.all->push_back(hit);
            return 1.0F; // the whole way
        }
        self.first = hit;
        return fraction; // nothing further away
    }
};

[[nodiscard]] f32 lengthOf(Vec2 value) noexcept {
    return std::sqrt((value.x * value.x) + (value.y * value.y));
}

// ---- joints ----------------------------------------------------------------------------------------------

[[nodiscard]] b2JointId toBox(JointHandle joint) noexcept {
    return b2LoadJointId(joint.value);
}

[[nodiscard]] b2JointType toBox(JointType type) noexcept {
    switch (type) {
        case JointType::Distance:
            return b2_distanceJoint;
        case JointType::Revolute:
            return b2_revoluteJoint;
        case JointType::Prismatic:
            return b2_prismaticJoint;
        case JointType::Weld:
            return b2_weldJoint;
        case JointType::Wheel:
            return b2_wheelJoint;
        case JointType::Mouse:
            break;
    }
    return b2_mouseJoint;
}

[[nodiscard]] Result<void> check(const JointDef& def) {
    const bool finite = isFinite(def.anchorA) && isFinite(def.anchorB) && isFinite(def.axis) &&
                        std::isfinite(def.angle) && std::isfinite(def.lower) && std::isfinite(def.upper) &&
                        std::isfinite(def.motorSpeed);
    if (!finite || !isAmount(def.length) || !isAmount(def.motorForce) || !isAmount(def.spring) ||
        !isAmount(def.damping) || !isAmount(def.breakForce) || !isAmount(def.breakTorque)) {
        return fail(ErrorCode::InvalidArgument, Module::Physics,
                    "A joint's numbers must be finite, and its length, forces, spring and damping not "
                    "negative");
    }
    if (def.limited && def.lower > def.upper) {
        return fail(ErrorCode::InvalidArgument, Module::Physics,
                    "A joint's lower limit {} is over its upper one {}", def.lower, def.upper);
    }
    if ((def.type == JointType::Prismatic || def.type == JointType::Wheel) &&
        lengthOf(def.axis) < kMinShapeSize) {
        return fail(ErrorCode::InvalidArgument, Module::Physics, "The axis of a joint has no length");
    }
    return {};
}

// A joint of the type with Box2D's default numbers.
[[nodiscard]] b2JointId makeJoint(b2WorldId world, const JointDef& def, b2BodyId a, b2BodyId b) {
    const auto make = [&](auto joint, auto create) {
        joint.bodyIdA = a;
        joint.bodyIdB = b;
        joint.collideConnected = def.collide;
        joint.userData = toUserData(def.user);
        return create(world, &joint);
    };
    switch (def.type) {
        case JointType::Distance:
            return make(b2DefaultDistanceJointDef(), b2CreateDistanceJoint);
        case JointType::Revolute:
            return make(b2DefaultRevoluteJointDef(), b2CreateRevoluteJoint);
        case JointType::Prismatic:
            return make(b2DefaultPrismaticJointDef(), b2CreatePrismaticJoint);
        case JointType::Weld:
            return make(b2DefaultWeldJointDef(), b2CreateWeldJoint);
        case JointType::Wheel:
            return make(b2DefaultWheelJointDef(), b2CreateWheelJoint);
        case JointType::Mouse:
            break;
    }
    return make(b2DefaultMouseJointDef(), b2CreateMouseJoint);
}

// Box2D forgets the impulses of a joint whose lengths are set, so only when they change.
void setLengths(b2JointId id, const JointDef& def) {
    const f32 length = def.limited ? std::clamp(def.length, def.lower, def.upper) : def.length;
    if (b2DistanceJoint_GetLength(id) != std::max(length, kMinShapeSize)) {
        b2DistanceJoint_SetLength(id, std::max(length, kMinShapeSize));
    }
    const f32 lower = std::max(def.lower, kMinShapeSize);
    const f32 upper = std::max(def.upper, lower);
    if (def.limited &&
        (b2DistanceJoint_GetMinLength(id) != lower || b2DistanceJoint_GetMaxLength(id) != upper)) {
        b2DistanceJoint_SetLengthRange(id, lower, upper);
    }
}

void setNumbers(b2JointId id, const JointDef& def) {
    b2Joint_SetLocalAnchorA(id, toBox(def.anchorA));
    b2Joint_SetLocalAnchorB(id, toBox(def.anchorB));
    b2Joint_SetCollideConnected(id, def.collide);
    // Within half a turn, as Box2D takes it.
    b2Joint_SetReferenceAngle(id, Rotation::fromAngle(def.angle).angle());
    const bool sprung = def.spring > 0.0F;
    switch (def.type) {
        case JointType::Distance:
            // What Box2D calls a spring is also what lets the length change.
            b2DistanceJoint_EnableSpring(id, sprung || def.limited || def.motor);
            b2DistanceJoint_SetSpringHertz(id, def.spring);
            b2DistanceJoint_SetSpringDampingRatio(id, def.damping);
            setLengths(id, def);
            b2DistanceJoint_EnableLimit(id, def.limited);
            b2DistanceJoint_EnableMotor(id, def.motor);
            b2DistanceJoint_SetMotorSpeed(id, def.motorSpeed);
            b2DistanceJoint_SetMaxMotorForce(id, def.motorForce);
            break;
        case JointType::Revolute: {
            constexpr f32 kMostAngle = 0.99F * B2_PI;
            b2RevoluteJoint_EnableSpring(id, sprung);
            b2RevoluteJoint_SetSpringHertz(id, def.spring);
            b2RevoluteJoint_SetSpringDampingRatio(id, def.damping);
            if (def.limited) {
                b2RevoluteJoint_SetLimits(id, std::clamp(def.lower, -kMostAngle, kMostAngle),
                                          std::clamp(def.upper, -kMostAngle, kMostAngle));
            }
            b2RevoluteJoint_EnableLimit(id, def.limited);
            b2RevoluteJoint_EnableMotor(id, def.motor);
            b2RevoluteJoint_SetMotorSpeed(id, def.motorSpeed);
            b2RevoluteJoint_SetMaxMotorTorque(id, def.motorForce);
            break;
        }
        case JointType::Prismatic:
            b2Joint_SetLocalAxisA(id, b2Normalize(toBox(def.axis)));
            b2PrismaticJoint_EnableSpring(id, sprung);
            b2PrismaticJoint_SetSpringHertz(id, def.spring);
            b2PrismaticJoint_SetSpringDampingRatio(id, def.damping);
            if (def.limited) {
                b2PrismaticJoint_SetLimits(id, def.lower, def.upper);
            }
            b2PrismaticJoint_EnableLimit(id, def.limited);
            b2PrismaticJoint_EnableMotor(id, def.motor);
            b2PrismaticJoint_SetMotorSpeed(id, def.motorSpeed);
            b2PrismaticJoint_SetMaxMotorForce(id, def.motorForce);
            break;
        case JointType::Weld:
            b2WeldJoint_SetLinearHertz(id, def.spring);
            b2WeldJoint_SetLinearDampingRatio(id, def.damping);
            b2WeldJoint_SetAngularHertz(id, def.spring);
            b2WeldJoint_SetAngularDampingRatio(id, def.damping);
            break;
        case JointType::Wheel:
            b2Joint_SetLocalAxisA(id, b2Normalize(toBox(def.axis)));
            b2WheelJoint_EnableSpring(id, sprung);
            b2WheelJoint_SetSpringHertz(id, def.spring);
            b2WheelJoint_SetSpringDampingRatio(id, def.damping);
            if (def.limited) {
                b2WheelJoint_SetLimits(id, def.lower, def.upper);
            }
            b2WheelJoint_EnableLimit(id, def.limited);
            b2WheelJoint_EnableMotor(id, def.motor);
            b2WheelJoint_SetMotorSpeed(id, def.motorSpeed);
            b2WheelJoint_SetMaxMotorTorque(id, def.motorForce);
            break;
        case JointType::Mouse:
            b2MouseJoint_SetTarget(id, toBox(def.anchorA));
            b2MouseJoint_SetSpringHertz(id, sprung ? def.spring : 5.0F);
            b2MouseJoint_SetSpringDampingRatio(id, def.damping);
            b2MouseJoint_SetMaxForce(id, def.motorForce);
            break;
    }
    b2Joint_WakeBodies(id);
}

// Fewer awake bodies than this are stepped faster by one thread than by waking the others.
constexpr int kMinParallelBodies = 256;
// The most threads that Box2D shares a step among.
constexpr u32 kMaxThreads = 64;

} // namespace

// What rests on the lines of one-way chains. Box2D asks staysOn() for every shape that touches one.
struct World2D::OneWay {
    struct Pair {
        u64 line = 0;
        u64 shape = 0;

        friend auto operator<=>(const Pair&, const Pair&) = default;
    };

    // The pairs that touched after the last step, in order.
    std::vector<Pair> held;

    static bool isLine(b2ShapeId shape) noexcept {
        return b2Shape_IsValid(shape) && b2Shape_ArePreSolveEventsEnabled(shape);
    }

    static Pair pairOf(b2ShapeId a, b2ShapeId b) noexcept {
        return isLine(a) ? Pair{.line = b2StoreShapeId(a), .shape = b2StoreShapeId(b)}
                         : Pair{.line = b2StoreShapeId(b), .shape = b2StoreShapeId(a)};
    }

    // After a step, from its events.
    void update(const b2ContactEvents& events) {
        const auto list = [](const auto* begin, int count) {
            return std::span(begin, static_cast<usize>(count));
        };
        if (!held.empty()) {
            for (const b2ContactEndTouchEvent& event : list(events.endEvents, events.endCount)) {
                // Either may be gone, so which of them is the line is not known.
                const u64 a = b2StoreShapeId(event.shapeIdA);
                const u64 b = b2StoreShapeId(event.shapeIdB);
                for (const Pair pair : {Pair{.line = a, .shape = b}, Pair{.line = b, .shape = a}}) {
                    const auto found = std::ranges::lower_bound(held, pair);
                    if (found != held.end() && *found == pair) {
                        held.erase(found);
                    }
                }
            }
        }
        for (const b2ContactBeginTouchEvent& event : list(events.beginEvents, events.beginCount)) {
            if (isLine(event.shapeIdA) || isLine(event.shapeIdB)) {
                const Pair pair = pairOf(event.shapeIdA, event.shapeIdB);
                held.insert(std::ranges::lower_bound(held, pair), pair);
            }
        }
    }

    // Whether the line holds the body that touches it: one that it held before, or that is no further through
    // it than it can have come from above within a step. The threads of a step call it.
    static bool staysOn(b2ShapeId a, b2ShapeId b, b2Manifold* contact, void* context) {
        // Resting bodies sink in a little, and a step is a 30th of a second at the most.
        constexpr f32 kDepth = 0.05F;
        constexpr f32 kStep = 1.0F / 30.0F;
        if (std::ranges::binary_search(static_cast<const OneWay*>(context)->held, pairOf(a, b))) {
            return true;
        }
        const b2Vec2 between =
            b2Sub(b2Body_GetLinearVelocity(b2Shape_GetBody(b)), b2Body_GetLinearVelocity(b2Shape_GetBody(a)));
        const f32 approach = std::max(-b2Dot(between, contact->normal), 0.0F);
        f32 depth = 0.0F;
        for (const b2ManifoldPoint& point :
             std::span(contact->points).first(static_cast<usize>(contact->pointCount))) {
            depth = std::max(depth, -point.separation);
        }
        return depth <= kDepth + (approach * kStep);
    }
};

// Box2D splits a step into tasks and hands them out through these hooks. It waits for all of them within the
// step, so the groups serve one step after the other.
struct World2D::Tasks {
    JobSystem* jobs;
    // The threads that can help: Box2D keeps memory for each, made with the world.
    u32 threads;
    // Whether the step at hand is shared.
    bool parallel = false;
    usize used = 0;
    // One for each task of a step: one for each thread and a few more.
    std::array<WaitGroup, kMaxThreads + 16> groups{};

    explicit Tasks(JobSystem& system) noexcept
        : jobs(&system), threads(std::min(system.workerCount() + 1, kMaxThreads)) {}

    // Runs `task` over [0, count) in slices of at least `minRange`. Returns what finish() waits for, or null
    // if it is done already.
    static void* enqueue(b2TaskCallback* task, i32 count, i32 minRange, void* context, void* user) {
        Tasks& self = *static_cast<Tasks*>(user);
        if (!self.parallel || self.used == self.groups.size()) {
            task(0, count, threadIndex(), context);
            return nullptr;
        }
        WaitGroup& group = self.groups[self.used++];
        const auto threads = static_cast<i32>(self.threads);
        const i32 range = std::max(minRange, (count + threads - 1) / threads);
        for (i32 first = 0; first < count; first += range) {
            const i32 last = std::min(first + range, count);
            self.jobs->submit(group,
                              [task, context, first, last] { task(first, last, threadIndex(), context); });
        }
        return &group;
    }

    static void finish(void* group, void* user) {
        static_cast<Tasks*>(user)->jobs->wait(*static_cast<WaitGroup*>(group));
    }

    // Which of the threads this is, for the memory Box2D keeps for each: the one that steps, which helps
    // while it waits, is 0 unless it is a worker itself.
    [[nodiscard]] static u32 threadIndex() noexcept {
        const std::optional<u32> worker = JobSystem::currentWorker();
        return worker ? *worker + 1 : 0;
    }
};

// Box2D's own conversions are fast and up to 0.0015 radians off, which moves the end of a long wall by
// centimeters, and those of the standard library differ between platforms. These use only operations that
// every platform rounds alike: the series of sine and cosine within an eighth of a turn, then the quarter
// turns.
Rotation Rotation::fromAngle(f32 radians) noexcept {
    constexpr f64 kQuarterTurn = std::numbers::pi / 2.0;
    const f64 quarters = std::floor((static_cast<f64>(radians) / kQuarterTurn) + 0.5);
    const f64 x = static_cast<f64>(radians) - (quarters * kQuarterTurn);
    const f64 x2 = x * x;
    const f64 sine = x * (1.0 - (x2 / 6.0 * (1.0 - (x2 / 20.0 * (1.0 - (x2 / 42.0 * (1.0 - (x2 / 72.0))))))));
    const f64 cosine =
        1.0 -
        (x2 / 2.0 * (1.0 - (x2 / 12.0 * (1.0 - (x2 / 30.0 * (1.0 - (x2 / 56.0 * (1.0 - (x2 / 90.0)))))))));
    const auto c = static_cast<f32>(cosine);
    const auto s = static_cast<f32>(sine);
    switch (static_cast<int>(quarters - (4.0 * std::floor(quarters / 4.0)))) {
        case 0:
            return {.cos = c, .sin = s};
        case 1:
            return {.cos = -s, .sin = c};
        case 2:
            return {.cos = -c, .sin = -s};
        default:
            return {.cos = s, .sin = -c};
    }
}

f32 Rotation::angle() const noexcept {
    // Box2D's estimate, corrected by the sine of what is left between the two rotations.
    const f32 estimate = b2Rot_GetAngle(toBox(*this));
    const Rotation near = fromAngle(estimate);
    return estimate + ((sin * near.cos) - (cos * near.sin));
}

Result<World2D> World2D::create(const WorldDef& def) {
    if (!isFinite(def.gravity) || def.subSteps == 0) {
        return fail(ErrorCode::InvalidArgument, Module::Physics,
                    "A physics world needs a finite gravity and at least 1 sub-step");
    }
    b2WorldDef worldDef = b2DefaultWorldDef();
    worldDef.gravity = toBox(def.gravity);
    std::unique_ptr<Tasks> tasks;
    if (def.jobs != nullptr && def.jobs->workerCount() > 0) {
        tasks = std::make_unique<Tasks>(*def.jobs);
        worldDef.workerCount = static_cast<i32>(tasks->threads);
        worldDef.enqueueTask = &Tasks::enqueue;
        worldDef.finishTask = &Tasks::finish;
        worldDef.userTaskContext = tasks.get();
    }
    const b2WorldId world = b2CreateWorld(&worldDef);
    if (B2_IS_NULL(world)) {
        return fail(ErrorCode::OutOfMemory, Module::Physics, "Too many physics worlds exist");
    }
    World2D result(b2StoreWorldId(world), def.subSteps, std::move(tasks));
    b2World_SetPreSolveCallback(world, &OneWay::staysOn, result.m_oneWay.get());
    // Contacts come and go all the time: room for the usual ones from the start.
    constexpr usize kUsualContacts = 64;
    result.m_begun.reserve(kUsualContacts);
    result.m_ended.reserve(kUsualContacts);
    return result;
}

World2D::World2D(u32 world, u32 subSteps, std::unique_ptr<Tasks> tasks)
    : m_world(world), m_subSteps(subSteps), m_tasks(std::move(tasks)), m_oneWay(std::make_unique<OneWay>()) {
}

World2D::~World2D() {
    if (m_world != 0) {
        b2DestroyWorld(b2LoadWorldId(m_world));
    }
}

World2D::World2D(World2D&& other) noexcept
    : m_world(std::exchange(other.m_world, 0)),
      m_subSteps(other.m_subSteps),
      m_tasks(std::move(other.m_tasks)),
      m_oneWay(std::move(other.m_oneWay)),
      m_moves(std::move(other.m_moves)),
      m_begun(std::move(other.m_begun)),
      m_ended(std::move(other.m_ended)),
      m_hits(std::move(other.m_hits)),
      m_removed(std::move(other.m_removed)),
      m_breakable(std::move(other.m_breakable)),
      m_broken(std::move(other.m_broken)),
      m_ground(other.m_ground) {
}

World2D& World2D::operator=(World2D&& other) noexcept {
    std::swap(m_world, other.m_world);
    std::swap(m_subSteps, other.m_subSteps);
    std::swap(m_tasks, other.m_tasks);
    std::swap(m_oneWay, other.m_oneWay);
    std::swap(m_moves, other.m_moves);
    std::swap(m_begun, other.m_begun);
    std::swap(m_ended, other.m_ended);
    std::swap(m_hits, other.m_hits);
    std::swap(m_removed, other.m_removed);
    std::swap(m_breakable, other.m_breakable);
    std::swap(m_broken, other.m_broken);
    std::swap(m_ground, other.m_ground);
    return *this;
}

void World2D::step(f32 seconds) {
    TESERRA_ASSERT(isAmount(seconds), "A physics step cannot take {} seconds", seconds);
    m_moves.clear();
    m_begun.clear();
    m_ended.clear();
    m_hits.clear();
    m_broken.clear();
    if (seconds == 0.0F) {
        return;
    }
    const b2WorldId world = b2LoadWorldId(m_world);
    if (m_tasks) {
        // Threads that came after the world have no place in Box2D's memory, so they must not help.
        m_tasks->parallel = m_tasks->jobs->workerCount() < m_tasks->threads &&
                            b2World_GetAwakeBodyCount(world) >= kMinParallelBodies;
        m_tasks->used = 0;
    }
    b2World_Step(world, seconds, static_cast<int>(m_subSteps));
    const b2BodyEvents events = b2World_GetBodyEvents(world);
    for (const b2BodyMoveEvent& event : std::span(events.moveEvents, static_cast<usize>(events.moveCount))) {
        m_moves.push_back({.body = fromBox(event.bodyId),
                           .user = fromUserData(event.userData),
                           .position = fromBox(event.transform.p),
                           .rotation = fromBox(event.transform.q),
                           .fellAsleep = event.fellAsleep});
    }
    readContacts();
    breakJoints();
}

void World2D::breakJoints() {
    std::erase_if(m_breakable, [&](const Breakable& limits) {
        const b2JointId id = toBox(limits.joint);
        if (!b2Joint_IsValid(id)) {
            return true; // it went with a body
        }
        const f32 force = lengthOf(fromBox(b2Joint_GetConstraintForce(id)));
        const f32 torque = std::abs(b2Joint_GetConstraintTorque(id));
        if ((limits.force == 0.0F || force <= limits.force) &&
            (limits.torque == 0.0F || torque <= limits.torque)) {
            return false;
        }
        m_broken.push_back({.user = fromUserData(b2Joint_GetUserData(id)), .force = force, .torque = torque});
        b2Joint_WakeBodies(id);
        b2DestroyJoint(id);
        return true;
    });
}

void World2D::readContacts() {
    std::ranges::sort(m_removed, {}, &RemovedShape::shape);
    const auto userOf = [&](b2ShapeId shape) -> u64 {
        if (b2Shape_IsValid(shape)) {
            return fromUserData(b2Shape_GetUserData(shape));
        }
        const u64 id = b2StoreShapeId(shape);
        const auto found = std::ranges::lower_bound(m_removed, id, {}, &RemovedShape::shape);
        TESERRA_ASSERT(found != m_removed.end() && found->shape == id, "A removed shape was not noted");
        return found->user;
    };
    const auto list = [](const auto* events, int count) {
        return std::span(events, static_cast<usize>(count));
    };

    const b2WorldId world = b2LoadWorldId(m_world);
    const b2ContactEvents contacts = b2World_GetContactEvents(world);
    m_oneWay->update(contacts);
    for (const auto& event : list(contacts.beginEvents, contacts.beginCount)) {
        m_begun.push_back({.userA = userOf(event.shapeIdA), .userB = userOf(event.shapeIdB)});
    }
    for (const auto& event : list(contacts.endEvents, contacts.endCount)) {
        m_ended.push_back({.userA = userOf(event.shapeIdA), .userB = userOf(event.shapeIdB)});
    }
    for (const auto& event : list(contacts.hitEvents, contacts.hitCount)) {
        m_hits.push_back({.userA = userOf(event.shapeIdA),
                          .userB = userOf(event.shapeIdB),
                          .point = fromBox(event.point),
                          .normal = fromBox(event.normal),
                          .speed = event.approachSpeed});
    }
    const b2SensorEvents sensors = b2World_GetSensorEvents(world);
    for (const auto& event : list(sensors.beginEvents, sensors.beginCount)) {
        m_begun.push_back({.userA = userOf(event.sensorShapeId), .userB = userOf(event.visitorShapeId)});
    }
    for (const auto& event : list(sensors.endEvents, sensors.endCount)) {
        m_ended.push_back({.userA = userOf(event.sensorShapeId), .userB = userOf(event.visitorShapeId)});
    }
    m_removed.clear();
}

void World2D::noteRemoved(BodyHandle body) {
    const b2BodyId id = toBox(body);
    std::vector<b2ShapeId> shapes(static_cast<usize>(b2Body_GetShapeCount(id)));
    shapes.resize(static_cast<usize>(b2Body_GetShapes(id, shapes.data(), static_cast<int>(shapes.size()))));
    for (const b2ShapeId shape : shapes) {
        m_removed.push_back(
            {.shape = b2StoreShapeId(shape), .user = fromUserData(b2Shape_GetUserData(shape))});
    }
}

Vec2 World2D::gravity() const noexcept {
    return fromBox(b2World_GetGravity(b2LoadWorldId(m_world)));
}

void World2D::setGravity(Vec2 gravity) noexcept {
    TESERRA_ASSERT(isFinite(gravity), "Gravity is not finite");
    b2World_SetGravity(b2LoadWorldId(m_world), toBox(gravity));
}

WorldStats World2D::stats() const noexcept {
    const b2WorldId world = b2LoadWorldId(m_world);
    const b2Counters counters = b2World_GetCounters(world);
    return {.bodies = static_cast<u32>(counters.bodyCount) - (m_ground.isNull() ? 0 : 1),
            .awakeBodies = static_cast<u32>(b2World_GetAwakeBodyCount(world)),
            .shapes = static_cast<u32>(counters.shapeCount),
            .contacts = static_cast<u32>(counters.contactCount)};
}

BodyHandle World2D::createBody(const BodyDef& def) {
    TESERRA_ASSERT(isValid(def.settings) && isFinite(def.position) &&
                       b2IsValidRotation(toBox(def.rotation)) && isFinite(def.linearVelocity) &&
                       std::isfinite(def.angularVelocity),
                   "A body's numbers are not finite, a damping is negative or its rotation is not one");
    b2BodyDef bodyDef = b2DefaultBodyDef();
    bodyDef.type = toBox(def.settings.type);
    bodyDef.position = toBox(def.position);
    bodyDef.rotation = toBox(def.rotation);
    bodyDef.linearVelocity = toBox(def.linearVelocity);
    bodyDef.angularVelocity = def.angularVelocity;
    bodyDef.linearDamping = def.settings.linearDamping;
    bodyDef.angularDamping = def.settings.angularDamping;
    bodyDef.gravityScale = def.settings.gravityScale;
    bodyDef.userData = toUserData(def.user);
    bodyDef.enableSleep = def.settings.canSleep;
    bodyDef.fixedRotation = def.settings.fixedRotation;
    bodyDef.isBullet = def.settings.bullet;
    return fromBox(b2CreateBody(b2LoadWorldId(m_world), &bodyDef));
}

void World2D::destroyBody(BodyHandle body) {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    noteRemoved(body);
    b2DestroyBody(toBox(body));
}

bool World2D::contains(BodyHandle body) const noexcept {
    const b2BodyId id = toBox(body);
    return id.world0 + 1 == b2LoadWorldId(m_world).index1 && b2Body_IsValid(id);
}

Result<ShapeHandle> World2D::addShape(BodyHandle body, const Shape& shape, const ShapeDef& def) {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    if (!isAmount(def.density) || !isAmount(def.friction) || !isAmount(def.restitution)) {
        return badShape("A shape's density, friction and restitution cannot be negative");
    }
    if (def.oneWay && !std::holds_alternative<Chain>(shape)) {
        return badShape("Only a chain can be one-way");
    }
    Result<ShapeHandle> added = std::visit(ShapeCreator{.body = toBox(body), .def = def}, shape);
    if (added) {
        b2Body_SetAwake(toBox(body), true); // Box2D leaves it asleep with its new mass
    }
    return added;
}

void World2D::removeShape(ShapeHandle shape) {
    TESERRA_ASSERT(contains(shape), "The shape is not in this world");
    if ((shape.value & kChainBit) != 0) {
        const b2ChainId chain = b2LoadChainId(shape.value & ~kChainBit);
        std::vector<b2ShapeId> lines(static_cast<usize>(b2Chain_GetSegmentCount(chain)));
        b2Chain_GetSegments(chain, lines.data(), static_cast<int>(lines.size()));
        for (const b2ShapeId line : lines) {
            m_removed.push_back(
                {.shape = b2StoreShapeId(line), .user = fromUserData(b2Shape_GetUserData(line))});
        }
        b2DestroyChain(chain); // of a static or kinematic body
    } else {
        const b2ShapeId id = b2LoadShapeId(shape.value);
        m_removed.push_back({.shape = shape.value, .user = fromUserData(b2Shape_GetUserData(id))});
        const b2BodyId body = b2Shape_GetBody(id);
        b2DestroyShape(id, true);
        b2Body_SetAwake(body, true);
    }
}

bool World2D::contains(ShapeHandle shape) const noexcept {
    const u16 world = b2LoadWorldId(m_world).index1;
    if ((shape.value & kChainBit) != 0) {
        const b2ChainId id = b2LoadChainId(shape.value & ~kChainBit);
        return id.world0 + 1 == world && b2Chain_IsValid(id);
    }
    const b2ShapeId id = b2LoadShapeId(shape.value);
    return id.world0 + 1 == world && b2Shape_IsValid(id);
}

Result<JointHandle> World2D::addJoint(const JointDef& def) {
    TESERRA_ASSERT((def.a.isNull() || contains(def.a)) && (def.b.isNull() || contains(def.b)),
                   "A body of the joint is not in this world");
    TESERRA_TRY(check(def));
    if (def.b.isNull() || def.a == def.b || (def.type == JointType::Mouse && !def.a.isNull())) {
        return fail(ErrorCode::InvalidArgument, Module::Physics,
                    "A joint needs two bodies, or one and the world: a Mouse joint takes only that");
    }
    if (def.a.isNull() && m_ground.isNull()) {
        m_ground = createBody({.settings = {.type = BodyType::Static}});
    }
    const b2JointId id =
        makeJoint(b2LoadWorldId(m_world), def, toBox(def.a.isNull() ? m_ground : def.a), toBox(def.b));
    setNumbers(id, def);
    const JointHandle joint{b2StoreJointId(id)};
    if (def.breakForce > 0.0F || def.breakTorque > 0.0F) {
        m_breakable.push_back({.joint = joint, .force = def.breakForce, .torque = def.breakTorque});
    }
    return joint;
}

Result<void> World2D::setJoint(JointHandle joint, const JointDef& def) {
    TESERRA_ASSERT(contains(joint), "The joint is not in this world");
    const b2JointId id = toBox(joint);
    TESERRA_ASSERT(fromBox(b2Joint_GetBodyA(id)) == (def.a.isNull() ? m_ground : def.a) &&
                       fromBox(b2Joint_GetBodyB(id)) == def.b && b2Joint_GetType(id) == toBox(def.type),
                   "A joint keeps its type and its bodies");
    TESERRA_TRY(check(def));
    setNumbers(id, def);
    b2Joint_SetUserData(id, toUserData(def.user));
    const auto known = std::ranges::find(m_breakable, joint, &Breakable::joint);
    if (known != m_breakable.end()) {
        known->force = def.breakForce;
        known->torque = def.breakTorque;
    } else if (def.breakForce > 0.0F || def.breakTorque > 0.0F) {
        m_breakable.push_back({.joint = joint, .force = def.breakForce, .torque = def.breakTorque});
    }
    return {};
}

void World2D::removeJoint(JointHandle joint) {
    TESERRA_ASSERT(contains(joint), "The joint is not in this world");
    b2Joint_WakeBodies(toBox(joint));
    b2DestroyJoint(toBox(joint)); // breakJoints() forgets its limits
}

bool World2D::contains(JointHandle joint) const noexcept {
    const b2JointId id = toBox(joint);
    return id.world0 + 1 == b2LoadWorldId(m_world).index1 && b2Joint_IsValid(id);
}

u64 World2D::user(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return fromUserData(b2Body_GetUserData(toBox(body)));
}

BodySettings World2D::settings(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    const b2BodyId id = toBox(body);
    return {.type = fromBox(b2Body_GetType(id)),
            .linearDamping = b2Body_GetLinearDamping(id),
            .angularDamping = b2Body_GetAngularDamping(id),
            .gravityScale = b2Body_GetGravityScale(id),
            .fixedRotation = b2Body_IsFixedRotation(id),
            .bullet = b2Body_IsBullet(id),
            .canSleep = b2Body_IsSleepEnabled(id)};
}

void World2D::setSettings(BodyHandle body, const BodySettings& settings) {
    TESERRA_ASSERT(isValid(settings), "A body's settings are not finite or a damping is negative");
    const BodySettings current = this->settings(body);
    const b2BodyId id = toBox(body);
    if (settings.type != current.type) {
        b2Body_SetType(id, toBox(settings.type));
    }
    if (settings.linearDamping != current.linearDamping) {
        b2Body_SetLinearDamping(id, settings.linearDamping);
    }
    if (settings.angularDamping != current.angularDamping) {
        b2Body_SetAngularDamping(id, settings.angularDamping);
    }
    if (settings.gravityScale != current.gravityScale) {
        b2Body_SetGravityScale(id, settings.gravityScale);
    }
    if (settings.fixedRotation != current.fixedRotation) {
        b2Body_SetFixedRotation(id, settings.fixedRotation);
    }
    if (settings.bullet != current.bullet) {
        b2Body_SetBullet(id, settings.bullet);
    }
    if (settings.canSleep != current.canSleep) {
        b2Body_EnableSleep(id, settings.canSleep);
    }
    if (settings != current) {
        b2Body_SetAwake(id, true);
    }
}

Vec2 World2D::position(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return fromBox(b2Body_GetPosition(toBox(body)));
}

Rotation World2D::rotation(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return fromBox(b2Body_GetRotation(toBox(body)));
}

void World2D::setTransform(BodyHandle body, Vec2 position, Rotation rotation) {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(isFinite(position) && b2IsValidRotation(toBox(rotation)),
                   "The transform is not a valid one");
    // Box2D leaves the bodies that rested on this one asleep in the air.
    const auto wakeAround = [&] {
        std::vector<b2BodyId> bodies;
        const b2AABB box = b2Body_ComputeAABB(toBox(body));
        b2World_OverlapAABB(
            b2LoadWorldId(m_world),
            {b2Sub(box.lowerBound, {kTouching, kTouching}), b2Add(box.upperBound, {kTouching, kTouching})},
            b2QueryFilter{.categoryBits = ~u64{0}, .maskBits = ~u64{0}},
            [](b2ShapeId shape, void* found) {
                static_cast<std::vector<b2BodyId>*>(found)->push_back(b2Shape_GetBody(shape));
                return true;
            },
            &bodies);
        for (const b2BodyId other : bodies) {
            b2Body_SetAwake(other, true);
        }
    };
    wakeAround();
    b2Body_SetTransform(toBox(body), toBox(position), toBox(rotation));
    wakeAround();
}

Vec2 World2D::linearVelocity(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return fromBox(b2Body_GetLinearVelocity(toBox(body)));
}

void World2D::setLinearVelocity(BodyHandle body, Vec2 velocity) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(isFinite(velocity), "The velocity is not finite");
    b2Body_SetLinearVelocity(toBox(body), toBox(velocity));
}

f32 World2D::angularVelocity(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return b2Body_GetAngularVelocity(toBox(body));
}

void World2D::setAngularVelocity(BodyHandle body, f32 velocity) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(std::isfinite(velocity), "The velocity is not finite");
    b2Body_SetAngularVelocity(toBox(body), velocity);
}

void World2D::applyForce(BodyHandle body, Vec2 force) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(isFinite(force), "The force is not finite");
    b2Body_ApplyForceToCenter(toBox(body), toBox(force), true);
}

void World2D::applyForce(BodyHandle body, Vec2 force, Vec2 point) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(isFinite(force) && isFinite(point), "The force or its point is not finite");
    b2Body_ApplyForce(toBox(body), toBox(force), toBox(point), true);
}

void World2D::applyTorque(BodyHandle body, f32 torque) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(std::isfinite(torque), "The torque is not finite");
    b2Body_ApplyTorque(toBox(body), torque, true);
}

void World2D::applyImpulse(BodyHandle body, Vec2 impulse) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(isFinite(impulse), "The impulse is not finite");
    b2Body_ApplyLinearImpulseToCenter(toBox(body), toBox(impulse), true);
}

void World2D::applyImpulse(BodyHandle body, Vec2 impulse, Vec2 point) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    TESERRA_ASSERT(isFinite(impulse) && isFinite(point), "The impulse or its point is not finite");
    b2Body_ApplyLinearImpulse(toBox(body), toBox(impulse), toBox(point), true);
}

f32 World2D::mass(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return b2Body_GetMass(toBox(body));
}

bool World2D::isAwake(BodyHandle body) const noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    return b2Body_IsAwake(toBox(body));
}

void World2D::setAwake(BodyHandle body, bool awake) noexcept {
    TESERRA_ASSERT(contains(body), "The body is not in this world");
    b2Body_SetAwake(toBox(body), awake);
}

std::optional<CastHit> World2D::raycast(Vec2 from, Vec2 delta, const QueryFilter& filter) const {
    TESERRA_ASSERT(isFinite(from) && isFinite(delta), "A ray is not finite");
    CastQuery query{.filter = filter, .length = lengthOf(delta), .skipsStart = true};
    b2World_CastRay(b2LoadWorldId(m_world), toBox(from), toBox(delta), queryFilterOf(filter),
                    &CastQuery::found, &query);
    return query.first;
}

void World2D::raycastAll(Vec2 from, Vec2 delta, std::vector<CastHit>& out, const QueryFilter& filter) const {
    TESERRA_ASSERT(isFinite(from) && isFinite(delta), "A ray is not finite");
    const auto before = static_cast<std::ptrdiff_t>(out.size());
    CastQuery query{.filter = filter, .length = lengthOf(delta), .skipsStart = true, .all = &out};
    b2World_CastRay(b2LoadWorldId(m_world), toBox(from), toBox(delta), queryFilterOf(filter),
                    &CastQuery::found, &query);
    std::ranges::sort(out.begin() + before, out.end(), {},
                      [](const CastHit& hit) { return std::tuple(hit.distance, hit.user, hit.shape.value); });
}

std::optional<CastHit> World2D::shapeCast(const ConvexShape& shape, Vec2 position, Vec2 delta,
                                          const QueryFilter& filter) const {
    TESERRA_ASSERT(isFinite(delta), "The way of a shape cast is not finite");
    const b2ShapeProxy proxy = proxyOf(shape, position);
    CastQuery query{.filter = filter, .length = lengthOf(delta), .skipsStart = false};
    b2World_CastShape(b2LoadWorldId(m_world), &proxy, toBox(delta), queryFilterOf(filter), &CastQuery::found,
                      &query);
    return query.first;
}

void World2D::overlap(const ConvexShape& shape, Vec2 position, std::vector<OverlapHit>& out,
                      const QueryFilter& filter) const {
    struct Query {
        const QueryFilter& filter;
        std::vector<OverlapHit>& out;
    } query{.filter = filter, .out = out};
    const auto before = static_cast<std::ptrdiff_t>(out.size());
    const b2ShapeProxy proxy = proxyOf(shape, position);
    b2World_OverlapShape(
        b2LoadWorldId(m_world), &proxy, queryFilterOf(filter),
        [](b2ShapeId found, void* context) {
            const Query& self = *static_cast<const Query*>(context);
            if (sees(self.filter, found)) {
                self.out.push_back({.shape = handleOf(found),
                                    .body = fromBox(b2Shape_GetBody(found)),
                                    .user = fromUserData(b2Shape_GetUserData(found))});
            }
            return true;
        },
        &query);
    std::ranges::sort(out.begin() + before, out.end(), {},
                      [](const OverlapHit& hit) { return std::tuple(hit.user, hit.shape.value); });
    out.erase(std::unique(out.begin() + before, out.end()), out.end()); // the lines of one chain
}

} // namespace teserra::physics

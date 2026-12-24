#include <teserra/physics/character.hpp>

#include <teserra/core/assert.hpp>

#include "box2d_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <utility>

namespace teserra::physics {

namespace {

// The gap that a character keeps to everything. Box2D's casts stop half a centimeter inside a shape, so they
// never start in one while there is a gap.
constexpr f32 kGap = 0.005F;
constexpr f32 kCastDepth = 0.005F;
// How far from its surface a shape is looked for that moves into the character.
constexpr f32 kReach = 0.25F;
constexpr int kMaxSlides = 5;
// Hanging on an edge by less than this much of its underside, a character slides off: the cosine of 60
// degrees.
constexpr f32 kEdgeHold = 0.5F;

[[nodiscard]] f32 dot(Vec2 a, Vec2 b) noexcept {
    return (a.x * b.x) + (a.y * b.y);
}

struct Contact {
    b2ShapeId shape{};
    Vec2 point{0.0F};
    Vec2 normal{0.0F};
    // How much of the way is left.
    f32 left = 0.0F;
};

struct Ground {
    b2ShapeId shape{};
    Vec2 normal{0.0F, 1.0F};
};

// One move of a character: a capsule that is swept through the world, stops a little before what it meets and
// goes on along it.
class Mover {
public:
    Mover(b2WorldId world, b2BodyId body, const b2Capsule& capsule, const b2Filter& filter,
          const CharacterMove& move, f32 seconds)
        : m_world(world),
          m_body(body),
          m_filter{.categoryBits = filter.categoryBits, .maskBits = filter.maskBits},
          m_move(move),
          m_seconds(seconds),
          m_walkable(std::cos(move.maxSlope) - 0.001F),
          m_a(fromBox(capsule.center1)),
          m_b(fromBox(capsule.center2)),
          m_radius(capsule.radius),
          m_velocity(move.velocity) {}

    CharacterResult run() {
        const b2BodyId stoodOn = toBox(m_move.ground);
        const bool isCarried = m_move.grounded && !m_move.ground.isNull() && b2Body_IsValid(stoodOn);
        Vec2 carried = isCarried ? velocityAt(stoodOn, foot(m_move.groundNormal)) : Vec2{0.0F};
        getOut(isCarried ? stoodOn : b2_nullBodyId);
        if (m_move.grounded && m_velocity.y <= 0.0F) {
            m_velocity.y = 0.0F;
            walk(m_velocity.x * m_seconds, m_move.groundNormal);
            if (!m_ground) {
                m_velocity += carried;
            }
        } else {
            m_velocity += carried;
            carried = Vec2{0.0F};
            fly();
        }
        // Everything was where it is before the step. The ground takes the character along during it.
        CharacterResult result{.velocity = m_velocity,
                               .grounded = m_ground.has_value(),
                               .wallNormal = m_wall,
                               .ceiling = m_ceiling};
        if (m_ground) {
            m_carrier = b2Shape_GetBody(m_ground->shape);
            carried = velocityAt(m_carrier, foot(m_ground->normal));
            result.groundNormal = m_ground->normal;
            result.groundVelocity = carried;
            result.ground = fromBox(m_carrier);
            result.groundUser = fromUserData(b2Shape_GetUserData(m_ground->shape));
        }
        slide(carried * m_seconds);
        return result;
    }

    [[nodiscard]] Vec2 moved() const noexcept { return m_position; }

private:
    // ---- what is in the way ----

    [[nodiscard]] bool isIgnored(b2ShapeId shape) const noexcept {
        const b2BodyId body = b2Shape_GetBody(shape);
        return b2Shape_IsSensor(shape) || B2_ID_EQUALS(body, m_body) || B2_ID_EQUALS(body, m_carrier);
    }

    // The lowest point of the character along `up`.
    [[nodiscard]] f32 lowest(Vec2 up) const noexcept {
        return std::min(dot(up, m_position + m_a), dot(up, m_position + m_b)) - m_radius;
    }

    // Whether a surface with `normal` stops the character: a line of a chain only from its front, and a
    // one-way line only what was over it.
    [[nodiscard]] bool stops(b2ShapeId shape, Vec2 normal) const noexcept {
        if (b2Shape_GetType(shape) != b2_chainSegmentShape) {
            return true;
        }
        const b2Segment line = b2Shape_GetChainSegment(shape).segment;
        const b2BodyId body = b2Shape_GetBody(shape);
        const Vec2 from = fromBox(b2Body_GetWorldPoint(body, line.point1));
        const Vec2 to = fromBox(b2Body_GetWorldPoint(body, line.point2));
        const Vec2 front = Vec2{to.y - from.y, from.x - to.x} / lengthOf(to - from);
        if (dot(normal, front) <= 0.0F) {
            return false;
        }
        if (!b2Shape_ArePreSolveEventsEnabled(shape)) {
            return true;
        }
        const f32 rises = std::max(dot(velocityAt(body, from), front), 0.0F) * m_seconds;
        return !m_move.dropThrough && lowest(front) - dot(front, from) >= -(kGap + rises);
    }

    [[nodiscard]] static Vec2 velocityAt(b2BodyId body, Vec2 point) noexcept {
        return fromBox(b2Body_GetWorldPointVelocity(body, toBox(point)));
    }

    // The point of the character that stands on ground with `normal`.
    [[nodiscard]] Vec2 foot(Vec2 normal) const noexcept {
        return m_position + (m_a.y < m_b.y ? m_a : m_b) - (normal * m_radius);
    }

    // ---- moving ----

    // Moves by `delta` up to a gap before the first thing in the way, and gives that.
    std::optional<Contact> sweep(Vec2 delta) {
        const f32 length = lengthOf(delta);
        if (length <= 0.0F) {
            return std::nullopt;
        }
        const Vec2 way = delta / length;
        struct Query {
            const Mover& mover;
            Vec2 way;
            std::optional<Contact> first;
        } query{.mover = *this, .way = way, .first = std::nullopt};
        // A little further, so that it does not end closer than the gap to something.
        const f32 ahead = length + (4.0F * (kGap + kCastDepth));
        const std::array<b2Vec2, 2> centers{toBox(m_a), toBox(m_b)};
        const b2ShapeProxy proxy =
            b2MakeOffsetProxy(centers.data(), 2, m_radius, toBox(m_position), b2Rot_identity);
        b2World_CastShape(
            m_world, &proxy, toBox(way * ahead), m_filter,
            [](b2ShapeId shape, b2Vec2 point, b2Vec2 normal, f32 fraction, void* context) {
                constexpr f32 kSkip = -1.0F;
                Query& self = *static_cast<Query*>(context);
                const Vec2 out = fromBox(normal);
                // What it starts in is getOut()'s, and what it leaves is not in the way.
                if (fraction == 0.0F || dot(out, self.way) >= 0.0F || self.mover.isIgnored(shape) ||
                    !self.mover.stops(shape, out)) {
                    return kSkip;
                }
                self.first = {.shape = shape, .point = fromBox(point), .normal = out, .left = fraction};
                return fraction;
            },
            &query);
        if (!query.first) {
            m_position += delta;
            return std::nullopt;
        }
        Contact& contact = *query.first;
        const f32 back = (kGap + kCastDepth) / std::max(-dot(way, contact.normal), 0.1F);
        const f32 done = std::clamp((contact.left * ahead) - back, 0.0F, length);
        m_position += way * done;
        contact.left = 1.0F - (done / length);
        return contact.left > 0.0F ? query.first : std::nullopt;
    }

    // Out of what the character is in, or what will have moved into it after the step, but for `stoodOn`,
    // which takes it along. Not out of dynamic bodies: its own body pushes those away.
    void getOut(b2BodyId stoodOn) {
        struct Plane {
            Vec2 normal;
            f32 depth;
        };
        struct Query {
            const Mover& mover;
            b2BodyId stoodOn;
            std::array<Plane, 8> planes{};
            usize count = 0;
            f32 rises = 0.0F;
        } query{.mover = *this, .stoodOn = stoodOn};
        const b2Capsule reach{.center1 = toBox(m_position + m_a),
                              .center2 = toBox(m_position + m_b),
                              .radius = m_radius + kReach};
        b2World_CollideMover(
            m_world, &reach, m_filter,
            [](b2ShapeId shape, const b2PlaneResult* plane, void* context) {
                Query& self = *static_cast<Query*>(context);
                const Vec2 normal = fromBox(plane->plane.normal);
                const b2BodyId body = b2Shape_GetBody(shape);
                if (self.mover.isIgnored(shape) || b2Body_GetType(body) == b2_dynamicBody ||
                    !self.mover.stops(shape, normal)) {
                    return true;
                }
                const f32 speed = B2_ID_EQUALS(body, self.stoodOn)
                                      ? 0.0F
                                      : dot(velocityAt(body, self.mover.foot(normal)), normal);
                const f32 comes = std::max(speed, 0.0F) * self.mover.m_seconds;
                const f32 depth = plane->plane.offset - kReach + comes;
                if (depth > -kGap * 0.5F) {
                    if (normal.y >= kEdgeHold) {
                        self.rises = std::max(self.rises, speed);
                    }
                    self.planes[self.count++] = {.normal = normal, .depth = depth + kGap};
                }
                return self.count < self.planes.size();
            },
            &query);
        Vec2 out{0.0F};
        for (int round = 0; round < 8; ++round) {
            for (const Plane& plane : std::span(query.planes).first(query.count)) {
                out += plane.normal * std::max(plane.depth - dot(plane.normal, out), 0.0F);
            }
        }
        m_position += out;
        m_rises = query.rises;
    }

    // Moves by `delta` and along whatever is in the way.
    void slide(Vec2 delta) {
        Vec2 last{0.0F};
        for (int i = 0; i < kMaxSlides; ++i) {
            const std::optional<Contact> contact = sweep(delta);
            if (!contact) {
                return;
            }
            delta = without(delta * contact->left, contact->normal);
            if (dot(delta, last) < 0.0F) {
                return; // in a corner
            }
            last = contact->normal;
        }
    }

    // `value` without its part into the surface.
    [[nodiscard]] static Vec2 without(Vec2 value, Vec2 normal) noexcept {
        return value - (normal * std::min(dot(value, normal), 0.0F));
    }

    // Goes `way` meters to the side along the ground, up and down slopes and steps.
    void walk(f32 way, Vec2 normal) {
        const f32 wanted = std::abs(way);
        for (int i = 0; i < kMaxSlides && way != 0.0F; ++i) {
            const std::optional<Contact> contact = sweep(Vec2{normal.y, -normal.x} * (way / normal.y));
            if (!contact) {
                break;
            }
            way *= contact->left;
            if (contact->normal.y >= m_walkable) {
                normal = contact->normal;
                continue;
            }
            if (stepUp(way)) {
                return;
            }
            // On the ground it only goes to the side, so whatever stops it is upright.
            hitWall(*contact, {std::copysign(1.0F, contact->normal.x), 0.0F});
            break;
        }
        // Down to the ground, which may have gone down as steeply as the character can walk, or by a step.
        findGround(std::max(m_move.stepHeight, wanted * std::tan(m_move.maxSlope)) + (4.0F * kGap));
    }

    // Up a step that is in the way, if there is one that is low enough with ground on it.
    bool stepUp(f32 way) {
        const Vec2 start = m_position;
        const auto isUp = [&] {
            if (m_move.stepHeight <= 0.0F) {
                return false;
            }
            static_cast<void>(sweep({0.0F, m_move.stepHeight}));
            const Vec2 raised = m_position;
            const f32 height = raised.y - start.y;
            // Far enough to stand on it with the middle, and not only to touch its edge.
            static_cast<void>(sweep({std::copysign(std::max(std::abs(way), m_radius), way), 0.0F}));
            if (std::abs(m_position.x - raised.x) <= kGap) {
                return false;
            }
            const std::optional<Contact> top = sweep({0.0F, -height});
            const std::optional<Ground> ground = top ? groundOf(*top) : std::nullopt;
            if (!ground || m_position.y <= start.y + kGap) {
                return false;
            }
            m_position = raised;
            static_cast<void>(sweep({way, 0.0F}));
            static_cast<void>(sweep({0.0F, -height}));
            m_ground = ground;
            return true;
        };
        const bool up = isUp();
        if (!up) {
            m_position = start;
        }
        return up;
    }

    // Through the air, until it lands.
    void fly() {
        m_velocity += fromBox(b2World_GetGravity(m_world)) * (m_move.gravityScale * m_seconds);
        const bool falls = m_velocity.y <= 0.0F;
        const bool lands = m_velocity.y <= m_rises;
        Vec2 delta = m_velocity * m_seconds;
        Vec2 last{0.0F};
        for (int i = 0; i < kMaxSlides; ++i) {
            const std::optional<Contact> contact = sweep(delta);
            if (!contact) {
                break;
            }
            delta *= contact->left;
            Vec2 normal = contact->normal;
            if (falls) {
                if (const std::optional<Ground> ground = groundOf(*contact)) {
                    land(*ground, delta.x);
                    return;
                }
            }
            if (normal.y > 0.0F) {
                // Too steep to stand on, or to go up by running into it: down along it, as fast as beside it.
                const f32 aside = falls ? -normal.y / normal.x : 0.0F;
                delta.x = delta.y * aside;
                m_velocity.x = m_velocity.y * aside;
            }
            if (normal.y < -kEdgeHold) {
                m_ceiling = true;
            }
            hitWall(*contact, normal);
            delta = without(delta, normal);
            if (dot(delta, last) < 0.0F) {
                break; // in a corner
            }
            last = normal;
        }
        // What rises under it is still below: getOut() went to where that will be.
        if (lands && findGround((2.0F * kGap) + (2.0F * m_rises * m_seconds)) && m_ground) {
            land(Ground{*m_ground}, 0.0F);
        }
    }

    // On the ground, on which the rest of the way goes on.
    void land(const Ground& ground, f32 way) {
        const Vec2 carried = velocityAt(b2Shape_GetBody(ground.shape), foot(ground.normal));
        m_velocity = {m_velocity.x - carried.x, 0.0F};
        walk(way, ground.normal);
        if (!m_ground) {
            m_velocity += carried;
        }
    }

    // ---- what it touches ----

    // Takes the part along `normal` from the velocity, or gives it to a body that can be pushed.
    void hitWall(const Contact& contact, Vec2 normal) {
        const b2BodyId body = b2Shape_GetBody(contact.shape);
        Vec2 yields{0.0F};
        if (b2Body_GetType(body) == b2_dynamicBody) {
            // Up to the character's own speed, through the middle so that it does not turn over.
            const f32 approach = dot(m_velocity - fromBox(b2Body_GetLinearVelocity(body)), normal);
            const f32 mass = b2Body_GetMass(body);
            const f32 impulse = std::min(-approach * mass, m_move.pushForce * m_seconds);
            if (impulse > 0.0F) {
                b2Body_ApplyLinearImpulseToCenter(body, toBox(normal * -impulse), true);
            }
            yields = normal * std::min(dot(fromBox(b2Body_GetLinearVelocity(body)), normal), 0.0F);
        }
        m_velocity = without(m_velocity - yields, normal) + yields;
        if (contact.normal.y > -kEdgeHold) {
            m_wall = contact.normal;
        }
    }

    // The ground of a contact from above, if it is one to stand on.
    [[nodiscard]] std::optional<Ground> groundOf(const Contact& contact) const {
        const Vec2 normal = contact.normal;
        if (normal.y > 0.9999F) {
            return Ground{.shape = contact.shape, .normal = normal};
        }
        if (normal.y >= kEdgeHold) {
            // On an edge the normal is that of the character's round underside: look at what is behind it.
            constexpr f32 kBehind = 0.02F;
            constexpr f32 kAbove = 0.1F;
            const Vec2 above = contact.point + Vec2{std::copysign(kBehind, -normal.x), kAbove};
            const b2RayResult ray = castDown(above, 2.0F * kAbove);
            if (ray.hit && ray.normal.y >= m_walkable) {
                return Ground{.shape = contact.shape, .normal = fromBox(ray.normal)};
            }
        }
        return normal.y >= m_walkable ? std::optional(Ground{.shape = contact.shape, .normal = normal})
                                      : std::nullopt;
    }

    [[nodiscard]] b2RayResult castDown(Vec2 from, f32 length) const {
        struct Query {
            const Mover& mover;
            b2RayResult result{};
        } query{.mover = *this};
        b2World_CastRay(
            m_world, toBox(from), {0.0F, -length}, m_filter,
            [](b2ShapeId shape, b2Vec2 point, b2Vec2 normal, f32 fraction, void* context) {
                constexpr f32 kSkip = -1.0F;
                Query& self = *static_cast<Query*>(context);
                if (fraction == 0.0F || self.mover.isIgnored(shape)) {
                    return kSkip;
                }
                self.result.shapeId = shape;
                self.result.point = point;
                self.result.normal = normal;
                self.result.hit = true;
                return fraction;
            },
            &query);
        return query.result;
    }

    // Down to ground that is at most `depth` below, past the edge of what it leaves; stays where it is
    // without any.
    bool findGround(f32 depth) {
        const Vec2 start = m_position;
        m_ground.reset();
        Vec2 way{0.0F, -depth};
        for (int i = 0; i < kMaxSlides; ++i) {
            const std::optional<Contact> contact = sweep(way);
            if (contact) {
                m_ground = groundOf(*contact);
            }
            const f32 left = depth - (start.y - m_position.y);
            if (m_ground || left <= kGap || (!contact && way.x == 0.0F)) {
                break;
            }
            way = without({0.0F, -left}, contact ? contact->normal : Vec2{0.0F});
        }
        if (!m_ground) {
            m_position = start;
        }
        return m_ground.has_value();
    }

    b2WorldId m_world;
    b2BodyId m_body;
    b2QueryFilter m_filter;
    const CharacterMove& m_move;
    f32 m_seconds;
    f32 m_walkable; // the least upward part of the normal of ground
    // The capsule in the world, from the character's position.
    Vec2 m_a;
    Vec2 m_b;
    f32 m_radius;

    Vec2 m_position{0.0F}; // from where the step began
    Vec2 m_velocity;
    f32 m_rises = 0.0F; // how fast what is under it comes up into it
    b2BodyId m_carrier = b2_nullBodyId;
    std::optional<Ground> m_ground;
    Vec2 m_wall{0.0F};
    bool m_ceiling = false;
};

} // namespace

Result<CharacterResult> moveCharacter(World2D& world, BodyHandle body, const CharacterMove& move,
                                      f32 seconds) {
    TESERRA_ASSERT(world.contains(body), "The body is not in this world");
    TESERRA_ASSERT(seconds > 0.0F, "A character moves for {} seconds", seconds);
    const b2BodyId id = toBox(body);
    if (b2Body_GetType(id) != b2_kinematicBody) {
        return fail(ErrorCode::InvalidArgument, Module::Physics, "The body of a character is not kinematic");
    }
    // Its first capsule or circle that is not a sensor.
    std::array<b2ShapeId, 16> shapes{};
    const int count = b2Body_GetShapes(id, shapes.data(), static_cast<int>(shapes.size()));
    const std::span<const b2ShapeId> all = std::span(shapes).first(static_cast<usize>(count));
    const auto found = std::ranges::find_if(all, [](b2ShapeId shape) {
        const b2ShapeType type = b2Shape_GetType(shape);
        return !b2Shape_IsSensor(shape) && (type == b2_capsuleShape || type == b2_circleShape);
    });
    if (found == all.end()) {
        return fail(ErrorCode::InvalidArgument, Module::Physics,
                    "The body of a character has no capsule or circle");
    }
    b2Capsule capsule;
    if (b2Shape_GetType(*found) == b2_capsuleShape) {
        capsule = b2Shape_GetCapsule(*found);
    } else {
        const b2Circle circle = b2Shape_GetCircle(*found);
        capsule = {.center1 = circle.center, .center2 = circle.center, .radius = circle.radius};
    }
    capsule.center1 = b2Body_GetWorldPoint(id, capsule.center1);
    capsule.center2 = b2Body_GetWorldPoint(id, capsule.center2);

    Mover mover(b2Body_GetWorld(id), id, capsule, b2Shape_GetFilter(*found), move, seconds);
    CharacterResult result = mover.run();
    b2Body_SetLinearVelocity(id, toBox(mover.moved() / seconds));
    b2Body_SetAngularVelocity(id, 0.0F);
    return result;
}

} // namespace teserra::physics

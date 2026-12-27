#include <teserra/scene/physics_debug.hpp>

#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/physics.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace teserra::scene {

void physicsDebugSystem(ecs::SystemContext& context) {
    const PhysicsDebug& debug = context.resource<const PhysicsDebug>();
    if (!debug.enabled) {
        return;
    }
    physics::World2D* world = context.resource<PhysicsWorld2D>().world();
    auto& draw = context.resource<renderer::DebugDrawList>();
    if (world == nullptr || !draw.isEnabled()) {
        return;
    }
    for (const physics::DebugLine& line : world->debugLines({.shapes = debug.shapes,
                                                             .contacts = debug.contacts,
                                                             .joints = debug.joints,
                                                             .massCenters = debug.massCenters,
                                                             .pointSize = debug.pointSize})) {
        draw.line({line.from, debug.z}, {line.to, debug.z}, line.color);
    }
}

void drawColliderOutline(const Collider2D& collider, const Mat4& world, renderer::DebugDrawList& lines,
                         const Color& color, u32 segments) {
    const f32 cosAngle = std::cos(collider.angle);
    const f32 sinAngle = std::sin(collider.angle);
    // A point of the shape, around its offset, to the world.
    const auto toWorld = [&](Vec2 point) {
        const Vec2 turned{(point.x * cosAngle) - (point.y * sinAngle),
                          (point.x * sinAngle) + (point.y * cosAngle)};
        const Vec4 at = world * Vec4{turned + collider.offset, 0.0F, 1.0F};
        return Vec3{at.x, at.y, 0.0F};
    };
    const auto joined = [&](auto&& pointAt, u32 count, bool closed) {
        const u32 edges = closed && count > 2 ? count : (count > 0 ? count - 1 : 0);
        for (u32 index = 0; index < edges; ++index) {
            lines.line(toWorld(pointAt(index)), toWorld(pointAt((index + 1) % count)), color);
        }
    };
    const Vec2 half = collider.size * 0.5F;
    const u32 steps = std::max(segments, 4U);
    switch (collider.shape) {
        case ColliderShape::Box: {
            const std::array corners{Vec2{-half.x, -half.y}, Vec2{half.x, -half.y}, Vec2{half.x, half.y},
                                     Vec2{-half.x, half.y}};
            joined([&](u32 index) { return corners[index]; }, 4, true);
            break;
        }
        case ColliderShape::Circle: {
            const f32 radius = std::max(half.x, half.y);
            joined(
                [&](u32 index) {
                    const f32 turn =
                        2.0F * std::numbers::pi_v<f32> * static_cast<f32>(index) / static_cast<f32>(steps);
                    return Vec2{std::cos(turn), std::sin(turn)} * radius;
                },
                steps, true);
            break;
        }
        case ColliderShape::Capsule: {
            // Two half circles on the short sides, joined along the long ones.
            const bool wide = half.x >= half.y;
            const f32 radius = wide ? half.y : half.x;
            const Vec2 reach = wide ? Vec2{half.x - radius, 0.0F} : Vec2{0.0F, half.y - radius};
            const u32 halfSteps = steps / 2;
            const f32 start = wide ? -std::numbers::pi_v<f32> * 0.5F : 0.0F;
            joined(
                [&](u32 index) {
                    const bool second = index > halfSteps;
                    const u32 along = second ? index - halfSteps - 1 : index;
                    const f32 turn =
                        start + (second ? std::numbers::pi_v<f32> : 0.0F) +
                        (std::numbers::pi_v<f32> * static_cast<f32>(along) / static_cast<f32>(halfSteps));
                    return (second ? -reach : reach) + Vec2{std::cos(turn), std::sin(turn)} * radius;
                },
                (halfSteps + 1) * 2, true);
            break;
        }
        case ColliderShape::Polygon:
        case ColliderShape::Chain: {
            const auto count = static_cast<u32>(collider.points.size());
            joined([&](u32 index) { return collider.points[index]; }, count,
                   collider.shape == ColliderShape::Polygon || collider.closed);
            break;
        }
    }
}

} // namespace teserra::scene

#include <teserra/scene/camera_follow.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/step_motion.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::scene {

namespace {

// A target slower than this, in world units per second, is not "moving" for the look-ahead.
constexpr f32 kMinLookAheadSpeed = 0.05F;

f32 smoothDampAxis(f32 current, f32 target, f32& velocity, f32 smoothTime, f32 dt) noexcept {
    // The exact solution of a critically damped spring with a fixed target (omega = 2 / smoothTime).
    const f32 omega = 2.0F / smoothTime;
    const f32 decay = std::exp(-omega * dt);
    const f32 change = current - target;
    const f32 carry = (velocity + (omega * change)) * dt;
    velocity = (velocity - (omega * carry)) * decay;
    return target + ((change + carry) * decay);
}

f32 deadZoneAxis(f32 camera, f32 target, f32 half) noexcept {
    const f32 distance = target - camera;
    if (std::abs(distance) <= half) {
        return camera;
    }
    return camera + distance - std::copysign(half, distance);
}

f32 limitAxis(f32 center, f32 half, f32 min, f32 max) noexcept {
    if (max - min <= 2.0F * half) {
        return 0.5F * (min + max);
    }
    return std::clamp(center, min + half, max - half);
}

// Where `entity` is for the follow: the Transform of a root as it is drawn, the GlobalTransform of a child.
bool positionOf(ecs::SystemContext& context, ecs::Entity entity, Vec2& position) {
    if (context.has<Parent>(entity)) {
        if (const auto* global = context.tryGet<const GlobalTransform>(entity)) {
            position = Vec2{global->matrix[3]};
            return true;
        }
        return false;
    }
    if (const auto* transform = context.tryGet<const Transform>(entity)) {
        const auto* motion = context.tryGet<const StepMotion2D>(entity);
        const f32 fraction = context.resource<const Time>().fixedStepFraction();
        position =
            (motion != nullptr ? drawnTransform(*transform, *motion, fraction) : *transform).position2D();
        return true;
    }
    return false;
}

} // namespace

Vec2 smoothDamp(Vec2 current, Vec2 target, Vec2& velocity, f32 smoothTime, f32 dt) noexcept {
    if (dt <= 0.0F) {
        return current;
    }
    if (smoothTime <= 0.0F) {
        velocity = Vec2{0.0F};
        return target;
    }
    return {smoothDampAxis(current.x, target.x, velocity.x, smoothTime, dt),
            smoothDampAxis(current.y, target.y, velocity.y, smoothTime, dt)};
}

Vec2 applyDeadZone(Vec2 camera, Vec2 target, Vec2 halfSize) noexcept {
    return {deadZoneAxis(camera.x, target.x, halfSize.x), deadZoneAxis(camera.y, target.y, halfSize.y)};
}

Vec2 limitView(Vec2 center, Vec2 halfView, Vec2 min, Vec2 max) noexcept {
    return {limitAxis(center.x, halfView.x, min.x, max.x), limitAxis(center.y, halfView.y, min.y, max.y)};
}

void cameraFollowSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    if (dt <= 0.0F) {
        return; // paused: the camera holds still
    }
    for (auto [entity, follow, transform] : context.view<CameraFollow, Transform>()) {
        if (const auto* transition = context.tryGet<const CameraTransition>(entity);
            transition != nullptr && !transition->finished) {
            continue; // a transition moves the camera
        }
        if (context.tryGet<const CameraBlend>(entity) != nullptr) {
            continue; // a blend puts the camera on a shot
        }
        Vec2 targetPosition{0.0F};
        if (follow.target.isNull() || !context.isAlive(follow.target) ||
            !positionOf(context, follow.target, targetPosition)) {
            continue;
        }
        const Vec2 aim = targetPosition + follow.offset;
        if (!follow.started) {
            follow.started = true;
            follow.velocity = Vec2{0.0F};
            follow.lookAheadOffset = Vec2{0.0F};
            follow.lookAheadVelocity = Vec2{0.0F};
            follow.lastTarget = targetPosition;
            transform.setPosition2D(aim);
            continue;
        }

        // The look-ahead: toward where the target is going, once it moves.
        const Vec2 moved = targetPosition - follow.lastTarget;
        follow.lastTarget = targetPosition;
        const f32 distance = math::length(moved);
        Vec2 ahead{0.0F};
        if (follow.lookAhead > 0.0F && distance / dt > kMinLookAheadSpeed) {
            ahead = (moved / distance) * follow.lookAhead;
        }
        follow.lookAheadOffset = smoothDamp(follow.lookAheadOffset, ahead, follow.lookAheadVelocity,
                                            follow.lookAheadSmoothTime, dt);

        // The dead zone is about the view without its look-ahead, which the camera adds on top.
        const Vec2 position = transform.position2D();
        const Vec2 base = applyDeadZone(position - follow.lookAheadOffset, aim, follow.deadZone);
        transform.setPosition2D(
            smoothDamp(position, base + follow.lookAheadOffset, follow.velocity, follow.smoothTime, dt));
    }
}

} // namespace teserra::scene

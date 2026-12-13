#include <teserra/scene/camera_blend.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>

namespace teserra::scene {

namespace {

// Where a shot is: its position and, when it has a CameraZoom, its zoom (0 without one).
struct Pose {
    Vec2 position{0.0F};
    f32 zoom = 0.0F;
};

// The pose of `shot`, or nothing when it is gone, has no Transform, or is the output itself.
bool poseOf(ecs::SystemContext& context, ecs::Entity shot, ecs::Entity output, Pose& pose) {
    if (shot.isNull() || shot == output || !context.isAlive(shot)) {
        return false;
    }
    const auto* transform = context.tryGet<const Transform>(shot);
    if (transform == nullptr) {
        return false;
    }
    pose.position = transform->position2D();
    const auto* zoom = context.tryGet<const CameraZoom>(shot);
    pose.zoom = zoom != nullptr ? zoom->current : 0.0F;
    return true;
}

} // namespace

f32 blendProgress(const CameraBlend& blend) noexcept {
    if (blend.finished || !(blend.duration > 0.0F) || blend.time >= blend.duration) {
        return 1.0F;
    }
    return ease(blend.ease, std::max(blend.time, 0.0F) / blend.duration);
}

void cameraBlendSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Time& time = context.resource<const Time>();
    auto& arrived = context.resource<ecs::Events<CameraBlendFinished>>();
    for (auto [entity, blend, transform] : context.view<CameraBlend, Transform>()) {
        auto* zoom = context.tryGet<CameraZoom>(entity);
        if (!blend.started) {
            blend.started = true;
            blend.time = 0.0F;
            blend.startPosition = transform.position2D();
            blend.startZoom = zoom != nullptr ? zoom->current : 1.0F;
        } else if (!blend.finished) {
            blend.time += blend.unscaled ? time.unscaledDeltaSeconds() : time.deltaSeconds();
        }

        Pose to;
        if (!poseOf(context, blend.to, entity, to)) {
            // Nowhere to go: the output stays where it is, and the end is told once.
            if (!blend.finished) {
                blend.finished = true;
                arrived.send({.camera = entity, .to = blend.to});
            }
            continue;
        }
        // Without a shot to start from, from where the output was; a shot without a zoom starts at the
        // output's own.
        Pose from{.position = blend.startPosition, .zoom = blend.startZoom};
        if (Pose fromShot; poseOf(context, blend.from, entity, fromShot)) {
            from.position = fromShot.position;
            from.zoom = fromShot.zoom > 0.0F ? fromShot.zoom : blend.startZoom;
        }

        const f32 progress = blendProgress(blend);
        transform.setPosition2D((from.position * (1.0F - progress)) + (to.position * progress));
        if (zoom != nullptr && to.zoom > 0.0F) {
            const f32 value = clampZoom(blendZoom(from.zoom, to.zoom, progress), zoom->min, zoom->max);
            // The goal and the zoom shown move together, so the spring of CameraZoom does not lag behind.
            zoom->zoom = value;
            zoom->current = value;
            zoom->velocity = 0.0F;
            zoom->started = true;
        }

        if (!blend.finished && (!(blend.duration > 0.0F) || blend.time >= blend.duration)) {
            blend.finished = true;
            if (auto* follow = context.tryGet<CameraFollow>(entity)) {
                follow->velocity = Vec2{0.0F};
            }
            arrived.send({.camera = entity, .to = blend.to});
        }
    }
}

} // namespace teserra::scene

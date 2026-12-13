#include <teserra/scene/camera_transition.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::scene {

f32 transitionProgress(const CameraTransition& transition) noexcept {
    if (transition.finished || !(transition.duration > 0.0F) || transition.time >= transition.duration) {
        return 1.0F;
    }
    return ease(transition.ease, std::max(transition.time, 0.0F) / transition.duration);
}

f32 blendZoom(f32 from, f32 to, f32 progress) noexcept {
    if (!(from > 0.0F) || !(to > 0.0F)) {
        return to;
    }
    // Exact at both ends, which exp(lerp(log)) is not.
    if (progress == 0.0F) {
        return from;
    }
    if (progress == 1.0F) {
        return to;
    }
    return std::exp((std::log(from) * (1.0F - progress)) + (std::log(to) * progress));
}

void cameraTransitionSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Time& time = context.resource<const Time>();
    auto& finished = context.resource<ecs::Events<CameraTransitionFinished>>();
    for (auto [entity, transition, transform] : context.view<CameraTransition, Transform>()) {
        if (transition.finished) {
            continue;
        }
        auto* zoom = context.tryGet<CameraZoom>(entity);
        const bool movesZoom = zoom != nullptr && transition.zoom > 0.0F;
        if (!transition.started) {
            transition.started = true;
            transition.time = 0.0F;
            transition.fromPosition = transform.position2D();
            transition.fromZoom = zoom != nullptr ? zoom->current : 1.0F;
        } else {
            transition.time += transition.unscaled ? time.unscaledDeltaSeconds() : time.deltaSeconds();
        }

        const bool done = !(transition.duration > 0.0F) || transition.time >= transition.duration;
        const f32 progress = transitionProgress(transition);
        if (transition.movesPosition) {
            transform.setPosition2D((transition.fromPosition * (1.0F - progress)) +
                                    (transition.position * progress));
        }
        if (movesZoom) {
            const f32 goal = clampZoom(transition.zoom, zoom->min, zoom->max);
            const f32 value = blendZoom(transition.fromZoom, goal, progress);
            // The goal and the zoom shown move together, so the spring of CameraZoom does not lag behind.
            zoom->zoom = value;
            zoom->current = value;
            zoom->velocity = 0.0F;
            zoom->started = true;
        }
        if (done) {
            transition.finished = true;
            if (auto* follow = context.tryGet<CameraFollow>(entity)) {
                follow->velocity = Vec2{0.0F};
            }
            finished.send({.camera = entity});
        }
    }
}

} // namespace teserra::scene

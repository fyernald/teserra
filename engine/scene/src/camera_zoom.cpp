#include <teserra/scene/camera_zoom.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/time.hpp>

#include <algorithm>
#include <cmath>

namespace teserra::scene {

f32 clampZoom(f32 zoom, f32 min, f32 max) noexcept {
    if (!(min > 0.0F)) {
        min = 1e-3F;
    }
    if (!(zoom > 0.0F)) {
        return min; // also NaN
    }
    return std::clamp(zoom, min, std::max(min, max));
}

f32 zoomedHeight(f32 baseHeight, f32 zoom, bool wholePixels, f32 viewportPixelsY,
                 f32 pixelsPerUnit) noexcept {
    if (!(baseHeight > 0.0F) || !(zoom > 0.0F)) {
        return baseHeight;
    }
    if (wholePixels && viewportPixelsY > 0.0F && pixelsPerUnit > 0.0F) {
        // Screen pixels per texel at zoom 1, then at this zoom, rounded to a whole number.
        const f32 wanted = viewportPixelsY / (pixelsPerUnit * baseHeight) * zoom;
        const f32 whole = std::max(1.0F, std::round(wanted));
        return viewportPixelsY / (pixelsPerUnit * whole);
    }
    return baseHeight / zoom;
}

f32 smoothZoom(f32 current, f32 goal, f32& velocity, f32 smoothTime, f32 dt) noexcept {
    if (!(current > 0.0F) || !(goal > 0.0F)) {
        velocity = 0.0F;
        return goal > 0.0F ? goal : current;
    }
    if (smoothTime <= 0.0F) {
        velocity = 0.0F;
        return goal;
    }
    Vec2 spring{velocity, 0.0F};
    const Vec2 next = smoothDamp({std::log(current), 0.0F}, {std::log(goal), 0.0F}, spring, smoothTime, dt);
    velocity = spring.x;
    return std::exp(next.x);
}

void cameraZoomSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const f32 dt = context.resource<const Time>().deltaSeconds();
    for (auto [entity, zoom] : context.view<CameraZoom>()) {
        const f32 goal = clampZoom(zoom.zoom, zoom.min, zoom.max);
        if (!zoom.started) {
            zoom.started = true;
            zoom.velocity = 0.0F;
            zoom.current = goal;
            continue;
        }
        if (dt <= 0.0F) {
            // Paused: the zoom holds, but a new limit still applies.
            zoom.current = clampZoom(zoom.current, zoom.min, zoom.max);
            continue;
        }
        zoom.current =
            clampZoom(smoothZoom(zoom.current, goal, zoom.velocity, zoom.smoothTime, dt), zoom.min, zoom.max);
    }
}

} // namespace teserra::scene

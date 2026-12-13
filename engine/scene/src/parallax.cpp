#include <teserra/scene/parallax.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/transform.hpp>

#include <cmath>
#include <tuple>
#include <variant>

namespace teserra::scene {

namespace {

f32 parallaxAxis(f32 view, f32 origin, f32 factor, f32 repeat) noexcept {
    if (!(repeat > 0.0F)) {
        return origin + (view * (1.0F - factor));
    }
    // Where the layer's picture is, seen from the view, and the same place within half a repeat.
    const f32 relative = origin - (factor * view);
    return view + (relative - (repeat * std::round(relative / repeat)));
}

// The center of the view of `camera` as it is drawn, after its zoom and limits (not its shake).
Vec2 viewCenterOf(ecs::SystemContext& context, ecs::Entity entity, const Camera& camera,
                  const Transform& transform, UVec2 targetSize, f32 pixelsPerUnit) {
    const Vec2 position = transform.position2D();
    const auto* ortho = std::get_if<renderer::Orthographic>(&camera.projection);
    const auto* limits = context.tryGet<const CameraLimits>(entity);
    if (ortho == nullptr || limits == nullptr || !camera.target.isNull() || targetSize.x == 0 ||
        targetSize.y == 0) {
        return position;
    }
    const Vec2 pixels = Vec2{targetSize} * camera.viewport.size;
    if (!(pixels.y > 0.0F)) {
        return position;
    }
    f32 height = ortho->height;
    if (const auto* zoom = context.tryGet<const CameraZoom>(entity)) {
        height = zoomedHeight(height, zoom->current, zoom->wholePixels, pixels.y, pixelsPerUnit);
    }
    const Vec2 halfView{0.5F * height * (pixels.x / pixels.y), 0.5F * height};
    return limitView(position, halfView, limits->min, limits->max);
}

} // namespace

Vec2 parallaxPosition(Vec2 view, const ParallaxLayer& layer) noexcept {
    return {parallaxAxis(view.x, layer.origin.x, layer.factor.x, layer.repeat.x),
            parallaxAxis(view.y, layer.origin.y, layer.factor.y, layer.repeat.y)};
}

void parallaxSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UVec2 targetSize = context.resource<const RenderExtraction>().targetSize;
    const auto* snap = context.tryResource<const PixelSnap>();
    const f32 pixelsPerUnit = snap != nullptr && snap->pixelsPerUnit > 0.0F ? snap->pixelsPerUnit : 0.0F;

    // The camera of a layer that names none: the first one, found once.
    ecs::Entity firstCamera{};
    auto cameras = context.view<const Camera>();
    if (const auto first = cameras.begin(); first != cameras.end()) {
        firstCamera = std::get<0>(*first);
    }

    for (auto [entity, layer, transform] : context.view<const ParallaxLayer, Transform>()) {
        const ecs::Entity cameraEntity = layer.camera.isNull() ? firstCamera : layer.camera;
        if (cameraEntity.isNull() || !context.isAlive(cameraEntity)) {
            continue;
        }
        const auto* camera = context.tryGet<const Camera>(cameraEntity);
        const auto* cameraTransform = context.tryGet<const Transform>(cameraEntity);
        if (camera == nullptr || cameraTransform == nullptr) {
            continue;
        }
        const Vec2 view =
            viewCenterOf(context, cameraEntity, *camera, *cameraTransform, targetSize, pixelsPerUnit);
        transform.setPosition2D(parallaxPosition(view, layer));
    }
}

} // namespace teserra::scene

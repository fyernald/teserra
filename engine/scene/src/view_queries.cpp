#include <teserra/scene/view_queries.hpp>

#include <teserra/renderer/camera.hpp>

#include <cmath>

namespace teserra::scene {

namespace {

// The pixel rectangle of a view on the main target.
struct PixelRect {
    Vec2 min{0.0F};
    Vec2 max{0.0F};
};

PixelRect pixelRect(const renderer::RenderView& view, UVec2 targetSize) {
    const Vec2 size{targetSize};
    const Vec2 min = view.viewport.position * size;
    return {.min = min, .max = min + (view.viewport.size * size)};
}

} // namespace

std::optional<ViewPoint> viewPointToWorld(const RenderExtraction& extraction, Vec2 pixel) {
    const auto& views = extraction.packet.views;
    if (extraction.targetSize.x == 0 || extraction.targetSize.y == 0 ||
        extraction.viewCameras.size() != views.size()) {
        return std::nullopt;
    }
    std::optional<usize> best;
    for (usize index = 0; index < views.size(); ++index) {
        const renderer::RenderView& view = views[index];
        if (!view.target.isNull()) {
            continue;
        }
        const PixelRect area = pixelRect(view, extraction.targetSize);
        const bool inside =
            pixel.x >= area.min.x && pixel.x < area.max.x && pixel.y >= area.min.y && pixel.y < area.max.y;
        if (inside && (!best.has_value() || view.order >= views[*best].order)) {
            best = index;
        }
    }
    if (!best.has_value()) {
        return std::nullopt;
    }
    const renderer::RenderView& view = views[*best];
    const Vec2 local = pixel - pixelRect(view, extraction.targetSize).min;
    // The ray through the pixel, from the near plane to the far one, meets z = 0 at one point (for an
    // orthographic camera looking along -z, directly under the pixel).
    const Vec3 near = renderer::screenToWorld(view.camera, local, 0.0F);
    const Vec3 far = renderer::screenToWorld(view.camera, local, 1.0F);
    const f32 run = far.z - near.z;
    if (!(std::abs(run) > 1e-6F)) {
        return std::nullopt;
    }
    const f32 along = -near.z / run;
    const Vec3 point = near + ((far - near) * along);
    return ViewPoint{.camera = extraction.viewCameras[*best], .world = Vec2{point}, .viewPixel = local};
}

std::optional<Vec2> worldToViewPoint(const RenderExtraction& extraction, ecs::Entity camera, Vec2 world) {
    const auto& views = extraction.packet.views;
    if (extraction.viewCameras.size() != views.size()) {
        return std::nullopt;
    }
    for (usize index = 0; index < views.size(); ++index) {
        if (extraction.viewCameras[index] != camera) {
            continue;
        }
        const renderer::RenderView& view = views[index];
        if (!view.target.isNull()) {
            return std::nullopt;
        }
        const Vec3 local = renderer::worldToScreen(view.camera, Vec3{world, 0.0F});
        return Vec2{local} + pixelRect(view, extraction.targetSize).min;
    }
    return std::nullopt;
}

} // namespace teserra::scene

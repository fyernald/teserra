#include <teserra/renderer/camera.hpp>

#include <algorithm>
#include <cmath>
#include <variant>

namespace teserra::renderer {

namespace {

// The smallest zoom zoomAt() leaves, so that a view always shows a finite area.
constexpr f32 kMinZoom = 1.0e-4F;

Vec2 viewportPixels(const Camera& camera, UVec2 targetSize) noexcept {
    return camera.viewport.size * Vec2(static_cast<f32>(targetSize.x), static_cast<f32>(targetSize.y));
}

} // namespace

Mat4 projectionMatrix(const Camera& camera, f32 aspect) noexcept {
    // get_if rather than std::visit, which may throw and so cannot sit in a noexcept function.
    if (const auto* lens = std::get_if<Perspective>(&camera.projection)) {
        return math::perspective(lens->fovYRadians, aspect, lens->nearPlane, lens->farPlane);
    }
    const auto* box = std::get_if<Orthographic>(&camera.projection);
    const Orthographic fallback{}; // only for a valueless variant, which a Camera never holds
    const Orthographic& ortho = box != nullptr ? *box : fallback;
    const f32 halfHeight = ortho.height * 0.5F;
    const f32 halfWidth = halfHeight * aspect;
    return math::orthographic(-halfWidth, halfWidth, -halfHeight, halfHeight, ortho.nearPlane,
                              ortho.farPlane);
}

CameraData cameraData(const Camera& camera, const Mat4& world, UVec2 targetSize, f32 time) noexcept {
    const Vec2 pixels = viewportPixels(camera, targetSize);
    const f32 aspect = pixels.y > 0.0F ? pixels.x / pixels.y : 1.0F; // a minimized window has no area
    CameraData data;
    data.view = math::inverse(world);
    data.projection = projectionMatrix(camera, aspect);
    data.viewProjection = data.projection * data.view;
    data.inverseViewProjection = math::inverse(data.viewProjection);
    data.position = Vec4(Vec3(world[3]), 1.0F);
    data.viewportSize = pixels;
    data.time = time;
    return data;
}

RenderView renderView(const Camera& camera, const Mat4& world, UVec2 targetSize, f32 time) noexcept {
    return {.camera = cameraData(camera, world, targetSize, time),
            .clearColor = camera.clearColor,
            .order = camera.order,
            .viewport = camera.viewport,
            .target = camera.target,
            .layerMask = camera.layerMask};
}

std::optional<LightGrid> pixelLightGrid(const CameraData& camera, f32 pixelsPerUnit) noexcept {
    // Orthographic and looking along z: only then are squares fixed in the world squares on the screen.
    const bool orthographic = camera.projection[3][3] == 1.0F && camera.projection[2][3] == 0.0F;
    const bool facing = std::abs(camera.view[2][0]) < 1.0e-4F && std::abs(camera.view[2][1]) < 1.0e-4F;
    if (!(pixelsPerUnit > 0.0F) || !orthographic || !facing) {
        return std::nullopt;
    }
    Vec2 low{0.0F};
    Vec2 high{0.0F};
    bool first = true;
    for (const Vec2 corner : {Vec2{-1.0F, -1.0F}, Vec2{1.0F, -1.0F}, Vec2{1.0F, 1.0F}, Vec2{-1.0F, 1.0F}}) {
        const Vec4 world = camera.inverseViewProjection * Vec4{corner.x, corner.y, 0.5F, 1.0F};
        const Vec2 at{world.x / world.w, world.y / world.w};
        low = first ? at : Vec2{std::min(low.x, at.x), std::min(low.y, at.y)};
        high = first ? at : Vec2{std::max(high.x, at.x), std::max(high.y, at.y)};
        first = false;
    }
    const Vec2 extent = high - low;
    if (!std::isfinite(extent.x) || !std::isfinite(extent.y) || !(extent.x > 0.0F) || !(extent.y > 0.0F)) {
        return std::nullopt;
    }
    // Sizes are rounded up to 8 texels, so a slowly zooming camera keeps its buffer; the margin below covers
    // that rounding and the two texels a view that starts between cells needs.
    constexpr u32 kStep = 8;
    f32 cell = 1.0F / pixelsPerUnit;
    while (std::max(extent.x, extent.y) / cell > static_cast<f32>(kMaxLightGridSize - (2 * kStep))) {
        cell *= 2.0F;
    }
    const auto cells = [cell](f32 length) {
        // The tolerance keeps rounding errors from changing the size as the camera moves.
        const u32 needed = static_cast<u32>(std::ceil((length / cell) - 0.01F)) + 2;
        return (needed + kStep - 1) / kStep * kStep;
    };
    return LightGrid{.min = {std::floor(low.x / cell) * cell, std::floor(low.y / cell) * cell},
                     .cell = cell,
                     .size = {cells(extent.x), cells(extent.y)}};
}

Vec3 worldToScreen(const CameraData& camera, const Vec3& point) noexcept {
    const Vec4 clip = camera.viewProjection * Vec4(point, 1.0F);
    const Vec3 ndc = Vec3(clip) / clip.w;
    // NDC +Y is up; viewport pixels count rows from the top (ADR-0024).
    return {(ndc.x + 1.0F) * 0.5F * camera.viewportSize.x, (1.0F - ndc.y) * 0.5F * camera.viewportSize.y,
            ndc.z};
}

Vec3 screenToWorld(const CameraData& camera, const Vec2& pixel, f32 depth) noexcept {
    const Vec2 ndc{(pixel.x / camera.viewportSize.x * 2.0F) - 1.0F,
                   1.0F - (pixel.y / camera.viewportSize.y * 2.0F)};
    const Vec4 world = camera.inverseViewProjection * Vec4(ndc, depth, 1.0F);
    return Vec3(world) / world.w;
}

void Camera2D::zoomAt(f32 factor, const Vec2& screenPixel, UVec2 viewportSize) noexcept {
    const Vec2 before = screenToWorld(screenPixel, viewportSize);
    zoom = std::max(zoom * factor, kMinZoom);
    position += before - screenToWorld(screenPixel, viewportSize);
}

Camera Camera2D::camera(UVec2 viewportSize) const noexcept {
    return {.projection = Orthographic{.height = static_cast<f32>(viewportSize.y) / pixelsPerWorldUnit()}};
}

Vec2 Camera2D::viewPosition() const noexcept {
    if (!pixelSnap) {
        return position;
    }
    const f32 scale = pixelsPerWorldUnit();
    return {std::round(position.x * scale) / scale, std::round(position.y * scale) / scale};
}

Mat4 Camera2D::world() const noexcept {
    Mat4 world{1.0F};
    world[3] = Vec4(viewPosition(), 0.0F, 1.0F);
    return world;
}

Vec2 Camera2D::worldToScreen(const Vec2& point, UVec2 viewportSize) const noexcept {
    const Vec2 offset = (point - viewPosition()) * pixelsPerWorldUnit();
    const Vec2 center = Vec2(static_cast<f32>(viewportSize.x), static_cast<f32>(viewportSize.y)) * 0.5F;
    return {center.x + offset.x, center.y - offset.y}; // screen rows count down
}

Vec2 Camera2D::screenToWorld(const Vec2& pixel, UVec2 viewportSize) const noexcept {
    const Vec2 center = Vec2(static_cast<f32>(viewportSize.x), static_cast<f32>(viewportSize.y)) * 0.5F;
    const Vec2 offset{pixel.x - center.x, center.y - pixel.y};
    return viewPosition() + (offset / pixelsPerWorldUnit());
}

} // namespace teserra::renderer

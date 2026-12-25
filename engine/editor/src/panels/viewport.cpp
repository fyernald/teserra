#include <teserra/editor/panels/viewport.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/scene/transform.hpp>

#include "widgets.hpp"
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace teserra::editor {

namespace {

// World units per window unit of a view `viewSize` high showing `height` units.
f32 unitsPerPixel(f32 height, Vec2 viewSize) noexcept {
    return viewSize.y > 0.0F ? height / viewSize.y : 0.0F;
}

} // namespace

Vec2 ViewCamera::toWorld(Vec2 pixel, Vec2 viewSize) const noexcept {
    const f32 scale = unitsPerPixel(height, viewSize);
    const Vec2 fromMiddle = pixel - viewSize * 0.5F;
    return center + Vec2{fromMiddle.x, -fromMiddle.y} * scale;
}

Vec2 ViewCamera::toPixel(Vec2 world, Vec2 viewSize) const noexcept {
    const f32 scale = unitsPerPixel(height, viewSize);
    if (scale <= 0.0F) {
        return viewSize * 0.5F;
    }
    const Vec2 fromCenter = (world - center) / scale;
    return viewSize * 0.5F + Vec2{fromCenter.x, -fromCenter.y};
}

void ViewCamera::pan(Vec2 pixels, Vec2 viewSize) noexcept {
    const f32 scale = unitsPerPixel(height, viewSize);
    center -= Vec2{pixels.x, -pixels.y} * scale;
}

void ViewCamera::zoom(f32 notches, Vec2 pixel, Vec2 viewSize) noexcept {
    const Vec2 before = toWorld(pixel, viewSize);
    height = std::clamp(height * std::pow(0.85F, notches), kMinHeight, kMaxHeight);
    // The point under the mouse stays under it.
    center += before - toWorld(pixel, viewSize);
}

scene::ToolView ViewCamera::toolView() const {
    return scene::ToolView{
        .camera = renderer::Camera{.projection = renderer::Orthographic{.height = height}},
        .world = scene::Transform{.position = {center.x, center.y, 0.0F}}.matrix(),
    };
}

f32 gridStep(f32 height, f32 pixels, f32 minPixels) noexcept {
    if (height <= 0.0F || pixels <= 0.0F) {
        return 1.0F;
    }
    const f32 smallest = minPixels * height / pixels; // world units of minPixels
    const f32 decade = std::pow(10.0F, std::floor(std::log10(smallest)));
    for (const f32 factor : {1.0F, 2.0F, 5.0F, 10.0F}) {
        if (decade * factor >= smallest) {
            return decade * factor;
        }
    }
    return decade * 10.0F;
}

int ViewportPanel::windowFlags() const noexcept {
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void ViewportPanel::draw(EditorContext& context) {
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const Vec2 size{std::floor(available.x), std::floor(available.y)};
    if (size.x < 1.0F || size.y < 1.0F) {
        return;
    }
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const Vec2 origin{corner.x, corner.y};
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 farCorner{origin.x + size.x, origin.y + size.y};

    // The App draws the scene through this camera into a texture of the panel's size, from the next frame.
    engine::App* app = context.app;
    bool drawn = false;
    if (app != nullptr && app->config().backend.has_value()) {
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        app->setGameView(
            {.size = UVec2{static_cast<u32>(size.x * scale.x), static_cast<u32>(size.y * scale.y)},
             .shownAt = Rect{.position = origin, .size = size},
             .input = false,
             .camera = m_camera.toolView()});
        if (const renderer::FrameTarget* target = app->renderer().renderTarget(app->gameViewTarget())) {
            drawList->AddImage(debugui::textureId(target->texture), corner, farCorner);
            drawn = true;
        }
    }
    if (!drawn) {
        drawList->AddRectFilled(corner, farCorner, detail::packed(context.theme.colors.window));
    }
    if (m_showGrid) {
        drawGrid(origin, size, context.theme);
    }

    // The view takes the mouse: the wheel zooms around it, the middle or right button drags the view.
    ImGui::InvisibleButton("##view", available,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const ImGuiIO& io = ImGui::GetIO();
    const Vec2 mouse = Vec2{io.MousePos.x, io.MousePos.y} - origin;
    if (ImGui::IsItemHovered() && io.MouseWheel != 0.0F) {
        m_camera.zoom(io.MouseWheel, mouse, size);
    }
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0F) ||
                                  ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0F))) {
        m_camera.pan({io.MouseDelta.x, io.MouseDelta.y}, size);
    }
    if (ImGui::IsItemHovered()) {
        const Vec2 world = m_camera.toWorld(mouse, size);
        const std::string where = std::format("{:.2f}, {:.2f}", world.x, world.y);
        const ImVec2 text = ImGui::CalcTextSize(where.c_str());
        const f32 pad = ImGui::GetStyle().FramePadding.x;
        drawList->AddText({farCorner.x - text.x - pad, farCorner.y - text.y - pad},
                          detail::packed(context.theme.colors.textMuted), where.c_str());
    }
}

void ViewportPanel::drawGrid(Vec2 origin, Vec2 size, const Theme& theme) const {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const f32 step = gridStep(m_camera.height, size.y);
    const Vec2 low = m_camera.toWorld({0.0F, size.y}, size);
    const Vec2 high = m_camera.toWorld({size.x, 0.0F}, size);
    Color line = theme.colors.textMuted;
    line.a = 0.18F;
    const ImU32 lineColor = detail::packed(line);
    const auto vertical = [&](f32 x, ImU32 color) {
        const f32 pixel = origin.x + m_camera.toPixel({x, 0.0F}, size).x;
        drawList->AddLine({pixel, origin.y}, {pixel, origin.y + size.y}, color);
    };
    const auto horizontal = [&](f32 y, ImU32 color) {
        const f32 pixel = origin.y + m_camera.toPixel({0.0F, y}, size).y;
        drawList->AddLine({origin.x, pixel}, {origin.x + size.x, pixel}, color);
    };
    // Counted in whole steps, so rounding does not add up along the lines.
    const auto first = [&](f32 value) { return static_cast<i64>(std::ceil(value / step)); };
    for (i64 index = first(low.x); static_cast<f32>(index) * step <= high.x; ++index) {
        vertical(static_cast<f32>(index) * step, lineColor);
    }
    for (i64 index = first(low.y); static_cast<f32>(index) * step <= high.y; ++index) {
        horizontal(static_cast<f32>(index) * step, lineColor);
    }
    // The axes through the origin, in their colors.
    Color xAxis = theme.colors.axisX;
    Color yAxis = theme.colors.axisY;
    xAxis.a = 0.6F;
    yAxis.a = 0.6F;
    if (low.y <= 0.0F && high.y >= 0.0F) {
        horizontal(0.0F, detail::packed(xAxis));
    }
    if (low.x <= 0.0F && high.x >= 0.0F) {
        vertical(0.0F, detail::packed(yAxis));
    }
}

} // namespace teserra::editor

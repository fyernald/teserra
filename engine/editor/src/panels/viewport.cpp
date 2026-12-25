#include <teserra/editor/panels/viewport.hpp>

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/scene/transform.hpp>

#include "widgets.hpp"
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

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
    drawBar(context);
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
    drawList->PushClipRect(corner, farCorner, true);
    if (m_showGrid) {
        drawGrid(origin, size, context.theme);
    }
    handleMouse(context, origin, size);
    drawList->PopClipRect();
}

void ViewportPanel::drawBar(EditorContext& context) {
    // What drags snap to, and the zoom, as the bar above the view in the design.
    ImGui::Checkbox("Snap", &m_snapping.enabled);
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_snapping.enabled);
    ImGui::Checkbox("Pixels", &m_snapping.pixels);
    const f32 field = ImGui::CalcTextSize("0000.00").x + ImGui::GetStyle().FramePadding.x * 2.0F;
    if (!m_snapping.pixels) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(field);
        ImGui::DragFloat("##step", &m_snapping.step, 0.05F, 0.01F, 1000.0F, "%.2f u");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(field);
    ImGui::DragFloat("##angle", &m_snapping.angle, 0.5F, 1.0F, 180.0F, "%.0f deg");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(field);
    ImGui::DragFloat("##scale", &m_snapping.scale, 0.01F, 0.01F, 10.0F, "x%.2f");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("Grid", &m_showGrid);
    ImGui::SameLine();
    const std::string zoom = std::format("{:.3g} units high", m_camera.height);
    ImGui::TextDisabled("%s", zoom.c_str());
    static_cast<void>(context);
}

void ViewportPanel::handleMouse(EditorContext& context, Vec2 origin, Vec2 size) {
    Document& document = context.document;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    // The view takes the mouse: the wheel zooms around it, the middle or right button drags the view, the
    // left one selects and drags handles.
    ImGui::SetCursorScreenPos({origin.x, origin.y});
    ImGui::InvisibleButton("##view", {size.x, size.y},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const ImGuiIO& io = ImGui::GetIO();
    const Vec2 mouse = Vec2{io.MousePos.x, io.MousePos.y} - origin;
    const Vec2 world = m_camera.toWorld(mouse, size);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && io.MouseWheel != 0.0F) {
        m_camera.zoom(io.MouseWheel, mouse, size);
    }
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0F) ||
                                  ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0F))) {
        m_camera.pan({io.MouseDelta.x, io.MouseDelta.y}, size);
    }

    const bool hasSelection = !document.selection().empty();
    const Vec2 center = m_camera.toPixel(selectionCenter(document), size);
    const ToolHandle under =
        hasSelection && !m_drag.active() ? handleAt(m_tool, center, mouse, m_handles) : ToolHandle::None;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (under != ToolHandle::None) {
            m_drag.begin(document, under, world);
        } else {
            m_pressed = true;
            m_pressedAt = mouse;
        }
    }
    if (m_drag.active()) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_drag.update(document, world, m_snapping);
        } else {
            m_drag.end(document);
        }
    }
    constexpr f32 kClick = 4.0F; // pixels the mouse may move for a press to still be a click
    const bool boxing = m_pressed && math::length(mouse - m_pressedAt) > kClick;
    if (m_pressed && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        m_pressed = false;
        std::vector<u64> ids;
        if (io.KeyCtrl) {
            ids.assign(document.selection().begin(), document.selection().end());
        }
        const auto toggle = [&](u64 id) {
            if (const auto found = std::ranges::find(ids, id); found != ids.end()) {
                if (io.KeyCtrl) {
                    ids.erase(found);
                }
            } else {
                ids.push_back(id);
            }
        };
        if (boxing) {
            for (const ecs::Entity entity :
                 entitiesInBox(document, m_camera.toWorld(m_pressedAt, size), world)) {
                toggle(document.idOf(entity));
            }
        } else {
            const f32 marker = m_handles.square * 2.0F * m_camera.height / size.y;
            if (const std::optional<ecs::Entity> picked = pickEntity(document, world, marker)) {
                toggle(document.idOf(*picked));
            }
        }
        document.select(std::span<const u64>(ids));
    }
    drawSelection(context, origin, size, m_drag.active() ? m_drag.handle() : under);
    if (boxing && m_pressed) {
        const ImVec2 a{std::min(origin.x + m_pressedAt.x, io.MousePos.x),
                       std::min(origin.y + m_pressedAt.y, io.MousePos.y)};
        const ImVec2 b{std::max(origin.x + m_pressedAt.x, io.MousePos.x),
                       std::max(origin.y + m_pressedAt.y, io.MousePos.y)};
        Color fill = context.theme.colors.accent;
        fill.a = 0.12F;
        drawList->AddRectFilled(a, b, detail::packed(fill));
        drawList->AddRect(a, b, detail::packed(context.theme.colors.accent));
    }
    if (hovered) {
        const std::string where = std::format("{:.2f}, {:.2f}", world.x, world.y);
        const ImVec2 text = ImGui::CalcTextSize(where.c_str());
        const f32 pad = ImGui::GetStyle().FramePadding.x;
        drawList->AddText({origin.x + size.x - text.x - pad, origin.y + size.y - text.y - pad},
                          detail::packed(context.theme.colors.textMuted), where.c_str());
    }
}

void ViewportPanel::drawSelection(EditorContext& context, Vec2 origin, Vec2 size, ToolHandle hovered) const {
    Document& document = context.document;
    const ThemeColors& colors = context.theme.colors;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const std::vector<ecs::Entity> selected = document.selectedEntities();
    if (selected.empty()) {
        return;
    }
    const f32 marker = m_handles.square * 2.0F * m_camera.height / size.y;
    const auto pixel = [&](Vec2 world) {
        const Vec2 at = origin + m_camera.toPixel(world, size);
        return ImVec2{at.x, at.y};
    };
    for (const ecs::Entity entity : selected) {
        const Aabb box = entityBounds(document, entity, marker);
        const ImVec2 a = pixel({box.min.x, box.max.y});
        const ImVec2 b = pixel({box.max.x, box.min.y});
        drawList->AddRect(a, b, detail::packed(colors.accent), 0.0F, 0, 1.5F);
    }
    const Vec2 centerWorld = selectionCenter(document);
    const ImVec2 center = pixel(centerWorld);
    const auto color = [&](ToolHandle handle, Color base) {
        return detail::packed(handle == hovered ? colors.accentHovered : base);
    };
    const f32 length = m_handles.length;
    const f32 square = m_handles.square;
    constexpr f32 kThickness = 2.5F;
    switch (m_tool) {
        case ViewTool::Select:
            break;
        case ViewTool::Move:
        case ViewTool::Scale: {
            const bool move = m_tool == ViewTool::Move;
            const ImVec2 xEnd{center.x + length, center.y};
            const ImVec2 yEnd{center.x, center.y - length};
            drawList->AddLine(center, xEnd,
                              color(move ? ToolHandle::MoveX : ToolHandle::ScaleX, colors.axisX), kThickness);
            drawList->AddLine(center, yEnd,
                              color(move ? ToolHandle::MoveY : ToolHandle::ScaleY, colors.axisY), kThickness);
            if (move) {
                drawList->AddTriangleFilled({xEnd.x + 10.0F, xEnd.y}, {xEnd.x, xEnd.y - 5.0F},
                                            {xEnd.x, xEnd.y + 5.0F}, color(ToolHandle::MoveX, colors.axisX));
                drawList->AddTriangleFilled({yEnd.x, yEnd.y - 10.0F}, {yEnd.x - 5.0F, yEnd.y},
                                            {yEnd.x + 5.0F, yEnd.y}, color(ToolHandle::MoveY, colors.axisY));
            } else {
                drawList->AddRectFilled({xEnd.x - 4.0F, xEnd.y - 4.0F}, {xEnd.x + 4.0F, xEnd.y + 4.0F},
                                        color(ToolHandle::ScaleX, colors.axisX));
                drawList->AddRectFilled({yEnd.x - 4.0F, yEnd.y - 4.0F}, {yEnd.x + 4.0F, yEnd.y + 4.0F},
                                        color(ToolHandle::ScaleY, colors.axisY));
            }
            Color middle = colors.accent;
            middle.a = 0.5F;
            drawList->AddRectFilled({center.x - square, center.y - square},
                                    {center.x + square, center.y + square},
                                    color(move ? ToolHandle::MoveXY : ToolHandle::ScaleXY, middle));
            break;
        }
        case ViewTool::Rotate:
            drawList->AddCircle(center, length, color(ToolHandle::Rotate, colors.axisZ), 64, kThickness);
            break;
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

void addViewportActions(EditorWindow& window, ViewportPanel& viewport) {
    Actions& actions = window.actions();
    const auto tool = [&viewport](std::string id, std::string label, Icon icon, int key, ViewTool which) {
        return Action{.id = std::move(id),
                      .label = std::move(label),
                      .icon = icon,
                      .shortcut = {.key = key},
                      .run = [&viewport, which] { viewport.setTool(which); },
                      .checked = [&viewport, which] { return viewport.tool() == which; }};
    };
    actions.add(tool("tool.select", "Select", Icon::Select, ImGuiKey_Q, ViewTool::Select));
    actions.add(tool("tool.move", "Move", Icon::Move, ImGuiKey_W, ViewTool::Move));
    actions.add(tool("tool.rotate", "Rotate", Icon::Rotate, ImGuiKey_E, ViewTool::Rotate));
    actions.add(tool("tool.scale", "Scale", Icon::Scale, ImGuiKey_R, ViewTool::Scale));
    actions.add({.id = "view.snap",
                 .label = "Snap",
                 .icon = Icon::Snap,
                 .shortcut = {.key = ImGuiKey_G, .shift = true},
                 .run = [&viewport] { viewport.snapping().enabled = !viewport.snapping().enabled; },
                 .checked = [&viewport] { return viewport.snapping().enabled; }});
    actions.add({.id = "view.grid",
                 .label = "Grid",
                 .icon = Icon::Grid,
                 .shortcut = {.key = ImGuiKey_G},
                 .run = [&viewport] { viewport.showGrid() = !viewport.showGrid(); },
                 .checked = [&viewport] { return viewport.showGrid(); }});
    for (Toolbar& toolbar : window.toolbars()) {
        if (toolbar.id == "main") {
            // Before the items at the right end, if the toolbar has any.
            const auto right = std::ranges::find(toolbar.items, "|");
            toolbar.items.insert(right, {"", "tool.select", "tool.move", "tool.rotate", "tool.scale", "",
                                         "view.grid", "view.snap"});
        }
    }
    for (Menu& menu : window.menus()) {
        if (menu.title == "Edit") {
            menu.items.insert(menu.items.end(),
                              {"", "tool.select", "tool.move", "tool.rotate", "tool.scale"});
        }
    }
}

} // namespace teserra::editor

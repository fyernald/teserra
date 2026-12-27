#include <teserra/editor/panels/viewport.hpp>

#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/panels/assets.hpp>
#include <teserra/editor/play_session.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/platform/system_info.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/physics_debug.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include "scene_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <tuple>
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

void ViewCamera::frame(const Aabb& box, Vec2 viewSize, f32 margin) noexcept {
    center = Vec2{box.min.x + box.max.x, box.min.y + box.max.y} * 0.5F;
    const Vec2 size{box.max.x - box.min.x, box.max.y - box.min.y};
    const f32 aspect = viewSize.y > 0.0F ? viewSize.x / viewSize.y : 1.0F;
    // The height that shows the box's height, and the one that shows its width.
    const f32 needed = std::max(size.y, aspect > 0.0F ? size.x / aspect : 0.0F) * margin;
    if (needed > 0.0F) {
        height = std::clamp(needed, kMinHeight, kMaxHeight);
    }
}

scene::ToolView ViewCamera::toolView() const {
    return scene::ToolView{
        .camera = renderer::Camera{.projection = renderer::Orthographic{.height = height}},
        .world = scene::Transform{.position = {center.x, center.y, 0.0F}}.matrix(),
    };
}

ViewCamera ViewCamera::onWholePixels(Vec2 viewSize) const noexcept {
    ViewCamera snapped = *this;
    if (viewSize.y > 0.0F) {
        const f32 pixel = height / viewSize.y; // world units of one pixel of the view
        snapped.center = Vec2{std::round(center.x / pixel) * pixel, std::round(center.y / pixel) * pixel};
    }
    return snapped;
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

// ---- the panel ------------------------------------------------------------------------------------------

namespace {

// A color from 0xRRGGBB, for the lines of the view when the theme has none.
constexpr Color rgb(u32 hex, f32 alpha = 1.0F) noexcept {
    return Color{.r = static_cast<f32>((hex >> 16U) & 0xFFU) / 255.0F,
                 .g = static_cast<f32>((hex >> 8U) & 0xFFU) / 255.0F,
                 .b = static_cast<f32>(hex & 0xFFU) / 255.0F,
                 .a = alpha};
}

Color withAlpha(Color color, f32 alpha) noexcept {
    color.a = alpha;
    return color;
}

bool held(const platform::Input& input, platform::Key left, platform::Key right) {
    return input.isDown(left) || input.isDown(right);
}

} // namespace

void ViewportPanel::build(EditorContext& context, ecs::Entity root) {
    buildBar(context, root);
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    // While the game plays: a bar that says so over the view, and a frame around it.
    m_playingBar = ui.row(root, {0.0F, metrics.rowHeight}, styles::kPlayingBar, 0.0F, 0.0F,
                          Vec4{metrics.padding, 0.0F, metrics.padding, 0.0F});
    m_playingText = ui.text(m_playingBar, std::string(), styles::kPlayingText);
    ui.scene().add<scene::UiLayoutItem>(m_playingText, scene::UiLayoutItem{.grow = 1.0F});
    ui.scene().world().get<scene::UiRect>(m_playingBar).visible = false;
    // The scene's picture: the App's game view texture, which the mouse works on.
    m_view = ui.box(root, Vec2{0.0F}, styles::kView, 1.0F);
    m_elsewhere = buildElsewhere(ui, m_view, "The scene shows in another view. Point here to show it.");
    // In the top right corner of the view, what the last frame drew.
    m_stats = ui.box(m_view, Vec2{0.0F}, styles::kStats);
    ui.scene().world().get<scene::UiRect>(m_stats) =
        scene::UiRect::anchored({1.0F, 1.0F}, {-8.0F, -8.0F}, {148.0F, 7.0F * metrics.rowHeight * 0.8F});
    m_statsText = ui.text(m_stats, std::string(), styles::kTextMuted);
    scene::UiRect& statsText = ui.scene().world().get<scene::UiRect>(m_statsText);
    statsText = scene::UiRect::filled(6.0F);
    scene::Text& lines = ui.scene().world().get<scene::Text>(m_statsText);
    lines.align = scene::TextAlign::Right;
    lines.pivot = Vec2{1.0F, 0.5F};
    lines.size = metrics.fontSize * 0.85F;
    m_playingFrame = ui.rect(m_view, scene::UiRect::filled(), styles::kPlayingFrame);
    ui.scene().world().get<scene::UiRect>(m_playingFrame).visible = false;
    ui.scene().world().get<scene::UiRect>(m_view).blocksInput = true;
    // Pictures and prefabs are dropped here from the assets.
    ui.scene().add<scene::UiDropTarget>(m_view, scene::UiDropTarget{.accepts = kAssetDragKind});
    // Under the view, a strip with where the mouse is in the world, off the picture so it stays readable.
    const ecs::Entity strip = ui.row(root, {0.0F, metrics.rowHeight}, styles::kToolbar, 0.0F, metrics.padding,
                                     Vec4{metrics.padding, 0.0F, metrics.padding, 0.0F});
    m_where = ui.text(strip, std::string(), styles::kTextMuted);
    ui.scene().add<scene::UiLayoutItem>(m_where, scene::UiLayoutItem{.grow = 1.0F});
    ecs::World& world = ui.scene().world();
    m_toggleCursor = world.resource<ecs::Events<scene::UiToggled>>().latest();
    m_valueCursor = world.resource<ecs::Events<scene::UiValueChanged>>().latest();
    m_dropCursor = world.resource<ecs::Events<scene::UiDropped>>().latest();
    if (!world.hasResource<ViewSettings>()) {
        world.insertResource<ViewSettings>(ViewSettings{});
    }
}

void ViewportPanel::buildBar(EditorContext& context, ecs::Entity root) {
    // What drags snap to, the grid and the zoom, as the bar above the view in the design.
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    scene::Scene& window = ui.scene();
    const f32 padding = metrics.padding;
    const ecs::Entity bar = ui.row(root, {0.0F, metrics.rowHeight + (2.0F * padding)}, styles::kToolbar, 0.0F,
                                   padding, Vec4{padding, padding, padding, padding});
    window.world().get<scene::UiRect>(bar).clipChildren = true; // a narrow view cuts its bar
    const auto labeled = [&](std::string label, bool on, f32 width = 48.0F) {
        const ecs::Entity check = ui.check(bar, on);
        static_cast<void>(ui.text(bar, std::move(label), styles::kText, {width, 0.0F}));
        return check;
    };
    // Each number after the icon of the tool it snaps, in a place of its own that hides with it.
    const auto number = [&](f32 value, f32 width, Icon icon, std::string tip) {
        const f32 iconWidth = metrics.iconSize + 4.0F;
        const ecs::Entity place = ui.space(bar, {iconWidth + 2.0F + width, 0.0F});
        window.add<scene::UiContainer>(
            place, scene::UiContainer{.kind = scene::UiLayoutKind::Horizontal, .spacing = 2.0F});
        static_cast<void>(ui.icon(place, icon, styles::kIconMuted, {iconWidth, 0.0F}));
        const ecs::Entity field = ui.numberField(place, value, 2);
        window.world().get<scene::UiLayoutItem>(field).grow = 0.0F;
        window.world().get<scene::UiRect>(field).size.x = width;
        ui.tooltip(field, std::move(tip));
        return std::pair{place, field};
    };
    m_snap = labeled("Snap", m_snapping.enabled, 34.0F);
    m_pixels = labeled("Pixels", m_snapping.pixels);
    std::tie(m_stepPlace, m_step) = number(m_snapping.step, 64.0F, Icon::Move, "Move step, in world units");
    m_angle = number(m_snapping.angle, 56.0F, Icon::Rotate, "Rotate step, in degrees").second;
    m_scale = number(m_snapping.scale, 56.0F, Icon::Scale, "Scale step").second;
    window.world().get<scene::UiNumberField>(m_step).min = 0.01F;
    window.world().get<scene::UiNumberField>(m_angle).min = 1.0F;
    window.world().get<scene::UiNumberField>(m_angle).max = 180.0F;
    window.world().get<scene::UiNumberField>(m_scale).min = 0.01F;
    // What the view shows over the scene, and how.
    m_grid = labeled("Grid", m_showGrid, 30.0F);
    m_collidersCheck = labeled("Colliders", m_showColliders, 62.0F);
    m_camerasCheck = labeled("Cameras", m_showCameras, 58.0F);
    m_litCheck = labeled("Lit", m_lit, 20.0F);
    m_statsCheck = labeled("Stats", m_showStats, 36.0F);
    m_zoom = ui.text(bar, std::string(), styles::kTextMuted);
    window.add<scene::UiLayoutItem>(m_zoom, scene::UiLayoutItem{.grow = 1.0F});
}

void ViewportPanel::showPlaying(EditorContext& context) {
    const PlayState state = context.play != nullptr ? context.play->state() : PlayState::Stopped;
    ecs::World& world = context.ui.scene().world();
    world.get<scene::UiRect>(m_playingBar).visible = state != PlayState::Stopped;
    world.get<scene::UiRect>(m_playingFrame).visible = state != PlayState::Stopped;
    context.ui.setText(m_playingText, state == PlayState::Paused
                                          ? "Paused. Changes are discarded when you stop."
                                          : "Playing. Changes are discarded when you stop.");
}

void ViewportPanel::updateBar(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    world.resource<ecs::Events<scene::UiToggled>>().read(m_toggleCursor,
                                                         [&](const scene::UiToggled& toggled) {
                                                             if (toggled.entity == m_snap) {
                                                                 m_snapping.enabled = toggled.on;
                                                             } else if (toggled.entity == m_pixels) {
                                                                 m_snapping.pixels = toggled.on;
                                                             } else if (toggled.entity == m_grid) {
                                                                 m_showGrid = toggled.on;
                                                             } else if (toggled.entity == m_statsCheck) {
                                                                 m_showStats = toggled.on;
                                                             } else if (toggled.entity == m_litCheck) {
                                                                 m_lit = toggled.on;
                                                             } else if (toggled.entity == m_collidersCheck) {
                                                                 m_showColliders = toggled.on;
                                                             } else if (toggled.entity == m_camerasCheck) {
                                                                 m_showCameras = toggled.on;
                                                             }
                                                         });
    world.resource<ecs::Events<scene::UiValueChanged>>().read(m_valueCursor,
                                                              [&](const scene::UiValueChanged& changed) {
                                                                  if (changed.entity == m_step) {
                                                                      m_snapping.step = changed.value;
                                                                  } else if (changed.entity == m_angle) {
                                                                      m_snapping.angle = changed.value;
                                                                  } else if (changed.entity == m_scale) {
                                                                      m_snapping.scale = changed.value;
                                                                  }
                                                              });
    // The actions change them too: the bar shows what is.
    world.get<scene::UiToggle>(m_snap).on = m_snapping.enabled;
    world.get<scene::UiToggle>(m_pixels).on = m_snapping.pixels;
    world.get<scene::UiToggle>(m_grid).on = m_showGrid;
    world.get<scene::UiToggle>(m_statsCheck).on = m_showStats;
    world.get<scene::UiToggle>(m_litCheck).on = m_lit;
    world.get<scene::UiToggle>(m_collidersCheck).on = m_showColliders;
    world.get<scene::UiToggle>(m_camerasCheck).on = m_showCameras;
    for (const ecs::Entity field : {m_pixels, m_step, m_angle, m_scale}) {
        world.get<scene::UiButton>(field).disabled = !m_snapping.enabled;
    }
    world.get<scene::UiRect>(m_stepPlace).visible = !m_snapping.pixels;
    context.ui.setText(m_zoom, std::format("{:.3g} units high", m_camera.height));
}

void ViewportPanel::update(EditorContext& context) {
    updateBar(context);
    showPlaying(context);
    scene::Scene& window = context.ui.scene();
    ecs::World& world = window.world();
    // Where the view is in the window, from the last layout: the App draws the scene there, at its pixels.
    const SceneViewArea area = sceneViewArea(world, m_view);
    m_viewRect = area.window;
    const bool hovered = world.resource<scene::UiPointer>().hovered == m_view;
    const bool draws = context.views == nullptr || context.views->draws(this, area.shown(), hovered);
    if (!draws) {
        showElsewhere(world, m_view, m_elsewhere, area.shown(), draws);
        m_hovered = ToolHandle::None; // another view has the scene: no tool, no grid, no box here
        m_pressed = false;
        m_boxing = false;
        context.ui.setText(m_where, std::string());
        return;
    }
    engine::App* app = context.app;
    if (app != nullptr) {
        const UVec2 resolution = app->config().sceneTarget.resolution;
        m_gameAspect = resolution.x != 0 && resolution.y != 0
                           ? static_cast<f32>(resolution.x) / static_cast<f32>(resolution.y)
                           : 16.0F / 9.0F;
    }
    if (app != nullptr && app->config().backend.has_value()) {
        // The copy of a game that plays runs, with the keys and the mouse, seen through the editor's camera.
        const bool running = context.play != nullptr && context.play->running();
        app->setGameView({.size = area.pixels,
                          .shownAt = m_viewRect,
                          .input = running,
                          .camera = litView(),
                          .scene = &context.document.scene(),
                          .running = running,
                          .singleStep = context.play != nullptr && context.play->stepping()});
        world.get<scene::SpriteRenderer>(m_view).renderTarget = app->gameViewTarget();
    }
    showElsewhere(world, m_view, m_elsewhere, area.shown(), draws);
    showStats(context);
    placeDropped(context);
    handleMouse(context);
    drawShapes(context);
    drawOverlay(context, m_drag.active() ? m_drag.handle() : m_hovered);
}

void ViewportPanel::placeDropped(EditorContext& context) {
    ecs::World& window = context.ui.scene().world();
    const AssetDrag* drag = window.tryResource<AssetDrag>();
    window.resource<ecs::Events<scene::UiDropped>>().read(m_dropCursor, [&](const scene::UiDropped& dropped) {
        if (dropped.target != m_view || drag == nullptr || dropped.entity != drag->tile) {
            return;
        }
        // Where the mouse let it go, on the grid's step or the art's pixels while drags snap.
        Vec2 at = m_camera.toWorld(context.input.mousePosition() - m_viewRect.position, m_viewRect.size);
        if (m_snapping.enabled) {
            const f32 step = positionStep(context.document, m_snapping);
            at = {snapTo(at.x, step), snapTo(at.y, step)};
        }
        if (drag->kind != AssetKind::Picture && drag->kind != AssetKind::Prefab) {
            return; // only pictures and prefabs have a place in the scene
        }
        const Result<ecs::Entity> placed = drag->kind == AssetKind::Picture
                                               ? placeSprite(context.document, drag->path, at)
                                               : placePrefab(context.document, drag->path, at);
        if (!placed) {
            TESERRA_LOG_WARN(LogCategory::App, "'{}' was not placed: {}", drag->path, placed.error());
        }
    });
}

void ViewportPanel::drawShapes(EditorContext& context) const {
    ecs::World& world = context.document.world();
    auto* lines = world.tryResource<renderer::DebugDrawList>();
    if (lines == nullptr || (!m_showColliders && !m_showCameras)) {
        return;
    }
    const UiBuilder& ui = context.ui;
    if (m_showColliders) {
        // The boxes that report overlaps, and the shapes of bodies, as the physics debug draws them.
        const Color overlap = ui.color("colliderBox", rgb(0x52BF59, 0.9F));
        const Color body = ui.color("colliderShape", rgb(0x4DD0E1, 0.9F));
        world.view<const scene::Collider, const scene::GlobalTransform>().each(
            [&](ecs::Entity, const scene::Collider& collider, const scene::GlobalTransform& global) {
                const Aabb box = scene::colliderBounds(collider, Vec3{global.matrix[3]});
                lines->rect(Rect{.position = Vec2{box.min}, .size = Vec2{box.max - box.min}}, overlap);
            });
        world.view<const scene::Collider2D, const scene::GlobalTransform>().each(
            [&](ecs::Entity, const scene::Collider2D& collider, const scene::GlobalTransform& global) {
                scene::drawColliderOutline(collider, global.matrix, *lines, body);
            });
    }
    if (m_showCameras) {
        // What each orthographic camera sees at the game's aspect, and where its view is kept.
        const Color seen = ui.color("cameraView", rgb(0xB18CFF, 0.9F));
        const Color kept = withAlpha(seen, 0.45F);
        world.view<const scene::Camera, const scene::GlobalTransform>().each(
            [&](ecs::Entity entity, const scene::Camera& camera, const scene::GlobalTransform& global) {
                const auto* ortho = std::get_if<renderer::Orthographic>(&camera.projection);
                if (ortho == nullptr) {
                    return;
                }
                const Vec2 half{ortho->height * 0.5F * m_gameAspect, ortho->height * 0.5F};
                const Vec2 at{global.matrix[3].x, global.matrix[3].y};
                lines->rect(Rect{.position = at - half, .size = half * 2.0F}, seen);
                if (const auto* limits = world.tryGet<scene::CameraLimits>(entity)) {
                    lines->rect(Rect{.position = limits->min, .size = limits->max - limits->min}, kept);
                }
            });
    }
}

scene::ToolView ViewportPanel::litView() const {
    scene::ToolView view = (m_wholePixels ? m_camera.onWholePixels(m_viewRect.size) : m_camera).toolView();
    view.lit = m_lit;
    return view;
}

void ViewportPanel::showStats(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    world.get<scene::UiRect>(m_stats).visible = m_showStats;
    if (!m_showStats) {
        return;
    }
    // The packet of the scene's last frame, as the App extracted it, the App's frame rate and draw calls, and
    // the memory of the editor, read every half a second or so.
    const scene::RenderExtraction* drawn = context.document.world().tryResource<scene::RenderExtraction>();
    const usize sprites = drawn != nullptr ? drawn->packet.sprites.size() : 0;
    const usize lights = drawn != nullptr ? drawn->packet.lights.size() : 0;
    constexpr u32 kMemoryFrames = 30;
    if (m_memoryAge == 0) {
        m_memoryBytes = platform::processMemoryBytes();
    }
    m_memoryAge = (m_memoryAge + 1) % kMemoryFrames;
    std::string text;
    const engine::App* app = context.app;
    if (app != nullptr && app->isInitialized()) {
        const f32 fps = app->frameTimer().fps();
        text = std::format("{:.0f} FPS  {:.1f} ms\n", fps, fps > 0.0F ? 1000.0F / fps : 0.0F);
    }
    text += std::format("Entities {}\n", context.document.world().entityCount());
    if (const renderer::SpritePassStats* pass = app != nullptr ? app->spriteStats() : nullptr) {
        text += std::format("Draw calls {}\n", pass->drawCalls);
    }
    text += std::format("Sprites {}\nLights {}", sprites, lights);
    if (m_memoryBytes != 0) {
        text += std::format("\nMemory {:.0f} MB", static_cast<f64>(m_memoryBytes) / (1024.0 * 1024.0));
    }
    if (world.get<scene::Text>(m_statsText).text != text) {
        context.ui.setText(m_statsText, std::move(text));
    }
}

void ViewportPanel::frameSelection(Document& document) {
    const Vec2 size = m_viewRect.size;
    if (size.y < 1.0F) {
        return;
    }
    // Entities without a sprite take the size of the marker the view draws for them.
    const f32 marker = m_handles.square * 2.0F * m_camera.height / size.y;
    if (const std::optional<Aabb> box = framedBounds(document, marker)) {
        m_camera.frame(*box, size);
    }
}

void ViewportPanel::handleMouse(EditorContext& context) {
    Document& document = context.document;
    const platform::Input& input = context.input;
    ecs::World& window = context.ui.scene().world();
    const Vec2 size = m_viewRect.size;
    const Vec2 mouse = input.mousePosition() - m_viewRect.position;
    const Vec2 moved = input.mousePosition() - m_lastMouse;
    m_lastMouse = input.mousePosition();
    const Vec2 world = m_camera.toWorld(mouse, size);
    // The view has the mouse when it is the topmost rect under it: an open menu or list above takes it.
    const bool hovered = window.resource<scene::UiPointer>().hovered == m_view;
    const ViewSettings& settings = window.resource<ViewSettings>();
    m_wholePixels = settings.wholePixels;
    if (hovered && input.scrollDelta().y != 0.0F) {
        m_camera.zoom(input.scrollDelta().y * settings.zoomSpeed, mouse, size);
    }
    const bool panButton =
        input.isDown(platform::MouseButton::Middle) || input.isDown(platform::MouseButton::Right);
    if (hovered &&
        (input.wasPressed(platform::MouseButton::Middle) || input.wasPressed(platform::MouseButton::Right))) {
        m_panning = true;
    }
    if (m_panning && panButton) {
        m_camera.pan(moved * settings.panSpeed, size);
    } else {
        m_panning = false;
    }

    m_toolShown = false;
    if (ViewportTool* tool = activeTool(context)) {
        if (m_drag.active()) {
            m_drag.end(document);
        }
        m_hovered = ToolHandle::None;
        m_pressed = false;
        m_boxing = false;
        const bool down = input.isDown(platform::MouseButton::Left);
        const bool pressed = hovered && input.wasPressed(platform::MouseButton::Left);
        m_toolPressed = m_toolPressed || pressed;
        const Vec2 low = m_camera.toWorld({0.0F, size.y}, size);
        const Vec2 high = m_camera.toWorld({size.x, 0.0F}, size);
        m_toolPointer = ViewPointer{.world = world,
                                    .visible = Aabb{.min = {low, 0.0F}, .max = {high, 0.0F}},
                                    .unit = m_camera.height / std::max(size.y, 1.0F),
                                    .over = hovered,
                                    .pressed = pressed,
                                    .down = m_toolPressed && down,
                                    .released = m_toolPressed && !down};
        if (!down) {
            m_toolPressed = false;
        }
        tool->pointer(document, m_toolPointer);
        m_toolShown = true;
        context.ui.setText(m_where,
                           hovered ? std::format("{:.2f}, {:.2f}", world.x, world.y) : std::string());
        return;
    }
    m_toolPressed = false;

    const bool hasSelection = !document.selection().empty();
    const Vec2 center = m_camera.toPixel(selectionCenter(document), size);
    m_hovered = hasSelection && !m_drag.active() && hovered ? handleAt(m_tool, center, mouse, m_handles)
                                                            : ToolHandle::None;
    if (hovered && input.wasPressed(platform::MouseButton::Left)) {
        if (m_hovered != ToolHandle::None) {
            m_drag.begin(document, m_hovered, world);
        } else {
            m_pressed = true;
            m_pressedAt = mouse;
        }
    }
    if (m_drag.active()) {
        if (input.isDown(platform::MouseButton::Left)) {
            m_drag.update(document, world, m_snapping);
        } else {
            m_drag.end(document);
        }
    }
    constexpr f32 kClick = 4.0F; // pixels the mouse may move for a press to still be a click
    const bool boxing = m_pressed && math::length(mouse - m_pressedAt) > kClick;
    if (m_pressed && !input.isDown(platform::MouseButton::Left)) {
        m_pressed = false;
        const bool add = held(input, platform::Key::LeftControl, platform::Key::RightControl);
        std::vector<u64> ids;
        if (add) {
            ids.assign(document.selection().begin(), document.selection().end());
        }
        const auto toggle = [&](u64 id) {
            if (const auto found = std::ranges::find(ids, id); found != ids.end()) {
                if (add) {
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
    m_boxing = boxing && m_pressed;
    context.ui.setText(m_where, hovered ? std::format("{:.2f}, {:.2f}", world.x, world.y) : std::string());
}

ViewportTool* ViewportPanel::activeTool(EditorContext& context) const {
    const auto* active = context.ui.scene().world().tryResource<ActiveViewportTool>();
    ViewportTool* tool = active != nullptr ? active->tool : nullptr;
    return tool != nullptr && tool->takesPointer(context.document) ? tool : nullptr;
}

void ViewportPanel::drawOverlay(EditorContext& context, ToolHandle hovered) const {
    Document& document = context.document;
    auto* lines = document.world().tryResource<renderer::DebugDrawList>();
    const Vec2 size = m_viewRect.size;
    if (lines == nullptr || size.x < 1.0F || size.y < 1.0F) {
        return;
    }
    const UiBuilder& ui = context.ui;
    const Color muted = ui.color("textMuted", rgb(0x8E8E94));
    const Color accent = ui.color("accent", rgb(0xF2921D));
    const Color accentHovered = ui.color("accentHovered", rgb(0xFFA940));
    const Color axisX = ui.color("axisX", rgb(0xE5483C));
    const Color axisY = ui.color("axisY", rgb(0x52BF59));
    const Color axisZ = ui.color("axisZ", rgb(0x4381E5));
    // World units of one window unit, for sizes kept in pixels.
    const f32 unit = m_camera.height / size.y;
    const auto line = [&](Vec2 a, Vec2 b, Color color) { lines->line({a, 0.0F}, {b, 0.0F}, color); };

    // The grid and its axes under the scene's sprites, the rest over them.
    auto* underlay = document.world().tryResource<renderer::DebugUnderlay>();
    if (m_showGrid && underlay != nullptr) {
        const auto gridLine = [&](Vec2 a, Vec2 b, Color color) {
            underlay->lines.line({a, 0.0F}, {b, 0.0F}, color);
        };
        const f32 step = gridStep(m_camera.height, size.y);
        const Vec2 low = m_camera.toWorld({0.0F, size.y}, size);
        const Vec2 high = m_camera.toWorld({size.x, 0.0F}, size);
        const Color lineColor = withAlpha(muted, 0.18F);
        // Counted in whole steps, so rounding does not add up along the lines.
        const auto first = [&](f32 value) { return static_cast<i64>(std::ceil(value / step)); };
        for (i64 index = first(low.x); static_cast<f32>(index) * step <= high.x; ++index) {
            const f32 x = static_cast<f32>(index) * step;
            gridLine({x, low.y}, {x, high.y}, index == 0 ? withAlpha(axisY, 0.6F) : lineColor);
        }
        for (i64 index = first(low.y); static_cast<f32>(index) * step <= high.y; ++index) {
            const f32 y = static_cast<f32>(index) * step;
            gridLine({low.x, y}, {high.x, y}, index == 0 ? withAlpha(axisX, 0.6F) : lineColor);
        }
    }
    if (m_toolShown) {
        // A viewport tool has the mouse: what it shows, and no handles to drag.
        if (ViewportTool* tool = activeTool(context)) {
            tool->draw(document, *lines, m_toolPointer);
        }
        return;
    }
    if (m_boxing) {
        const Vec2 a = m_camera.toWorld(m_pressedAt, size);
        const Vec2 b = m_camera.toWorld(context.input.mousePosition() - m_viewRect.position, size);
        const Vec2 low{std::min(a.x, b.x), std::min(a.y, b.y)};
        lines->rect(Rect{.position = low, .size = Vec2{std::abs(b.x - a.x), std::abs(b.y - a.y)}}, accent);
    }
    const std::vector<ecs::Entity> selected = document.selectedEntities();
    if (selected.empty()) {
        return;
    }
    const f32 marker = m_handles.square * 2.0F * unit;
    for (const ecs::Entity entity : selected) {
        const Aabb box = entityBounds(document, entity, marker);
        lines->rect(Rect{.position = Vec2{box.min}, .size = Vec2{box.max - box.min}}, accent);
    }
    const Vec2 center = selectionCenter(document);
    const auto color = [&](ToolHandle handle, Color base) {
        return handle == hovered ? accentHovered : base;
    };
    const f32 length = m_handles.length * unit;
    const f32 square = m_handles.square * unit;
    switch (m_tool) {
        case ViewTool::Select:
            break;
        case ViewTool::Move:
        case ViewTool::Scale: {
            const bool move = m_tool == ViewTool::Move;
            const Vec2 xEnd = center + Vec2{length, 0.0F};
            const Vec2 yEnd = center + Vec2{0.0F, length};
            const Color xColor = color(move ? ToolHandle::MoveX : ToolHandle::ScaleX, axisX);
            const Color yColor = color(move ? ToolHandle::MoveY : ToolHandle::ScaleY, axisY);
            line(center, xEnd, xColor);
            line(center, yEnd, yColor);
            const f32 tip = 5.0F * unit;
            if (move) {
                line(xEnd + Vec2{2.0F * tip, 0.0F}, xEnd + Vec2{0.0F, tip}, xColor);
                line(xEnd + Vec2{2.0F * tip, 0.0F}, xEnd - Vec2{0.0F, tip}, xColor);
                line(yEnd + Vec2{0.0F, 2.0F * tip}, yEnd + Vec2{tip, 0.0F}, yColor);
                line(yEnd + Vec2{0.0F, 2.0F * tip}, yEnd - Vec2{tip, 0.0F}, yColor);
            } else {
                lines->rect(Rect{.position = xEnd - Vec2{tip * 0.8F}, .size = Vec2{tip * 1.6F}}, xColor);
                lines->rect(Rect{.position = yEnd - Vec2{tip * 0.8F}, .size = Vec2{tip * 1.6F}}, yColor);
            }
            lines->rect(Rect{.position = center - Vec2{square}, .size = Vec2{2.0F * square}},
                        color(move ? ToolHandle::MoveXY : ToolHandle::ScaleXY, accent));
            break;
        }
        case ViewTool::Rotate:
            lines->circle({center, 0.0F}, length, color(ToolHandle::Rotate, axisZ), 64);
            break;
    }
}

void addViewportActions(EditorWindow& window, ViewportPanel& viewport) {
    Actions& actions = window.actions();
    const auto tool = [&viewport](std::string id, std::string label, Icon icon, platform::Key key,
                                  ViewTool which) {
        return Action{.id = std::move(id),
                      .label = std::move(label),
                      .icon = icon,
                      .shortcut = {.key = key},
                      .run = [&viewport, which] { viewport.setTool(which); },
                      .checked = [&viewport, which] { return viewport.tool() == which; }};
    };
    actions.add(tool("tool.select", "Select", Icon::Select, platform::Key::Q, ViewTool::Select));
    actions.add(tool("tool.move", "Move", Icon::Move, platform::Key::W, ViewTool::Move));
    actions.add(tool("tool.rotate", "Rotate", Icon::Rotate, platform::Key::E, ViewTool::Rotate));
    actions.add(tool("tool.scale", "Scale", Icon::Scale, platform::Key::R, ViewTool::Scale));
    actions.add({.id = "view.snap",
                 .label = "Snap",
                 .icon = Icon::Snap,
                 .shortcut = {.key = platform::Key::G, .shift = true},
                 .run = [&viewport] { viewport.snapping().enabled = !viewport.snapping().enabled; },
                 .checked = [&viewport] { return viewport.snapping().enabled; }});
    actions.add({.id = "view.grid",
                 .label = "Grid",
                 .icon = Icon::Grid,
                 .shortcut = {.key = platform::Key::G},
                 .run = [&viewport] { viewport.showGrid() = !viewport.showGrid(); },
                 .checked = [&viewport] { return viewport.showGrid(); }});
    actions.add({.id = "view.frame",
                 .label = "Frame selection",
                 .icon = Icon::Focus,
                 .shortcut = {.key = platform::Key::F},
                 .run = [&window, &viewport] {
                     if (PlaySession* play = window.playSession()) {
                         viewport.frameSelection(play->shown());
                     }
                 }});
    for (Toolbar& toolbar : window.toolbars()) {
        if (toolbar.id == "main") {
            // Before the items at the right end, if the toolbar has any.
            const auto right = std::ranges::find(toolbar.items, "|");
            toolbar.items.insert(right, {"", "tool.select", "tool.move", "tool.rotate", "tool.scale", "",
                                         "view.grid", "view.snap", "view.frame"});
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

#include <teserra/editor/panels/game.hpp>

#include <teserra/editor/document.hpp>
#include <teserra/editor/play_session.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/renderer/camera.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui.hpp>

#include "scene_view.hpp"

namespace teserra::editor {

void GamePanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    m_view = ui.box(root, Vec2{0.0F}, styles::kView, 1.0F);
    ui.scene().world().get<scene::UiRect>(m_view).blocksInput = true;
    m_elsewhere = buildElsewhere(ui, m_view, "The scene shows in another view. Point here to show it.");
    m_noCamera = buildElsewhere(ui, m_view, "The scene has no camera to show it through.");
}

void GamePanel::update(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    const SceneViewArea area = sceneViewArea(world, m_view);
    const bool hovered = world.resource<scene::UiPointer>().hovered == m_view;
    m_draws = context.views == nullptr || context.views->draws(this, area.shown(), hovered);
    auto cameras = context.document.world().view<const renderer::Camera>();
    const bool hasCamera = cameras.begin() != cameras.end();
    world.get<scene::UiRect>(m_noCamera).visible = m_draws && !hasCamera;
    engine::App* app = context.app;
    if (m_draws && app != nullptr && app->config().backend.has_value()) {
        // Through the scene's own cameras, with its UI; while it plays, the keys and the mouse are the
        // game's.
        const bool running = context.play != nullptr && context.play->running();
        app->setGameView({.size = area.pixels,
                          .shownAt = area.window,
                          .input = running,
                          .scene = &context.document.scene(),
                          .running = running,
                          .singleStep = context.play != nullptr && context.play->stepping()});
        world.get<scene::SpriteRenderer>(m_view).renderTarget = app->gameViewTarget();
    }
    showElsewhere(world, m_view, m_elsewhere, area.shown(), m_draws);
}

} // namespace teserra::editor

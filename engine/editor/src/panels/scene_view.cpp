#include "scene_view.hpp"

#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace teserra::editor {

SceneViewArea sceneViewArea(ecs::World& window, ecs::Entity view) {
    const scene::UiResolved* resolved = window.tryGet<scene::UiResolved>(view);
    if (resolved == nullptr || !resolved->visible) {
        return {};
    }
    const scene::UiScreen& screen = window.resource<scene::UiScreen>();
    const scene::UiSettings& settings = window.resource<scene::UiSettings>();
    const Rect ui = resolved->rect;
    const Vec2 topLeft = scene::uiToWindow(settings, screen, ui.position + Vec2{0.0F, ui.size.y});
    const Vec2 bottomRight = scene::uiToWindow(settings, screen, ui.position + Vec2{ui.size.x, 0.0F});
    SceneViewArea area{.window = Rect{.position = topLeft, .size = bottomRight - topLeft}};
    const Vec2 density = screen.windowSize.x > 0 && screen.windowSize.y > 0
                             ? Vec2(screen.outputSize) / Vec2(screen.windowSize)
                             : Vec2{1.0F};
    const Vec2 scaled = area.window.size * density;
    area.pixels = UVec2(Vec2{std::max(1.0F, std::floor(scaled.x)), std::max(1.0F, std::floor(scaled.y))});
    return area;
}

ecs::Entity buildElsewhere(UiBuilder& ui, ecs::Entity view, std::string words) {
    const ecs::Entity text = ui.text(view, std::move(words), styles::kTextMuted, Vec2{0.0F}, true);
    scene::UiRect& rect = ui.scene().world().get<scene::UiRect>(text);
    rect = scene::UiRect::anchored(Vec2{0.5F}, Vec2{0.0F}, {420.0F, ui.metrics().rowHeight});
    rect.visible = false;
    return text;
}

void showElsewhere(ecs::World& window, ecs::Entity view, ecs::Entity elsewhere, bool shown, bool draws) {
    window.get<scene::UiRect>(elsewhere).visible = shown && !draws;
    // The picture once there is one, and the panel behind the words otherwise, not the white of the sprite.
    scene::SpriteRenderer& picture = window.get<scene::SpriteRenderer>(view);
    picture.visible = draws && !picture.renderTarget.isNull();
}

} // namespace teserra::editor

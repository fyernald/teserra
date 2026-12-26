#include <teserra/editor/ui_builder.hpp>

#include <teserra/renderer/assets.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <utility>

namespace teserra::editor {

namespace {

// The room between a field's edges and its words: the metrics' padding on the left and the right.
scene::UiTextPadding fieldPadding(const EditorMetrics& metrics) noexcept {
    return {.padding = {metrics.padding, 0.0F, metrics.padding, 0.0F}};
}

} // namespace

UiBuilder::UiBuilder(scene::Scene& window, assets::Asset<renderer::Texture> white, EditorMetrics metrics)
    : m_window(&window), m_white(std::move(white)), m_metrics(metrics) {
}

void UiBuilder::look(ecs::Entity entity, std::string_view style) {
    m_window->add<scene::SpriteRenderer>(entity, scene::SpriteRenderer{.texture = m_white});
    m_window->add<scene::UiStyle>(entity, scene::UiStyle{.styleClass = std::string(style)});
}

ecs::Entity UiBuilder::rect(ecs::Entity parent, const scene::UiRect& rect, std::string_view style) {
    const ecs::Entity entity = m_window->spawn();
    m_window->add<scene::UiRect>(entity, rect);
    look(entity, style);
    if (!parent.isNull()) {
        scene::setParent(m_window->world(), entity, parent);
    }
    return entity;
}

ecs::Entity UiBuilder::box(ecs::Entity parent, Vec2 size, std::string_view style, f32 grow) {
    const ecs::Entity entity = rect(parent, scene::UiRect{.size = size}, style);
    if (grow > 0.0F) {
        m_window->add<scene::UiLayoutItem>(entity, scene::UiLayoutItem{.grow = grow});
    }
    return entity;
}

ecs::Entity UiBuilder::space(ecs::Entity parent, Vec2 size) {
    const ecs::Entity entity = m_window->spawn();
    m_window->add<scene::UiRect>(entity, scene::UiRect{.size = size});
    if (!parent.isNull()) {
        scene::setParent(m_window->world(), entity, parent);
    }
    return entity;
}

ecs::Entity UiBuilder::column(ecs::Entity parent, Vec2 size, std::string_view style, f32 grow, f32 spacing,
                              Vec4 padding) {
    const ecs::Entity entity = box(parent, size, style, grow);
    m_window->add<scene::UiContainer>(
        entity,
        scene::UiContainer{.kind = scene::UiLayoutKind::Vertical, .spacing = spacing, .padding = padding});
    return entity;
}

ecs::Entity UiBuilder::row(ecs::Entity parent, Vec2 size, std::string_view style, f32 grow, f32 spacing,
                           Vec4 padding) {
    const ecs::Entity entity = box(parent, size, style, grow);
    m_window->add<scene::UiContainer>(
        entity,
        scene::UiContainer{.kind = scene::UiLayoutKind::Horizontal, .spacing = spacing, .padding = padding});
    return entity;
}

ecs::Entity UiBuilder::scrolling(ecs::Entity parent, std::string_view style, f32 grow) {
    const f32 padding = m_metrics.padding;
    const ecs::Entity entity =
        column(parent, Vec2{0.0F}, style, grow, 0.0F, Vec4{padding, padding, padding, padding});
    m_window->add<scene::UiScroll>(entity);
    return entity;
}

ecs::Entity UiBuilder::text(ecs::Entity parent, std::string text, std::string_view style, Vec2 size,
                            bool centered) {
    const ecs::Entity entity = m_window->spawn();
    m_window->add<scene::UiRect>(entity, scene::UiRect{.size = size});
    m_window->add<scene::UiStyle>(entity, scene::UiStyle{.styleClass = std::string(style)});
    m_window->add<scene::Text>(
        entity, scene::Text{.text = std::move(text),
                            .size = m_metrics.fontSize,
                            .align = centered ? renderer::TextAlign::Center : renderer::TextAlign::Left,
                            .pivot = centered ? Vec2{0.5F} : Vec2{0.0F, 0.5F}});
    if (!parent.isNull()) {
        scene::setParent(m_window->world(), entity, parent);
    }
    return entity;
}

ecs::Entity UiBuilder::button(ecs::Entity parent, std::string label, std::string_view style, Vec2 size) {
    const ecs::Entity entity = box(parent, size, style);
    m_window->add<scene::UiButton>(entity);
    m_window->add<scene::Text>(entity, scene::Text{.text = std::move(label),
                                                   .size = m_metrics.fontSize,
                                                   .align = renderer::TextAlign::Center,
                                                   .pivot = Vec2{0.5F}});
    return entity;
}

ecs::Entity UiBuilder::icon(ecs::Entity parent, Icon shown, std::string_view style, Vec2 size) {
    const Vec2 square{m_metrics.rowHeight};
    const ecs::Entity entity =
        text(parent, std::string(iconText(shown)), style,
             Vec2{size.x > 0.0F ? size.x : square.x, size.y > 0.0F ? size.y : square.y}, true);
    m_window->world().get<scene::Text>(entity).size = m_metrics.iconSize;
    return entity;
}

ecs::Entity UiBuilder::iconButton(ecs::Entity parent, Icon shown, std::string tip, Vec2 size) {
    const Vec2 square{m_metrics.rowHeight};
    const ecs::Entity entity =
        button(parent, std::string(iconText(shown)), styles::kIconButton,
               Vec2{size.x > 0.0F ? size.x : square.x, size.y > 0.0F ? size.y : square.y});
    m_window->world().get<scene::Text>(entity).size = m_metrics.iconSize;
    if (!tip.empty()) {
        tooltip(entity, std::move(tip));
    }
    return entity;
}

ecs::Entity UiBuilder::textField(ecs::Entity parent, std::string value, std::string placeholder) {
    const ecs::Entity entity = box(parent, Vec2{0.0F, m_metrics.rowHeight}, styles::kField, 1.0F);
    m_window->add<scene::UiButton>(entity);
    m_window->add<scene::Text>(entity,
                               scene::Text{.text = value, .size = m_metrics.fontSize, .pivot = {0.0F, 0.5F}});
    m_window->add<scene::UiTextPadding>(entity, fieldPadding(m_metrics));
    m_window->add<scene::UiTextInput>(
        entity, scene::UiTextInput{.text = std::move(value), .placeholder = std::move(placeholder)});
    return entity;
}

ecs::Entity UiBuilder::numberField(ecs::Entity parent, f32 value, u32 decimals, f32 step) {
    const ecs::Entity entity = box(parent, Vec2{0.0F, m_metrics.rowHeight}, styles::kField, 1.0F);
    m_window->add<scene::UiButton>(entity);
    m_window->add<scene::Text>(entity,
                               scene::Text{.text = {}, .size = m_metrics.fontSize, .pivot = {0.0F, 0.5F}});
    m_window->add<scene::UiTextPadding>(entity, fieldPadding(m_metrics));
    m_window->add<scene::UiTextInput>(entity);
    m_window->add<scene::UiNumberField>(entity, scene::UiNumberField{.value = value,
                                                                     .step = step,
                                                                     .min = -1.0e9F,
                                                                     .max = 1.0e9F,
                                                                     .dragSpeed = step > 0.0F ? step : 0.01F,
                                                                     .decimals = decimals});
    return entity;
}

ecs::Entity UiBuilder::check(ecs::Entity parent, bool on) {
    const f32 side = m_metrics.rowHeight - 6.0F;
    // The box keeps its square in the middle of the place a row or a column stretches.
    const ecs::Entity place = space(parent, Vec2{side, 0.0F});
    const ecs::Entity entity = rect(place, scene::UiRect{.size = Vec2{side, side}}, styles::kCheck);
    m_window->add<scene::UiButton>(entity);
    m_window->add<scene::UiToggle>(entity, scene::UiToggle{.on = on});
    const ecs::Entity mark = icon(entity, Icon::Check, styles::kIconAccent);
    scene::UiRect& markRect = m_window->world().get<scene::UiRect>(mark);
    markRect = scene::UiRect::filled();
    markRect.visible = on; // shown from the first frame, then by the toggle
    m_window->world().get<scene::Text>(mark).size = side - 2.0F;
    m_window->add<scene::UiToggleMark>(mark, scene::UiToggleMark{.toggle = entity});
    return entity;
}

void UiBuilder::tooltip(ecs::Entity entity, std::string words) {
    const ecs::Entity tip = row({}, {0.0F, m_metrics.rowHeight}, styles::kMenuList);
    scene::UiContainer& container = m_window->world().get<scene::UiContainer>(tip);
    container.fitWidth = true;
    container.padding = Vec4{8.0F, 0.0F, 8.0F, 0.0F};
    scene::UiRect& rect = m_window->world().get<scene::UiRect>(tip);
    rect.layer = kPopupLayer;
    rect.visible = false;
    const ecs::Entity shown = text(tip, std::move(words), styles::kText, {0.0F, m_metrics.rowHeight});
    m_window->add<scene::UiTextFit>(shown);
    m_window->add<scene::UiTooltip>(entity, scene::UiTooltip{.tip = tip});
}

void UiBuilder::setText(ecs::Entity entity, std::string_view text) const {
    if (scene::Text* shown = m_window->world().tryGet<scene::Text>(entity);
        shown != nullptr && shown->text != text) {
        shown->text = std::string(text);
    }
}

Color UiBuilder::color(std::string_view token, Color fallback) const {
    const scene::UiThemeSettings* settings = m_window->world().tryResource<scene::UiThemeSettings>();
    if (settings == nullptr || !settings->theme.isReady()) {
        return fallback;
    }
    return settings->theme.get().color(token).value_or(fallback);
}

} // namespace teserra::editor

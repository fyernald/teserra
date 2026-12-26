#pragma once

// Makes the entities of the editor's window (docs/architecture/editor.md#the-window, ADR-0051): rects of the
// engine's UI with a UiStyle of the editor's theme and a sprite of the engine's white texture, which the
// theme tints. The window and every panel build their parts with it, so a part looks the same wherever it is
// and a game's editor builds its own panels the same way.
//
//   UiBuilder ui(window, white);
//   const ecs::Entity row = ui.row(panel, {0.0F, ui.metrics().rowHeight});
//   ui.text(row, "Position", styles::kTextMuted);
//   ui.numberField(row, 1.5F);

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/theme.hpp>

#include <string>
#include <string_view>

namespace teserra::renderer {
class Texture;
} // namespace teserra::renderer

namespace teserra::scene {
class Scene;
struct UiRect;
} // namespace teserra::scene

namespace teserra::editor {

/// Builds styled UI entities in one scene, each the last child of the parent it is given.
class UiBuilder {
public:
    /// A builder of entities in `window`, whose plain rects show `white` tinted by the theme; a null texture
    /// (tests without a device) draws nothing and changes nothing else.
    UiBuilder(scene::Scene& window, assets::Asset<renderer::Texture> white, EditorMetrics metrics = {});

    /// The scene the entities are made in.
    [[nodiscard]] scene::Scene& scene() const noexcept { return *m_window; }
    /// The sizes the parts are made with.
    [[nodiscard]] const EditorMetrics& metrics() const noexcept { return m_metrics; }

    /// A rect laid out as `rect` says, with the look of `style`, under `parent` (null: at the top).
    ecs::Entity rect(ecs::Entity parent, const scene::UiRect& rect, std::string_view style);
    /// A rect `size` big in its parent's layout (0 on an axis: as the layout gives it), taking the share
    /// `grow` of the room its parent's container leaves free.
    ecs::Entity box(ecs::Entity parent, Vec2 size, std::string_view style, f32 grow = 0.0F);
    /// An empty place `size` big in its parent's layout, with no look: room kept for something inside it that
    /// may hide, so what follows does not move.
    ecs::Entity space(ecs::Entity parent, Vec2 size);
    /// A column of children, top to bottom, `spacing` apart and inside `padding` (left, bottom, right, top).
    ecs::Entity column(ecs::Entity parent, Vec2 size, std::string_view style, f32 grow = 0.0F,
                       f32 spacing = 0.0F, Vec4 padding = Vec4{0.0F});
    /// A row of children, left to right, as column() places them.
    ecs::Entity row(ecs::Entity parent, Vec2 size, std::string_view style, f32 grow = 0.0F,
                    f32 spacing = 0.0F, Vec4 padding = Vec4{0.0F});
    /// A column that scrolls up and down when its rows are taller than it, with a mouse wheel.
    ecs::Entity scrolling(ecs::Entity parent, std::string_view style, f32 grow = 1.0F);
    /// One line of text in a rect `size` big, at its left and its middle (centered with `centered`), with no
    /// back of its own.
    ecs::Entity text(ecs::Entity parent, std::string text, std::string_view style = styles::kText,
                     Vec2 size = Vec2{0.0F}, bool centered = false);
    /// A button with `label` on it, centered.
    ecs::Entity button(ecs::Entity parent, std::string label, std::string_view style = styles::kButton,
                       Vec2 size = Vec2{0.0F});
    /// An icon in a square of the metrics' row height (or `size`), centered, with no back of its own.
    ecs::Entity icon(ecs::Entity parent, Icon icon, std::string_view style = styles::kIcon,
                     Vec2 size = Vec2{0.0F});
    /// A button with an icon on it, square, in the icon font (styles::kIconButton); `tip` shows while the
    /// mouse is over it.
    ecs::Entity iconButton(ecs::Entity parent, Icon icon, std::string tip, Vec2 size = Vec2{0.0F});
    /// A field that types a line of text, showing `value`.
    ecs::Entity textField(ecs::Entity parent, std::string value, std::string placeholder = {});
    /// A field of a number dragged sideways or typed (UiNumberField), showing `value` with `decimals`.
    ecs::Entity numberField(ecs::Entity parent, f32 value, u32 decimals = 3, f32 step = 0.0F);
    /// A box ticked on or off, square and centered in the room its parent's layout gives it, with a check
    /// that shows while it is on.
    ecs::Entity check(ecs::Entity parent, bool on);
    /// Shows `words` in a tip over everything while the mouse rests on `entity` (scene::UiTooltip).
    void tooltip(ecs::Entity entity, std::string words);

    /// The UI layer of what opens over the window: menus and tips.
    static constexpr i16 kPopupLayer = 100;

    /// Changes the text of `entity`'s Text, if it differs, so a retained panel touches only what changed.
    void setText(ecs::Entity entity, std::string_view text) const;
    /// The color `token` of the window's theme ("accent"), or `fallback` while the theme is not ready or has
    /// no such color: for what is drawn in another way than a styled rect, such as the viewport's lines.
    [[nodiscard]] Color color(std::string_view token, Color fallback) const;

private:
    // The sprite and the style that make the look of `entity`.
    void look(ecs::Entity entity, std::string_view style);

    scene::Scene* m_window;
    assets::Asset<renderer::Texture> m_white;
    EditorMetrics m_metrics;
};

} // namespace teserra::editor

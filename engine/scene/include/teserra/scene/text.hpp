#pragma once

// Text in a scene (#381, ADR-0031): a Text component draws a string at its entity's GlobalTransform, laid out
// by renderer::layoutText() and drawn as glyph sprites with its font's material, so it sorts with sprites by
// layer and shows in every camera that sees it.
//
//   const ecs::Entity score = level.spawn();
//   level.add<Transform>(score, Transform{.position = {-8.0F, 4.5F, 0.0F}});
//   level.add<Text>(score, Text{.text = "Score: 0", .size = 0.6F, .layer = 100});
//   ...
//   ctx.tryGet<Text>(score)->text = std::format("Score: {}", points);

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/renderer/text_layout.hpp>
#include <teserra/scene/render_enum_names.hpp>

#include <string>

namespace teserra::scene {

using renderer::TextAlign;

/// A string drawn at the entity's GlobalTransform, in the entity's plane (z = 0 of its transform).
struct Text {
    /// The font; a null asset uses the DefaultFont resource (the App's embedded font). A font that is not
    /// ready draws nothing.
    assets::Asset<renderer::Font> font{};
    /// UTF-8. '\n' breaks lines.
    std::string text;
    /// World units per em: the height of the font's size, about 1.2 to 1.5 times its capital letters.
    f32 size = 1.0F;
    /// Multiplies the glyphs, in linear values.
    Color color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// How the lines line up.
    TextAlign align = TextAlign::Left;
    /// Lines wrap at this width (world units); 0 never wraps.
    f32 wrapWidth = 0.0F;
    /// Multiplies the font's line height.
    f32 lineSpacing = 1.0F;
    /// The point of the text block at the transform's origin, normalized like a sprite's pivot: {0, 0} is the
    /// block's top-left corner, {1, 1} its bottom-right one, {0.5, 0.5} its center.
    Vec2 pivot{0.0F, 0.0F};
    /// Higher layers draw over lower ones, sprites included.
    i16 layer = 0;
    /// Orders texts and sprites within a layer: higher values draw later, on top.
    f32 sortDepth = 0.0F;
    /// Not darkened by 2D lighting, like SpriteRenderer::emissive.
    bool emissive = false;
    /// Whether the text is drawn.
    bool visible = true;
    /// Reads tags in square brackets, which give a part of the text a color, a size, or bold or
    /// italic letters: `[color=gold]Lantern[/color]`, `[size=1.5]`, `[b]`, `[i]` (text_markup.hpp). Off,
    /// brackets are characters like any other.
    bool markup = false;
};

/// The font of texts without one, a world resource the App inserts into every scene (its embedded default
/// font).
struct DefaultFont {
    /// The font.
    assets::Asset<renderer::Font> font{};
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::Text, "Text");
TESERRA_FIELDS(teserra::scene::Text, text, size, color, align, wrapWidth, lineSpacing, pivot, layer,
               sortDepth, emissive, visible, markup);
TESERRA_COMPONENT(teserra::scene::DefaultFont, "DefaultFont");

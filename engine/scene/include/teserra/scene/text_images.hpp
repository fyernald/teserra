#pragma once

// Images in the lines of a Text (#963, ADR-0045): the markup `[img=coin]` shows the image that TextImages, on
// the same entity, has under that name. It wraps, aligns and types like a letter.
//
//   level.add<Text>(line, Text{.text = "Press [img=use] to open: 5 [img=coin]", .markup = true});
//   level.add<TextImages>(line, TextImages{{{.name = "use", .texture = keyE}, {.name = "coin", .texture =
//   coin}}});
//
// The text says which image and the game says what it looks like, so a translation has no file in it and the
// icons of the keyboard can be swapped for those of a gamepad.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/frame_packet.hpp>

#include <string>
#include <vector>

namespace teserra::scene {

/// An image a text can show.
struct TextImage {
    /// What the markup calls it: the `coin` of `[img=coin]`.
    std::string name;
    /// The texture. While it is not ready its place stays empty.
    assets::Asset<renderer::Texture> texture{};
    /// The part of the texture shown, top-left origin.
    renderer::UvRect uv{};
    /// Its width and height in ems: times Text::size, and the size of the markup around it. More than 0.
    Vec2 size{1.0F, 1.0F};
    /// Where its bottom edge is, in ems above the line the letters stand on; below 0 is under it.
    f32 bottom = -0.2F;
};

/// The images the markup of the entity's Text can show. An image has its own colors, whatever those of the
/// text, and fades with the text's alpha. One taller than the line reaches over the lines around it.
struct TextImages {
    /// The images. Of two with the same name, the first counts.
    std::vector<TextImage> images;
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::TextImages, "TextImages");

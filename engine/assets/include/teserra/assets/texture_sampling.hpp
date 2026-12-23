#pragma once

// How a texture is sampled where it is drawn: its filter and what happens past its edges
// (docs/architecture/assets.md#import-settings). An import setting of the texture's sidecar, carried by the
// texture and its draw items to the sprite pass, which picks a sampler for it.
//
//   {"filter": "nearest", "wrap": "repeat"}     // assets://sprites/rope.png.tmeta

#include <teserra/core/types.hpp>

#include <optional>
#include <string_view>

namespace teserra::assets {

/// How texels are mixed when a texture is drawn larger or smaller than its size.
enum class TextureFilter : u8 {
    Default, ///< The pass's own choice (SpritePassConfig::filter, or the tilemap filter for tilemaps).
    Nearest, ///< The nearest texel: crisp pixel art.
    Linear,  ///< The four nearest texels mixed: smooth art.
};

/// What a texture shows outside its 0 to 1 coordinates.
enum class TextureWrap : u8 {
    Clamp,  ///< The edge texels stretch on: sprites and atlas regions.
    Repeat, ///< The texture tiles: a rope, a chain, a scrolling background.
    Mirror, ///< The texture tiles, every other copy flipped, so the seams match.
};

/// The filter and the wrap of a texture.
struct TextureSampling {
    /// How texels are mixed when scaled.
    TextureFilter filter = TextureFilter::Default;
    /// What shows outside the texture.
    TextureWrap wrap = TextureWrap::Clamp;

    /// Whether both are equal.
    friend bool operator==(const TextureSampling&, const TextureSampling&) = default;
};

/// The filter named `name` in a sidecar ("default", "nearest" or "linear"); nullopt for any other name.
[[nodiscard]] std::optional<TextureFilter> textureFilterFromName(std::string_view name) noexcept;
/// The wrap named `name` in a sidecar ("clamp", "repeat" or "mirror"); nullopt for any other name.
[[nodiscard]] std::optional<TextureWrap> textureWrapFromName(std::string_view name) noexcept;

} // namespace teserra::assets

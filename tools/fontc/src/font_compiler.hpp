#pragma once

// The font compiler of teserra_fontc (#380, ADR-0031): a TrueType / OpenType font becomes FontData with an
// MSDF atlas. Glyph outlines and metrics come from stb_truetype, the distance fields from msdfgen's core.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/font_data.hpp>

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace teserra::fontc {

/// An inclusive range of code points.
using CodepointRange = std::pair<u32, u32>;

/// Printable ASCII and Latin-1, plus U+FFFD: the default character set.
[[nodiscard]] std::vector<CodepointRange> defaultRanges();

struct FontCompileSettings {
    /// The code points to include; those the font lacks are skipped.
    std::vector<CodepointRange> ranges = defaultRanges();
    /// Atlas pixels per em.
    f32 pixelsPerEm = 32.0F;
    /// The width of the distance field, in atlas pixels.
    f32 distanceRange = 4.0F;
    /// The atlas's width; its height grows to fit.
    u32 atlasWidth = 1024;
};

/// Compiles the font file `ttf` (the first font of a collection). InvalidData if stb_truetype cannot read it;
/// InvalidArgument for settings out of range or glyphs that do not fit the atlas's width.
[[nodiscard]] Result<renderer::FontData> compileFont(std::span<const std::byte> ttf,
                                                     const FontCompileSettings& settings = {});

/// Parses "32-126,160-255,0xFFFD" (decimal or 0x-prefixed hex, single values or ranges). InvalidArgument on
/// a malformed list.
[[nodiscard]] Result<std::vector<CodepointRange>> parseRanges(std::string_view text);

} // namespace teserra::fontc

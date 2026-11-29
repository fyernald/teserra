#pragma once

// Text layout (#379, ADR-0031): UTF-8 text and a font become positioned glyph quads, left to right, with
// kerning, line breaks, word wrap and alignment. No GPU: the text pass (#381) draws what this produces.
//
//   TextLayout layout;                                       // reuse it: its memory is kept
//   layoutText(font, "Score: 120\nLives: 3", {.size = 0.5F, .align = TextAlign::Center}, layout);
//   for (const PositionedGlyph& glyph : layout.glyphs) { ... glyph.min, glyph.max, glyph.uv ... }
//
// The block's origin is the top-left corner of its first line; y goes up (ADR-0024), so lines go down to
// negative y. Units are those of `size`: world units per em for world-space text, pixels per em for UI text.
// No shaping: ligatures, complex scripts and right-to-left text are not supported (ADR-0031).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/font_data.hpp>

#include <string_view>
#include <vector>

namespace teserra::renderer {

/// How each line sits in the block's width.
enum class TextAlign : u8 {
    Left,
    Center,
    Right,
};

struct TextLayoutOptions {
    /// Units per em: the font's size.
    f32 size = 1.0F;
    TextAlign align = TextAlign::Left;
    /// Lines longer than this (in the units of `size`) break at the last space before it, or inside a word
    /// that is longer than a line. 0 never wraps; lines break only at '\n'.
    f32 wrapWidth = 0.0F;
    /// Multiplies the font's line height.
    f32 lineSpacing = 1.0F;
};

/// One glyph quad of a laid-out text.
struct PositionedGlyph {
    /// The quad, relative to the block's top-left corner, y up.
    Vec2 min{0.0F};
    Vec2 max{0.0F};
    /// Its part of the font atlas, top-left origin.
    UvRect uv{};
    /// The line it is on, from 0.
    u32 line = 0;
};

/// A laid-out text: its quads and its size.
struct TextLayout {
    /// Only glyphs with a quad: spaces move the pen but have none.
    std::vector<PositionedGlyph> glyphs;
    /// The block: the widest line (or the wrap width, when wrapping) by the height of its lines.
    Vec2 size{0.0F};
    /// Lines, at least 1 for non-empty text.
    u32 lineCount = 0;
    /// Scratch memory of layoutText(), reused.
    std::vector<f32> lineWidths;
};

/// Lays out `text` (UTF-8; invalid bytes become U+FFFD) in `font` into `out`, reusing its memory. Code points
/// without a glyph are drawn as FontData::fallback(), or skipped without one.
void layoutText(const FontData& font, std::string_view text, const TextLayoutOptions& options,
                TextLayout& out);

/// The size of `text`'s block, as layoutText() would give it.
[[nodiscard]] Vec2 measureText(const FontData& font, std::string_view text, const TextLayoutOptions& options);

/// Decodes one code point at `text[offset]`, advancing `offset`; U+FFFD for an invalid or truncated sequence
/// (consuming one byte).
[[nodiscard]] u32 decodeUtf8(std::string_view text, usize& offset) noexcept;

} // namespace teserra::renderer

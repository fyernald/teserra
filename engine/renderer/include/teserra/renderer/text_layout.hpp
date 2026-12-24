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
//
// A font chain (#690) lays out text a font does not cover: the first font of the list that has a code point's
// glyph draws it, so one string can show Latin, Cyrillic and CJK from three fonts.
//
//   const FontData* chain[] = {&latin, &cjk};
//   layoutText(chain, "Score 点数", {.size = 0.5F}, layout);    // glyph.font says which one drew a glyph
//
// Runs (#936, ADR-0045) give parts of one text a size and a font of their own; the parts wrap and align as
// one block:
//
//   const FontData* fonts[] = {&regular, &bold};
//   const TextRun runs[] = {{.begin = 0, .end = 4, .size = 1.5F, .font = 1}};
//   layoutText(fonts, "Boss appears", {.size = 0.5F}, runs, layout);    // "Boss" is large and bold

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/font_data.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace teserra::renderer {

/// How each line sits in the block's width.
enum class TextAlign : u8 {
    Left,
    Center,
    Right,
};

/// How a text is laid out.
struct TextLayoutOptions {
    /// Units per em: the font's size.
    f32 size = 1.0F;
    /// How the lines line up.
    TextAlign align = TextAlign::Left;
    /// Lines longer than this (in the units of `size`) break at the last space before it, or inside a word
    /// that is longer than a line. 0 never wraps; lines break only at '\n'.
    f32 wrapWidth = 0.0F;
    /// Multiplies the font's line height.
    f32 lineSpacing = 1.0F;
};

/// A part of a text with a size or a font of its own.
struct TextRun {
    /// Its first byte in the text.
    u32 begin = 0;
    /// The byte after its last one.
    u32 end = 0;
    /// How many times as large as TextLayoutOptions::size it is; more than 0.
    f32 size = 1.0F;
    /// The font tried first for its characters, before the others in their order: an index in the list given
    /// to layoutText().
    u32 font = 0;
    /// Above 0 in both, each of its characters is an empty box of this width and height in ems instead of a
    /// glyph, for an image in the line (#963). The box is a PositionedGlyph with no part of an atlas.
    Vec2 box{0.0F};
    /// Where the bottom of the box is, in ems above the baseline.
    f32 boxBottom = 0.0F;
};

/// One glyph quad of a laid-out text.
struct PositionedGlyph {
    /// The quad, relative to the block's top-left corner, y up.
    Vec2 min{0.0F};
    /// The corner of the quad with the largest coordinates, relative to the block's top-left corner, y up.
    Vec2 max{0.0F};
    /// Its part of the font atlas, top-left origin.
    UvRect uv{};
    /// The line it is on, from 0.
    u32 line = 0;
    /// The font of the chain that has the glyph: its index in the list given to layoutText(), 0 for a single
    /// font.
    u32 font = 0;
    /// The byte of the text its code point starts at, which leads from a glyph back to the text. The glyphs
    /// are in the order of the text, so it only grows.
    u32 source = 0;
};

/// A laid-out text: its quads and its size.
struct TextLayout {
    /// Only glyphs with a quad: spaces move the pen but have none.
    std::vector<PositionedGlyph> glyphs;
    /// The block: the widest line (or the wrap width, when wrapping) by the height of its lines.
    Vec2 size{0.0F};
    /// Lines, at least 1 for non-empty text.
    u32 lineCount = 0;
    /// The code points no font of the chain has a glyph for, each once, in the order they appear. They were
    /// drawn as the fallback glyph of the first font that has one (or skipped).
    std::vector<u32> missing;
    /// Scratch memory of layoutText(), reused.
    std::vector<f32> lineWidths;
    /// Scratch memory of layoutText(), reused: the size of each line's largest run.
    std::vector<f32> lineScales;
};

/// Lays out `text` (UTF-8; invalid bytes become U+FFFD) in `font` into `out`, reusing its memory. Code points
/// without a glyph are drawn as FontData::fallback(), or skipped without one.
void layoutText(const FontData& font, std::string_view text, const TextLayoutOptions& options,
                TextLayout& out);

/// Lays out `text` in a chain of fonts: every code point is drawn by the first font of `fonts` that has a
/// glyph for it. The first font sets the line height and the ascender (the other fonts' glyphs sit on the
/// same baseline), and kerning applies between two glyphs of the same font only. A code point no font has is
/// drawn as the fallback glyph of the first font that has one, and listed in `out.missing`. Empty `fonts`
/// lays out nothing; null entries are skipped.
void layoutText(std::span<const FontData* const> fonts, std::string_view text,
                const TextLayoutOptions& options, TextLayout& out);

/// Lays out `text` in a chain of fonts with `runs`: parts with a size or a font of their own, in the order of
/// the text and without overlaps; what is between them has size 1 and the chain's order. All glyphs of a line
/// sit on one baseline, and a line is as tall as its largest run. Kerning applies between glyphs of the same
/// font and size only. Without runs it is the layout above.
void layoutText(std::span<const FontData* const> fonts, std::string_view text,
                const TextLayoutOptions& options, std::span<const TextRun> runs, TextLayout& out);

/// The size of `text`'s block, as layoutText() would give it.
[[nodiscard]] Vec2 measureText(const FontData& font, std::string_view text, const TextLayoutOptions& options);

/// The size of `text`'s block in a chain of fonts, as layoutText() would give it.
[[nodiscard]] Vec2 measureText(std::span<const FontData* const> fonts, std::string_view text,
                               const TextLayoutOptions& options);

/// The size of `text`'s block in a chain of fonts with runs, as layoutText() would give it.
[[nodiscard]] Vec2 measureText(std::span<const FontData* const> fonts, std::string_view text,
                               const TextLayoutOptions& options, std::span<const TextRun> runs);

/// Decodes one code point at `text[offset]`, advancing `offset`; U+FFFD for an invalid or truncated sequence
/// (consuming one byte).
[[nodiscard]] u32 decodeUtf8(std::string_view text, usize& offset) noexcept;

} // namespace teserra::renderer

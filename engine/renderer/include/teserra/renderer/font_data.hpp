#pragma once

// A font's glyphs, metrics and atlas image, independent of the GPU (#379, ADR-0031): what teserra_fontc
// writes into a .tfont file, what a BMFont bitmap font loads into, and what text layout
// (<teserra/renderer/text_layout.hpp>) reads. renderer::Font (#381) adds the atlas texture.
//
//   Result<FontData> font = FontData::read(bytes);           // a .tfont file
//   const GlyphMetrics* a = font->find('A');
//
// Units: metrics are in ems (1 em = the font's size), y up from the baseline (ADR-0024). The atlas is
// top-down RGBA8: a multi-channel signed distance field for FontKind::Msdf, colors with alpha for
// FontKind::Bitmap.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/renderer/frame_packet.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace teserra::renderer {

/// How a font's atlas is drawn.
enum class FontKind : u8 {
    /// A multi-channel signed distance field: sharp at any size, with outlines (ADR-0031).
    Msdf,
    /// Plain glyph images, for pixel-art fonts: drawn with nearest sampling at whole multiples of their size.
    Bitmap,
};

/// One glyph: how far it moves the pen, the quad it covers around the pen and where it is in the atlas.
struct GlyphMetrics {
    /// The Unicode code point.
    u32 codepoint = 0;
    /// How far the pen moves after the glyph, in ems.
    f32 advance = 0.0F;
    /// The quad around the pen position on the baseline, in ems (y up). Empty (min == max) for a space.
    Vec2 planeMin{0.0F};
    /// The corner of the quad with the largest coordinates, in ems.
    Vec2 planeMax{0.0F};
    /// The quad's part of the atlas, top-left origin, normalized.
    UvRect uv{};

    /// Whether the glyph has no quad, as a space.
    [[nodiscard]] bool isEmpty() const noexcept {
        return planeMax.x <= planeMin.x || planeMax.y <= planeMin.y;
    }
};

/// An extra advance between two code points, in ems (usually negative: "AV" moves closer).
struct KerningPair {
    /// The code point on the left.
    u32 first = 0;
    /// The code point on the right.
    u32 second = 0;
    /// The extra advance in ems.
    f32 advance = 0.0F;
};

/// Font-wide metrics, in ems unless noted.
struct FontMetrics {
    /// The top of the tallest glyphs above the baseline.
    f32 ascender = 0.8F;
    /// The bottom of the lowest glyphs below the baseline (negative).
    f32 descender = -0.2F;
    /// From one baseline to the next.
    f32 lineHeight = 1.2F;
    /// The atlas's resolution: pixels per em it was generated at.
    f32 atlasPixelsPerEm = 32.0F;
    /// For FontKind::Msdf, the width of the distance field in atlas pixels; what the shader needs to turn
    /// distances into screen pixels.
    f32 distanceRange = 4.0F;
};

/// A font as data. Copyable, so tests and tools can build one by hand.
struct FontData {
    /// How the atlas is drawn: as a distance field or as plain pixels.
    FontKind kind = FontKind::Msdf;
    /// The font-wide metrics.
    FontMetrics metrics{};
    /// Sorted by code point (sort() puts them in order).
    std::vector<GlyphMetrics> glyphs;
    /// Sorted by (first, second).
    std::vector<KerningPair> kerning;
    /// The atlas: width × height RGBA8 texels, top row first.
    UVec2 atlasSize{0U};
    /// The atlas pixels.
    std::vector<std::byte> atlasPixels;

    /// The glyph of `codepoint`, or nullptr. Glyphs must be sorted.
    [[nodiscard]] const GlyphMetrics* find(u32 codepoint) const noexcept;
    /// The kerning between `first` and `second`, 0 if none.
    [[nodiscard]] f32 kerningBetween(u32 first, u32 second) const noexcept;
    /// What a code point without a glyph is drawn as: U+FFFD, else '?', else nullptr (nothing is drawn).
    [[nodiscard]] const GlyphMetrics* fallback() const noexcept;
    /// Sorts the glyphs and the kerning pairs.
    void sort();

    /// The .tfont bytes of this font.
    [[nodiscard]] std::vector<std::byte> write() const;
    /// Reads a .tfont file. InvalidData if it is truncated, not a .tfont or of another version.
    [[nodiscard]] static Result<FontData> read(std::span<const std::byte> bytes);

    /// The .tfont format version write() produces and read() accepts.
    static constexpr u32 kFormatVersion = 1;
};

} // namespace teserra::renderer

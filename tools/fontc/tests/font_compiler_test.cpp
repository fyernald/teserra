// The font compiler (#380): metrics, glyphs, kerning and the MSDF atlas of a real font, ranges, and errors.

#include "font_compiler.hpp"

#include <teserra/renderer/text_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <vector>

using namespace teserra;
using namespace teserra::fontc;

namespace {

std::vector<std::byte> readFont() {
    std::ifstream file(TESERRA_TEST_FONT, std::ios::binary);
    const std::vector<char> chars((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return {reinterpret_cast<const std::byte*>(chars.data()),
            reinterpret_cast<const std::byte*>(chars.data()) + chars.size()};
}

// The atlas texel at (x, y), channel c.
u8 texel(const renderer::FontData& font, u32 x, u32 y, u32 c) {
    return std::to_integer<u8>(font.atlasPixels[(((usize{y} * font.atlasSize.x) + x) * 4) + c]);
}

} // namespace

TEST_CASE("compileFont: ASCII glyphs with em metrics and an MSDF atlas", "[fontc]") {
    const std::vector<std::byte> ttf = readFont();
    REQUIRE(!ttf.empty());
    const Result<renderer::FontData> compiled = compileFont(ttf, {.ranges = {{0x20, 0x7E}}});
    REQUIRE(compiled.has_value());
    const renderer::FontData& font = *compiled;

    CHECK(font.kind == renderer::FontKind::Msdf);
    CHECK(font.glyphs.size() == 95);
    CHECK(font.metrics.ascender > 0.6F);
    CHECK(font.metrics.ascender < 1.2F);
    CHECK(font.metrics.descender < 0.0F);
    CHECK(font.metrics.lineHeight >= font.metrics.ascender - font.metrics.descender);
    CHECK(font.metrics.atlasPixelsPerEm == 32.0F);

    const renderer::GlyphMetrics& space = *font.find(' ');
    CHECK(space.isEmpty());
    CHECK(space.advance > 0.0F);
    const renderer::GlyphMetrics& h = *font.find('H');
    CHECK_FALSE(h.isEmpty());
    CHECK(h.advance > 0.4F);
    // 'H' sits on the baseline: its quad (with the distance range around it) reaches a little below 0 and up
    // to about the cap height.
    CHECK(h.planeMin.y < 0.0F);
    CHECK(h.planeMin.y > -0.2F);
    CHECK(h.planeMax.y > 0.6F);
    CHECK(h.uv.min.x < h.uv.max.x);
    CHECK(h.uv.min.y < h.uv.max.y); // top-left origin

    // The quad's aspect matches its texels: the atlas holds it at 32 px per em.
    const f32 texelsWide = (h.uv.max.x - h.uv.min.x) * static_cast<f32>(font.atlasSize.x);
    const f32 emsWide = h.planeMax.x - h.planeMin.x;
    CHECK(texelsWide / emsWide > 31.0F);
    CHECK(texelsWide / emsWide < 33.0F);

    // A point on the H's left stem is inside the glyph (the median of the channels above 0.5); the gutter at
    // the atlas's corner is empty.
    const f32 stemU = h.uv.min.x + ((h.uv.max.x - h.uv.min.x) * 0.25F);
    const auto x = static_cast<u32>(stemU * static_cast<f32>(font.atlasSize.x));
    const auto y = static_cast<u32>((h.uv.min.y + h.uv.max.y) * 0.5F * static_cast<f32>(font.atlasSize.y));
    std::array<u8, 3> channels{texel(font, x, y, 0), texel(font, x, y, 1), texel(font, x, y, 2)};
    std::ranges::sort(channels);
    CHECK(channels[1] > 127);
    CHECK(texel(font, 0, 0, 3) == 0);
    CHECK(font.atlasPixels.size() == usize{font.atlasSize.x} * font.atlasSize.y * 4);
}

TEST_CASE("compileFont: kerning pairs and the default ranges", "[fontc]") {
    const Result<renderer::FontData> font = compileFont(readFont());
    REQUIRE(font.has_value());
    CHECK(font->find(0xE9) != nullptr); // e with acute, from Latin-1
    CHECK(font->find(0x263A) == nullptr);
    CHECK_FALSE(font->kerning.empty());
    // Lays out with the layout of #379.
    renderer::TextLayout layout;
    renderer::layoutText(*font, "Hello, World!", {.size = 1.0F}, layout);
    CHECK(layout.glyphs.size() == 12); // no quad for the space
    CHECK(layout.size.x > 4.0F);
}

TEST_CASE("compileFont: errors", "[fontc]") {
    const std::vector<std::byte> garbage(64, std::byte{7});
    CHECK(compileFont(garbage).error().code == ErrorCode::InvalidData);
    CHECK(compileFont({}).error().code == ErrorCode::InvalidData);
    CHECK(compileFont(readFont(), {.pixelsPerEm = 1.0F}).error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("parseRanges: decimal, hex, single values", "[fontc]") {
    const Result<std::vector<CodepointRange>> ranges = parseRanges("32-126, 0xA0-0xFF,0xFFFD");
    REQUIRE(ranges.has_value());
    CHECK(*ranges == std::vector<CodepointRange>{{32, 126}, {0xA0, 0xFF}, {0xFFFD, 0xFFFD}});
    CHECK_FALSE(parseRanges("").has_value());
    CHECK_FALSE(parseRanges("126-32").has_value());
    CHECK_FALSE(parseRanges("abc").has_value());
    CHECK_FALSE(parseRanges("0x110000").has_value());
}

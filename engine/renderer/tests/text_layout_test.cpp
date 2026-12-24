// Font data and text layout (#379): the .tfont format round trip and its errors, glyph lookup, kerning,
// UTF-8, line breaks, word wrap, alignment, fallback glyphs and memory reuse, with a hand-made monospaced
// font.

#include <teserra/renderer/text_layout.hpp>

#include <teserra/renderer/font_data.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;
using Catch::Approx;

namespace {

// Every glyph is 0.5 em wide with a 0.6 em advance, from the baseline to 0.7 em; ascender 0.8, line
// height 1.25. "AV" kerns by -0.1 em. A space advances 0.3 em and has no quad.
FontData
monoFont(std::string_view characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789?") {
    FontData font;
    font.metrics = {.ascender = 0.8F, .descender = -0.2F, .lineHeight = 1.25F};
    f32 u = 0.0F;
    for (const char c : characters) {
        font.glyphs.push_back({.codepoint = static_cast<u8>(c),
                               .advance = 0.6F,
                               .planeMin = {0.05F, 0.0F},
                               .planeMax = {0.55F, 0.7F},
                               .uv = {.min = {u, 0.0F}, .max = {u + 0.01F, 1.0F}}});
        u += 0.01F;
    }
    font.glyphs.push_back({.codepoint = ' ', .advance = 0.3F});
    font.kerning.push_back({.first = 'A', .second = 'V', .advance = -0.1F});
    font.sort();
    return font;
}

TextLayout layout(const FontData& font, std::string_view text, const TextLayoutOptions& options = {}) {
    TextLayout result;
    layoutText(font, text, options, result);
    return result;
}

} // namespace

TEST_CASE("FontData: find, kerning and fallback", "[renderer][text]") {
    const FontData font = monoFont();
    REQUIRE(font.find('A') != nullptr);
    CHECK(font.find('A')->advance == 0.6F);
    CHECK(font.find(0x263A) == nullptr);
    CHECK(font.kerningBetween('A', 'V') == -0.1F);
    CHECK(font.kerningBetween('V', 'A') == 0.0F);
    REQUIRE(font.fallback() != nullptr);
    CHECK(font.fallback()->codepoint == '?');
    CHECK(font.find(' ')->isEmpty());
}

TEST_CASE("FontData: .tfont round trip", "[renderer][text]") {
    FontData font = monoFont("AB");
    font.kind = FontKind::Bitmap;
    font.metrics.distanceRange = 3.0F;
    font.atlasSize = {2, 1};
    font.atlasPixels = std::vector<std::byte>(8, std::byte{0x7F});

    const std::vector<std::byte> bytes = font.write();
    const Result<FontData> read = FontData::read(bytes);
    REQUIRE(read.has_value());
    CHECK(read->kind == FontKind::Bitmap);
    CHECK(read->metrics.lineHeight == 1.25F);
    CHECK(read->metrics.distanceRange == 3.0F);
    REQUIRE(read->glyphs.size() == 3);
    CHECK(read->find('B')->uv == font.find('B')->uv);
    CHECK(read->kerningBetween('A', 'V') == -0.1F);
    CHECK(read->atlasSize == UVec2{2, 1});
    CHECK(read->atlasPixels == font.atlasPixels);
}

TEST_CASE("FontData: truncated or foreign files are InvalidData", "[renderer][text]") {
    std::vector<std::byte> bytes = monoFont("A").write();
    CHECK(FontData::read(std::span(bytes).first(10)).error().code == ErrorCode::InvalidData);
    CHECK(FontData::read(std::span(bytes).first(bytes.size() - 1)).error().code == ErrorCode::InvalidData);
    bytes[0] = std::byte{'X'};
    CHECK(FontData::read(bytes).error().code == ErrorCode::InvalidData);
    bytes[0] = std::byte{'T'};
    bytes[4] = std::byte{99}; // version
    CHECK(FontData::read(bytes).error().message.find("version 99") != std::string::npos);
}

TEST_CASE("decodeUtf8: code points, and U+FFFD for invalid bytes", "[renderer][text]") {
    const std::string_view text = "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\xFF\xC3";
    usize offset = 0;
    std::vector<u32> codepoints;
    while (offset < text.size()) {
        codepoints.push_back(decodeUtf8(text, offset));
    }
    CHECK(codepoints == std::vector<u32>{'A', 0xE9, 0x20AC, 0x1F600, 0xFFFD, 0xFFFD});
    usize overlong = 0;
    CHECK(decodeUtf8("\xC0\xAF", overlong) == 0xFFFD); // an overlong '/'
}

TEST_CASE("layoutText: pen advance, kerning and the first baseline", "[renderer][text]") {
    const FontData font = monoFont();
    const TextLayout text = layout(font, "AVA", {.size = 2.0F});
    REQUIRE(text.glyphs.size() == 3);
    CHECK(text.lineCount == 1);
    // A at 0, V at 1.2 - 0.2 (kerning), A at 1.0 + 1.2.
    CHECK(text.glyphs[0].min.x == Approx(0.1F));
    CHECK(text.glyphs[1].min.x == Approx(1.0F + 0.1F));
    CHECK(text.glyphs[2].min.x == Approx(2.2F + 0.1F));
    // The block's top is y = 0; the baseline is the ascender below it.
    CHECK(text.glyphs[0].min.y == Approx(-1.6F));
    CHECK(text.glyphs[0].max.y == Approx(-1.6F + 1.4F));
    CHECK(text.size.x == Approx(3.4F));
    CHECK(text.size.y == Approx(2.5F));
    CHECK(text.glyphs[0].uv == font.find('A')->uv);
}

TEST_CASE("layoutText: spaces, newlines and empty lines", "[renderer][text]") {
    const FontData font = monoFont();
    const TextLayout text = layout(font, "A B\n\nC");
    REQUIRE(text.glyphs.size() == 3); // no quad for the space
    CHECK(text.lineCount == 3);
    CHECK(text.glyphs[1].min.x == Approx(0.6F + 0.3F + 0.05F));
    CHECK(text.glyphs[2].line == 2);
    CHECK(text.glyphs[2].min.y == Approx(-0.8F - 2.5F));
    CHECK(text.size.y == Approx(3.75F));
    CHECK(layout(font, "").lineCount == 0);
}

TEST_CASE("layoutText: alignment in the widest line", "[renderer][text]") {
    const FontData font = monoFont();
    const TextLayout center = layout(font, "AAAA\nAA", {.align = TextAlign::Center});
    REQUIRE(center.glyphs.size() == 6);
    CHECK(center.size.x == Approx(2.4F));
    CHECK(center.glyphs[4].min.x == Approx(0.6F + 0.05F)); // (2.4 - 1.2) / 2
    const TextLayout right = layout(font, "AAAA\nAA", {.align = TextAlign::Right});
    CHECK(right.glyphs[4].min.x == Approx(1.2F + 0.05F));
}

TEST_CASE("layoutText: word wrap at spaces, and inside words longer than a line", "[renderer][text]") {
    const FontData font = monoFont();
    // "AB CD EF" with a width of 3.0: "AB CD" is 0.6 * 4 + 0.3 = 2.7 wide; "EF" moves to the next line.
    const TextLayout wrapped = layout(font, "AB CD EF", {.wrapWidth = 3.0F});
    CHECK(wrapped.lineCount == 2);
    REQUIRE(wrapped.glyphs.size() == 6);
    CHECK(wrapped.glyphs[4].line == 1);
    CHECK(wrapped.glyphs[4].min.x == Approx(0.05F));
    CHECK(wrapped.size.x == Approx(3.0F));
    CHECK(wrapped.lineWidths[0] == Approx(2.7F)); // the trailing space does not count

    const TextLayout broken = layout(font, "ABCDEFGH", {.wrapWidth = 2.0F}); // 3 glyphs per line
    CHECK(broken.lineCount == 3);
    CHECK(broken.glyphs[3].line == 1);
    CHECK(broken.glyphs[3].min.x == Approx(0.05F));
}

TEST_CASE("layoutText: missing glyphs use the fallback", "[renderer][text]") {
    const FontData font = monoFont();
    const TextLayout text = layout(font, "A\xE2\x98\xBA"
                                         "B"); // A ☺ B
    REQUIRE(text.glyphs.size() == 3);
    CHECK(text.glyphs[1].uv == font.find('?')->uv);
    const FontData noFallback = monoFont("AB");
    CHECK(layout(noFallback, "A\xE2\x98\xBA"
                             "B")
              .glyphs.size() == 2);
}

TEST_CASE("layoutText: reusing a layout allocates nothing", "[renderer][text][allocation]") {
    const FontData font = monoFont();
    TextLayout text;
    layoutText(font, "Score: 1200\nLives: 3", {.align = TextAlign::Center, .wrapWidth = 4.0F}, text);
    const test::AllocationCounter counter;
    layoutText(font, "Score: 1300\nLives: 2", {.align = TextAlign::Center, .wrapWidth = 4.0F}, text);
    CHECK(counter.count() == 0);
    CHECK(measureText(font, "AB", {}).x == Approx(1.2F));
}

namespace {

// A square font: every glyph of `characters` (code points) is one em wide and tall, advance 1.1, ascender
// 0.9, line height 1.5. Latin and CJK fonts of a chain differ in the characters they cover.
FontData squareFont(std::span<const u32> characters, f32 lineHeight = 1.5F) {
    FontData font;
    font.metrics = {.ascender = 0.9F, .descender = -0.3F, .lineHeight = lineHeight};
    f32 u = 0.0F;
    for (const u32 codepoint : characters) {
        font.glyphs.push_back({.codepoint = codepoint,
                               .advance = 1.1F,
                               .planeMin = {0.05F, -0.1F},
                               .planeMax = {1.05F, 0.9F},
                               .uv = {.min = {u, 0.0F}, .max = {u + 0.01F, 1.0F}}});
        u += 0.01F;
    }
    font.sort();
    return font;
}

constexpr u32 kPoint = 0x70B9; // 点
constexpr u32 kCount = 0x6570; // 数
constexpr u32 kSmile = 0x263A; // ☺

} // namespace

TEST_CASE("layoutText: a font chain draws each character with the first font that has it",
          "[renderer][text]") {
    const FontData latin = monoFont();
    constexpr std::array<u32, 2> kCjk{kPoint, kCount};
    const FontData cjk = squareFont(kCjk);
    const std::array<const FontData*, 2> chain{&latin, &cjk};

    TextLayout text;
    layoutText(chain, "AB\xE7\x82\xB9\xE6\x95\xB0", {.size = 2.0F}, text); // A B 点 数
    REQUIRE(text.glyphs.size() == 4);
    CHECK(text.glyphs[0].font == 0);
    CHECK(text.glyphs[1].font == 0);
    CHECK(text.glyphs[2].font == 1);
    CHECK(text.glyphs[3].font == 1);
    CHECK(text.glyphs[2].uv == cjk.find(kPoint)->uv);
    CHECK(text.missing.empty());
    // The pen moves by each glyph's own advance, in the units of `size`: 2 * 0.6 twice, then 2 * 1.1.
    CHECK(text.glyphs[2].min.x == Approx(2.4F + 0.1F));
    CHECK(text.glyphs[2].max.x - text.glyphs[2].min.x == Approx(2.0F));
    CHECK(text.glyphs[3].min.x == Approx(2.4F + 2.2F + 0.1F));
    CHECK(text.size.x == Approx(2.4F + 4.4F));
    // The first font sets the lines: its ascender, and its line height for the next line.
    CHECK(text.glyphs[2].max.y == Approx(-0.8F * 2.0F + 0.9F * 2.0F));
    CHECK(measureText(chain, "AB\xE7\x82\xB9", {.size = 2.0F}).x == Approx(2.4F + 2.2F));
}

TEST_CASE("layoutText: kerning applies inside one font of a chain, not between two", "[renderer][text]") {
    const FontData latin = monoFont();
    constexpr std::array<u32, 2> kCjk{'V', kPoint};
    FontData other = squareFont(kCjk);
    other.kerning.push_back({.first = 'A', .second = 'V', .advance = -0.5F});
    const std::array<const FontData*, 2> chain{&latin, &other};
    TextLayout text;
    // 'V' is in the Latin font, so "AV" kerns by its -0.1 em and the other font's pair is not used.
    layoutText(chain, "AV", {}, text);
    REQUIRE(text.glyphs.size() == 2);
    CHECK(text.glyphs[1].min.x == Approx(0.6F - 0.1F + 0.05F));
    // 'A' from the Latin font and a glyph of the second font: no kerning between them.
    const FontData onlyA = monoFont("A");
    const std::array<const FontData*, 2> split{&onlyA, &other};
    layoutText(split, "AV", {}, text);
    REQUIRE(text.glyphs.size() == 2);
    CHECK(text.glyphs[0].font == 0);
    CHECK(text.glyphs[1].font == 1);
    CHECK(text.glyphs[1].min.x == Approx(0.6F + 0.05F));
}

TEST_CASE("layoutText: a character no font has is listed once and drawn with a fallback glyph",
          "[renderer][text]") {
    const FontData latin = monoFont();
    constexpr std::array<u32, 1> kCjk{kPoint};
    const FontData cjk = squareFont(kCjk);
    const std::array<const FontData*, 2> chain{&latin, &cjk};
    TextLayout text;
    layoutText(chain,
               "A\xE2\x98\xBA\xE2\x98\xBA\xE2\x98\xBA"
               "B",
               {}, text); // A ☺ ☺ ☺ B
    REQUIRE(text.glyphs.size() == 5);
    CHECK(text.missing == std::vector<u32>{kSmile});
    CHECK(text.glyphs[1].font == 0);
    CHECK(text.glyphs[1].uv == latin.find('?')->uv);
    // The list is for this layout only.
    layoutText(chain, "AB", {}, text);
    CHECK(text.missing.empty());
    // Without a '?' in the first font the second one's fallback glyph is used.
    const FontData noFallback = monoFont("AB");
    constexpr std::array<u32, 2> kQuestion{'?', kPoint};
    const FontData withQuestion = squareFont(kQuestion);
    const std::array<const FontData*, 2> second{&noFallback, &withQuestion};
    layoutText(second, "A\xE2\x98\xBA", {}, text);
    REQUIRE(text.glyphs.size() == 2);
    CHECK(text.glyphs[1].font == 1);
}

TEST_CASE("layoutText: a chain skips null fonts, and an empty chain lays out nothing", "[renderer][text]") {
    const FontData latin = monoFont();
    const std::array<const FontData*, 2> withNull{nullptr, &latin};
    TextLayout text;
    layoutText(withNull, "AB", {}, text);
    REQUIRE(text.glyphs.size() == 2);
    CHECK(text.glyphs[0].font == 1);
    layoutText(std::span<const FontData* const>{}, "AB", {}, text);
    CHECK(text.glyphs.empty());
    CHECK(text.lineCount == 0);
}

TEST_CASE("layoutText: a font chain reuses the layout's memory", "[renderer][text][allocation]") {
    const FontData latin = monoFont();
    constexpr std::array<u32, 2> kCjk{kPoint, kCount};
    const FontData cjk = squareFont(kCjk);
    const std::array<const FontData*, 2> chain{&latin, &cjk};
    TextLayout text;
    layoutText(chain, "Score \xE7\x82\xB9\xE6\x95\xB0 \xE2\x98\xBA\nLives", {.wrapWidth = 4.0F}, text);
    const test::AllocationCounter counter;
    layoutText(chain, "Score \xE7\x82\xB9\xE6\x95\xB0 \xE2\x98\xBA\nLives", {.wrapWidth = 4.0F}, text);
    CHECK(counter.count() == 0);
}

TEST_CASE("layoutText: runs of size 1 change nothing", "[renderer][text]") {
    const FontData font = monoFont();
    const std::array<const FontData*, 1> chain{&font};
    const TextLayoutOptions options{
        .size = 0.37F, .align = TextAlign::Center, .wrapWidth = 2.1F, .lineSpacing = 1.1F};
    constexpr std::string_view kText = "AV long enough\n\nto wrap AV twice";
    const std::array<TextRun, 2> runs{{{.begin = 1, .end = 6}, {.begin = 9, .end = 20}}};
    TextLayout plain;
    TextLayout split;
    layoutText(chain, kText, options, plain);
    layoutText(chain, kText, options, runs, split);
    CHECK(split.size == plain.size);
    CHECK(split.lineCount == plain.lineCount);
    REQUIRE(split.glyphs.size() == plain.glyphs.size());
    for (usize i = 0; i < plain.glyphs.size(); ++i) {
        CAPTURE(i);
        CHECK(split.glyphs[i].min == plain.glyphs[i].min);
        CHECK(split.glyphs[i].max == plain.glyphs[i].max);
    }
}

TEST_CASE("layoutText: a run's size scales its glyphs on the line's one baseline", "[renderer][text]") {
    const FontData font = monoFont();
    const std::array<const FontData*, 1> chain{&font};
    const std::array<TextRun, 1> runs{{{.begin = 1, .end = 2, .size = 2.0F}}};
    TextLayout text;
    layoutText(chain, "ABC\nD", {}, runs, text);
    REQUIRE(text.glyphs.size() == 4);
    CHECK(text.glyphs[1].min.x == Approx(0.6F + 0.1F));
    CHECK(text.glyphs[1].max.y - text.glyphs[1].min.y == Approx(1.4F));
    CHECK(text.glyphs[2].min.x == Approx(0.6F + 1.2F + 0.05F));
    // The large glyph sets the line: its ascender above the baseline, its height to the next line.
    CHECK(text.glyphs[0].min.y == Approx(-1.6F));
    CHECK(text.glyphs[1].min.y == Approx(-1.6F));
    CHECK(text.glyphs[3].min.y == Approx(-2.5F - 0.8F));
    CHECK(text.size.x == Approx(2.4F));
    CHECK(text.size.y == Approx(2.5F + 1.25F));
    CHECK(measureText(chain, "ABC\nD", {}, runs) == text.size);
}

TEST_CASE("layoutText: a line is as tall as the runs that end up on it", "[renderer][text]") {
    const FontData font = monoFont();
    const std::array<const FontData*, 1> chain{&font};
    const auto height = [&](std::string_view text, const TextRun& run, f32 wrap = 0.0F) {
        return measureText(chain, text, {.wrapWidth = wrap}, std::span{&run, 1}).y;
    };
    // "CD" is large and wraps to the second line, so the first keeps its height.
    CHECK(height("AB CD", {.begin = 3, .end = 5, .size = 2.0F}, 3.0F) == Approx(1.25F + 2.5F));
    // The first word is large, and the second one on the next line is not.
    CHECK(height("AB CD", {.begin = 0, .end = 2, .size = 2.0F}, 3.0F) == Approx(2.5F + 1.25F));
    // A large word that breaks inside: both of its lines are large.
    CHECK(height("ABCD", {.begin = 0, .end = 4, .size = 2.0F}, 3.0F) == Approx(5.0F));
    // A small run alone makes a small line, and an empty line has the size of its line break.
    CHECK(height("AB", {.begin = 0, .end = 2, .size = 0.5F}) == Approx(0.625F));
    CHECK(height("A\n\nB", {.begin = 2, .end = 3, .size = 2.0F}) == Approx(1.25F + 2.5F + 1.25F));
}

TEST_CASE("layoutText: a run's font is tried first, and kerning needs one font and size",
          "[renderer][text]") {
    const FontData regular = monoFont();
    FontData bold = monoFont("AV");
    for (GlyphMetrics& glyph : bold.glyphs) {
        glyph.advance = 0.8F;
    }
    const std::array<const FontData*, 2> chain{&regular, &bold};
    TextLayout text;
    const std::array<TextRun, 1> boldRun{{{.begin = 1, .end = 4, .font = 1}}};
    layoutText(chain, "AAVB", {}, boldRun, text);
    REQUIRE(text.glyphs.size() == 4);
    CHECK(text.glyphs[0].font == 0);
    CHECK(text.glyphs[1].font == 1);
    CHECK(text.glyphs[2].font == 1);
    CHECK(text.glyphs[3].font == 0); // the bold font has no B
    CHECK(text.missing.empty());
    CHECK(text.glyphs[2].min.x == Approx(0.6F + 0.8F - 0.1F + 0.05F));

    // "AV" kerns inside a run and not across its edge, whether the font or the size changes there.
    const auto second = [&](const TextRun& run) {
        layoutText(chain, "AV", {}, std::span{&run, 1}, text);
        return text.glyphs.at(1).min.x;
    };
    CHECK(second({.begin = 0, .end = 2}) == Approx(0.5F + 0.05F));
    CHECK(second({.begin = 1, .end = 2, .font = 1}) == Approx(0.6F + 0.05F));
    CHECK(second({.begin = 1, .end = 2, .size = 2.0F}) == Approx(0.6F + 0.1F));
    // An index past the list is the chain's own order.
    CHECK(second({.begin = 0, .end = 2, .font = 9}) == Approx(0.5F + 0.05F));
}

TEST_CASE("layoutText: a box in the line has the place and the advance it asks for", "[renderer][text]") {
    const FontData font = monoFont();
    const std::array<const FontData*, 1> chain{&font};
    // The character of a box needs no glyph in the font.
    constexpr std::string_view kBox = "\xEF\xBF\xBC";
    const std::string text = "A" + std::string(kBox) + "B";
    TextRun box{.begin = 1, .end = 4, .box = {1.5F, 2.0F}, .boxBottom = -0.25F};
    TextLayout layout;
    layoutText(chain, text, {}, std::span(&box, 1), layout);
    REQUIRE(layout.glyphs.size() == 3);
    CHECK(layout.missing.empty());
    const f32 baseline = layout.glyphs[0].min.y;
    CHECK(layout.glyphs[1].min.x == Approx(0.6F));
    CHECK(layout.glyphs[1].max.x == Approx(2.1F));
    CHECK(layout.glyphs[1].min.y == Approx(baseline - 0.25F));
    CHECK(layout.glyphs[1].max.y == Approx(baseline + 1.75F));
    CHECK(layout.glyphs[1].source == 1);
    CHECK(layout.glyphs[2].min.x == Approx(2.1F + 0.05F));
    CHECK(layout.size.x == Approx(2.7F));

    // The size of its run counts, and a box that does not fit wraps like a word.
    box.size = 2.0F;
    layoutText(chain, text, {}, std::span(&box, 1), layout);
    CHECK(layout.glyphs[1].max.x - layout.glyphs[1].min.x == Approx(3.0F));
    box = {.begin = 2, .end = 5, .box = {1.5F, 1.0F}};
    layoutText(chain, "A " + std::string(kBox), {.wrapWidth = 2.0F}, std::span(&box, 1), layout);
    REQUIRE(layout.glyphs.size() == 2);
    CHECK(layout.glyphs[1].line == 1);
    CHECK(layout.glyphs[1].min.x == Approx(0.0F));
}

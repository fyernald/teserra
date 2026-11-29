// Bitmap fonts (#382): BMFont text parsing into em metrics, the page file, errors, and loading a .fnt with
// its page through the asset registry as a nearest-sampled Font; also .tfont files through FontLoader.

#include <teserra/renderer/bitmap_font.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::renderer;
using Catch::Approx;

namespace {

// An 8 px font on a 32x16 page: 'A' 5x7 at (0, 0), 'B' at (6, 0), a space; "AB" kerns by -1 px.
constexpr std::string_view kFnt =
    R"(info face="Tiny" size=8 bold=0 italic=0 charset="" unicode=1 padding=0,0,0,0
common lineHeight=10 base=8 scaleW=32 scaleH=16 pages=1 packed=0
page id=0 file="tiny_0.png"
chars count=3
char id=65 x=0 y=0 width=5 height=7 xoffset=0 yoffset=1 xadvance=6 page=0 chnl=15
char id=66 x=6 y=0 width=5 height=7 xoffset=0 yoffset=1 xadvance=6 page=0 chnl=15
char id=32 x=0 y=0 width=0 height=0 xoffset=0 yoffset=0 xadvance=3 page=0 chnl=15
kernings count=1
kerning first=65 second=66 amount=-1
)";

assets::ImageData page(u32 width = 32, u32 height = 16) {
    return {.width = width, .height = height, .pixels = std::vector<std::byte>(usize{width} * height * 4)};
}

} // namespace

TEST_CASE("parseBmFont: metrics, glyphs and kerning in ems of info size", "[renderer][text][bitmap]") {
    const Result<FontData> font = parseBmFont(kFnt, page());
    REQUIRE(font.has_value());
    CHECK(font->kind == FontKind::Bitmap);
    CHECK(font->metrics.ascender == Approx(1.0F));    // base 8 of 8
    CHECK(font->metrics.descender == Approx(-0.25F)); // 10 - 8 below
    CHECK(font->metrics.lineHeight == Approx(1.25F));
    CHECK(font->metrics.atlasPixelsPerEm == 8.0F);
    const GlyphMetrics& a = *font->find('A');
    CHECK(a.advance == Approx(0.75F));
    CHECK(a.planeMin.x == Approx(0.0F));
    CHECK(a.planeMax.x == Approx(5.0F / 8.0F));
    CHECK(a.planeMax.y ==
          Approx(7.0F / 8.0F)); // yoffset 1 below the line top, base 8: top 7 px above baseline
    CHECK(a.planeMin.y == Approx(0.0F));
    CHECK(a.uv.min.x == Approx(0.0F));
    CHECK(a.uv.max.x == Approx(5.0F / 32.0F));
    CHECK(a.uv.max.y == Approx(7.0F / 16.0F));
    CHECK(font->find(' ')->isEmpty());
    CHECK(font->kerningBetween('A', 'B') == Approx(-0.125F));
    CHECK(font->atlasSize == UVec2{32, 16});
}

TEST_CASE("parseBmFont: the page file, and errors", "[renderer][text][bitmap]") {
    CHECK(*bmFontPageFile(kFnt) == "tiny_0.png");
    CHECK_FALSE(bmFontPageFile("info size=8\n").has_value());
    CHECK(parseBmFont(kFnt, page(16, 16)).error().code == ErrorCode::InvalidData); // wrong page size
    CHECK(
        parseBmFont("info size=8\ncommon lineHeight=10 base=8 scaleW=32 scaleH=16\n", page()).error().code ==
        ErrorCode::InvalidData); // no chars
    CHECK(parseBmFont("info size=8\ncommon lineHeight=10 base=8 scaleW=32 scaleH=16 pages=2\n"
                      "char id=65 x=0 y=0 width=5 height=7 xoffset=0 yoffset=1 xadvance=6\n",
                      page())
              .error()
              .message.find("2 pages") != std::string::npos);
    CHECK_FALSE(
        parseBmFont("info size=8\ncommon lineHeight=10 base=8 scaleW=32 scaleH=16\nchar id=65 x=zz\n", page())
            .has_value());
}

TEST_CASE("Font assets: a .fnt with its page, and a .tfont, through the registry",
          "[renderer][text][bitmap]") {
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    const std::vector<u8> texels(usize{32} * 16 * 4, 200);
    files.addFile("/game/assets/fonts/tiny_0.png", test::writePng(32, 16, test::PngColor::Rgba, texels));
    files.addTextFile("/game/assets/fonts/tiny.fnt", kFnt);
    FontData msdf = *parseBmFont(kFnt, page());
    msdf.kind = FontKind::Msdf;
    const std::vector<std::byte> tfont = msdf.write();
    files.addFile("/game/assets/fonts/tiny.tfont", tfont);

    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    REQUIRE(registerAssetLoaders(registry, *device));
    {
        const assets::Asset<Font> bitmap = registry.load<Font>("assets://fonts/tiny.fnt");
        REQUIRE(bitmap.isLoaded());
        CHECK(bitmap.get().kind() == FontKind::Bitmap);
        CHECK(bitmap.get().atlas().get().format() == rhi::Format::Rgba8Srgb); // glyph colors
        CHECK(bitmap.get().material().material().name() == "Text (bitmap)");
        const assets::Asset<Font> vector = registry.load<Font>("assets://fonts/tiny.tfont");
        REQUIRE(vector.isLoaded());
        CHECK(vector.get().material().material().name() == "Text (MSDF)");
        CHECK(registry.load<Font>("assets://fonts/missing.fnt").isLoaded() == false);
    }
    registry.endFrame();
}

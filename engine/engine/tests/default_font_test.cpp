// The default font (#380): embedded in teserra_engine as a .tfont that reads back with ASCII and Latin-1.

#include <teserra/engine/default_font.hpp>

#include <teserra/renderer/font_data.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace teserra;

TEST_CASE("defaultFontBytes: an MSDF .tfont with ASCII and Latin-1", "[engine][text]") {
    const Result<renderer::FontData> font = renderer::FontData::read(engine::defaultFontBytes());
    REQUIRE(font.has_value());
    CHECK(font->kind == renderer::FontKind::Msdf);
    CHECK(font->find('A') != nullptr);
    CHECK(font->find(0xE9) != nullptr); // e with acute
    CHECK(font->fallback() != nullptr);
    CHECK(font->atlasSize.x == 1024);
    CHECK(font->metrics.lineHeight > 1.0F);
}

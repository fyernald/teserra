// Text in a scene (#381): a Text becomes one glyph sprite per visible glyph, with its font's atlas and
// material, placed by its transform and pivot, culled by block, and drawn with the DefaultFont when it has no
// font.

#include <teserra/scene/text.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// Glyphs 0.5 em wide (plane 0.05..0.55), 0.7 em tall from the baseline, advance 0.6; ascender 0.8.
renderer::FontData monoFont() {
    renderer::FontData font;
    font.metrics = {.ascender = 0.8F, .descender = -0.2F, .lineHeight = 1.25F};
    f32 u = 0.0F;
    for (const char c : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ?")) {
        font.glyphs.push_back({.codepoint = static_cast<u8>(c),
                               .advance = 0.6F,
                               .planeMin = {0.05F, 0.0F},
                               .planeMax = {0.55F, 0.7F},
                               .uv = {.min = {u, 0.0F}, .max = {u + 0.03F, 1.0F}}});
        u += 0.03F;
    }
    font.glyphs.push_back({.codepoint = ' ', .advance = 0.3F});
    font.atlasSize = {4, 4};
    font.atlasPixels = std::vector<std::byte>(64, std::byte{255});
    font.sort();
    return font;
}

struct Fixture {
    Fixture() {
        font = registry.load<renderer::Font>("test://mono.tfont", [&] {
            return renderer::Font::create(registry, *device, monoFont(), "test://mono.tfont");
        });
        const ecs::Entity camera = level.spawn();
        level.add<Transform>(camera);
        level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
    }

    RenderExtraction& extract() {
        RenderExtraction& extraction = level.world().resource<RenderExtraction>();
        extraction.targetSize = {200U, 100U}; // x in [-10, 10], y in [-5, 5]
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        return extraction;
    }

    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    assets::Asset<renderer::Font> font;
    Scene level{"level"};
};

} // namespace

TEST_CASE("Font: creates its atlas and material on the device", "[scene][text]") {
    Fixture fixture;
    REQUIRE(fixture.font.isLoaded());
    const renderer::Font& font = fixture.font.get();
    CHECK(font.kind() == renderer::FontKind::Msdf);
    CHECK(font.data().atlasPixels.empty()); // uploaded, not kept
    REQUIRE(font.atlas().isLoaded());
    CHECK(font.atlas().get().format() == rhi::Format::Rgba8Unorm);
    CHECK(font.material().material().layout().texture("atlas") != nullptr);
    fixture.font.edit().setOutline({.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}, 0.2F);
}

TEST_CASE("Text: one glyph sprite per visible glyph, placed by transform and pivot", "[scene][text]") {
    Fixture fixture;
    const ecs::Entity label = fixture.level.spawn();
    fixture.level.add<Transform>(label, Transform{.position = {1.0F, 2.0F, 0.0F}});
    fixture.level.add<Text>(label, Text{.font = fixture.font,
                                        .text = "AB C",
                                        .size = 2.0F,
                                        .color = {.r = 1.0F, .g = 0.5F, .b = 0.0F, .a = 1.0F},
                                        .layer = 7,
                                        .sortDepth = 3.0F});
    const RenderExtraction& extraction = fixture.extract();

    REQUIRE(extraction.packet.sprites.size() == 3); // no sprite for the space
    const renderer::SpriteDrawItem& a = extraction.packet.sprites[0];
    // Pivot {0, 0}: the block's top-left corner at the transform, the first baseline 0.8 * 2 below it.
    CHECK(a.world[3].x == Approx(1.0F + 0.1F));
    CHECK(a.world[3].y == Approx(2.0F - 1.6F));
    CHECK(a.size.x == Approx(1.0F));
    CHECK(a.size.y == Approx(1.4F));
    CHECK(a.pivot == Vec2{0.0F, 1.0F});
    CHECK(a.uv == fixture.font.get().data().find('A')->uv);
    CHECK(a.texture == fixture.font.get().atlas().get().handle());
    CHECK(a.material == &fixture.font.get().material());
    CHECK(a.tint.g == 0.5F);
    CHECK(a.layer == 7);
    CHECK(a.sortDepth == 3.0F);
}

TEST_CASE("Text: a centered pivot centers the block", "[scene][text]") {
    Fixture fixture;
    const ecs::Entity label = fixture.level.spawn();
    fixture.level.add<Transform>(label);
    fixture.level.add<Text>(label, Text{.font = fixture.font, .text = "AA", .pivot = {0.5F, 0.5F}});
    const RenderExtraction& extraction = fixture.extract();
    REQUIRE(extraction.packet.sprites.size() == 2);
    // The block is 1.2 x 1.25: its left edge at -0.6, its top at +0.625.
    CHECK(extraction.packet.sprites[0].world[3].x == Approx(-0.6F + 0.05F));
    CHECK(extraction.packet.sprites[0].world[3].y == Approx(0.625F - 0.8F));
}

TEST_CASE("Text: hidden, empty, off-screen and fontless texts draw nothing", "[scene][text]") {
    Fixture fixture;
    const auto add = [&](Vec3 position, Text text) {
        const ecs::Entity entity = fixture.level.spawn();
        fixture.level.add<Transform>(entity, Transform{.position = position});
        fixture.level.add<Text>(entity, std::move(text));
    };
    add({}, Text{.font = fixture.font, .text = "A", .visible = false});
    add({}, Text{.font = fixture.font, .text = ""});
    add({50.0F, 0.0F, 0.0F}, Text{.font = fixture.font, .text = "A"});
    add({}, Text{.text = "A"}); // no font and no DefaultFont
    CHECK(fixture.extract().packet.sprites.empty());

    // With a DefaultFont, the fontless text draws with it.
    fixture.level.world().insertResource<DefaultFont>(DefaultFont{.font = fixture.font});
    CHECK(fixture.extract().packet.sprites.size() == 1);
}

TEST_CASE("Text: steady-state extraction allocates nothing", "[scene][text][allocation]") {
    Fixture fixture;
    for (int i = 0; i < 20; ++i) {
        const ecs::Entity label = fixture.level.spawn();
        fixture.level.add<Transform>(label,
                                     Transform{.position = {-8.0F, 4.0F - static_cast<f32>(i) * 0.4F, 0.0F}});
        fixture.level.add<Text>(label, Text{.font = fixture.font, .text = "SCORE AND LIVES", .size = 0.3F});
    }
    static_cast<void>(fixture.extract());
    static_cast<void>(fixture.extract());
    const test::AllocationCounter counter;
    const RenderExtraction& extraction = fixture.extract();
    CHECK(counter.count() == 0);
    CHECK(extraction.packet.sprites.size() == usize{20} * 13);
}

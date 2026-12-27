// Text in a scene (#381): a Text becomes one glyph sprite per visible glyph, with its font's atlas and
// material, placed by its transform and pivot, culled by block, and drawn with the DefaultFont when it has no
// font.

#include <teserra/scene/text.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>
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

namespace {

// A font of two CJK characters, one em wide and tall, advance 1.1.
renderer::FontData cjkFont() {
    renderer::FontData font;
    font.metrics = {.ascender = 0.9F, .descender = -0.3F, .lineHeight = 1.5F};
    f32 u = 0.0F;
    for (const u32 codepoint : {u32{0x70B9}, u32{0x6570}}) { // 点 数
        font.glyphs.push_back({.codepoint = codepoint,
                               .advance = 1.1F,
                               .planeMin = {0.05F, -0.1F},
                               .planeMax = {1.05F, 0.9F},
                               .uv = {.min = {u, 0.0F}, .max = {u + 0.03F, 1.0F}}});
        u += 0.03F;
    }
    font.atlasSize = {4, 4};
    font.atlasPixels = std::vector<std::byte>(64, std::byte{255});
    font.sort();
    return font;
}

} // namespace

TEST_CASE("Text: a font's fallbacks draw the characters it lacks, with their own atlas", "[scene][text]") {
    Fixture fixture;
    const assets::Asset<renderer::Font> cjk = fixture.registry.load<renderer::Font>("test://cjk.tfont", [&] {
        return renderer::Font::create(fixture.registry, *fixture.device, cjkFont(), "test://cjk.tfont");
    });
    REQUIRE(cjk.isLoaded());
    fixture.font.edit().setFallbacks({cjk});
    CHECK(fixture.font.get().fallbacks().size() == 1);

    const ecs::Entity label = fixture.level.spawn();
    fixture.level.add<Transform>(label);
    fixture.level.add<Text>(label, Text{.font = fixture.font, .text = "A\xE7\x82\xB9\xE6\x95\xB0"});
    const RenderExtraction& extraction = fixture.extract();

    REQUIRE(extraction.packet.sprites.size() == 3);
    const renderer::Font& mono = fixture.font.get();
    CHECK(extraction.packet.sprites[0].texture == mono.atlas().get().handle());
    CHECK(extraction.packet.sprites[0].material == &mono.material());
    CHECK(extraction.packet.sprites[1].texture == cjk.get().atlas().get().handle());
    CHECK(extraction.packet.sprites[1].material == &cjk.get().material());
    CHECK(extraction.packet.sprites[1].uv == cjk.get().data().find(0x70B9)->uv);
    CHECK(extraction.packet.sprites[2].material == &cjk.get().material());
    // The CJK glyphs follow the 'A' at the pen: 0.6 em for 'A', 1.1 em for each CJK character.
    CHECK(extraction.packet.sprites[1].world[3].x - extraction.packet.sprites[0].world[3].x == Approx(0.6F));
    CHECK(extraction.packet.sprites[2].world[3].x - extraction.packet.sprites[1].world[3].x == Approx(1.1F));

    // Without the fallback the same text draws the '?' of the first font for each of them.
    fixture.font.edit().setFallbacks({});
    const RenderExtraction& without = fixture.extract();
    REQUIRE(without.packet.sprites.size() == 3);
    CHECK(without.packet.sprites[1].material == &mono.material());
    CHECK(without.packet.sprites[1].uv == mono.data().find('?')->uv);
}

TEST_CASE("Text: a fallback chain skips fonts that are not ready and does not loop", "[scene][text]") {
    Fixture fixture;
    const assets::Asset<renderer::Font> cjk = fixture.registry.load<renderer::Font>("test://cjk.tfont", [&] {
        return renderer::Font::create(fixture.registry, *fixture.device, cjkFont(), "test://cjk.tfont");
    });
    const assets::Asset<renderer::Font> missing =
        fixture.registry.load<renderer::Font>("test://broken.tfont", [&]() -> Result<renderer::Font> {
            return fail(ErrorCode::InvalidData, Module::Renderer, "broken");
        });
    // The broken font is skipped, the same font twice counts once, and a font listing the first one is not
    // followed back to it.
    cjk.edit().setFallbacks({fixture.font});
    fixture.font.edit().setFallbacks({missing, cjk, cjk});
    std::vector<const renderer::Font*> chain;
    fixture.font.get().collectChain(chain);
    REQUIRE(chain.size() == 2);
    CHECK(chain[0] == &fixture.font.get());
    CHECK(chain[1] == &cjk.get());
    cjk.edit().setFallbacks({});
    fixture.font.edit().setFallbacks({});
}

TEST_CASE("Text: a UI text is laid out inside its UiTextPadding", "[scene][text][ui]") {
    // Where the first glyph of "A" in a field 50 by 20 starts, left and middle, with `padding`.
    const auto glyphAt = [](const UiTextPadding* padding) {
        Fixture fixture;
        fixture.level.world().resource<UiScreen>() = {.outputSize = {200, 100}, .windowSize = {200, 100}};
        const ecs::Entity field = fixture.level.spawn();
        fixture.level.add<UiRect>(field, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {50.0F, 20.0F}));
        fixture.level.add<Text>(
            field, Text{.font = fixture.font, .text = "A", .size = 10.0F, .pivot = {0.0F, 0.5F}});
        if (padding != nullptr) {
            fixture.level.add<UiTextPadding>(field, *padding);
        }
        fixture.level.run(ecs::Phase::PostUpdate);
        const RenderExtraction& extraction = fixture.extract();
        REQUIRE(extraction.packet.uiSprites.size() == 1);
        return Vec2{extraction.packet.uiSprites[0].world[3]};
    };
    const Vec2 flush = glyphAt(nullptr);
    const UiTextPadding inset{.padding = {8.0F, 0.0F, 8.0F, 0.0F}};
    const Vec2 padded = glyphAt(&inset);
    CHECK(padded.x == Approx(flush.x + 8.0F));
    CHECK(padded.y == Approx(flush.y));
    // The bottom and the top move a text that is not in the middle; equal ones leave it there.
    const UiTextPadding lifted{.padding = {0.0F, 6.0F, 0.0F, 2.0F}};
    CHECK(glyphAt(&lifted).y == Approx(flush.y + 2.0F));
}

TEST_CASE("Text: high contrast draws faint UI text black or white and leaves readable text alone",
          "[scene][text][ui][accessibility]") {
    // The tint of the first glyph of a UI text of `color` on a panel of `panel`, in a scene with the setting
    // `highContrast`.
    const auto drawn = [](Color color, Color panel, bool highContrast) {
        Fixture fixture;
        fixture.level.world().resource<UiScreen>() = {.outputSize = {200, 100}, .windowSize = {200, 100}};
        fixture.level.world().resource<AccessibilitySettings>().highContrast = highContrast;
        const ecs::Entity back = fixture.level.spawn();
        fixture.level.add<UiRect>(back, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {100.0F, 50.0F}));
        fixture.level.add<SpriteRenderer>(back, SpriteRenderer{.tint = panel});
        const ecs::Entity label = fixture.level.spawn();
        fixture.level.add<UiRect>(label, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {50.0F, 20.0F}));
        fixture.level.add<Text>(label,
                                Text{.font = fixture.font, .text = "A", .size = 10.0F, .color = color});
        setParent(fixture.level.world(), label, back);
        fixture.level.run(ecs::Phase::PostUpdate);
        fixture.level.run(ecs::Phase::PostUpdate);
        const RenderExtraction& extraction = fixture.extract();
        REQUIRE(extraction.packet.uiSprites.size() == 1);
        return extraction.packet.uiSprites[0].tint;
    };
    const Color grey{.r = 0.45F, .g = 0.45F, .b = 0.45F, .a = 0.8F};
    const Color midPanel{.r = 0.4F, .g = 0.4F, .b = 0.4F, .a = 1.0F};

    // Off: the game's color, as it was.
    CHECK(drawn(grey, midPanel, false) == grey);
    // On: grey on grey is black (9 : 1 against the panel, white would be 2.3 : 1), and the alpha stays.
    const Color black = drawn(grey, midPanel, true);
    CHECK(black == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.8F});
    // On a dark panel the same text is white.
    const Color darkPanel{.r = 0.1F, .g = 0.1F, .b = 0.1F, .a = 1.0F};
    CHECK(drawn({.r = 0.2F, .g = 0.2F, .b = 0.2F, .a = 1.0F}, darkPanel, true) ==
          Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    // A text with 7 : 1 already keeps its color.
    const Color light{.r = 0.9F, .g = 0.9F, .b = 0.9F, .a = 1.0F};
    CHECK(drawn(light, {.r = 0.05F, .g = 0.05F, .b = 0.05F, .a = 1.0F}, true) == light);
}

TEST_CASE("UiTextFit: a UI rect takes the size of its text, follows changes and wraps at maxWidth",
          "[scene][text][ui]") {
    Fixture fixture;
    fixture.level.world().resource<UiScreen>() = {.outputSize = {200, 100}, .windowSize = {200, 100}};
    const ecs::Entity label = fixture.level.spawn();
    fixture.level.add<UiRect>(label, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {1.0F, 1.0F}));
    fixture.level.add<Text>(label, Text{.font = fixture.font, .text = "AB", .size = 10.0F});
    fixture.level.add<UiTextFit>(label);
    const auto size = [&] {
        fixture.level.run(ecs::Phase::PostUpdate);
        fixture.level.run(ecs::Phase::PostUpdate);
        return fixture.level.world().get<UiResolved>(label).rect.size;
    };
    // Two glyphs of 0.6 em, one line of 1.25 em.
    CHECK(size().x == Approx(12.0F));
    CHECK(size().y == Approx(12.5F));

    // A longer text in the same frame it changes.
    fixture.level.world().get<Text>(label).text = "ABCD";
    CHECK(size().x == Approx(24.0F));
    // A line break adds a line.
    fixture.level.world().get<Text>(label).text = "AB\nCD";
    CHECK(size().x == Approx(12.0F));
    CHECK(size().y == Approx(25.0F));

    // maxWidth wraps the words that do not fit: "AB CD" breaks at the space, the rect is as wide as a line.
    fixture.level.world().get<Text>(label).text = "AB CD";
    fixture.level.world().get<UiTextFit>(label).maxWidth = 20.0F;
    const Vec2 wrapped = size();
    CHECK(fixture.level.world().get<Text>(label).wrapWidth == 20.0F);
    CHECK(wrapped.x <= 20.0F);
    CHECK(wrapped.y == Approx(25.0F));
}

TEST_CASE(
    "UiTextFit: a container that fits takes the size of the words inside it, and a text with no font keeps "
    "its rect",
    "[scene][text][ui]") {
    Fixture fixture;
    fixture.level.world().resource<UiScreen>() = {.outputSize = {200, 100}, .windowSize = {200, 100}};
    const ecs::Entity tip = fixture.level.spawn();
    fixture.level.add<UiRect>(tip, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {1.0F, 1.0F}));
    fixture.level.add<UiContainer>(
        tip, UiContainer{
                 .kind = UiLayoutKind::Vertical, .padding = Vec4{4.0F}, .fitWidth = true, .fitHeight = true});
    const ecs::Entity label = fixture.level.spawn();
    fixture.level.add<UiRect>(label, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {1.0F, 1.0F}));
    fixture.level.add<Text>(label, Text{.font = fixture.font, .text = "ABC", .size = 10.0F});
    fixture.level.add<UiTextFit>(label);
    setParent(fixture.level.world(), label, tip);
    fixture.level.run(ecs::Phase::PostUpdate);
    fixture.level.run(ecs::Phase::PostUpdate);
    const Vec2 tipSize = fixture.level.world().get<UiResolved>(tip).rect.size;
    CHECK(tipSize.x == Approx(18.0F + 8.0F));
    CHECK(tipSize.y == Approx(12.5F + 8.0F));

    // A font that is not ready: the rect stays as it is.
    const ecs::Entity fontless = fixture.level.spawn();
    fixture.level.add<UiRect>(fontless, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {33.0F, 7.0F}));
    fixture.level.add<Text>(fontless, Text{.text = "ABC", .size = 10.0F}); // no font, no DefaultFont
    fixture.level.add<UiTextFit>(fontless);
    fixture.level.run(ecs::Phase::PostUpdate);
    fixture.level.run(ecs::Phase::PostUpdate);
    CHECK(fixture.level.world().get<UiResolved>(fontless).rect.size == Vec2{33.0F, 7.0F});
}

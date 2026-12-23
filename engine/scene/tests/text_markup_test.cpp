// The markup of a Text (ADR-0045, #923): tags give the plain string and its colored runs, a tag that is not
// one shows as written, and the drawn glyphs, the typing, the fitted rect and the contrast rules follow the
// runs.

#include <teserra/scene/text_markup.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/typed_text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_contrast.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

constexpr Color kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
constexpr Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kBlue{.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 1.0F};

MarkupResult parsed(std::string_view source) {
    MarkupResult result;
    parseMarkup(source, result);
    return result;
}

// The runs as "text" pieces of the plain string.
std::vector<std::string> pieces(const MarkupResult& result) {
    std::vector<std::string> out;
    out.reserve(result.runs.size());
    for (const MarkupRun& run : result.runs) {
        out.push_back(result.plain.substr(run.begin, run.end - run.begin));
    }
    return out;
}

// Glyphs of A to Z and the brackets, 0.5 em wide, advance 0.6, and a space of 0.3.
renderer::FontData monoFont() {
    renderer::FontData font;
    font.metrics = {.ascender = 0.8F, .descender = -0.2F, .lineHeight = 1.25F};
    for (const char c : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ[]=/abcdefghijklmnopqrstuvwxyz?")) {
        font.glyphs.push_back({.codepoint = static_cast<u8>(c),
                               .advance = 0.6F,
                               .planeMin = {0.05F, 0.0F},
                               .planeMax = {0.55F, 0.7F},
                               .uv = {.min = {0.0F, 0.0F}, .max = {0.03F, 1.0F}}});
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
        level.world().resource<UiScreen>() = {.outputSize = {200, 100}, .windowSize = {200, 100}};
    }

    ecs::Entity addText(Text text) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity);
        text.font = font;
        level.add<Text>(entity, std::move(text));
        return entity;
    }

    ecs::Entity addUiText(Text text) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {150.0F, 40.0F}));
        text.font = font;
        level.add<Text>(entity, std::move(text));
        return entity;
    }

    RenderExtraction& extract() {
        RenderExtraction& extraction = level.world().resource<RenderExtraction>();
        extraction.targetSize = {200U, 100U};
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        return extraction;
    }

    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    assets::Asset<renderer::Font> font;
    Scene level{"level"};
};

std::vector<Color> tints(const std::vector<renderer::SpriteDrawItem>& sprites) {
    std::vector<Color> out;
    out.reserve(sprites.size());
    for (const renderer::SpriteDrawItem& sprite : sprites) {
        out.push_back(sprite.tint);
    }
    return out;
}

} // namespace

TEST_CASE("parseMarkup: a tag colors its part and leaves the plain text", "[scene][text][markup]") {
    const MarkupResult result = parsed("The [color=#ff0000]Lantern[/color] is out");
    CHECK(result.plain == "The Lantern is out");
    REQUIRE(pieces(result) == std::vector<std::string>{"Lantern"});
    CHECK(result.runs[0].color == kRed);
    CHECK(result.errors.empty());

    CHECK(parsed("").plain.empty());
    CHECK(parsed("no tags").plain == "no tags");
    CHECK(parsed("no tags").runs.empty());
}

TEST_CASE("parseMarkup: colors are sRGB hex with or without alpha, or CSS names", "[scene][text][markup]") {
    const auto color = [](std::string_view value) {
        const MarkupResult result = parsed("[color=" + std::string(value) + "]x");
        REQUIRE(result.runs.size() == 1);
        return result.runs[0].color;
    };
    // 0x80 is 0.2159 in linear values; alpha is not sRGB.
    const Color half = color("#80FF0080");
    CHECK(half.r == Approx(0.2159F).margin(0.0005));
    CHECK(half.g == Approx(1.0F));
    CHECK(half.b == 0.0F);
    CHECK(half.a == Approx(128.0F / 255.0F));
    CHECK(color("blue") == kBlue);
    CHECK(color("green") == color("#008000"));
    CHECK(color("gold") == color("#ffd700"));
}

TEST_CASE("parseMarkup: colors nest, the innermost counts, and an open one ends with the text",
          "[scene][text][markup]") {
    const MarkupResult result = parsed("a[color=red]b[color=blue]c[/color]d[/color]e[color=blue]f");
    CHECK(result.plain == "abcdef");
    REQUIRE(pieces(result) == std::vector<std::string>{"b", "c", "d", "f"});
    CHECK(result.runs[0].color == kRed);
    CHECK(result.runs[1].color == kBlue);
    CHECK(result.runs[2].color == kRed);
    CHECK(result.runs[3].color == kBlue);
    // Tags around nothing leave no run.
    CHECK(parsed("a[color=red][/color]b[color=red][color=blue]").runs.empty());
}

TEST_CASE("parseMarkup: two brackets are one, and what is not a tag shows as written",
          "[scene][text][markup]") {
    CHECK(parsed("[[color=red] x ]").plain == "[color=red] x ]");
    CHECK(parsed("[[color=red] x ]").errors.empty());

    for (const std::string_view source :
         {"[Elder] hi", "[color=nocolor] hi", "[color=#12] hi", "[color=#gg0000] hi", "[color=#+10000] hi",
          "[/color] hi", "[color] hi", "[] hi"}) {
        CAPTURE(source);
        const MarkupResult result = parsed(source);
        CHECK(result.plain == source);
        CHECK(result.runs.empty());
        REQUIRE(result.errors.size() == 1);
        CHECK(source.substr(result.errors[0].begin, result.errors[0].end - result.errors[0].begin) ==
              source.substr(0, source.find(']') + 1));
    }
    // Brackets that do not close on their line are not taken for a tag.
    for (const std::string_view source : {"a [ b", "[color=red", "[color=\nred]", "x ["}) {
        CAPTURE(source);
        CHECK(parsed(source).plain == source);
        CHECK(parsed(source).errors.empty());
    }
    // A tag after an open bracket still counts.
    CHECK(pieces(parsed("[a [color=red]b")) == std::vector<std::string>{"b"});
}

TEST_CASE("parseMarkup: allocates nothing once its result has the memory",
          "[scene][text][markup][allocation]") {
    MarkupResult result;
    constexpr std::string_view kSource =
        "A [color=red]long enough [color=blue]line of text[/color] with[/color] [oops] two colors";
    parseMarkup(kSource, result);
    const test::AllocationCounter counter;
    parseMarkup(kSource, result);
    CHECK(counter.count() == 0);
}

TEST_CASE("Text: without markup, brackets draw as they always did", "[scene][text][markup]") {
    Fixture fixture;
    fixture.addText({.text = "[color=red]A"});
    const std::vector<Color> drawn = tints(fixture.extract().packet.sprites);
    CHECK(drawn == std::vector<Color>(12, kWhite));
}

TEST_CASE("Text: markup tints the glyphs of a run, in the places of the plain text",
          "[scene][text][markup]") {
    const auto sprites = [](std::string text, bool markup) {
        Fixture fixture;
        fixture.addText({.text = std::move(text),
                         .color = {.r = 0.5F, .g = 0.5F, .b = 0.5F, .a = 0.5F},
                         .align = TextAlign::Center,
                         .wrapWidth = 2.5F,
                         .markup = markup});
        return fixture.extract().packet.sprites;
    };
    // The spaces have no glyph, and the wrap breaks inside the red run.
    const auto marked = sprites("AB [color=red]CD EF[/color] G", true);
    const auto plain = sprites("AB CD EF G", false);
    REQUIRE(marked.size() == plain.size());
    for (usize i = 0; i < plain.size(); ++i) {
        CAPTURE(i);
        CHECK(marked[i].world == plain[i].world);
        CHECK(marked[i].size == plain[i].size);
    }
    const Color grey{.r = 0.5F, .g = 0.5F, .b = 0.5F, .a = 0.5F};
    const Color darkRed{.r = 0.5F, .g = 0.0F, .b = 0.0F, .a = 0.5F}; // the run times Text::color
    CHECK(tints(marked) == std::vector<Color>{grey, grey, darkRed, darkRed, darkRed, darkRed, grey});
}

TEST_CASE("Text: markup is per text, and extraction allocates nothing in a steady state",
          "[scene][text][markup][allocation]") {
    Fixture fixture;
    fixture.addText({.text = "[color=red]AB[/color]C", .markup = true});
    fixture.addText({.text = "DE"});
    static_cast<void>(fixture.extract());
    static_cast<void>(fixture.extract());
    const test::AllocationCounter counter;
    const RenderExtraction& extraction = fixture.extract();
    CHECK(counter.count() == 0);
    CHECK(tints(extraction.packet.sprites) == std::vector<Color>{kRed, kRed, kWhite, kWhite, kWhite});
}

TEST_CASE("Text: a tag that is not valid is logged once", "[scene][text][markup]") {
    Fixture fixture;
    fixture.addText({.text = "[oops]A[color=red]B", .markup = true});
    fixture.addText({.text = "[oops]", .markup = true});
    const test::LogCapture log;
    static_cast<void>(fixture.extract());
    static_cast<void>(fixture.extract());
    usize warnings = 0;
    for (const test::CapturedLog& record : log.records()) {
        warnings += record.message.find("'[oops]'") != std::string::npos ? 1U : 0U;
    }
    CHECK(warnings == 1);
}

TEST_CASE("Text: high contrast makes each color of a UI text readable",
          "[scene][text][markup][accessibility]") {
    Fixture fixture;
    const ecs::Entity panel = fixture.level.spawn();
    fixture.level.add<UiRect>(panel, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {150.0F, 40.0F}));
    fixture.level.add<SpriteRenderer>(
        panel, SpriteRenderer{.tint = {.r = 0.02F, .g = 0.02F, .b = 0.02F, .a = 1.0F}});
    const ecs::Entity label =
        fixture.addUiText({.text = "A[color=blue]B[/color][color=yellow]C", .size = 10.0F, .markup = true});
    setParent(fixture.level.world(), label, panel);
    fixture.level.run(ecs::Phase::PostUpdate);
    fixture.level.run(ecs::Phase::PostUpdate);
    const Color yellow{.r = 1.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F};
    CHECK(tints(fixture.extract().packet.uiSprites) == std::vector<Color>{kWhite, kBlue, yellow});

    // Blue on near black has under 7 : 1, so it is drawn white; white and yellow have more and stay.
    fixture.level.world().resource<AccessibilitySettings>().highContrast = true;
    CHECK(tints(fixture.extract().packet.uiSprites) == std::vector<Color>{kWhite, kWhite, yellow});
}

TEST_CASE("collectContrastIssues: a text with markup is measured by its faintest color",
          "[scene][text][markup][ui_contrast]") {
    Fixture fixture;
    const auto issuesOf = [&](std::string text) {
        const ecs::Entity entity =
            fixture.addUiText({.text = std::move(text), .size = 10.0F, .markup = true});
        std::vector<ContrastIssue> issues;
        collectContrastIssues(fixture.level.world(), issues,
                              Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
        fixture.level.world().destroy(entity);
        return issues;
    };
    CHECK(issuesOf("AB [color=yellow]CD[/color]").empty());
    const std::vector<ContrastIssue> issues = issuesOf("AB [color=blue]CD[/color] [color=#0000a0]E[/color]");
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].text.b < 0.5F); // the darker blue
    // A color on nothing but a space is not seen, and neither is Text::color under runs that cover it all.
    CHECK(issuesOf("AB[color=blue] [/color]CD").empty());
    CHECK(issuesOf("").empty());
}

TEST_CASE("UiTextFit: a text with markup takes the size of its plain text", "[scene][text][markup][ui]") {
    Fixture fixture;
    const ecs::Entity marked =
        fixture.addUiText({.text = "A[color=red]BC[/color]", .size = 10.0F, .markup = true});
    fixture.level.add<UiTextFit>(marked);
    fixture.level.run(ecs::Phase::PostUpdate);
    fixture.level.run(ecs::Phase::PostUpdate);
    CHECK(fixture.level.world().get<UiRect>(marked).size.x == Approx(18.0F)); // three glyphs of 0.6 em
}

TEST_CASE("TypedText: types over markup without showing or timing a tag", "[scene][typed_text][markup]") {
    Scene level{"typed"};
    const ecs::Entity box = level.spawn();
    level.add<Text>(box, Text{.text = {}, .markup = true});
    level.add<TypedText>(box, TypedText{.charsPerSecond = 10.0F, .punctuationPause = 0.0F});
    constexpr std::string_view kLine = "[color=red]H[/color]\u00e9[color=blue][[[/color]x[/no]";
    level.world().get<TypedText>(box).show(kLine);

    MarkupResult whole;
    parseMarkup(kLine, whole);
    REQUIRE(whole.plain == "H\u00e9[x[/no]");
    MarkupResult shown;
    // The plain text grows by one character a step, and never shows a part of a tag.
    std::vector<std::string> steps;
    level.time().advance(0.05F, 0.05F); // half a character ahead of the steps, so rounding does not matter
    level.run(ecs::Phase::Update);
    for (int i = 0; i < 9; ++i) {
        level.time().advance(0.1F, 0.1F);
        level.run(ecs::Phase::Update);
        parseMarkup(level.world().get<Text>(box).text, shown);
        steps.push_back(shown.plain);
        for (usize run = 0; run < shown.runs.size(); ++run) {
            CHECK(shown.runs[run].color == whole.runs[run].color);
        }
    }
    CHECK(steps == std::vector<std::string>{"H", "H\u00e9", "H\u00e9[", "H\u00e9[x", "H\u00e9[x[",
                                            "H\u00e9[x[/", "H\u00e9[x[/n", "H\u00e9[x[/no",
                                            "H\u00e9[x[/no]"});
    CHECK(level.world().get<TypedText>(box).finished());

    // A tag at the end does not hold the line up, and neither does a text of tags alone.
    for (const std::string_view line : {"[color=red]A[/color]", "[color=red][/color]"}) {
        CAPTURE(line);
        level.world().get<TypedText>(box).show(line);
        level.time().advance(0.11F, 0.11F);
        level.run(ecs::Phase::Update);
        CHECK(level.world().get<TypedText>(box).finished());
    }
}

TEST_CASE("TypedText: the pause after punctuation counts through a tag", "[scene][typed_text][markup]") {
    Scene level{"typed"};
    const ecs::Entity box = level.spawn();
    level.add<Text>(box, Text{.text = {}, .markup = true});
    level.add<TypedText>(box, TypedText{.charsPerSecond = 10.0F, .punctuationPause = 1.0F});
    level.world().get<TypedText>(box).show("[color=red]A.[/color]B");
    const auto step = [&](f32 seconds) {
        level.time().advance(seconds, seconds);
        level.run(ecs::Phase::Update);
        MarkupResult shown;
        parseMarkup(level.world().get<Text>(box).text, shown);
        return shown.plain;
    };
    CHECK(step(0.25F) == "A.");
    CHECK(step(0.5F) == "A."); // waits a second after the full stop
    CHECK(step(0.6F) == "A.B");
}

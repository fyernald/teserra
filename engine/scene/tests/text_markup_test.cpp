// The markup of a Text (ADR-0045, #923, #936): tags give the plain string and its runs of a color, size or
// style, a tag that is not one shows as written, and the drawn glyphs, the typing, the fitted rect and the
// contrast rules follow the runs.

#include <teserra/scene/text_markup.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_images.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/typed_text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_contrast.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/log_capture.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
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
renderer::FontData monoFont(f32 advance = 0.6F) {
    renderer::FontData font;
    font.metrics = {.ascender = 0.8F, .descender = -0.2F, .lineHeight = 1.25F};
    for (const char c : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ[]=/abcdefghijklmnopqrstuvwxyz?")) {
        font.glyphs.push_back({.codepoint = static_cast<u8>(c),
                               .advance = advance,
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
        font = loadFont("test://mono.tfont", 0.6F);
        const ecs::Entity camera = level.spawn();
        level.add<Transform>(camera);
        level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
        level.world().resource<UiScreen>() = {.outputSize = {200, 100}, .windowSize = {200, 100}};
    }

    assets::Asset<renderer::Font> loadFont(const std::string& path, f32 advance) {
        return registry.load<renderer::Font>(
            path, [&] { return renderer::Font::create(registry, *device, monoFont(advance), path); });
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

TEST_CASE("parseMarkup: sizes and styles nest with colors", "[scene][text][markup]") {
    using renderer::FontStyle;
    const MarkupResult result =
        parsed("a[size=1.5]b[color=red]c[b]d[i]e[/i][/b][/color]f[size=0.5]g[/size][/size][i]h");
    CHECK(result.plain == "abcdefgh");
    CHECK(result.errors.empty());
    REQUIRE(pieces(result) == std::vector<std::string>{"b", "c", "d", "e", "f", "g", "h"});
    const std::vector<MarkupRun>& runs = result.runs;
    CHECK(runs[0].size == 1.5F);
    CHECK(runs[0].color == kWhite);
    CHECK(runs[0].style == FontStyle::Regular);
    CHECK(runs[1].size == 1.5F);
    CHECK(runs[1].color == kRed);
    CHECK(runs[2].style == FontStyle::Bold);
    CHECK(runs[3].style == FontStyle::BoldItalic);
    CHECK(runs[3].color == kRed);
    CHECK(runs[3].size == 1.5F);
    CHECK(runs[4].color == kWhite);
    CHECK(runs[5].size == 0.5F); // of the text, not of the tag around it
    CHECK(runs[6].style == FontStyle::Italic);
    CHECK(runs[6].size == 1.0F);
}

TEST_CASE("parseMarkup: a size out of range and a tag closed out of order show as written",
          "[scene][text][markup]") {
    for (const std::string_view tag :
         {"[size=0]", "[size=-1]", "[size=0.05]", "[size=11]", "[size=nan]", "[size=inf]", "[size=2x]",
          "[size=]", "[size]", "[/b]", "[b=1]", "[B]"}) {
        CAPTURE(tag);
        const MarkupResult result = parsed(tag);
        CHECK(result.plain == tag);
        CHECK(result.errors.size() == 1);
    }
    CHECK(parsed("[size=0.1]a[/size][size=10]b").runs.size() == 2);

    const MarkupResult crossed = parsed("[b]a[color=red]b[/b]c[/color]d");
    CHECK(crossed.plain == "ab[/b]cd");
    CHECK(crossed.errors.size() == 1);
    CHECK(pieces(crossed) == std::vector<std::string>{"a", "b[/b]c", "d"});
}

TEST_CASE("parseMarkup: tags nest 32 deep, and one more shows as written", "[scene][text][markup]") {
    std::string source;
    for (int i = 0; i < 33; ++i) {
        source += "[i]";
    }
    const MarkupResult result = parsed(source + "a");
    CHECK(result.plain == "[i]a");
    CHECK(result.errors.size() == 1);
}

TEST_CASE("Text: bold and italic draw with the font's variants, or with the font itself",
          "[scene][text][markup]") {
    Fixture fixture;
    const assets::Asset<renderer::Font> bold = fixture.loadFont("test://bold.tfont", 0.8F);
    const assets::Asset<renderer::Font> italic = fixture.loadFont("test://italic.tfont", 0.7F);
    fixture.addText({.text = "A[b]B[i]C[/i][/b][i]D[/i][b]E", .markup = true});
    const auto materials = [&] {
        std::vector<const renderer::MaterialInstance*> out;
        for (const renderer::SpriteDrawItem& sprite : fixture.extract().packet.sprites) {
            out.push_back(sprite.material);
        }
        return out;
    };
    using Materials = std::vector<const renderer::MaterialInstance*>;
    const renderer::MaterialInstance* const plain = &fixture.font.get().material();
    const renderer::MaterialInstance* const heavy = &bold.get().material();
    const renderer::MaterialInstance* const slanted = &italic.get().material();
    CHECK(materials() == Materials(5, plain));
    fixture.font.edit().setVariants({.bold = bold, .italic = italic});
    CHECK(materials() == Materials{plain, heavy, heavy, slanted, heavy}); // no bold italic: the bold one
    fixture.font.edit().setVariants({.italic = italic, .boldItalic = bold});
    CHECK(materials() == Materials{plain, plain, heavy, slanted, plain});

    static_cast<void>(fixture.extract());
    const test::AllocationCounter counter;
    static_cast<void>(fixture.extract());
    CHECK(counter.count() == 0);
}

TEST_CASE("UiTextFit: sizes and bold letters count for the rect", "[scene][text][markup][ui]") {
    Fixture fixture;
    fixture.font.edit().setVariants(
        {.bold = fixture.loadFont("test://bold.tfont", 0.8F), .italic = {}, .boldItalic = {}});
    const ecs::Entity label =
        fixture.addUiText({.text = "A[size=2]B[/size][b]C", .size = 10.0F, .markup = true});
    fixture.level.add<UiTextFit>(label);
    fixture.level.run(ecs::Phase::PostUpdate);
    fixture.level.run(ecs::Phase::PostUpdate);
    const Vec2 size = fixture.level.world().get<UiRect>(label).size;
    CHECK(size.x == Approx(6.0F + 12.0F + 8.0F));
    CHECK(size.y == Approx(25.0F)); // a line of size 2
}

TEST_CASE("collectContrastIssues: a part of a text needs what its own size needs",
          "[scene][text][markup][ui_contrast]") {
    Fixture fixture;
    // About 3.6 : 1 on black: enough for large text and not for normal text.
    constexpr Color kDim{.r = 0.13F, .g = 0.13F, .b = 0.13F, .a = 1.0F};
    const auto issuesOf = [&](std::string text) {
        const ecs::Entity entity =
            fixture.addUiText({.text = std::move(text), .size = 16.0F, .color = kDim, .markup = true});
        std::vector<ContrastIssue> issues;
        collectContrastIssues(fixture.level.world(), issues,
                              Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
        fixture.level.world().destroy(entity);
        return issues;
    };
    CHECK(issuesOf("[size=2]AB").empty());
    const std::vector<ContrastIssue> issues = issuesOf("[size=2]AB[/size]C");
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].size == 16.0F);
    CHECK(issues[0].required == kContrastAA);
}

namespace {

// Where the glyphs of the first text are drawn.
std::vector<Vec2> places(const std::vector<renderer::SpriteDrawItem>& sprites) {
    std::vector<Vec2> out;
    out.reserve(sprites.size());
    for (const renderer::SpriteDrawItem& sprite : sprites) {
        out.emplace_back(sprite.world[3]);
    }
    return out;
}

} // namespace

TEST_CASE("parseMarkup: effects nest with each other and with the other tags", "[scene][text][markup]") {
    const MarkupResult result =
        parsed("a[wave]b[shake][color=red]c[/color][/shake][/wave][rainbow]d[/rainbow]e[/wave]");
    CHECK(result.plain == "abcde[/wave]");
    REQUIRE(pieces(result) == std::vector<std::string>{"b", "c", "d"});
    CHECK(result.runs[0].effects.wave);
    CHECK_FALSE(result.runs[0].effects.shake);
    CHECK(result.runs[1].effects.wave);
    CHECK(result.runs[1].effects.shake);
    CHECK(result.runs[1].color == kRed);
    CHECK_FALSE(result.runs[2].effects.wave);
    CHECK(result.runs[2].effects.rainbow);
}

TEST_CASE("markupTags: the valid tags as written, in order", "[scene][text][markup]") {
    std::vector<std::string_view> tags{"old"};
    markupTags("[b]a[color=#ff0000]\u00e9[/color][oops][[i][/b][/b][size=2]", tags);
    CHECK(tags == std::vector<std::string_view>{"b", "color=#ff0000", "/color", "/b", "size=2"});
    markupTags("none", tags);
    CHECK(tags.empty());
}

TEST_CASE("Text: effects move glyphs of their run a little, with the time",
          "[scene][text][markup][effects]") {
    Fixture fixture;
    fixture.addText(
        {.text = "A[wave]BC[/wave][size=2][shake]DE[/shake][/size]F", .size = 2.0F, .markup = true});
    Fixture still;
    still.addText({.text = "ABC[size=2]DE[/size]F", .size = 2.0F, .markup = true});
    const std::vector<Vec2> base = places(still.extract().packet.sprites);
    std::vector<Vec2> before;
    int moved = 0;
    for (int frame = 0; frame < 40; ++frame) {
        CAPTURE(frame);
        fixture.level.time().advance(0.06F, 0.06F);
        const std::vector<Vec2> now = places(fixture.extract().packet.sprites);
        REQUIRE(now.size() == base.size());
        CHECK(now[0] == base[0]);
        CHECK(now[5] == base[5]);
        for (const usize i : {1U, 2U}) { // a wave of 0.1 em goes up and down only
            CHECK(now[i].x == base[i].x);
            CHECK(std::abs(now[i].y - base[i].y) <= 0.2001F);
        }
        for (const usize i : {3U, 4U}) { // 0.05 em of a run twice as large
            CHECK(std::abs(now[i].x - base[i].x) <= 0.2001F);
            CHECK(std::abs(now[i].y - base[i].y) <= 0.2001F);
        }
        if (!before.empty() && now[1] != before[1] && now[3] != before[3]) {
            ++moved;
        }
        before = now;
    }
    CHECK(moved > 35);
    // The same time gives the same picture.
    CHECK(places(fixture.extract().packet.sprites) == before);
}

TEST_CASE("Text: a rainbow gives each letter a color of its own that changes, times the text's",
          "[scene][text][markup][effects]") {
    Fixture fixture;
    fixture.addText({.text = "[rainbow]AB[/rainbow]C",
                     .color = {.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.5F},
                     .markup = true});
    const std::vector<Color> first = tints(fixture.extract().packet.sprites);
    REQUIRE(first.size() == 3);
    CHECK(first[0] != first[1]);
    CHECK(first[0].a == 0.5F);
    CHECK(first[2] == Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.5F});
    fixture.level.time().advance(0.3F, 0.3F);
    CHECK(tints(fixture.extract().packet.sprites)[0] != first[0]);
}

TEST_CASE("Text: with reduced motion the effects stand still", "[scene][text][markup][accessibility]") {
    Fixture fixture;
    fixture.addText({.text = "[wave][shake][rainbow]AB", .markup = true});
    Fixture still;
    still.addText({.text = "AB"});
    fixture.level.world().resource<AccessibilitySettings>() = AccessibilitySettings::reducedMotion();
    const std::vector<Vec2> base = places(still.extract().packet.sprites);
    const std::vector<Color> colors = tints(fixture.extract().packet.sprites);
    for (int frame = 0; frame < 5; ++frame) {
        fixture.level.time().advance(0.13F, 0.13F);
        const std::vector<renderer::SpriteDrawItem>& sprites = fixture.extract().packet.sprites;
        CHECK(places(sprites) == base);
        CHECK(tints(sprites) == colors);
    }
}

TEST_CASE("Text: high contrast draws a rainbow in one readable color",
          "[scene][text][markup][accessibility]") {
    Fixture fixture;
    fixture.addUiText({.text = "[rainbow]ABCDEFGH", .size = 10.0F, .markup = true});
    fixture.level.world().resource<AccessibilitySettings>().highContrast = true;
    const std::vector<Color> drawn = tints(fixture.extract().packet.uiSprites);
    REQUIRE(drawn.size() == 8);
    CHECK(drawn == std::vector<Color>(8, drawn[0]));
    CHECK((drawn[0] == kWhite || drawn[0] == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}));
}

TEST_CASE("Text: effects allocate nothing in a steady state", "[scene][text][markup][allocation]") {
    Fixture fixture;
    fixture.addText({.text = "[wave]AB[/wave][shake]CD[/shake][rainbow]EF", .markup = true});
    for (int frame = 0; frame < 3; ++frame) { // the first frames with time in them warm the scene up
        static_cast<void>(fixture.extract());
        fixture.level.time().advance(0.1F, 0.1F);
    }
    const test::AllocationCounter counter;
    static_cast<void>(fixture.extract());
    CHECK(counter.count() == 0);
}

TEST_CASE("collectContrastIssues: a rainbow is measured by its faintest color",
          "[scene][text][markup][ui_contrast]") {
    Fixture fixture;
    fixture.addUiText({.text = "[rainbow]AB", .size = 10.0F, .markup = true});
    std::vector<ContrastIssue> issues;
    collectContrastIssues(fixture.level.world(), issues, Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
    CHECK(issues.empty()); // over 4.5 : 1 on black all the way round
    collectContrastIssues(fixture.level.world(), issues, kWhite);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].ratio < 1.5F); // its yellow on white
}

TEST_CASE("parseMarkup: links have an id and do not nest", "[scene][text][markup][links]") {
    constexpr std::string_view kSource =
        "a [url=the shop]b [b]c[/b][/url] [url=https://example.com/?a=1]d[/url]";
    const MarkupResult result = parsed(kSource);
    CHECK(result.plain == "a b c d");
    CHECK(result.errors.empty());
    REQUIRE(result.links.size() == 2);
    const auto id = [&](usize link) {
        return kSource.substr(result.links[link].begin, result.links[link].end - result.links[link].begin);
    };
    CHECK(id(0) == "the shop");
    CHECK(id(1) == "https://example.com/?a=1");
    REQUIRE(pieces(result) == std::vector<std::string>{"b ", "c", "d"});
    CHECK(result.runs[0].link == 1);
    CHECK(result.runs[1].link == 1);
    CHECK(result.runs[2].link == 2);

    CHECK(parsed("[url=]a").plain == "[url=]a");
    CHECK(parsed("[url]a").plain == "[url]a");
    CHECK(parsed("[url=x]a[i][url=y]b").plain == "a[url=y]b");
    CHECK(parsed("[url=x]a[/url][url=y]b").links.size() == 2);
}

namespace {

// A UI of one unit per window coordinate, with texts of 10 units: a letter is 6 wide, a space 3, a line 12.5
// high. The default element of addUiText() is 150 by 40 at the bottom left, its text at the top.
struct LinkFixture : Fixture {
    LinkFixture() { screen() = {.outputSize = {1280, 720}, .windowSize = {1280, 720}}; }

    UiScreen& screen() { return level.world().resource<UiScreen>(); }

    ecs::Entity addLinks(std::string text, f32 wrapWidth = 0.0F) {
        const ecs::Entity entity =
            addUiText({.text = std::move(text), .size = 10.0F, .wrapWidth = wrapWidth, .markup = true});
        level.add<UiLinks>(entity);
        layout();
        return entity;
    }

    void layout() {
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::PostUpdate);
    }

    // A frame with the mouse at the UI point `at`; the links clicked in it are added to `clicked`.
    void frame(Vec2 at, bool pressed = false, bool released = false) {
        screen().mousePosition = {at.x, 720.0F - at.y};
        screen().mousePressed = pressed;
        screen().mouseReleased = released;
        level.run(ecs::Phase::PreUpdate);
        level.world().resource<ecs::Events<UiLinkClicked>>().read(
            cursor, [this](const UiLinkClicked& event) { clicked.push_back(event.id); });
    }

    void click(Vec2 at) {
        frame(at, true);
        frame(at, false, true);
    }

    u32 hovered(ecs::Entity entity) { return level.world().get<UiLinks>(entity).hovered; }

    ecs::EventCursor cursor;
    std::vector<std::string> clicked;
};

using Ids = std::vector<std::string>;

} // namespace

TEST_CASE("UiLinks: a click on a link sends its id once, and one beside it nothing",
          "[scene][ui][markup][links]") {
    LinkFixture fixture;
    // AB is at 0 to 12, the link at 15 to 42, G at 45, the second link at 51 to 57.
    const ecs::Entity text = fixture.addLinks("AB [url=shop]CD EF[/url] G[url=inn]H[/url]");
    fixture.click({17.0F, 35.0F});
    CHECK(fixture.clicked == Ids{"shop"});
    CHECK(fixture.hovered(text) == 1);
    CHECK(fixture.level.world().resource<UiPointer>().overUi);
    fixture.click({28.5F, 35.0F}); // the space inside the link
    CHECK(fixture.clicked == Ids{"shop", "shop"});
    fixture.click({54.0F, 28.0F});
    CHECK(fixture.clicked == Ids{"shop", "shop", "inn"});
    fixture.clicked.clear();

    fixture.click({6.0F, 35.0F});  // a word
    fixture.click({17.0F, 20.0F}); // under the line
    fixture.click({17.0F, 45.0F}); // over the element
    CHECK(fixture.hovered(text) == 0);
    CHECK_FALSE(fixture.level.world().resource<UiPointer>().overUi);
    fixture.frame({17.0F, 35.0F}, true); // pressed on one, released on the other
    fixture.frame({54.0F, 35.0F}, false, true);
    fixture.frame({6.0F, 35.0F}, true); // pressed beside it
    fixture.frame({17.0F, 35.0F}, false, true);
    CHECK(fixture.clicked.empty());
}

TEST_CASE("UiLinks: a wrapped link is clickable on each of its lines", "[scene][ui][markup][links]") {
    LinkFixture fixture;
    // "AB CD" and, twice as large, "EF G": 12.5 and 25 high.
    static_cast<void>(fixture.addLinks("AB [url=x]CD [size=2]EF[/size][/url] G", 30.0F));
    fixture.click({17.0F, 35.0F});
    fixture.click({3.0F, 5.0F});
    fixture.click({20.0F, 25.0F});
    CHECK(fixture.clicked == Ids{"x", "x", "x"});
    fixture.click({3.0F, 35.0F});  // AB
    fixture.click({28.5F, 10.0F}); // G
    CHECK(fixture.clicked.size() == 3);
}

TEST_CASE("UiLinks: what is over the text, a modal and markup turned off keep the click",
          "[scene][ui][markup][links]") {
    LinkFixture fixture;
    ecs::World& world = fixture.level.world();
    const ecs::Entity text = fixture.addLinks("[url=x]ABCD[/url]");
    const ecs::Entity cover = fixture.level.spawn();
    fixture.level.add<UiRect>(cover, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {150.0F, 40.0F}));
    world.get<UiRect>(cover).blocksInput = true;
    fixture.layout();
    fixture.click({5.0F, 35.0F});
    CHECK(fixture.clicked.empty());
    world.get<UiRect>(cover).layer = -1; // behind the text
    fixture.layout();
    fixture.click({5.0F, 35.0F});
    CHECK(fixture.clicked.size() == 1);

    const ecs::Entity dialog = fixture.level.spawn();
    fixture.level.add<UiRect>(dialog, UiRect::anchored({1.0F, 1.0F}, {0.0F, 0.0F}, {50.0F, 50.0F}));
    fixture.level.add<UiModal>(dialog);
    fixture.layout();
    fixture.click({5.0F, 35.0F});
    CHECK(fixture.clicked.size() == 1);
    world.get<UiRect>(dialog).visible = false;
    fixture.layout();
    fixture.click({5.0F, 35.0F});
    CHECK(fixture.clicked.size() == 2);

    world.get<Text>(text).markup = false;
    fixture.click({5.0F, 35.0F});
    CHECK(fixture.clicked.size() == 2);
}

TEST_CASE("UiLinks: the press that closes an open dropdown is not a click on a link",
          "[scene][ui][markup][links]") {
    LinkFixture fixture;
    static_cast<void>(fixture.addLinks("[url=x]ABCD[/url]"));
    const ecs::Entity field = fixture.level.spawn();
    fixture.level.add<UiRect>(field, UiRect::anchored({1.0F, 1.0F}, {0.0F, 0.0F}, {50.0F, 20.0F}));
    fixture.level.add<UiDropdown>(field, UiDropdown{.open = true});
    fixture.layout();
    fixture.click({5.0F, 35.0F});
    CHECK_FALSE(fixture.level.world().get<UiDropdown>(field).open);
    CHECK(fixture.clicked.empty());
    fixture.click({5.0F, 35.0F});
    CHECK(fixture.clicked == Ids{"x"});
}

TEST_CASE("UiLinks: dragging a list's content by a link does not click the link",
          "[scene][ui][markup][links]") {
    LinkFixture fixture;
    Scene& level = fixture.level;
    const ecs::Entity list = level.spawn();
    level.add<UiRect>(list, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {100.0F, 100.0F}));
    level.add<UiContainer>(list, UiContainer{.kind = UiLayoutKind::Vertical});
    level.add<UiScroll>(list, UiScroll{.dragContent = true});
    const auto space = [&](f32 height) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, UiRect::anchored({0.0F, 0.0F}, {0.0F, 0.0F}, {100.0F, height}));
        setParent(level.world(), entity, list);
    };
    space(20.0F);
    // The link is at 67.5 to 80 until the list scrolls.
    setParent(level.world(), fixture.addLinks("[url=x]ABCD[/url]"), list);
    space(200.0F);
    fixture.layout();

    fixture.screen().mouseDown = true;
    fixture.frame({5.0F, 72.0F}, true);
    fixture.frame({5.0F, 87.0F}); // the content, and the link with it, follow the mouse
    fixture.layout();
    CHECK(level.world().get<UiScroll>(list).offset.y == Approx(15.0F));
    fixture.screen().mouseDown = false;
    fixture.frame({5.0F, 87.0F}, false, true);
    CHECK(fixture.clicked.empty());
    fixture.click({5.0F, 87.0F}); // where the link is now
    CHECK(fixture.clicked == Ids{"x"});
}

TEST_CASE("UiLinks: the link under the mouse is drawn in the hover color", "[scene][ui][markup][links]") {
    LinkFixture fixture;
    const ecs::Entity text = fixture.addLinks("A[color=red][url=x]B[/url][/color][url=y]C[/url]");
    fixture.level.world().get<UiLinks>(text).hoverColor = kBlue;
    fixture.frame({9.0F, 35.0F});
    CHECK(tints(fixture.extract().packet.uiSprites) == std::vector<Color>{kWhite, kBlue, kWhite});
    fixture.frame({3.0F, 35.0F});
    CHECK(tints(fixture.extract().packet.uiSprites) == std::vector<Color>{kWhite, kRed, kWhite});
}

TEST_CASE("UiLinks: resting on a link allocates nothing", "[scene][ui][markup][links][allocation]") {
    LinkFixture fixture;
    static_cast<void>(fixture.addLinks("AB [url=shop]CD EF[/url]"));
    for (int i = 0; i < 3; ++i) {
        fixture.frame({17.0F, 35.0F});
    }
    const test::AllocationCounter counter;
    fixture.level.run(ecs::Phase::PreUpdate);
    CHECK(counter.count() == 0);
}

TEST_CASE("parseMarkup: an image is one character with a run of its own", "[scene][text][markup][images]") {
    constexpr std::string_view kSource = "a[color=red]b[img=big coin]c[/color][img=key]d";
    const MarkupResult result = parsed(kSource);
    const std::string mark(kImageCharacter);
    CHECK(result.plain == "ab" + mark + "c" + mark + "d");
    CHECK(result.errors.empty());
    REQUIRE(pieces(result) == std::vector<std::string>{"b", mark, "c", mark});
    CHECK(result.runs[0].image == 0);
    CHECK(result.runs[1].image == 1);
    CHECK(result.runs[1].color == kRed);
    CHECK(result.runs[2].image == 0);
    CHECK(result.runs[2].color == kRed);
    CHECK(result.runs[3].image == 2);
    CHECK(result.runs[3].color == kWhite);
    REQUIRE(result.images.size() == 2);
    CHECK(kSource.substr(result.images[0].begin, result.images[0].end - result.images[0].begin) ==
          "big coin");

    CHECK(parsed("[img=]a[img]").plain == "[img=]a[img]");
    CHECK(parsed("[img=x][/img]").errors.size() == 1); // there is nothing to close
    std::vector<std::string_view> tags;
    markupTags(kSource, tags);
    CHECK(tags == std::vector<std::string_view>{"color=red", "img=big coin", "/color", "img=key"});
}

namespace {

// Texts of 10 units with the images "coin" (1 by 1 em) and "key" (2 by 1.5 em, on the baseline).
struct ImageFixture : LinkFixture {
    ImageFixture() {
        texture = registry.load<renderer::Texture>("test://icons", [&]() -> Result<renderer::Texture> {
            TESERRA_TRY_ASSIGN(const rhi::TextureHandle handle,
                               device->createTexture({.width = 32, .height = 16}));
            return renderer::Texture(*device, handle, {32, 16});
        });
        images.images = {
            {.name = "coin", .texture = texture, .uv = {.min = {0.0F, 0.0F}, .max = {0.5F, 1.0F}}},
            {.name = "key", .texture = texture, .size = {2.0F, 1.5F}, .bottom = 0.0F}};
    }

    assets::Asset<renderer::Texture> texture;
    TextImages images;
};

} // namespace

TEST_CASE("Text: an image is drawn in the line with its own texture and colors",
          "[scene][text][markup][images]") {
    ImageFixture fixture;
    const Text text{.text = "A[color=red][img=coin]B[/color][img=key]",
                    .size = 10.0F,
                    .color = {.r = 0.0F, .g = 1.0F, .b = 1.0F, .a = 0.5F},
                    .markup = true};
    fixture.level.add<TextImages>(fixture.addText(text), fixture.images);
    fixture.level.add<TextImages>(fixture.addUiText(text), fixture.images);
    const RenderExtraction& extraction = fixture.extract();
    const rhi::TextureHandle icons = fixture.texture.get().handle();
    for (const auto* sprites : {&extraction.packet.sprites, &extraction.packet.uiSprites}) {
        REQUIRE(sprites->size() == 4);
        const renderer::SpriteDrawItem& coin = (*sprites)[1];
        CHECK(coin.texture == icons);
        CHECK(coin.material == nullptr);
        CHECK(coin.uv.max == Vec2{0.5F, 1.0F});
        CHECK(coin.size.x == Approx(10.0F));
        CHECK(coin.tint == Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 0.5F});
        // The B begins where the coin ends, and the key stands on the line of the letters.
        const auto at = [&](usize i) { return Vec2{(*sprites)[i].world[3]}; };
        CHECK(at(1).x - at(0).x == Approx(5.5F));
        CHECK(at(1).y - at(0).y == Approx(-2.0F));
        CHECK(at(2).x - at(1).x == Approx(10.5F));
        CHECK(at(3).y == Approx(at(0).y));
        CHECK((*sprites)[3].size.y == Approx(15.0F));
        CHECK((*sprites)[2].texture != icons);
    }

    static_cast<void>(fixture.extract());
    const test::AllocationCounter counter;
    static_cast<void>(fixture.extract());
    CHECK(counter.count() == 0);
}

TEST_CASE("Text: high contrast and the contrast check leave images alone", "[scene][ui][markup][images]") {
    ImageFixture fixture;
    const ecs::Entity entity =
        fixture.addUiText({.text = "[color=black][img=coin][/color]A", .size = 10.0F, .markup = true});
    fixture.level.add<TextImages>(entity, fixture.images);
    fixture.level.world().resource<AccessibilitySettings>().highContrast = true;
    CHECK(tints(fixture.extract().packet.uiSprites) == std::vector<Color>{kWhite, kWhite});
    std::vector<ContrastIssue> issues;
    collectContrastIssues(fixture.level.world(), issues, Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
    CHECK(issues.empty());
}

TEST_CASE("Text: an image that has no texture yet keeps its place, and an unknown one is logged once",
          "[scene][text][markup][images]") {
    ImageFixture fixture;
    fixture.images.images[0].texture = {};
    const ecs::Entity entity = fixture.addText({.text = "[img=coin]A", .size = 10.0F, .markup = true});
    fixture.level.add<TextImages>(entity, fixture.images);
    const std::vector<renderer::SpriteDrawItem>& sprites = fixture.extract().packet.sprites;
    REQUIRE(sprites.size() == 1);
    CHECK(sprites[0].world[3].x == Approx(10.5F));

    fixture.level.world().get<Text>(entity).text = "[img=sword]A";
    const test::LogCapture log;
    static_cast<void>(fixture.extract());
    static_cast<void>(fixture.extract());
    usize warnings = 0;
    for (const test::CapturedLog& record : log.records()) {
        warnings += record.message.find("no image named 'sword'") != std::string::npos ? 1U : 0U;
    }
    CHECK(warnings == 1);
}

TEST_CASE("UiTextFit and UiLinks: an image counts for the rect and is part of a link",
          "[scene][ui][markup][images]") {
    ImageFixture fixture;
    const ecs::Entity entity =
        fixture.addUiText({.text = "A[url=buy][img=key][/url]", .size = 10.0F, .markup = true});
    fixture.level.add<TextImages>(entity, fixture.images);
    fixture.level.add<UiLinks>(entity);
    fixture.level.add<UiTextFit>(entity);
    fixture.layout();
    CHECK(fixture.level.world().get<UiRect>(entity).size.x == Approx(26.0F));
    fixture.click({20.0F, 5.0F});
    CHECK(fixture.clicked == Ids{"buy"});
}

TEST_CASE("TypedText: an image is typed like a letter", "[scene][typed_text][markup][images]") {
    ImageFixture fixture;
    const ecs::Entity box = fixture.addText({.text = {}, .markup = true});
    fixture.level.add<TypedText>(box, TypedText{.charsPerSecond = 10.0F, .punctuationPause = 0.0F});
    fixture.level.world().get<TypedText>(box).show("A[img=coin]B");
    std::vector<std::string> shown;
    for (int i = 0; i < 3; ++i) {
        fixture.level.time().advance(0.1001F, 0.1001F);
        fixture.level.run(ecs::Phase::Update);
        shown.push_back(fixture.level.world().get<Text>(box).text);
    }
    CHECK(shown == std::vector<std::string>{"A", "A[img=coin]", "A[img=coin]B"});
}

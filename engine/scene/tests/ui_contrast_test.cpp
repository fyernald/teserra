// Contrast of UI text (#771): the WCAG ratio of two colors, and the audit that lists the texts of a UI that
// are hard to read against the sprite behind them.

#include <teserra/scene/ui_contrast.hpp>

#include <teserra/ecs/world.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

constexpr Color kBlack{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};

Color grey(f32 value, f32 alpha = 1.0F) {
    return {.r = value, .g = value, .b = value, .a = alpha};
}

// A panel of `tint` in the UI, or a child of `parent`.
ecs::Entity addPanel(Scene& level, Color tint, ecs::Entity parent = {}) {
    const ecs::Entity panel = level.spawn();
    level.add<UiRect>(panel);
    level.add<SpriteRenderer>(panel, SpriteRenderer{.tint = tint});
    if (!parent.isNull()) {
        setParent(level.world(), panel, parent);
    }
    return panel;
}

// A text in the UI, a child of `parent` when there is one.
ecs::Entity addText(Scene& level, Color color, f32 size, ecs::Entity parent = {},
                    std::string words = "Score") {
    const ecs::Entity entity = level.spawn();
    level.add<UiRect>(entity);
    level.add<Text>(entity, Text{.text = std::move(words), .size = size, .color = color});
    if (!parent.isNull()) {
        setParent(level.world(), entity, parent);
    }
    return entity;
}

} // namespace

TEST_CASE("contrastRatio: black on white is 21 : 1, the same either way round, and equal colors are 1 : 1",
          "[scene][ui_contrast]") {
    CHECK(contrastRatio(kBlack, kWhite) == Approx(21.0F));
    CHECK(contrastRatio(kWhite, kBlack) == Approx(21.0F));
    CHECK(contrastRatio(grey(0.3F), grey(0.3F)) == Approx(1.0F));
    // A middle grey against white: (1 + 0.05) / (0.5 + 0.05).
    CHECK(contrastRatio(kWhite, grey(0.5F)) == Approx(1.05F / 0.55F));
    // Alpha is not part of the ratio.
    CHECK(contrastRatio(grey(0.0F, 0.2F), kWhite) == Approx(21.0F));
    CHECK(kContrastAA < kContrastAAA);
    CHECK(kContrastAALarge < kContrastAA);
}

TEST_CASE("relativeLuminance: weights green most and clamps", "[scene][ui_contrast]") {
    CHECK(relativeLuminance(kBlack) == Approx(0.0F));
    CHECK(relativeLuminance(kWhite) == Approx(1.0F));
    CHECK(relativeLuminance({.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F}) == Approx(0.7152F));
    CHECK(relativeLuminance({.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}) == Approx(0.2126F));
    CHECK(relativeLuminance(grey(4.0F)) == Approx(1.0F)); // above 1 counts as 1
}

TEST_CASE("compositeOver: blends by the top color's alpha and ends opaque", "[scene][ui_contrast]") {
    const Color half = compositeOver(grey(1.0F, 0.5F), kBlack);
    CHECK(half.r == Approx(0.5F));
    CHECK(half.a == 1.0F);
    CHECK(compositeOver(grey(0.2F, 1.0F), kWhite).r == Approx(0.2F)); // opaque: the top color
    CHECK(compositeOver(grey(0.2F, 0.0F), kWhite).r == Approx(1.0F)); // clear: the bottom color
}

TEST_CASE(
    "collectContrastIssues: a grey text on a grey panel is reported, a white one on a dark panel is not",
    "[scene][ui_contrast]") {
    Scene level("ui");
    const ecs::Entity panel = addPanel(level, grey(0.4F));
    const ecs::Entity faint = addText(level, grey(0.5F), 18.0F, panel);
    addText(level, kWhite, 18.0F, addPanel(level, grey(0.05F)));

    std::vector<ContrastIssue> issues;
    collectContrastIssues(level.world(), issues, kBlack);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].entity == faint);
    CHECK(issues[0].ratio == Approx(contrastRatio(grey(0.5F), grey(0.4F))));
    CHECK(issues[0].required == kContrastAA);
    CHECK(issues[0].size == 18.0F);
    CHECK(issues[0].background.r == Approx(0.4F));
    CHECK(issues[0].text.r == Approx(0.5F));

    collectContrastIssues(level.world(), issues, kBlack); // the list is replaced, not added to
    CHECK(issues.size() == 1);
}

TEST_CASE("collectContrastIssues: large text needs less, and the limits can be set", "[scene][ui_contrast]") {
    Scene level("ui");
    const ecs::Entity panel = addPanel(level, kWhite);
    // 3.5 : 1 against white: under 4.5 for small text, over 3 for large.
    const Color mid = grey(0.25F);
    REQUIRE(contrastRatio(mid, kWhite) > 3.0F);
    REQUIRE(contrastRatio(mid, kWhite) < 4.5F);
    const ecs::Entity small = addText(level, mid, 18.0F, panel);
    addText(level, mid, 30.0F, panel);

    std::vector<ContrastIssue> issues;
    collectContrastIssues(level.world(), issues, kBlack);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].entity == small);

    collectContrastIssues(level.world(), issues, kBlack, {.normal = kContrastAAA, .large = kContrastAAA});
    CHECK(issues.size() == 2);
    collectContrastIssues(level.world(), issues, kBlack, {.normal = 2.0F, .large = 2.0F});
    CHECK(issues.empty());
}

TEST_CASE("collectContrastIssues: the background is the nearest opaque-enough sprite, blended over the ones "
          "behind it",
          "[scene][ui_contrast]") {
    Scene level("ui");
    // A dark window with a faint white veil child (alpha 0.2: ignored) holding a white text.
    const ecs::Entity window = addPanel(level, grey(0.05F));
    const ecs::Entity veil = addPanel(level, grey(1.0F, 0.2F), window);
    addText(level, kWhite, 18.0F, veil);
    std::vector<ContrastIssue> issues;
    collectContrastIssues(level.world(), issues,
                          kWhite); // the camera's white would hide it if the window did not
    CHECK(issues.empty());

    // A translucent dark panel (alpha 0.5) over a white window: the text sees the grey they make.
    const ecs::Entity white = addPanel(level, kWhite);
    const ecs::Entity glass = addPanel(level, grey(0.0F, 0.5F), white);
    const ecs::Entity text = addText(level, grey(0.6F), 18.0F, glass);
    collectContrastIssues(level.world(), issues, kBlack);
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].entity == text);
    CHECK(issues[0].background.r == Approx(0.5F));
}

TEST_CASE("collectContrastIssues: a text on no sprite is measured against the camera's clear color",
          "[scene][ui_contrast]") {
    Scene level("ui");
    const ecs::Entity camera = level.spawn();
    level.add<Camera>(camera, Camera{.clearColor = grey(0.9F)});
    const ecs::Entity text = addText(level, grey(0.95F), 20.0F);

    std::vector<ContrastIssue> issues;
    collectContrastIssues(level.world(), issues); // the first camera's clear color
    REQUIRE(issues.size() == 1);
    CHECK(issues[0].entity == text);
    CHECK(issues[0].background.r == Approx(0.9F));
    collectContrastIssues(level.world(), issues, kBlack); // against black it is fine
    CHECK(issues.empty());
}

TEST_CASE("collectContrastIssues: hidden, empty and transparent texts, and texts outside the UI, are skipped",
          "[scene][ui_contrast]") {
    Scene level("ui");
    const ecs::Entity panel = addPanel(level, grey(0.5F));
    const ecs::Entity hidden = addText(level, grey(0.5F), 18.0F, panel);
    level.world().get<Text>(hidden).visible = false;
    const ecs::Entity hiddenRect = addText(level, grey(0.5F), 18.0F, panel);
    level.world().get<UiRect>(hiddenRect).visible = false;
    addText(level, grey(0.5F), 18.0F, panel, {});   // no words
    addText(level, grey(0.5F, 0.0F), 18.0F, panel); // clear
    const ecs::Entity world = level.spawn();        // a world text, no UiRect
    level.add<Text>(world, Text{.text = "Hero", .color = grey(0.5F)});

    std::vector<ContrastIssue> issues;
    collectContrastIssues(level.world(), issues, kBlack);
    CHECK(issues.empty());
}

TEST_CASE("highContrastTextColor: keeps a color with enough contrast, else black or white",
          "[scene][ui_contrast]") {
    CHECK(highContrastTextColor(kBlack, kWhite) == kBlack);
    // Light grey on white is faint: black stands out more.
    CHECK(highContrastTextColor(grey(0.8F), kWhite) == kBlack);
    // Dark grey on black: white.
    CHECK(highContrastTextColor(grey(0.05F), kBlack) == kWhite);
    // A middle grey background: the side with the larger ratio wins, and the alpha of the text stays.
    CHECK(highContrastTextColor(grey(0.45F, 0.5F), grey(0.4F)) ==
          Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.5F});
    // The limit can be asked for: black on a dark grey is 5 : 1, enough for 3 : 1 and not for 7 : 1.
    CHECK(highContrastTextColor(grey(0.0F), grey(0.2F), 3.0F) == grey(0.0F));
    CHECK(highContrastTextColor(grey(0.1F), grey(0.2F), 3.0F) == kBlack);
    CHECK(highContrastTextColor(grey(0.1F), grey(0.8F), 3.0F) == grey(0.1F));
}

TEST_CASE("Backdrop: layers blend nearest on top, and an opaque sprite ends the walk",
          "[scene][ui_contrast]") {
    Backdrop backdrop(0.5F);
    CHECK(backdrop.add(true, grey(1.0F, 0.5F))); // a half-covering white panel on the text's entity
    CHECK(backdrop.add(false, kWhite));          // hidden: not a background
    CHECK(backdrop.add(true, grey(1.0F, 0.2F))); // fainter than the limit: ignored
    CHECK_FALSE(backdrop.add(true, grey(0.0F))); // opaque black: nothing farther shows
    const Color result = backdrop.over(grey(0.5F));
    // The black is blended over the base (black), then the half white over it: 0.5.
    CHECK(result.r == Approx(0.5F));
    CHECK(result.a == Approx(1.0F));
}

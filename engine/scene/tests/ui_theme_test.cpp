// UI themes (ADR-0044, #592): a theme file's tokens, styles, classes that fall back to their parents, the
// theme it extends and its high-contrast layer, the errors that name what is wrong, and the system that
// writes a style into the widgets when the class, the theme or the look changes, and leaves a game's own
// edits.

#include <teserra/scene/ui_theme.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <string_view>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr std::string_view kDark = R"({
  "version": 1,
  "font": "assets://fonts/ui.tfont",
  "colors": { "text": "#ffffff", "accent": "#ff0000", "panel": "#00000080" },
  "styles": {
    "button": {
      "sprite": { "path": "assets://ui/button.png", "slice": [6, 4, 6, 4], "unitsPerTexel": 2 },
      "states": { "normal": { "tint": "#808080" }, "focused": { "tint": "$accent" }, "on": { "tint": "#00ff00" } },
      "text": "$text"
    },
    "button.primary": { "states": { "normal": { "tint": "$accent" } } },
    "panel": { "tint": "$panel" },
    "label.title": { "text": "$accent", "size": 28 },
    "button.label": { "text": "$text", "states": { "hovered": { "text": "$accent" }, "disabled": { "text": "#000000" } } },
    "slider": { "fill": "#0000ff" }
  },
  "highContrast": {
    "colors": { "accent": "#ffff00" },
    "styles": { "panel": { "tint": "#000000" } }
  }
})";

UiTheme parsed(std::string_view json, const UiTheme::BaseLookup& base = {}) {
    Result<UiTheme> theme = UiTheme::parse(json, base);
    if (!theme) {
        FAIL(theme.error().message);
    }
    return std::move(*theme);
}

std::string errorOf(std::string_view json) {
    const Result<UiTheme> theme = UiTheme::parse(json);
    REQUIRE_FALSE(theme.has_value());
    CHECK(theme.error().code == ErrorCode::InvalidData);
    return theme.error().message;
}

Color state(const UiStyleDef& style, UiStyleState which) {
    return style.states[static_cast<usize>(which)].value_or(
        Color{.r = -1.0F, .g = -1.0F, .b = -1.0F, .a = -1.0F});
}

Color stateText(const UiStyleDef& style, UiStyleState which) {
    return style.stateText[static_cast<usize>(which)].value_or(
        Color{.r = -1.0F, .g = -1.0F, .b = -1.0F, .a = -1.0F});
}

constexpr Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kYellow{.r = 1.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F};

} // namespace

TEST_CASE("UI theme: hex colors are sRGB, tokens resolve and every entry of a style is read",
          "[scene][ui][theme]") {
    const UiTheme theme = parsed(kDark);
    const UiStyleDef button = theme.style("button");
    CHECK(state(button, UiStyleState::Focused) == kRed);
    // 0x80 in sRGB is about 0.216 linear.
    CHECK(state(button, UiStyleState::Normal).r == Approx(0.2158605F));
    CHECK(state(button, UiStyleState::On).g == Approx(1.0F));
    CHECK_FALSE(button.states[static_cast<usize>(UiStyleState::Pressed)].has_value());
    CHECK(button.text == Color{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F});
    const UiStyleSprite sprite = button.sprite.value_or(UiStyleSprite{});
    CHECK(sprite.path == "assets://ui/button.png");
    CHECK(sprite.slice == Vec4{6.0F, 4.0F, 6.0F, 4.0F});
    CHECK(sprite.unitsPerTexel == 2.0F);
    CHECK(button.fontPath == "assets://fonts/ui.tfont"); // the theme's font, under every class

    CHECK(theme.style("panel").tint.value_or(Color{}).a == Approx(128.0F / 255.0F)); // alpha is not sRGB
    CHECK(theme.style("slider").fill.value_or(Color{}).b == Approx(1.0F));
    CHECK(theme.style("label.title").size == 28.0F);
    CHECK(theme.color("accent") == kRed);
    CHECK_FALSE(theme.color("missing").has_value());

    // A state's text color, with or without a tint; a class without one names none.
    const UiStyleDef label = theme.style("button.label");
    CHECK(stateText(label, UiStyleState::Hovered) == kRed);
    CHECK(stateText(label, UiStyleState::Disabled) == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
    CHECK_FALSE(label.stateText[static_cast<usize>(UiStyleState::Normal)].has_value());
    CHECK(state(label, UiStyleState::Focused) == kRed); // the tints of "button" still reach it
    CHECK(std::ranges::none_of(button.stateText, [](const auto& color) { return color.has_value(); }));
    const UiStyleDef both = parsed(R"({"version": 1, "styles": {"tab": {"states": {
        "pressed": {"tint": "#808080", "text": "#ff0000"}}}}})")
                                .style("tab");
    CHECK(state(both, UiStyleState::Pressed).r == Approx(0.2158605F));
    CHECK(stateText(both, UiStyleState::Pressed) == kRed);
}

TEST_CASE("UI theme: a class falls back to its parent and names only what it changes", "[scene][ui][theme]") {
    const UiTheme theme = parsed(kDark);
    const UiStyleDef primary = theme.style("button.primary");
    CHECK(state(primary, UiStyleState::Normal) == kRed);
    CHECK(state(primary, UiStyleState::Focused) == kRed); // the button's
    CHECK(primary.sprite.has_value());
    // A class the theme lacks looks like its parent; one with no parent at all gets only the theme's font.
    CHECK(state(theme.style("button.primary.large"), UiStyleState::Normal) == kRed);
    const UiStyleDef unknown = theme.style("checkbox");
    CHECK_FALSE(unknown.sprite.has_value());
    CHECK_FALSE(unknown.text.has_value());
    CHECK(unknown.fontPath == "assets://fonts/ui.tfont");
    CHECK(theme.hasStyle("button.primary"));
    CHECK_FALSE(theme.hasStyle("button.primary.large"));
}

TEST_CASE("UI theme: the high-contrast layer replaces the tokens and styles it names", "[scene][ui][theme]") {
    const UiTheme theme = parsed(kDark);
    REQUIRE(theme.hasHighContrast());
    // The token changes everywhere it is used, the panel's own tint is replaced, the rest stays.
    CHECK(state(theme.style("button", true), UiStyleState::Focused) == kYellow);
    CHECK(state(theme.style("button.primary", true), UiStyleState::Normal) == kYellow);
    CHECK(theme.style("panel", true).tint == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
    CHECK(theme.style("label.title", true).size == 28.0F);
    CHECK(theme.color("accent", true) == kYellow);

    const UiTheme plain = parsed(R"({"version": 1, "styles": {"panel": {"tint": "#ff0000"}}})");
    CHECK_FALSE(plain.hasHighContrast());
    CHECK(plain.style("panel", true).tint == kRed); // without a layer, high contrast looks the same
}

TEST_CASE("UI theme: a theme that extends another replaces what it names, entry by entry",
          "[scene][ui][theme]") {
    const UiTheme base = parsed(kDark);
    const std::map<std::string, const UiTheme*, std::less<>> loaded{{"assets://ui/dark.tuitheme", &base}};
    const auto lookup = [&](std::string_view path) -> const UiTheme* {
        const auto found = loaded.find(path);
        return found != loaded.end() ? found->second : nullptr;
    };
    const UiTheme light = parsed(R"({
      "version": 1, "extends": "assets://ui/dark.tuitheme",
      "colors": { "text": "#000000" },
      "styles": { "button": { "states": { "focused": { "tint": "#0000ff" } } } }
    })",
                                 lookup);
    CHECK(light.extends() == "assets://ui/dark.tuitheme");
    const UiStyleDef button = light.style("button");
    CHECK(state(button, UiStyleState::Focused) == Color{.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 1.0F});
    CHECK(state(button, UiStyleState::Normal).r == Approx(0.2158605F));      // the base's
    CHECK(button.text == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}); // its token, its own value
    CHECK(button.sprite.has_value());
    // The base's high-contrast layer, under the new file.
    CHECK(light.hasHighContrast());
    CHECK(state(light.style("button.primary", true), UiStyleState::Normal) == kYellow);

    const Result<UiTheme> orphan =
        UiTheme::parse(R"({"version": 1, "extends": "assets://ui/gone.tuitheme"})", lookup);
    REQUIRE_FALSE(orphan.has_value());
    CHECK_THAT(orphan.error().message, ContainsSubstring("assets://ui/gone.tuitheme"));
}

TEST_CASE("UI theme: what is wrong is named", "[scene][ui][theme]") {
    CHECK_THAT(errorOf("[1]"), ContainsSubstring("\"version\" 1"));
    CHECK_THAT(errorOf(R"({"version": 2})"), ContainsSubstring("\"version\" 1"));
    CHECK_THAT(errorOf(R"({"version": 1, "colours": {}})"), ContainsSubstring("\"colours\""));
    CHECK_THAT(errorOf(R"({"version": 1, "colors": {"text": "white"}})"), ContainsSubstring("\"text\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"button": {"tnit": "#ffffff"}}})"),
               ContainsSubstring("\"button\" has no entry \"tnit\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"button": {"tint": "#ffff"}}})"),
               ContainsSubstring("\"button\": \"tint\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"button": {"states": {"held": {"tint": "#ffffff"}}}}})"),
               ContainsSubstring("no state \"held\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"button": {"tint": "$accent"}}})"),
               ContainsSubstring("\"$accent\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"button": {"states": {"hovered": {}}}}})"),
               ContainsSubstring("\"tint\", a \"text\" or both"));
    CHECK_THAT(
        errorOf(R"({"version": 1, "styles": {"button": {"states": {"hovered": {"glow": "#ffffff"}}}}})"),
        ContainsSubstring("\"tint\", a \"text\" or both"));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"toggle": {"states": {"on": {"text": "#ffffff"}}}}})"),
               ContainsSubstring("no text color of its own"));
    CHECK_THAT(
        errorOf(
            R"({"version": 1, "styles": {"toggle": {"states": {"on": {"tint": "#ffffff", "replace": 1}}}}})"),
        ContainsSubstring("\"replace\", true or false"));
    CHECK_THAT(
        errorOf(
            R"({"version": 1, "styles": {"button": {"states": {"hovered": {"tint": "#ffffff", "replace": true}}}}})"),
        ContainsSubstring("\"tint\", a \"text\" or both"));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"button": {"states": {"hovered": {"text": "$glow"}}}}})"),
               ContainsSubstring("hovered.text"));
    CHECK_THAT(
        errorOf(R"({"version": 1, "styles": {"panel": {"sprite": {"path": "a.png", "slice": [1, 2]}}}})"),
        ContainsSubstring("\"slice\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {"label": {"size": -3}}})"),
               ContainsSubstring("\"size\""));
    CHECK_THAT(errorOf(R"({"version": 1, "styles": {".label": {}}})"), ContainsSubstring("class name"));
}

namespace {

// A scene with the theme of kDark, made in code, and a button, a panel, a slider and a title label.
struct ThemedScene {
    ThemedScene() {
        dark = registry.load<UiTheme>("game://dark.tuitheme", [] { return UiTheme::parse(kDark); });
        level.world().resource<UiThemeSettings>().theme = dark;
        button = widget("button.primary");
        level.add<UiButton>(button);
        level.add<SpriteRenderer>(button);
        level.add<UiToggle>(button);
        panel = widget("panel");
        level.add<SpriteRenderer>(panel);
        slider = widget("slider");
        level.add<UiSlider>(slider);
        title = widget("label.title");
        level.add<Text>(title, Text{.text = "Settings"});
    }

    ecs::Entity widget(std::string styleClass) {
        const ecs::Entity entity = level.spawn();
        level.add<UiRect>(entity, UiRect::anchored({0.5F, 0.5F}, {}, {100.0F, 40.0F}));
        level.add<UiStyle>(entity, UiStyle{.styleClass = std::move(styleClass)});
        return entity;
    }

    void frame() { level.run(ecs::Phase::PreUpdate); }

    template <typename T>
    T& get(ecs::Entity entity) {
        return level.world().get<T>(entity);
    }

    assets::AssetRegistry registry;
    assets::Asset<UiTheme> dark;
    Scene level{"menu"};
    ecs::Entity button;
    ecs::Entity panel;
    ecs::Entity slider;
    ecs::Entity title;
};

} // namespace

TEST_CASE("UI theme system: a style reaches the components the widgets read", "[scene][ui][theme]") {
    ThemedScene scene;
    scene.frame();

    const UiButton& button = scene.get<UiButton>(scene.button);
    CHECK(button.normal == kRed);
    CHECK(button.focused == kRed);
    CHECK(button.pressed == UiButton{}.pressed); // the theme names no pressed color
    CHECK(scene.get<UiToggle>(scene.button).onColor.g == Approx(1.0F));
    // The nine-slice is added; the texture of a theme read without a registry is left.
    REQUIRE(scene.level.world().tryGet<UiNineSlice>(scene.button) != nullptr);
    CHECK(scene.get<UiNineSlice>(scene.button).border == Vec4{6.0F, 4.0F, 6.0F, 4.0F});
    CHECK(scene.get<UiNineSlice>(scene.button).unitsPerTexel == 2.0F);
    CHECK(scene.get<SpriteRenderer>(scene.panel).tint.a == Approx(128.0F / 255.0F));
    CHECK(scene.get<UiSlider>(scene.slider).fill.b == Approx(1.0F));
    CHECK(scene.get<Text>(scene.title).color == kRed);
    CHECK(scene.get<Text>(scene.title).size == 28.0F);
}

TEST_CASE("UI theme system: an \"on\" that replaces gives a toggle that is on that color itself",
          "[scene][ui][theme]") {
    constexpr std::string_view kTabs = R"({
      "version": 1,
      "styles": {
        "tab": { "states": { "normal": { "tint": "#202020" }, "on": { "tint": "#ff0000", "replace": true } } },
        "tab.plain": { "states": { "normal": { "tint": "#404040" } } }
      }
    })";
    const UiTheme theme = parsed(kTabs);
    CHECK(theme.style("tab").onReplaces == true);
    CHECK(theme.style("tab.plain").onReplaces == true); // from the class it falls back to
    CHECK_FALSE(parsed(kDark).style("button").onReplaces.has_value());

    assets::AssetRegistry registry;
    Scene level{"tabs"};
    level.world().resource<UiThemeSettings>().theme =
        registry.load<UiTheme>("game://tabs.tuitheme", [&] { return UiTheme::parse(kTabs); });
    const ecs::Entity tab = level.spawn();
    level.add<UiRect>(tab, UiRect::anchored({0.5F, 0.5F}, {}, {100.0F, 40.0F}));
    level.add<UiStyle>(tab, UiStyle{.styleClass = "tab"});
    level.add<UiButton>(tab);
    level.add<SpriteRenderer>(tab);
    level.add<UiToggle>(tab, UiToggle{.on = true});
    level.run(ecs::Phase::PreUpdate);
    const UiToggle& toggle = level.world().get<UiToggle>(tab);
    CHECK(toggle.onReplaces);
    CHECK(toggle.onColor == kRed);
    CHECK(level.world().get<SpriteRenderer>(tab).tint == kRed); // not red times the gray
}

TEST_CASE("UI theme system: a label's colors in its button's states", "[scene][ui][theme]") {
    ThemedScene scene;
    ecs::World& world = scene.level.world();
    const ecs::Entity label = scene.widget("button.label");
    world.add<Text>(label, Text{.text = "Play"});
    setParent(world, label, scene.button);
    // A label that already follows its button takes the style's "text" in the states it does not name.
    const ecs::Entity plain = scene.widget("label.title");
    world.add<Text>(plain, Text{.text = "Back"});
    world.add<UiTextStates>(plain);
    setParent(world, plain, scene.button);
    scene.frame();

    const Color white{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    REQUIRE(world.tryGet<UiTextStates>(label) != nullptr); // added, since the style names a state's text
    const UiTextStates& states = world.get<UiTextStates>(label);
    CHECK(states.normal == white);
    CHECK(states.hovered == kRed);
    CHECK(states.pressed == white);
    CHECK(states.focused == white);
    CHECK(states.disabledColor == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
    const UiTextStates& titled = world.get<UiTextStates>(plain);
    CHECK(titled.normal == kRed);
    CHECK(titled.hovered == kRed);
    CHECK(titled.disabledColor == kRed);
    CHECK(world.tryGet<UiTextStates>(scene.title) == nullptr); // a label outside any button gets none

    // The widget system shows them as the button's state changes.
    scene.get<UiButton>(scene.button).disabled = true;
    scene.frame();
    CHECK(scene.get<Text>(label).color == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
    CHECK(scene.get<Text>(plain).color == kRed);

    SECTION("keep protects the state colors with the text") {
        scene.get<UiTextStates>(label).hovered = kYellow;
        scene.get<UiStyle>(label).keep = static_cast<u32>(UiStyleKeep::Text);
        world.resource<AccessibilitySettings>().highContrast = true; // restyles every widget
        scene.frame();
        CHECK(scene.get<UiTextStates>(label).hovered == kYellow);
    }
}

TEST_CASE("UI theme system: a game's edit stays until something changes, and keep protects for good",
          "[scene][ui][theme]") {
    ThemedScene scene;
    scene.frame();
    scene.get<SpriteRenderer>(scene.panel).tint = kYellow; // the game's own color
    scene.get<Text>(scene.title).color = kYellow;
    scene.get<UiStyle>(scene.title).keep = static_cast<u32>(UiStyleKeep::Text);
    scene.frame();
    CHECK(scene.get<SpriteRenderer>(scene.panel).tint == kYellow);
    CHECK(scene.get<Text>(scene.title).color == kYellow);

    SECTION("high contrast restyles every widget, but not the kept text") {
        scene.level.world().resource<AccessibilitySettings>().highContrast = true;
        scene.frame();
        CHECK(scene.get<SpriteRenderer>(scene.panel).tint ==
              Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
        CHECK(scene.get<UiButton>(scene.button).normal == kYellow);
        CHECK(scene.get<Text>(scene.title).color == kYellow);
    }
    SECTION("another class restyles that widget") {
        scene.get<UiStyle>(scene.panel).styleClass = "button";
        scene.frame();
        CHECK(scene.get<SpriteRenderer>(scene.panel).tint == kYellow); // "button" names no tint
        CHECK(scene.level.world().tryGet<UiNineSlice>(scene.panel) != nullptr);
    }
    SECTION("another theme restyles every widget") {
        scene.level.world().resource<UiThemeSettings>().theme =
            scene.registry.load<UiTheme>("game://flat.tuitheme", [] {
                return UiTheme::parse(R"({"version": 1, "styles": {"panel": {"tint": "#ff0000"}}})");
            });
        scene.frame();
        CHECK(scene.get<SpriteRenderer>(scene.panel).tint == kRed);
    }
    SECTION("without a theme nothing is touched") {
        scene.level.world().resource<UiThemeSettings>().theme = {};
        scene.get<UiStyle>(scene.panel).styleClass = "button";
        scene.frame();
        CHECK(scene.get<SpriteRenderer>(scene.panel).tint == kYellow);
    }
}

TEST_CASE("UI theme loader: a file loads the theme it extends, and a reload restyles the widgets",
          "[scene][ui][theme][assets]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addTextFile(
        "/game/ui/base.tuitheme",
        R"({"version": 1, "colors": {"panel": "#ff0000"}, "styles": {"panel": {"tint": "$panel"}}})");
    files.addTextFile(
        "/game/ui/game.tuitheme",
        R"({"version": 1, "extends": "assets://ui/base.tuitheme", "styles": {"label": {"size": 20}}})");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registerUiThemeLoader(registry);
    const assets::Asset<UiTheme> theme = registry.load<UiTheme>("assets://ui/game.tuitheme");
    REQUIRE(theme.isReady());
    REQUIRE_FALSE(theme.isFallback());
    CHECK(theme.get().style("panel").tint == kRed);
    CHECK(theme.get().style("label").size == 20.0F);

    Scene level{"menu"};
    level.world().resource<UiThemeSettings>().theme = theme;
    const ecs::Entity panel = level.spawn();
    level.add<UiRect>(panel, UiRect::anchored({0.5F, 0.5F}, {}, {100.0F, 40.0F}));
    level.add<SpriteRenderer>(panel);
    level.add<UiStyle>(panel, UiStyle{.styleClass = "panel"});
    level.run(ecs::Phase::PreUpdate);
    CHECK(level.world().get<SpriteRenderer>(panel).tint == kRed);

    // The file changes while the game runs: the panel follows it the next frame.
    files.addTextFile(
        "/game/ui/game.tuitheme",
        R"({"version": 1, "extends": "assets://ui/base.tuitheme", "colors": {"panel": "#ffff00"}})");
    REQUIRE(registry.reload(theme.id()).has_value());
    level.run(ecs::Phase::PreUpdate);
    CHECK(level.world().get<SpriteRenderer>(panel).tint == kYellow);

    // A file that is not a good theme is refused, and the theme and the panel keep their look.
    files.addTextFile("/game/ui/game.tuitheme", R"({"version": 1, "styles": {"panel": {"tint": "$gone"}}})");
    CHECK_FALSE(registry.reload(theme.id()).has_value());
    level.run(ecs::Phase::PreUpdate);
    CHECK(theme.get().style("panel").tint == kYellow);
    CHECK(level.world().get<SpriteRenderer>(panel).tint == kYellow);
}

namespace {

// Whether two colors are the same to within what an sRGB byte rounds to.
bool near(const Color& a, const Color& b) {
    constexpr f32 kByte = 0.01F;
    return std::abs(a.r - b.r) < kByte && std::abs(a.g - b.g) < kByte && std::abs(a.b - b.b) < kByte &&
           std::abs(a.a - b.a) < kByte;
}

} // namespace

TEST_CASE("UI theme: the engine's own theme has the widgets' default colors and a high-contrast layer",
          "[scene][ui][theme]") {
    const UiTheme theme = parsed(defaultUiThemeText());
    const UiButton defaults;
    for (const char* name : {"button", "button.primary", "toggle", "slider", "input"}) {
        INFO(name);
        const UiStyleDef style = theme.style(name);
        CHECK(near(state(style, UiStyleState::Normal), defaults.normal));
        CHECK(near(state(style, UiStyleState::Hovered), defaults.hovered));
        CHECK(near(state(style, UiStyleState::Pressed), defaults.pressed));
        CHECK(near(state(style, UiStyleState::Focused), defaults.focused));
        CHECK(near(state(style, UiStyleState::Disabled), defaults.disabledColor));
    }
    CHECK(near(state(theme.style("toggle"), UiStyleState::On), UiToggle{}.onColor));
    CHECK(near(theme.style("slider").fill.value_or(Color{}), UiSlider{}.fill));
    CHECK(near(theme.style("progress").fill.value_or(Color{}), UiProgressBar{}.fill));
    CHECK(theme.style("label").text == Text{}.color);
    CHECK(theme.style("button.label").stateText[static_cast<usize>(UiStyleState::Disabled)].has_value());
    CHECK(theme.style("panel").tint.value_or(Color{}).a < 1.0F); // a dark glass
    CHECK(theme.style("label").fontPath.empty());                // texts keep the App's default font

    REQUIRE(theme.hasHighContrast());
    CHECK(state(theme.style("button", true), UiStyleState::Focused) == kYellow);
    CHECK(theme.style("panel", true).tint == Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F});
}

namespace {

// A loader of textures or fonts that only counts what it is asked for; every file of it fails.
template <typename T>
class CountingLoader final : public assets::AssetLoader<T> {
public:
    explicit CountingLoader(std::vector<std::string>& asked)
        : m_asked(&asked) {}
    [[nodiscard]] std::string_view typeName() const override { return "Counted"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<T> load(assets::AssetLoadContext& context,
                                 std::span<const std::byte> /*bytes*/) override {
        m_asked->emplace_back(context.path());
        return Unexpected(
            Error{.code = ErrorCode::InvalidData, .module = Module::Scene, .message = "no device"});
    }

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"png", "ttf"};
    std::vector<std::string>* m_asked;
};

} // namespace

TEST_CASE("UI theme loader: a theme in the background brings all that it names with it",
          "[scene][ui][theme][assets][async]") {
    const test::LogCapture logs;
    test::MemoryFileSystem files;
    files.addTextFile("/game/base.tuitheme",
                      R"({"version": 1, "styles": {"panel": {"sprite": {"path": "assets://base.png"}}}})");
    files.addTextFile("/game/game.tuitheme",
                      R"({"version": 1, "extends": "assets://base.tuitheme", "font": "assets://all.ttf",
                          "styles": {"button": {"sprite": {"path": "assets://button.png"}},
                                     "label": {"font": "assets://label.ttf"}},
                          "highContrast": {
                              "styles": {"button": {"sprite": {"path": "assets://contrast.png"}}}}})");
    for (const char* name : {"base.png", "button.png", "contrast.png", "all.ttf", "label.ttf"}) {
        files.addTextFile(std::string("/game/") + name, "x");
    }
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registerUiThemeLoader(registry);
    std::vector<std::string> asked;
    registry.registerLoader<renderer::Texture>(std::make_unique<CountingLoader<renderer::Texture>>(asked));
    registry.registerLoader<renderer::Font>(std::make_unique<CountingLoader<renderer::Font>>(asked));

    const assets::Asset<UiTheme> theme = registry.loadAsync<UiTheme>("assets://game.tuitheme");
    registry.waitForLoads();
    REQUIRE(theme.isLoaded());
    CHECK(theme.get().extends() == "assets://base.tuitheme");
    CHECK(theme.get().style("button").sprite.has_value());
    std::ranges::sort(asked);
    CHECK(asked == std::vector<std::string>{"assets://all.ttf", "assets://base.png", "assets://button.png",
                                            "assets://contrast.png", "assets://label.ttf"});
    // Both themes and the five files, each of them a load in the background.
    CHECK(registry.loadProgress().total == 7);
}

TEST_CASE("UI theme: the engine's own theme loads once by its path, and a game's theme extends it",
          "[scene][ui][theme][assets]") {
    test::MemoryFileSystem files;
    files.addTextFile("/game/ui/game.tuitheme",
                      R"({"version": 1, "extends": "engine://ui/default.tuitheme",
                          "colors": {"focused": "#ff0000"}, "styles": {"panel": {"tint": "#ffff00"}}})");
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game"));
    assets::AssetRegistry registry{{.mounts = &mounts}};
    registerUiThemeLoader(registry);
    const assets::Asset<UiTheme> engine = loadDefaultUiTheme(registry);
    REQUIRE(engine.isReady());
    CHECK(loadDefaultUiTheme(registry).id() == engine.id());
    CHECK(registry.load<UiTheme>(kDefaultUiThemePath).id() == engine.id()); // no file is read for it

    const assets::Asset<UiTheme> game = registry.load<UiTheme>("assets://ui/game.tuitheme");
    REQUIRE(game.isReady());
    REQUIRE_FALSE(game.isFallback());
    CHECK(state(game.get().style("button"), UiStyleState::Focused) == kRed); // its token over the engine's
    CHECK(near(state(game.get().style("button"), UiStyleState::Normal), UiButton{}.normal));
    CHECK(game.get().style("panel").tint == kYellow);
    CHECK(game.get().extends() == kDefaultUiThemePath);
}

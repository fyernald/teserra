#pragma once

// UI themes (ADR-0044, docs/architecture/ecs.md#ui-themes, #592): one asset that says how every widget of a
// class looks, so a change in one file reaches every button, panel and label that uses it, and a player can
// switch between looks while the game runs.
//
//   level.world().resource<UiThemeSettings>().theme = assets.load<UiTheme>("assets://ui/dark.tuitheme");
//   level.add<UiStyle>(play, UiStyle{.styleClass = "button.primary"});
//
// A `.tuitheme` file holds color tokens, styles by class name and, optionally, a high-contrast layer and the
// theme it extends:
//
//   {
//     "version": 1,
//     "extends": "assets://ui/base.tuitheme",
//     "colors": { "text": "#f2f2f2", "accent": "#e8c170" },
//     "styles": {
//       "button": { "states": { "normal": { "tint": "#bfbfbf" }, "focused": { "tint": "$accent" } } },
//       "button.label": { "text": "$text", "states": { "disabled": { "text": "#808080" } } },
//       "label.title": { "text": "$accent", "size": 28 }
//     },
//     "highContrast": { "colors": { "text": "#ffffff" } }
//   }
//
// uiThemeSystem() writes a style into the components the widgets already read (a button's state colors, a
// sprite's texture and tint, a nine-slice, a text's color, size and font, and its color in each state of the
// button it is in) when something changes: the class, the theme or its file, or
// AccessibilitySettings::highContrast. A game's own edit stays until the next change, and UiStyle::keep
// protects the parts a game always sets itself.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/font.hpp>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::ecs {
class SystemContext;
} // namespace teserra::ecs

namespace teserra::scene {

/// The version of the `.tuitheme` format this build reads and writes.
inline constexpr i64 kUiThemeFileVersion = 1;

/// A state of a widget that a style can tint: the five of a button, and a toggle that is on.
enum class UiStyleState : u8 {
    Normal,
    Hovered,
    Pressed,
    Focused,
    Disabled,
    On,
};

/// The number of UiStyleState values.
inline constexpr usize kUiStyleStateCount = 6;

/// The name of `state` in a theme file: "normal", "hovered", "pressed", "focused", "disabled", "on".
[[nodiscard]] std::string_view uiStyleStateName(UiStyleState state) noexcept;

/// The picture of a style: a texture and, for a panel that keeps its borders, its nine-slice.
struct UiStyleSprite {
    /// The texture's path, as the file names it.
    std::string path;
    /// The texture, once the loader has loaded it; a style read without a registry has a null one.
    assets::Asset<renderer::Texture> texture{};
    /// The borders in texels (left, top, right, bottom), when the picture is nine-sliced.
    std::optional<Vec4> slice{};
    /// UI units per texel of the borders.
    f32 unitsPerTexel = 1.0F;
};

/// What a class looks like, its color tokens resolved to linear colors. An entry that is empty leaves the
/// component it would write as it is.
struct UiStyleDef {
    /// The picture of a sprite (SpriteRenderer::texture) and its UiNineSlice.
    std::optional<UiStyleSprite> sprite{};
    /// The tint of a sprite that is not a button (a button's sprite takes its state's color).
    std::optional<Color> tint{};
    /// The color of each state, by UiStyleState: a UiButton's five colors, and UiToggle::onColor for On.
    std::array<std::optional<Color>, kUiStyleStateCount> states{};
    /// UiToggle::onReplaces: whether the On color is the tint of a toggle that is on, rather than multiplied
    /// with its state's color (`"on": {"tint": ..., "replace": true}`).
    std::optional<bool> onReplaces{};
    /// A Text's color.
    std::optional<Color> text{};
    /// A Text's color in each of a button's five states, by UiStyleState (the On entry is always empty): the
    /// UiTextStates of the text, which follows the state of its button.
    std::array<std::optional<Color>, kUiStyleStateCount> stateText{};
    /// A Text's size, in its units per em.
    std::optional<f32> size{};
    /// A Text's font path, as the file names it; empty for none.
    std::string fontPath{};
    /// The font, once the loader has loaded it.
    assets::Asset<renderer::Font> font{};
    /// The fill of a UiSlider or a UiProgressBar.
    std::optional<Color> fill{};
};

/// A theme: color tokens and the styles of class names, and an optional high-contrast layer over them. A
/// value: the loader makes it from a `.tuitheme` file, and code can parse one too.
class UiTheme {
public:
    /// The theme a file extends, by its path: nullptr if it is not loaded (the file is then refused).
    using BaseLookup = std::function<const UiTheme*(std::string_view path)>;

    /// Reads a theme file. A theme that names "extends" starts from the tokens and styles of the theme
    /// `base` gives for that path and replaces what it names, entry by entry. Fails with InvalidData, naming
    /// the class and the entry, for a file of another version, an entry this build does not know, a color
    /// that is not "#rrggbb", "#rrggbbaa" or a "$token" the theme has, or a base that `base` cannot give.
    [[nodiscard]] static Result<UiTheme> parse(std::string_view json, const BaseLookup& base = {});

    /// The style of `styleClass` ("button.primary"), with the high-contrast layer over it when
    /// `highContrast` is set: the entries of "button", then those "button.primary" names over them, so a
    /// class that the theme lacks looks like its parent. An empty style when none of them is in the theme.
    [[nodiscard]] UiStyleDef style(std::string_view styleClass, bool highContrast = false) const;

    /// Whether the theme has a style of exactly `styleClass`, without falling back to its parent.
    [[nodiscard]] bool hasStyle(std::string_view styleClass) const;
    /// Whether the file has a "highContrast" layer of its own (or extends one that has).
    [[nodiscard]] bool hasHighContrast() const noexcept { return m_hasHighContrast; }
    /// The color of `token` ("accent", without the "$"), in the normal or the high-contrast look.
    [[nodiscard]] std::optional<Color> color(std::string_view token, bool highContrast = false) const;
    /// The path of the theme it extends; empty for none.
    [[nodiscard]] const std::string& extends() const noexcept { return m_extends; }

    /// Gives every sprite and font that a style names its asset, through `texture` and `font` (a loader's
    /// AssetLoadContext). Paths that a base theme already gave keep their asset.
    void loadAssets(const std::function<assets::Asset<renderer::Texture>(std::string_view)>& texture,
                    const std::function<assets::Asset<renderer::Font>(std::string_view)>& font);

    /// A color of a style as the file wrote it: a value, or a token of the theme.
    struct ColorEntry {
        /// The color, when the entry is a value.
        Color value{};
        /// The token's name, without "$", when the entry is a token; empty otherwise.
        std::string token;
    };

private:
    struct StyleEntries {
        std::optional<UiStyleSprite> sprite;
        std::optional<ColorEntry> tint;
        std::array<std::optional<ColorEntry>, kUiStyleStateCount> states{};
        std::optional<bool> onReplaces;
        std::optional<ColorEntry> text;
        std::array<std::optional<ColorEntry>, kUiStyleStateCount> stateText{};
        std::optional<f32> size;
        std::string fontPath;
        assets::Asset<renderer::Font> font{};
        std::optional<ColorEntry> fill;
    };
    struct Layer {
        std::map<std::string, Color, std::less<>> colors;
        std::map<std::string, StyleEntries, std::less<>> styles;
    };

    static void merge(Layer& into, const Layer& over);
    static void merge(StyleEntries& into, const StyleEntries& over);
    [[nodiscard]] static Result<void> checkTokens(const Layer& layer, std::string_view which);
    [[nodiscard]] static UiStyleDef resolve(const StyleEntries& entries, const Layer& layer);

    Layer m_normal;
    // The normal layer with the high-contrast one over it.
    Layer m_highContrast;
    bool m_hasHighContrast = false;
    std::string m_extends;
    // The base theme the file extends, kept loaded.
    std::vector<assets::Asset<UiTheme>> m_bases;

    friend class UiThemeLoader;
};

/// Loads `.tuitheme` files as UiTheme assets, with the textures and fonts they name and the theme they
/// extend. Registered by registerUiThemeLoader().
class UiThemeLoader final : public assets::AssetLoader<UiTheme> {
public:
    /// The name of the asset type in logs.
    [[nodiscard]] std::string_view typeName() const override { return "UiTheme"; }
    /// The file extensions it loads: `tuitheme`.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    /// Reads a theme and loads what it names; an error names the class and the entry that is wrong.
    [[nodiscard]] Result<UiTheme> load(assets::AssetLoadContext& context,
                                       std::span<const std::byte> bytes) override;
    /// Names the theme it extends, its textures and its fonts as dependencies, for a load in the background.
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& context,
                                                        std::span<const std::byte> bytes) const override;
    /// Hot reload: a changed file replaces the theme, and every styled widget follows it the next frame; a
    /// file that is not a good theme leaves the old one. A theme copies the one it extends when it is read,
    /// so a change to the base shows in a theme that extends it once that theme's own file is read again.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      UiTheme& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tuitheme"};
};

/// Registers UiThemeLoader with `registry`; the App does it for its registry.
void registerUiThemeLoader(assets::AssetRegistry& registry);

/// Where the engine's own theme is (ADR-0044): a plain look in tints only, with the widgets' own default
/// colors and a high-contrast layer, which a game assigns as it is or extends with a theme of its own.
inline constexpr std::string_view kDefaultUiThemePath = "engine://ui/default.tuitheme";

/// The text of the engine's own theme, built into the engine: the `.tuitheme` at kDefaultUiThemePath.
[[nodiscard]] std::string_view defaultUiThemeText() noexcept;

/// The engine's own theme in `registry`, made from defaultUiThemeText() the first time and shared after that
/// at kDefaultUiThemePath, so load<UiTheme>() of the path and a theme that names it in "extends" find it with
/// no file. The App loads it when it starts.
[[nodiscard]] assets::Asset<UiTheme> loadDefaultUiTheme(assets::AssetRegistry& registry);

/// The parts of a widget that a theme leaves alone, for UiStyle::keep: the game sets them itself.
enum class UiStyleKeep : u8 {
    /// Tints: a button's state colors, a toggle's on color, a sprite's tint and a fill.
    Tint = 1U << 0U,
    /// The sprite's texture and its nine-slice.
    Sprite = 1U << 1U,
    /// A text's color and size.
    Text = 1U << 2U,
    /// A text's font.
    Font = 1U << 3U,
};

/// Gives the entity the style of a class of the scene's theme (UiThemeSettings): uiThemeSystem() writes it
/// into the entity's widget components when the class, the theme or the high-contrast setting changes. An
/// entity without one is not touched by a theme.
struct UiStyle {
    /// The class: "button", "button.primary", "panel", "label.title". A class the theme lacks falls back to
    /// its parent, the part before the last dot.
    std::string styleClass;
    /// The parts the theme never writes, as UiStyleKeep flags or'ed together.
    u32 keep = 0;

    /// Whether `part` is kept.
    [[nodiscard]] bool keeps(UiStyleKeep part) const noexcept { return (keep & static_cast<u32>(part)) != 0; }
};

/// What uiThemeSystem() applied to an entity last: written by it, not saved.
struct UiStyleApplied {
    /// The class it applied.
    std::string styleClass;
    /// The theme, its version and the high-contrast setting it was applied with.
    u64 themeKey = 0;
};

/// The theme of a scene, a resource of every scene. The App sets it in every scene from App::uiTheme(), but
/// for a scene that keeps a look of its own, as an editor's window does. A null theme styles nothing.
struct UiThemeSettings {
    /// The theme; a theme that is not ready styles nothing until it is.
    assets::Asset<UiTheme> theme{};
    /// Whether the scene keeps `theme`: the App leaves it as the scene set it.
    bool keep = false;
};

/// The name of uiThemeSystem() in a scene's schedule.
inline constexpr std::string_view kUiThemeSystemName = "teserra.ui_theme";
/// The name of its second run, early in PostUpdate, which styles the widgets made during Update.
inline constexpr std::string_view kUiThemeLateSystemName = "teserra.ui_theme.late";

/// Writes the style of each UiStyle entity's class into its widget components when the class, the theme, the
/// theme's file or AccessibilitySettings::highContrast changes (PreUpdate, before the widget system, and
/// again early in PostUpdate for what was made during Update).
void uiThemeSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::UiStyle, "UiStyle");
TESERRA_COMPONENT(teserra::scene::UiStyleApplied, "UiStyleApplied");
TESERRA_COMPONENT(teserra::scene::UiThemeSettings, "UiThemeSettings");
TESERRA_FIELDS(teserra::scene::UiStyle, styleClass, keep);

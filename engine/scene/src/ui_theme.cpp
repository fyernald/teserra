#include <teserra/scene/ui_theme.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/color.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace teserra::scene {

namespace {

using assets::JsonValue;

constexpr std::array<std::string_view, kUiStyleStateCount> kStateNames{"normal",  "hovered",  "pressed",
                                                                       "focused", "disabled", "on"};

Error themeError(std::string message) {
    return Error{.code = ErrorCode::InvalidData, .module = Module::Scene, .message = std::move(message)};
}

// Whether `key` is one of `known`.
bool knownKey(std::string_view key, std::initializer_list<std::string_view> known) {
    return std::ranges::find(known, key) != known.end();
}

// The first member of `object` that is not one of `known`, if any.
std::optional<std::string> unknownMember(const JsonValue& object,
                                         std::initializer_list<std::string_view> known) {
    std::optional<std::string> unknown;
    object.forEachMember([&](std::string_view key, const JsonValue&) {
        if (!knownKey(key, known)) {
            unknown = std::string(key);
            return false;
        }
        return true;
    });
    return unknown;
}

// "#rrggbb" or "#rrggbbaa" in sRGB, as a linear color; the '#' is required here.
std::optional<Color> hexColor(std::string_view text) {
    return text.starts_with('#') ? colorFromHex(text) : std::nullopt;
}

// The key of the theme a widget was styled with, so a change of theme, file or look is seen.
u64 themeKeyOf(const assets::Asset<UiTheme>& theme, bool highContrast) {
    if (!theme.isReady()) {
        return 0;
    }
    const u64 handle = std::hash<assets::AssetHandle>{}(theme.handle());
    return (handle * 1099511628211ULL) ^ (u64{theme.version()} << 1U) ^ (highContrast ? 1U : 0U) ^ 1U;
}

} // namespace

std::string_view uiStyleStateName(UiStyleState state) noexcept {
    return kStateNames[static_cast<usize>(state)];
}

// ---- parsing ---------------------------------------------------------------------------------------------

namespace {

// Reads the members of a theme file into a UiTheme's parts; the first error stops it and names the place.
class ThemeReader {
public:
    using ColorEntry = UiTheme::ColorEntry;

    // A color entry: "#rrggbb", "#rrggbbaa" or "$token".
    std::optional<ColorEntry> color(const JsonValue& value, std::string_view where) {
        const std::optional<std::string_view> text = value.asString();
        if (text && text->starts_with('$') && text->size() > 1) {
            return ColorEntry{.value = {}, .token = std::string(text->substr(1))};
        }
        if (const std::optional<Color> parsed = text ? hexColor(*text) : std::nullopt) {
            return ColorEntry{.value = *parsed, .token = {}};
        }
        fail(std::format("{} is \"#rrggbb\", \"#rrggbbaa\" or a \"$token\"", where));
        return std::nullopt;
    }

    void fail(std::string message) {
        if (!error) {
            error = themeError("A UI theme: " + std::move(message));
        }
    }

    std::optional<Error> error;
};

} // namespace

Result<UiTheme> UiTheme::parse(std::string_view json, const BaseLookup& base) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(json);
    if (!parsed) {
        return Unexpected(themeError("A UI theme is JSON: " + parsed.error().message));
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kUiThemeFileVersion) {
        return Unexpected(
            themeError(std::format("A UI theme is an object with \"version\" {}", kUiThemeFileVersion)));
    }
    if (const std::optional<std::string> unknown =
            unknownMember(root, {"version", "extends", "font", "colors", "styles", "highContrast"})) {
        return Unexpected(themeError(std::format("A UI theme has no entry \"{}\"", *unknown)));
    }

    UiTheme theme;
    ThemeReader reader;
    const auto readStyle = [&](const JsonValue& body, std::string_view name) {
        StyleEntries style;
        const std::string where = std::format("the style \"{}\"", name);
        if (!body.isObject()) {
            reader.fail(where + " is an object");
            return style;
        }
        if (const std::optional<std::string> unknown =
                unknownMember(body, {"sprite", "tint", "states", "text", "size", "font", "fill"})) {
            reader.fail(std::format("{} has no entry \"{}\"", where, *unknown));
            return style;
        }
        if (const JsonValue sprite = body["sprite"]; sprite.exists()) {
            const std::optional<std::string_view> path = sprite["path"].asString();
            if (!sprite.isObject() || !path || path->empty() ||
                unknownMember(sprite, {"path", "slice", "unitsPerTexel"})) {
                reader.fail(where + ": \"sprite\" is an object with a \"path\", and a \"slice\" and "
                                    "\"unitsPerTexel\" if it is nine-sliced");
                return style;
            }
            UiStyleSprite picture{.path = std::string(*path)};
            if (const JsonValue slice = sprite["slice"]; slice.exists()) {
                std::vector<f32> borders;
                slice.forEach([&](const JsonValue& border) {
                    borders.push_back(static_cast<f32>(border.asNumber().value_or(-1.0)));
                });
                if (!slice.isArray() || borders.size() != 4 ||
                    std::ranges::any_of(borders, [](f32 border) { return border < 0.0F; })) {
                    reader.fail(where + ": \"slice\" is four borders in texels: left, top, right, bottom");
                    return style;
                }
                picture.slice = Vec4{borders[0], borders[1], borders[2], borders[3]};
            }
            if (const JsonValue units = sprite["unitsPerTexel"]; units.exists()) {
                const std::optional<f64> value = units.asNumber();
                if (!value || *value <= 0.0) {
                    reader.fail(where + ": \"unitsPerTexel\" is a number above 0");
                    return style;
                }
                picture.unitsPerTexel = static_cast<f32>(*value);
            }
            style.sprite = std::move(picture);
        }
        if (const JsonValue tint = body["tint"]; tint.exists()) {
            style.tint = reader.color(tint, where + ": \"tint\"");
        }
        if (const JsonValue states = body["states"]; states.exists()) {
            if (!states.isObject()) {
                reader.fail(where + ": \"states\" is an object of states");
            }
            states.forEachMember([&](std::string_view state, const JsonValue& entry) {
                const auto found = std::ranges::find(kStateNames, state);
                if (found == kStateNames.end()) {
                    reader.fail(std::format("{} has no state \"{}\" (normal, hovered, pressed, focused, "
                                            "disabled, on)",
                                            where, state));
                    return false;
                }
                const auto index = static_cast<usize>(found - kStateNames.begin());
                const bool on = index == static_cast<usize>(UiStyleState::On);
                const JsonValue tint = entry["tint"];
                const JsonValue text = entry["text"];
                const JsonValue replace = entry["replace"];
                if (!entry.isObject() || (!tint.exists() && !text.exists()) ||
                    unknownMember(entry, on ? std::initializer_list<std::string_view>{"tint", "replace"}
                                            : std::initializer_list<std::string_view>{"tint", "text"}) ||
                    (replace.exists() && !replace.isBool())) {
                    reader.fail(
                        on ? std::format("{}: the state \"on\" is an object with a \"tint\" and an optional "
                                         "\"replace\", true or false (a toggle that is on has no text color "
                                         "of its own)",
                                         where)
                           : std::format("{}: the state \"{}\" is an object with a \"tint\", a "
                                         "\"text\" or both",
                                         where, state));
                    return false;
                }
                if (tint.exists()) {
                    style.states[index] =
                        reader.color(tint, std::format("{}: the tint of \"{}\"", where, state));
                }
                if (replace.exists()) {
                    style.onReplaces = replace.asBool();
                }
                if (text.exists() && !reader.error) {
                    style.stateText[index] =
                        reader.color(text, std::format("{}: the text of \"{}\"", where, state));
                }
                return !reader.error;
            });
        }
        if (const JsonValue text = body["text"]; text.exists()) {
            style.text = reader.color(text, where + ": \"text\"");
        }
        if (const JsonValue size = body["size"]; size.exists()) {
            const std::optional<f64> value = size.asNumber();
            if (!value || *value <= 0.0) {
                reader.fail(where + ": \"size\" is a number above 0");
                return style;
            }
            style.size = static_cast<f32>(*value);
        }
        if (const JsonValue font = body["font"]; font.exists()) {
            const std::optional<std::string_view> path = font.asString();
            if (!path || path->empty()) {
                reader.fail(where + ": \"font\" is a path");
                return style;
            }
            style.fontPath = std::string(*path);
        }
        if (const JsonValue fill = body["fill"]; fill.exists()) {
            style.fill = reader.color(fill, where + ": \"fill\"");
        }
        return style;
    };
    const auto readLayer = [&](const JsonValue& object, std::string_view which) {
        Layer layer;
        if (const JsonValue colors = object["colors"]; colors.exists()) {
            if (!colors.isObject()) {
                reader.fail(std::format("\"colors\" of {} is an object of tokens", which));
            }
            colors.forEachMember([&](std::string_view token, const JsonValue& value) {
                const std::optional<Color> parsedColor =
                    value.asString() ? hexColor(*value.asString()) : std::nullopt;
                if (!parsedColor) {
                    reader.fail(
                        std::format("the color \"{}\" of {} is \"#rrggbb\" or \"#rrggbbaa\"", token, which));
                    return false;
                }
                layer.colors.insert_or_assign(std::string(token), *parsedColor);
                return true;
            });
        }
        if (const JsonValue styles = object["styles"]; styles.exists()) {
            if (!styles.isObject()) {
                reader.fail(std::format("\"styles\" of {} is an object of classes", which));
            }
            styles.forEachMember([&](std::string_view name, const JsonValue& body) {
                if (name.empty() || name.starts_with('.') || name.ends_with('.')) {
                    reader.fail(std::format("\"{}\" is not a class name", name));
                    return false;
                }
                layer.styles.insert_or_assign(std::string(name), readStyle(body, name));
                return !reader.error;
            });
        }
        return layer;
    };

    // The theme it extends first: this file replaces what it names.
    if (const JsonValue extends = root["extends"]; extends.exists()) {
        const std::optional<std::string_view> path = extends.asString();
        const UiTheme* const parent = path && base ? base(*path) : nullptr;
        if (!path || parent == nullptr) {
            return Unexpected(themeError(
                std::format("A UI theme extends \"{}\", which is not a loaded theme", path.value_or(""))));
        }
        theme = *parent;
        theme.m_extends = std::string(*path);
    }
    Layer own = readLayer(root, "the theme");
    if (const JsonValue font = root["font"]; font.exists()) {
        const std::optional<std::string_view> path = font.asString();
        if (!path || path->empty()) {
            reader.fail("\"font\" is a path");
        } else {
            own.styles[""].fontPath = std::string(*path); // the style every class starts from
        }
    }
    Layer overlay;
    const JsonValue highContrast = root["highContrast"];
    if (highContrast.exists()) {
        if (!highContrast.isObject() || unknownMember(highContrast, {"colors", "styles"})) {
            reader.fail("\"highContrast\" is an object with \"colors\" and \"styles\"");
        }
        overlay = readLayer(highContrast, "\"highContrast\"");
    }
    if (reader.error) {
        return Unexpected(*reader.error);
    }

    // The base's high-contrast layer goes over the base, then this file over both.
    Layer baseHighContrast = theme.m_hasHighContrast ? theme.m_highContrast : theme.m_normal;
    merge(theme.m_normal, own);
    merge(baseHighContrast, own);
    merge(baseHighContrast, overlay);
    theme.m_highContrast = std::move(baseHighContrast);
    theme.m_hasHighContrast = theme.m_hasHighContrast || highContrast.exists();
    TESERRA_TRY(checkTokens(theme.m_normal, "the theme"));
    TESERRA_TRY(checkTokens(theme.m_highContrast, "the high-contrast theme"));
    return theme;
}

void UiTheme::merge(Layer& into, const Layer& over) {
    for (const auto& [token, value] : over.colors) {
        into.colors.insert_or_assign(token, value);
    }
    for (const auto& [name, style] : over.styles) {
        merge(into.styles[name], style);
    }
}

void UiTheme::merge(StyleEntries& into, const StyleEntries& over) {
    const auto take = [](auto& to, const auto& from) {
        if (from) {
            to = from;
        }
    };
    take(into.sprite, over.sprite);
    take(into.tint, over.tint);
    for (usize state = 0; state < kUiStyleStateCount; ++state) {
        take(into.states[state], over.states[state]);
        take(into.stateText[state], over.stateText[state]);
    }
    take(into.onReplaces, over.onReplaces);
    take(into.text, over.text);
    take(into.size, over.size);
    if (!over.fontPath.empty()) {
        into.fontPath = over.fontPath;
        into.font = over.font;
    }
    take(into.fill, over.fill);
}

Result<void> UiTheme::checkTokens(const Layer& layer, std::string_view which) {
    for (const auto& [name, style] : layer.styles) {
        const auto check = [&](const std::optional<ColorEntry>& entry,
                               std::string_view entryName) -> Result<void> {
            if (entry && !entry->token.empty() && !layer.colors.contains(entry->token)) {
                return Unexpected(themeError(std::format("A UI theme: \"{}\" of the style \"{}\" names the "
                                                         "color \"${}\", which {} does not have",
                                                         entryName, name, entry->token, which)));
            }
            return {};
        };
        TESERRA_TRY(check(style.tint, "tint"));
        TESERRA_TRY(check(style.text, "text"));
        TESERRA_TRY(check(style.fill, "fill"));
        for (usize state = 0; state < kUiStyleStateCount; ++state) {
            TESERRA_TRY(check(style.states[state], kStateNames[state]));
            TESERRA_TRY(check(style.stateText[state], std::format("{}.text", kStateNames[state])));
        }
    }
    return {};
}

UiStyleDef UiTheme::resolve(const StyleEntries& entries, const Layer& layer) {
    const auto resolved = [&](const std::optional<ColorEntry>& entry) -> std::optional<Color> {
        if (!entry) {
            return std::nullopt;
        }
        if (entry->token.empty()) {
            return entry->value;
        }
        const auto found = layer.colors.find(entry->token);
        return found != layer.colors.end() ? std::optional<Color>{found->second} : std::nullopt;
    };
    UiStyleDef style{.sprite = entries.sprite,
                     .tint = resolved(entries.tint),
                     .states = {},
                     .onReplaces = entries.onReplaces,
                     .text = resolved(entries.text),
                     .stateText = {},
                     .size = entries.size,
                     .fontPath = entries.fontPath,
                     .font = entries.font,
                     .fill = resolved(entries.fill)};
    for (usize state = 0; state < kUiStyleStateCount; ++state) {
        style.states[state] = resolved(entries.states[state]);
        style.stateText[state] = resolved(entries.stateText[state]);
    }
    return style;
}

UiStyleDef UiTheme::style(std::string_view styleClass, bool highContrast) const {
    const Layer& layer = highContrast && m_hasHighContrast ? m_highContrast : m_normal;
    StyleEntries merged;
    if (const auto root = layer.styles.find(std::string_view{}); root != layer.styles.end()) {
        merge(merged, root->second);
    }
    // "button", then "button.primary": each class over its parent.
    for (usize dot = styleClass.find('.'); !styleClass.empty(); dot = styleClass.find('.', dot + 1)) {
        const std::string_view prefix = styleClass.substr(0, dot);
        if (const auto found = layer.styles.find(prefix); found != layer.styles.end()) {
            merge(merged, found->second);
        }
        if (dot == std::string_view::npos) {
            break;
        }
    }
    return resolve(merged, layer);
}

bool UiTheme::hasStyle(std::string_view styleClass) const {
    return !styleClass.empty() && m_normal.styles.contains(styleClass);
}

std::optional<Color> UiTheme::color(std::string_view token, bool highContrast) const {
    const Layer& layer = highContrast && m_hasHighContrast ? m_highContrast : m_normal;
    const auto found = layer.colors.find(token);
    return found != layer.colors.end() ? std::optional<Color>{found->second} : std::nullopt;
}

void UiTheme::loadAssets(const std::function<assets::Asset<renderer::Texture>(std::string_view)>& texture,
                         const std::function<assets::Asset<renderer::Font>(std::string_view)>& font) {
    for (Layer* layer : {&m_normal, &m_highContrast}) {
        for (auto& [name, style] : layer->styles) {
            if (style.sprite && style.sprite->texture.handle().isNull()) {
                style.sprite->texture = texture(style.sprite->path);
            }
            if (!style.fontPath.empty() && style.font.handle().isNull()) {
                style.font = font(style.fontPath);
            }
        }
    }
}

// ---- the loader ------------------------------------------------------------------------------------------

Result<assets::PreparedAsset> UiThemeLoader::prepare(const assets::AssetPrepareContext& context,
                                                     std::span<const std::byte> bytes) const {
    const Result<assets::JsonDocument> document = assets::JsonDocument::parse(bytes);
    if (!document) {
        return assets::PreparedAsset{}; // load() reports what is wrong with a file
    }
    const JsonValue root = document->root();
    const auto font = [&](const JsonValue& path) {
        if (const std::string_view text = path.asString().value_or(""); !text.empty()) {
            context.dependsOn<renderer::Font>(text);
        }
    };
    if (const std::string_view base = root["extends"].asString().value_or(""); !base.empty()) {
        context.dependsOn<UiTheme>(base);
    }
    font(root["font"]);
    for (const JsonValue& layer : {root, root["highContrast"]}) {
        layer["styles"].forEachMember([&](std::string_view /*name*/, const JsonValue& style) {
            const std::string_view sprite = style["sprite"]["path"].asString().value_or("");
            if (!sprite.empty()) {
                context.dependsOn<renderer::Texture>(sprite);
            }
            font(style["font"]);
            return true;
        });
    }
    return assets::PreparedAsset{};
}

Result<UiTheme> UiThemeLoader::load(assets::AssetLoadContext& context, std::span<const std::byte> bytes) {
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), // NOLINT
                                bytes.size());
    std::vector<assets::Asset<UiTheme>> bases;
    Result<UiTheme> theme = UiTheme::parse(text, [&](std::string_view path) -> const UiTheme* {
        assets::Asset<UiTheme> base = context.load<UiTheme>(path);
        if (!base.isReady() || base.isFallback()) {
            return nullptr;
        }
        bases.push_back(base);
        return &bases.back().get();
    });
    if (!theme) {
        return Unexpected(theme.error());
    }
    theme->m_bases.insert(theme->m_bases.end(), bases.begin(), bases.end());
    theme->loadAssets([&](std::string_view path) { return context.load<renderer::Texture>(path); },
                      [&](std::string_view path) { return context.load<renderer::Font>(path); });
    return theme;
}

Result<void> UiThemeLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                   UiTheme& asset) {
    Result<UiTheme> reloaded = load(context, bytes);
    if (!reloaded) {
        return Unexpected(reloaded.error()); // the asset keeps what it had
    }
    asset = std::move(*reloaded);
    return {};
}

void registerUiThemeLoader(assets::AssetRegistry& registry) {
    registry.registerLoader<UiTheme>(std::make_unique<UiThemeLoader>());
}

// ---- the engine's own theme
// ---------------------------------------------------------------------------------

namespace {

// The widgets' default colors as sRGB: UiButton's 0.75, 1, 0.5, (1, 0.92, 0.7) and 0.35, UiToggle's on
// (0.6, 1, 0.6), UiSlider's fill (1, 0.75, 0.3) and UiProgressBar's (0.9, 0.2, 0.2) are linear in the
// components. Panels, tips and dialogs, white by default, get a dark glass so text reads over them.
constexpr std::string_view kDefaultUiTheme = R"({
  "version": 1,
  "colors": {
    "text": "#ffffff",
    "textDisabled": "#a0a0a0",
    "idle": "#e1e1e1",
    "hovered": "#ffffff",
    "pressed": "#bcbcbc",
    "focused": "#fff6da",
    "disabled": "#a0a0a0",
    "on": "#cbffcb",
    "sliderFill": "#ffe195",
    "progressFill": "#f37c7c",
    "panel": "#1c1f2be6"
  },
  "styles": {
    "button": {
      "states": {
        "normal": { "tint": "$idle" },
        "hovered": { "tint": "$hovered" },
        "pressed": { "tint": "$pressed" },
        "focused": { "tint": "$focused" },
        "disabled": { "tint": "$disabled" }
      },
      "text": "$text"
    },
    "button.label": { "text": "$text", "states": { "disabled": { "text": "$textDisabled" } } },
    "toggle": {
      "states": {
        "normal": { "tint": "$idle" },
        "hovered": { "tint": "$hovered" },
        "pressed": { "tint": "$pressed" },
        "focused": { "tint": "$focused" },
        "disabled": { "tint": "$disabled" },
        "on": { "tint": "$on" }
      }
    },
    "slider": {
      "states": {
        "normal": { "tint": "$idle" },
        "hovered": { "tint": "$hovered" },
        "pressed": { "tint": "$pressed" },
        "focused": { "tint": "$focused" },
        "disabled": { "tint": "$disabled" }
      },
      "fill": "$sliderFill"
    },
    "input": {
      "states": {
        "normal": { "tint": "$idle" },
        "hovered": { "tint": "$hovered" },
        "pressed": { "tint": "$pressed" },
        "focused": { "tint": "$focused" },
        "disabled": { "tint": "$disabled" }
      },
      "text": "$text"
    },
    "progress": { "fill": "$progressFill" },
    "panel": { "tint": "$panel" },
    "tooltip": { "tint": "$panel" },
    "modal": { "tint": "$panel" },
    "label": { "text": "$text" }
  },
  "highContrast": {
    "colors": {
      "textDisabled": "#c0c0c0",
      "idle": "#ffffff",
      "pressed": "#ffffff",
      "focused": "#ffff00",
      "disabled": "#808080",
      "on": "#00ff00",
      "sliderFill": "#ffff00",
      "progressFill": "#ff4040",
      "panel": "#000000"
    }
  }
})";

} // namespace

std::string_view defaultUiThemeText() noexcept {
    return kDefaultUiTheme;
}

assets::Asset<UiTheme> loadDefaultUiTheme(assets::AssetRegistry& registry) {
    return registry.load<UiTheme>(kDefaultUiThemePath, [] { return UiTheme::parse(kDefaultUiTheme); });
}

// ---- applying a theme ------------------------------------------------------------------------------------

namespace {

// The colors of a text in its button's states: a state the style names takes its color, the others the
// style's `text`, or else what the text had. A text with no UiTextStates gets one only when the style names a
// state's text; one that has it follows the style's `text` in every state the style does not name.
void applyTextStates(ecs::SystemContext& context, ecs::Entity entity, const UiStyleDef& style,
                     const Color& textColor) {
    UiTextStates* const existing = context.tryGet<UiTextStates>(entity);
    const bool namesAState =
        std::ranges::any_of(style.stateText, [](const auto& color) { return color.has_value(); });
    if (existing == nullptr && !namesAState) {
        return;
    }
    UiTextStates states = existing != nullptr ? *existing
                                              : UiTextStates{.normal = textColor,
                                                             .hovered = textColor,
                                                             .pressed = textColor,
                                                             .focused = textColor,
                                                             .disabledColor = textColor};
    const auto take = [&](UiStyleState which, Color& into) {
        if (const std::optional<Color>& color = style.stateText[static_cast<usize>(which)]) {
            into = *color;
        } else if (style.text) {
            into = *style.text;
        }
    };
    take(UiStyleState::Normal, states.normal);
    take(UiStyleState::Hovered, states.hovered);
    take(UiStyleState::Pressed, states.pressed);
    take(UiStyleState::Focused, states.focused);
    take(UiStyleState::Disabled, states.disabledColor);
    if (existing != nullptr) {
        *existing = states;
    } else {
        context.commands().add<UiTextStates>(entity, states);
    }
}

// Writes `style` into the widget components of `entity`, leaving the parts that `keep` names.
void applyStyle(ecs::SystemContext& context, ecs::Entity entity, const UiStyleDef& style,
                const UiStyle& keep) {
    const auto state = [&](UiStyleState which, Color& into) {
        if (const std::optional<Color>& color = style.states[static_cast<usize>(which)]) {
            into = *color;
        }
    };
    if (!keep.keeps(UiStyleKeep::Tint)) {
        if (UiButton* button = context.tryGet<UiButton>(entity)) {
            state(UiStyleState::Normal, button->normal);
            state(UiStyleState::Hovered, button->hovered);
            state(UiStyleState::Pressed, button->pressed);
            state(UiStyleState::Focused, button->focused);
            state(UiStyleState::Disabled, button->disabledColor);
        } else if (SpriteRenderer* sprite = context.tryGet<SpriteRenderer>(entity);
                   sprite != nullptr && style.tint) {
            sprite->tint = *style.tint; // a button's sprite takes its state's color instead
        }
        if (UiToggle* toggle = context.tryGet<UiToggle>(entity)) {
            state(UiStyleState::On, toggle->onColor);
            if (style.onReplaces) {
                toggle->onReplaces = *style.onReplaces;
            }
        }
        // A button styled after the widget system ran this frame, one made in Update, shows its colors
        // already, not the white of a new sprite.
        if (const UiButton* button = context.tryGet<const UiButton>(entity)) {
            if (SpriteRenderer* sprite = context.tryGet<SpriteRenderer>(entity)) {
                sprite->tint = uiButtonTint(*button, context.tryGet<const UiToggle>(entity));
            }
        }
        if (style.fill) {
            if (UiSlider* slider = context.tryGet<UiSlider>(entity)) {
                slider->fill = *style.fill;
            }
            if (UiProgressBar* bar = context.tryGet<UiProgressBar>(entity)) {
                bar->fill = *style.fill;
            }
        }
    }
    if (style.sprite && !keep.keeps(UiStyleKeep::Sprite)) {
        if (SpriteRenderer* sprite = context.tryGet<SpriteRenderer>(entity);
            sprite != nullptr && !style.sprite->texture.handle().isNull()) {
            sprite->texture = style.sprite->texture;
        }
        if (style.sprite->slice) {
            const UiNineSlice slice{.border = *style.sprite->slice,
                                    .unitsPerTexel = style.sprite->unitsPerTexel};
            if (UiNineSlice* existing = context.tryGet<UiNineSlice>(entity)) {
                *existing = slice;
            } else {
                context.commands().add<UiNineSlice>(entity, slice);
            }
        }
    }
    if (Text* text = context.tryGet<Text>(entity)) {
        if (!keep.keeps(UiStyleKeep::Text)) {
            if (style.text) {
                text->color = *style.text;
            }
            if (style.size) {
                text->size = *style.size;
            }
            applyTextStates(context, entity, style, text->color);
        }
        if (!keep.keeps(UiStyleKeep::Font) && !style.font.handle().isNull()) {
            text->font = style.font;
        }
    }
}

} // namespace

void uiThemeSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const UiThemeSettings* const settings = context.tryResource<const UiThemeSettings>();
    if (settings == nullptr || !settings->theme.isReady() || settings->theme.isFallback()) {
        return;
    }
    const AccessibilitySettings* const access = context.tryResource<const AccessibilitySettings>();
    const bool highContrast = access != nullptr && access->highContrast;
    const u64 key = themeKeyOf(settings->theme, highContrast);
    const UiTheme& theme = settings->theme.get();
    for (const auto& [entity, style] : context.view<const UiStyle>()) {
        UiStyleApplied* const applied = context.tryGet<UiStyleApplied>(entity);
        if (applied != nullptr && applied->themeKey == key && applied->styleClass == style.styleClass) {
            continue; // nothing changed: the game's own edits stay
        }
        applyStyle(context, entity, theme.style(style.styleClass, highContrast), style);
        if (applied != nullptr) {
            applied->themeKey = key;
            applied->styleClass = style.styleClass;
        } else {
            context.commands().add<UiStyleApplied>(
                entity, UiStyleApplied{.styleClass = style.styleClass, .themeKey = key});
        }
    }
}

} // namespace teserra::scene

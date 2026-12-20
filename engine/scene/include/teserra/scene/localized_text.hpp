#pragma once

// Text that follows the language (docs/architecture/ecs.md#localization, #689): an entity with a Text and a
// LocalizedText shows the translation of the LocalizedText's key, and shows it again when the language, the
// tables or its arguments change, so a language switch while the game runs updates every text of the scene.
//
//   level.add<Text>(title);
//   level.add<LocalizedText>(title, LocalizedText{.key = "menu.play"});
//   level.add<LocalizedText>(score, LocalizedText{.key = "hud.items", .count = 3});
//   level.world().get<LocalizedText>(greeting).setArgument("name", "Ada");     // shows again
//
// The scene's LocalizationContext resource names the Localizer: the App sets it to its own
// (App::localizer(), AppConfig::languageFiles), and a scene without one leaves the texts as they are. Needs
// the renderer (Text) and the assets module (the Localizer).

#include <teserra/core/types.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/localization.hpp>
#include <teserra/scene/variables.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// The Localizer that LocalizedText reads, as a resource of a scene's world. Null: nothing is translated.
struct LocalizationContext {
    /// The localizer, or null for none.
    const Localizer* localizer = nullptr;
};

/// A key and what it needs; the Text of the entity shows the translation.
struct LocalizedText { // NOLINT(bugprone-exception-escape): the implicit move of the strings may allocate
    /// The key of the text in the language tables.
    std::string key{};
    /// A count picks the plural form (and is `{count}`); empty for text without one.
    std::optional<i64> count{};
    /// The `{name}` placeholders.
    Variables arguments{};

    /// Sets a placeholder and has the text shown again.
    template <typename T>
    void setArgument(std::string_view name, T value) {
        arguments.set(name, value);
        shown = false;
    }
    /// Sets the key and has the text shown again.
    void setKey(std::string_view newKey) {
        key = std::string(newKey);
        shown = false;
    }
    /// Sets the count and has the text shown again.
    void setCount(i64 newCount) {
        count = newCount;
        shown = false;
    }

    /// For the system: whether the text shows this key and these arguments as of `revision`.
    bool shown = false;
    /// The localizer's revision at which the text was set.
    u32 revision = 0;
};

/// The name the localized text system is registered under, to order a game's systems around it.
inline constexpr std::string_view kLocalizedTextSystemName = "teserra.localized_text";

/// Sets the Text of every entity with a LocalizedText whose translation changed. Registered by Scene in
/// PostUpdate, before the transforms and the render extraction.
void localizedTextSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::LocalizedText, "LocalizedText");

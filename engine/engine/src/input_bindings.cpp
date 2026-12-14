#include <teserra/engine/input_bindings.hpp>

#include <teserra/core/log.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <type_traits>
#include <variant>
#include <vector>

namespace teserra::engine {

namespace {

using platform::Axis2DKeys;
using platform::Axis2DSource;
using platform::AxisHalf;
using platform::AxisSource;
using platform::GamepadAxis;
using platform::GamepadButton;
using platform::GamepadStick;
using platform::Key;
using platform::MouseButton;

template <class Enum>
std::optional<Enum> findByName(usize count, std::string_view name, std::string_view (*nameOf)(Enum),
                               usize first = 0) {
    for (usize index = first; index < count; ++index) {
        const auto value = static_cast<Enum>(index);
        if (nameOf(value) == name) {
            return value;
        }
    }
    return std::nullopt;
}

std::optional<platform::ActionSource> sourceOf(const assets::JsonValue& value) {
    const std::optional<std::string_view> text = value.asString();
    return text ? sourceFromText(*text) : std::nullopt;
}

// A required member that reads as a source.
bool readSource(const assets::JsonValue& object, std::string_view key, platform::ActionSource& out) {
    const std::optional<platform::ActionSource> source = sourceOf(object[key]);
    if (!source) {
        return false;
    }
    out = *source;
    return true;
}

} // namespace

std::string sourceToText(const platform::ActionSource& source) {
    return std::visit(
        [](const auto& value) -> std::string {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Key>) {
                return "Key:" + std::string(platform::keyName(value));
            } else if constexpr (std::is_same_v<T, MouseButton>) {
                return "Mouse:" + std::string(platform::mouseButtonName(value));
            } else if constexpr (std::is_same_v<T, GamepadButton>) {
                return "Gamepad:" + std::string(platform::gamepadButtonName(value));
            } else {
                return "Axis:" + std::string(platform::gamepadAxisName(value.axis)) +
                       (value.positive ? "+" : "-");
            }
        },
        source);
}

std::optional<platform::ActionSource> sourceFromText(std::string_view text) {
    const usize colon = text.find(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view kind = text.substr(0, colon);
    const std::string_view name = text.substr(colon + 1);
    if (kind == "Key") {
        // Key::Unknown (index 0) is not a key anyone can press.
        const auto key = findByName<Key>(platform::kKeyCount, name, &platform::keyName, 1);
        return key ? std::optional<platform::ActionSource>{*key} : std::nullopt;
    }
    if (kind == "Mouse") {
        const auto button =
            findByName<MouseButton>(platform::kMouseButtonCount, name, &platform::mouseButtonName);
        return button ? std::optional<platform::ActionSource>{*button} : std::nullopt;
    }
    if (kind == "Gamepad") {
        const auto button =
            findByName<GamepadButton>(platform::kGamepadButtonCount, name, &platform::gamepadButtonName);
        return button ? std::optional<platform::ActionSource>{*button} : std::nullopt;
    }
    if (kind == "Axis" && name.size() > 1 && (name.back() == '+' || name.back() == '-')) {
        const auto axis = findByName<GamepadAxis>(
            platform::kGamepadAxisCount, name.substr(0, name.size() - 1), &platform::gamepadAxisName);
        if (axis) {
            return AxisHalf{.axis = *axis, .positive = name.back() == '+'};
        }
    }
    return std::nullopt;
}

void writeInputBindings(const platform::InputActions& actions, assets::JsonWriter& json) {
    json.beginObject();
    for (u32 index = 0; index < actions.size(); ++index) {
        const platform::ActionDefinition& definition = actions.definition({.index = index});
        json.key(definition.name).beginObject();
        switch (definition.kind) {
            case platform::ActionKind::Button:
                json.key("buttons").beginArray();
                for (const platform::ActionSource& source : definition.buttons) {
                    json.string(sourceToText(source));
                }
                json.endArray();
                // The accessibility behavior, only when the player changed it from the plain one.
                if (const platform::ButtonBehavior behavior = actions.behavior({.index = index});
                    behavior != platform::ButtonBehavior{}) {
                    json.key("toggle").boolean(behavior.toggle);
                    json.key("holdSeconds").number(static_cast<f64>(behavior.holdSeconds));
                }
                break;
            case platform::ActionKind::Axis:
                json.key("axes").beginArray();
                for (const AxisSource& source : definition.axes) {
                    json.beginObject()
                        .key("negative")
                        .string(sourceToText(source.negative))
                        .key("positive")
                        .string(sourceToText(source.positive))
                        .endObject();
                }
                json.endArray();
                break;
            case platform::ActionKind::Axis2D:
                json.key("directions").beginArray();
                for (const Axis2DSource& source : definition.directions) {
                    if (const auto* stick = std::get_if<GamepadStick>(&source)) {
                        json.beginObject()
                            .key("stick")
                            .string(*stick == GamepadStick::Left ? "Left" : "Right")
                            .endObject();
                        continue;
                    }
                    const auto& keys = std::get<Axis2DKeys>(source);
                    json.beginObject()
                        .key("left")
                        .string(sourceToText(keys.left))
                        .key("right")
                        .string(sourceToText(keys.right))
                        .key("down")
                        .string(sourceToText(keys.down))
                        .key("up")
                        .string(sourceToText(keys.up))
                        .endObject();
                }
                json.endArray();
                break;
        }
        json.endObject();
    }
    json.endObject();
}

InputBindingsReport readInputBindings(platform::InputActions& actions,
                                      const assets::JsonValue& actionsMember) {
    InputBindingsReport report;
    actionsMember.forEachMember([&](std::string_view name, assets::JsonValue entry) {
        const platform::ActionId id = actions.find(name);
        if (id.isNull()) {
            TESERRA_LOG_WARN(LogCategory::App, "Input bindings: there is no action '{}' any more", name);
            ++report.skipped;
            return;
        }
        // Everything of the entry is read before anything changes, so a bad source leaves the defaults.
        std::vector<platform::ActionSource> buttons;
        std::vector<AxisSource> axes;
        std::vector<Axis2DSource> directions;
        bool readable = true;
        std::optional<platform::ButtonBehavior> behavior;
        switch (actions.definition(id).kind) {
            case platform::ActionKind::Button:
                readable = entry["buttons"].isArray();
                if (entry["toggle"].exists() || entry["holdSeconds"].exists()) {
                    platform::ButtonBehavior read;
                    const std::optional<bool> toggle = entry["toggle"].asBool();
                    const std::optional<f64> hold = entry["holdSeconds"].asNumber();
                    readable =
                        readable && (!entry["toggle"].exists() || toggle.has_value()) &&
                        (!entry["holdSeconds"].exists() || (hold && std::isfinite(*hold) && *hold >= 0.0));
                    read.toggle = toggle.value_or(false);
                    read.holdSeconds = static_cast<f32>(hold.value_or(0.0));
                    behavior = read;
                }
                entry["buttons"].forEach([&](assets::JsonValue element) {
                    const std::optional<platform::ActionSource> source = sourceOf(element);
                    readable = readable && source.has_value();
                    if (source) {
                        buttons.push_back(*source);
                    }
                });
                break;
            case platform::ActionKind::Axis:
                readable = entry["axes"].isArray();
                entry["axes"].forEach([&](assets::JsonValue element) {
                    AxisSource source{Key::Unknown, Key::Unknown};
                    readable = readable && readSource(element, "negative", source.negative) &&
                               readSource(element, "positive", source.positive);
                    axes.push_back(source);
                });
                break;
            case platform::ActionKind::Axis2D:
                readable = entry["directions"].isArray();
                entry["directions"].forEach([&](assets::JsonValue element) {
                    if (const std::optional<std::string_view> stick = element["stick"].asString()) {
                        if (*stick == "Left" || *stick == "Right") {
                            directions.emplace_back(*stick == "Left" ? GamepadStick::Left
                                                                     : GamepadStick::Right);
                        } else {
                            readable = false;
                        }
                        return;
                    }
                    Axis2DKeys keys{Key::Unknown, Key::Unknown, Key::Unknown, Key::Unknown};
                    readable = readable && readSource(element, "left", keys.left) &&
                               readSource(element, "right", keys.right) &&
                               readSource(element, "down", keys.down) && readSource(element, "up", keys.up);
                    directions.emplace_back(keys);
                });
                break;
        }
        if (!readable) {
            TESERRA_LOG_WARN(LogCategory::App,
                             "Input bindings: the entry of '{}' is not readable, its defaults stay", name);
            ++report.skipped;
            return;
        }
        actions.clear(id);
        for (const platform::ActionSource& source : buttons) {
            actions.bind(id, source);
        }
        for (const AxisSource& source : axes) {
            actions.bind(id, source);
        }
        for (const Axis2DSource& source : directions) {
            actions.bind(id, source);
        }
        if (behavior) {
            actions.setBehavior(id, *behavior);
        }
        ++report.applied;
    });
    return report;
}

Result<void> saveInputBindings(const platform::InputActions& actions, const assets::SaveData& file) {
    return file.save(kInputBindingsVersion, [&](assets::JsonWriter& json) {
        json.key("actions");
        writeInputBindings(actions, json);
    });
}

InputBindingsReport loadInputBindings(platform::InputActions& actions, const assets::SaveData& file) {
    const assets::SaveLoad loaded = file.load();
    if (loaded.status != assets::SaveStatus::Loaded || !loaded.document) {
        return {};
    }
    if (loaded.version != kInputBindingsVersion) {
        TESERRA_LOG_WARN(LogCategory::App,
                         "Input bindings in '{}' are version {}, this game reads {}: ignored", file.path(),
                         loaded.version, kInputBindingsVersion);
        return {};
    }
    return readInputBindings(actions, loaded.document->root()["actions"]);
}

} // namespace teserra::engine

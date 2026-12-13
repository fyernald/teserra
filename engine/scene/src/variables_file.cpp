#include <teserra/scene/variables_file.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/core/log.hpp>

#include <cmath>
#include <limits>
#include <string>

namespace teserra::scene {

Result<void> saveVariables(const Variables& variables, const assets::SaveData& file) {
    return file.save(kVariablesFileVersion, [&](assets::JsonWriter& json) {
        json.key("variables").beginObject();
        variables.forEach([&](const std::string& name, const Variables::Value& value) {
            json.key(name);
            std::visit(
                [&json](const auto& held) {
                    using T = std::decay_t<decltype(held)>;
                    if constexpr (std::is_same_v<T, bool>) {
                        json.boolean(held);
                    } else if constexpr (std::is_same_v<T, i32>) {
                        json.integer(held);
                    } else if constexpr (std::is_same_v<T, f32>) {
                        // A float with no fraction may read back as an integer: use number() for either.
                        json.number(static_cast<f64>(held));
                    } else {
                        json.string(held);
                    }
                },
                value);
        });
        json.endObject();
    });
}

VariablesLoad loadVariables(Variables& variables, const assets::SaveData& file) {
    const assets::SaveLoad found = file.load();
    VariablesLoad result;
    if (found.status != assets::SaveStatus::Loaded || !found.document) {
        return result;
    }
    if (found.version != kVariablesFileVersion) {
        TESERRA_LOG_WARN(LogCategory::Scene,
                         "'{}' has version {}, this engine reads {}: its variables are not read", file.path(),
                         found.version, kVariablesFileVersion);
        return result;
    }
    result.loaded = true;
    found.document->root()["variables"].forEachMember([&](std::string_view name, assets::JsonValue value) {
        if (const std::optional<bool> flag = value.asBool()) {
            variables.set(name, *flag);
        } else if (const std::optional<i64> integer = value.asInt();
                   integer && *integer >= std::numeric_limits<i32>::min() &&
                   *integer <= std::numeric_limits<i32>::max()) {
            variables.set(name, static_cast<i32>(*integer));
        } else if (const std::optional<f64> number = value.asNumber(); number && std::isfinite(*number)) {
            variables.set(name, static_cast<f32>(*number));
        } else if (const std::optional<std::string_view> text = value.asString()) {
            variables.set(name, *text);
        } else {
            ++result.skipped;
            TESERRA_LOG_WARN(LogCategory::Scene,
                             "Variable '{}' of '{}' is not a boolean, a number or a string", name,
                             file.path());
        }
    });
    return result;
}

} // namespace teserra::scene

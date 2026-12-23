#include <teserra/scene/variables_file.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/core/log.hpp>

#include "variable_json.hpp"

#include <string>
#include <utility>

namespace teserra::scene {

Result<void> saveVariables(const Variables& variables, const assets::SaveData& file) {
    return file.save(kVariablesFileVersion, [&](assets::JsonWriter& json) {
        json.key("variables").beginObject();
        variables.forEach([&](const std::string& name, const Variables::Value& value) {
            json.key(name);
            detail::writeVariable(json, value);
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
        if (std::optional<Variables::Value> read = detail::variableFromJson(value)) {
            variables.setValue(name, std::move(*read));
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

#include <teserra/assets/save_data.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace teserra::assets {

SaveLoad SaveData::load() const {
    Result<std::vector<std::byte>> bytes = m_mounts->readFile(m_path);
    if (!bytes) {
        if (bytes.error().code == ErrorCode::NotFound) {
            return {};
        }
        TESERRA_LOG_WARN(LogCategory::Assets, "Cannot read the save file, so the defaults are used: {}",
                         bytes.error());
        return {.status = SaveStatus::Corrupt};
    }

    std::string problem;
    Result<JsonDocument> document = JsonDocument::parse(*bytes);
    if (!document) {
        problem = document.error().message;
    } else if (!document->root().isObject()) {
        problem = "the top-level value is not an object";
    } else if (const std::optional<i64> version = document->root()["version"].asInt(); !version) {
        problem = "there is no integer \"version\"";
    } else {
        return {.status = SaveStatus::Loaded, .document = std::move(*document), .version = *version};
    }

    const std::string badPath = m_path + ".bad";
    const Result<void> kept = m_mounts->writeFile(badPath, *bytes);
    TESERRA_LOG_WARN(LogCategory::Assets,
                     "The save file '{}' is not valid ({}), so the defaults are used. {}", m_path, problem,
                     kept ? "The file is kept as '" + badPath + "'."
                          : "It could not be kept as '" + badPath + "': " + kept.error().message);
    return {.status = SaveStatus::Corrupt};
}

Result<void> SaveData::save(i64 version, const std::function<void(JsonWriter&)>& write) const {
    JsonWriter json;
    json.beginObject();
    json.key("version").integer(version);
    if (write) {
        write(json);
    }
    json.endObject();
    TESERRA_ASSERT(json.isComplete(), "The save writer must close every object and array it opens");

    const std::string& text = json.text();
    return m_mounts->writeFile(m_path, std::as_bytes(std::span<const char>(text.data(), text.size())));
}

} // namespace teserra::assets

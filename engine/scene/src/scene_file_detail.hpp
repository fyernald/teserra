#pragma once

// What the scene file reader and writer, and the codecs of the components that need one, share: ids as text
// and numbers as the text of a scene file. Private to the scene module.

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/scene_file.hpp>

#include <array>
#include <charconv>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace teserra::scene::detail {

using assets::JsonValue;
using assets::JsonWriter;

// ---- ids -------------------------------------------------------------------------------------------------

inline std::string idToText(u64 id) {
    return std::format("{:x}", id);
}

// A hex number of 1 to 16 digits, not 0.
inline std::optional<u64> idFromText(std::string_view text) {
    if (text.empty() || text.size() > 16) {
        return std::nullopt;
    }
    u64 id = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || id == 0) {
        return std::nullopt;
    }
    return id;
}

// SplitMix64 from a random seed: ids that do not repeat between runs, scenes or people.
inline std::function<u64()> randomIds() {
    std::random_device device;
    auto state = std::make_shared<u64>((u64{device()} << 32U) | device());
    return [state] {
        *state += 0x9e3779b97f4a7c15ULL;
        u64 z = *state;
        z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31U);
    };
}

// ---- numbers ---------------------------------------------------------------------------------------------

// The shortest text that reads back as the same f32, as a number: 0.1F is written 0.1, not
// 0.10000000149011612.
inline void writeF32(JsonWriter& json, f32 value) {
    // A whole number reads as 3, not 3.0 (it reads back as the same f32); minus zero keeps its sign.
    if (std::abs(value) < 1.0e9F && value == std::floor(value) && !(value == 0.0F && std::signbit(value))) {
        json.integer(static_cast<i64>(value));
        return;
    }
    std::array<char, 40> digits{};
    const auto written = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    f64 widened = static_cast<f64>(value);
    std::from_chars(digits.data(), written.ptr, widened);
    json.number(widened);
}

inline void writeNumbers(JsonWriter& json, std::span<const f32> values) {
    json.beginArray(JsonWriter::Layout::Inline);
    for (const f32 value : values) {
        writeF32(json, value);
    }
    json.endArray();
}

// Exactly `count` numbers of an array.
inline bool readNumbers(const JsonValue& value, usize count, f32* out) {
    if (!value.isArray() || value.size() != count) {
        return false;
    }
    usize index = 0;
    bool ok = true;
    value.forEach([&](const JsonValue& element) {
        const std::optional<f64> number = element.asNumber();
        ok = ok && number.has_value() && std::isfinite(*number);
        out[index++] = number ? static_cast<f32>(*number) : 0.0F;
    });
    return ok;
}

// ---- reading, for scene files and prefabs
// ----------------------------------------------------------------------

using IdEntities = std::unordered_map<u64, ecs::Entity>;

struct LoadStats {
    u32 unknownComponents = 0;
    u32 skippedMembers = 0;
};

// Components with a `finish` step, to be finished once everything is made.
using Finishing = std::vector<std::pair<const SceneSchema::Entry*, ecs::Entity>>;

// What loading entries needs: the world, the schema, the options, the entities that the ids of this file (or
// this prefab) name, and where to count. `depth` is how many prefabs deep this is.
struct LoadEnv {
    ecs::World& world;
    const SceneSchema& schema;
    const SceneReadOptions& options;
    const IdEntities& entities;
    LoadStats& stats;
    int depth = 0;
};

// A parsed scene-format document, migrated to the current version.
struct ParsedScene {
    std::optional<assets::JsonDocument> document;
    i64 fileVersion = 0;

    // The root of the document, or a missing value.
    [[nodiscard]] JsonValue root() const { return document ? document->root() : JsonValue{}; }
};
[[nodiscard]] Result<ParsedScene> parseSceneDocument(std::string_view json, const SceneSchema& schema,
                                                     std::string_view what);

// One entry of the "entities" list that has passed the checks that need nothing else.
struct EntryPlan {
    u64 id = 0;
    JsonValue entry;
};
[[nodiscard]] Result<std::vector<EntryPlan>> planEntries(const JsonValue& list, std::string_view what);

// Makes the content of `entry` on `entity`: a prefab instance's entities, its components, its overrides.
void loadEntry(const LoadEnv& env, Finishing& finishing, ecs::Entity entity, const JsonValue& entry,
               std::string_view idText);

// Reads `value` into the member `member` of a component (a field, or a member of its codec); false if it
// cannot.
[[nodiscard]] bool applyMember(const LoadEnv& env, const SceneSchema::Entry& entry, std::byte* data,
                               std::string_view member, const JsonValue& value);

// In prefab.cpp: makes the entities of the prefab at `path` with `root` as its root entity, and one override.
[[nodiscard]] Result<void> fillInstance(const LoadEnv& env, ecs::Entity root, std::string_view path);
[[nodiscard]] Result<void> applyOverride(const LoadEnv& env, ecs::Entity instanceRoot,
                                         const PrefabOverride& change);

} // namespace teserra::scene::detail

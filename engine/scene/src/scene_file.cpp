#include <teserra/scene/scene_file.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/core/assert.hpp>
#include <teserra/core/log.hpp>
#include <teserra/ecs/disabled.hpp>
#include <teserra/scene/camera_blend.hpp>
#include <teserra/scene/camera_follow.hpp>
#include <teserra/scene/camera_shake.hpp>
#include <teserra/scene/camera_transition.hpp>
#include <teserra/scene/camera_zoom.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/transform.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace teserra::scene {

namespace {

using assets::JsonValue;
using assets::JsonWriter;
using EntityIds = std::unordered_map<ecs::Entity, u64>;
using IdEntities = std::unordered_map<u64, ecs::Entity>;

// ---- ids -------------------------------------------------------------------------------------------------

std::string idToText(u64 id) {
    return std::format("{:x}", id);
}

// A hex number of 1 to 16 digits, not 0.
std::optional<u64> idFromText(std::string_view text) {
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
std::function<u64()> randomIds() {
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
void writeF32(JsonWriter& json, f32 value) {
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

void writeNumbers(JsonWriter& json, std::span<const f32> values) {
    json.beginArray(JsonWriter::Layout::Inline);
    for (const f32 value : values) {
        writeF32(json, value);
    }
    json.endArray();
}

// Exactly `count` numbers of an array.
bool readNumbers(const JsonValue& value, usize count, f32* out) {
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

// ---- fields ----------------------------------------------------------------------------------------------

template <typename T>
[[nodiscard]] T load(const std::byte* base, u32 offset) {
    T value;
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(T));
    return value;
}

template <typename T>
void store(std::byte* base, u32 offset, const T& value) {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(T));
}

// The std::string a String field is.
[[nodiscard]] const std::string& textAt(const std::byte* base, u32 offset) {
    return *std::launder(reinterpret_cast<const std::string*>(
        base + offset)); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

[[nodiscard]] std::string& textAt(std::byte* base, u32 offset) {
    return *std::launder(
        reinterpret_cast<std::string*>(base + offset)); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

[[nodiscard]] i64 loadEnum(const ecs::FieldDescriptor& field, const std::byte* base) {
    switch (field.enumSize) {
        case 1:
            return field.enumSigned ? i64{load<i8>(base, field.offset)} : i64{load<u8>(base, field.offset)};
        case 2:
            return field.enumSigned ? i64{load<i16>(base, field.offset)} : i64{load<u16>(base, field.offset)};
        case 8:
            return load<i64>(base, field.offset);
        default:
            return field.enumSigned ? i64{load<i32>(base, field.offset)} : i64{load<u32>(base, field.offset)};
    }
}

void storeEnum(const ecs::FieldDescriptor& field, std::byte* base, i64 value) {
    switch (field.enumSize) {
        case 1:
            store(base, field.offset, static_cast<u8>(value));
            break;
        case 2:
            store(base, field.offset, static_cast<u16>(value));
            break;
        case 8:
            store(base, field.offset, value);
            break;
        default:
            store(base, field.offset, static_cast<u32>(value));
            break;
    }
}

// The size in bytes of a field that is plain data, for comparing and copying.
[[nodiscard]] usize plainSize(ecs::FieldType type) {
    switch (type) {
        case ecs::FieldType::Bool:
            return sizeof(bool);
        case ecs::FieldType::I32:
            return sizeof(i32);
        case ecs::FieldType::U32:
            return sizeof(u32);
        case ecs::FieldType::F32:
            return sizeof(f32);
        case ecs::FieldType::Vec2:
            return sizeof(Vec2);
        case ecs::FieldType::Vec3:
            return sizeof(Vec3);
        case ecs::FieldType::Vec4:
            return sizeof(Vec4);
        case ecs::FieldType::Quat:
            return sizeof(Quat);
        case ecs::FieldType::Color:
            return sizeof(Color);
        case ecs::FieldType::Entity:
            return sizeof(ecs::Entity);
        case ecs::FieldType::I16:
            return sizeof(i16);
        case ecs::FieldType::U8:
            return sizeof(u8);
        case ecs::FieldType::Rect:
            return sizeof(Rect);
        case ecs::FieldType::String:
        case ecs::FieldType::Enum:
            break;
    }
    return 0;
}

// Whether the field of `a` is what `defaults` has: what is not written. A reference to an entity that is not
// in the file is written as null, so it counts as null.
[[nodiscard]] bool sameField(const ecs::FieldDescriptor& field, const std::byte* a, const std::byte* defaults,
                             const EntityIds& ids) {
    const std::byte* b = defaults;
    if (field.type == ecs::FieldType::Entity) {
        const auto entity = load<ecs::Entity>(a, field.offset);
        const bool saved = !entity.isNull() && ids.contains(entity);
        return (saved ? entity : ecs::Entity{}) == load<ecs::Entity>(b, field.offset);
    }
    if (field.type == ecs::FieldType::String) {
        return textAt(a, field.offset) == textAt(b, field.offset);
    }
    const usize size = field.type == ecs::FieldType::Enum ? field.enumSize : plainSize(field.type);
    return std::memcmp(a + field.offset, b + field.offset, size) == 0;
}

struct WriteContext {
    const EntityIds& ids;
    u32 dangling = 0; // references to an entity that is not in the file, written as null
};

void writeField(JsonWriter& json, const ecs::FieldDescriptor& field, const std::byte* base,
                WriteContext& context) {
    switch (field.type) {
        case ecs::FieldType::Bool:
            json.boolean(load<bool>(base, field.offset));
            break;
        case ecs::FieldType::I32:
            json.integer(load<i32>(base, field.offset));
            break;
        case ecs::FieldType::U32:
            json.integer(load<u32>(base, field.offset));
            break;
        case ecs::FieldType::I16:
            json.integer(load<i16>(base, field.offset));
            break;
        case ecs::FieldType::U8:
            json.integer(load<u8>(base, field.offset));
            break;
        case ecs::FieldType::F32:
            writeF32(json, load<f32>(base, field.offset));
            break;
        case ecs::FieldType::Vec2: {
            const auto v = load<Vec2>(base, field.offset);
            writeNumbers(json, std::array{v.x, v.y});
            break;
        }
        case ecs::FieldType::Vec3: {
            const auto v = load<Vec3>(base, field.offset);
            writeNumbers(json, std::array{v.x, v.y, v.z});
            break;
        }
        case ecs::FieldType::Vec4: {
            const auto v = load<Vec4>(base, field.offset);
            writeNumbers(json, std::array{v.x, v.y, v.z, v.w});
            break;
        }
        case ecs::FieldType::Quat: {
            const auto q = load<Quat>(base, field.offset);
            writeNumbers(json, std::array{q.x, q.y, q.z, q.w});
            break;
        }
        case ecs::FieldType::Color: {
            const auto c = load<Color>(base, field.offset);
            writeNumbers(json, std::array{c.r, c.g, c.b, c.a});
            break;
        }
        case ecs::FieldType::Rect: {
            const auto r = load<Rect>(base, field.offset);
            writeNumbers(json, std::array{r.position.x, r.position.y, r.size.x, r.size.y});
            break;
        }
        case ecs::FieldType::Entity: {
            const auto entity = load<ecs::Entity>(base, field.offset);
            if (entity.isNull()) {
                json.null();
            } else if (const auto found = context.ids.find(entity); found != context.ids.end()) {
                json.string(idToText(found->second));
            } else {
                ++context.dangling;
                json.null();
            }
            break;
        }
        case ecs::FieldType::String:
            json.string(textAt(base, field.offset));
            break;
        case ecs::FieldType::Enum: {
            const i64 value = loadEnum(field, base);
            const auto named = std::ranges::find(field.enumValues, value, &ecs::EnumValue::value);
            if (named != field.enumValues.end()) {
                json.string(named->name);
            } else {
                json.integer(value);
            }
            break;
        }
    }
}

// Reads `value` into the field; false if it is not a value the field can have.
bool readField(const JsonValue& value, const ecs::FieldDescriptor& field, std::byte* base,
               const IdEntities& entities) {
    const auto integer = [&](i64 low, i64 high) -> std::optional<i64> {
        const std::optional<i64> number = value.asInt();
        return number && *number >= low && *number <= high ? number : std::nullopt;
    };
    std::array<f32, 4> numbers{};
    switch (field.type) {
        case ecs::FieldType::Bool: {
            const std::optional<bool> flag = value.asBool();
            if (flag) {
                store(base, field.offset, *flag);
            }
            return flag.has_value();
        }
        case ecs::FieldType::I32: {
            const auto number = integer(std::numeric_limits<i32>::min(), std::numeric_limits<i32>::max());
            if (number) {
                store(base, field.offset, static_cast<i32>(*number));
            }
            return number.has_value();
        }
        case ecs::FieldType::U32: {
            const auto number = integer(0, std::numeric_limits<u32>::max());
            if (number) {
                store(base, field.offset, static_cast<u32>(*number));
            }
            return number.has_value();
        }
        case ecs::FieldType::I16: {
            const auto number = integer(std::numeric_limits<i16>::min(), std::numeric_limits<i16>::max());
            if (number) {
                store(base, field.offset, static_cast<i16>(*number));
            }
            return number.has_value();
        }
        case ecs::FieldType::U8: {
            const auto number = integer(0, std::numeric_limits<u8>::max());
            if (number) {
                store(base, field.offset, static_cast<u8>(*number));
            }
            return number.has_value();
        }
        case ecs::FieldType::F32: {
            const std::optional<f64> number = value.asNumber();
            if (number && std::isfinite(*number)) {
                store(base, field.offset, static_cast<f32>(*number));
                return true;
            }
            return false;
        }
        case ecs::FieldType::Vec2:
            if (!readNumbers(value, 2, numbers.data())) {
                return false;
            }
            store(base, field.offset, Vec2{numbers[0], numbers[1]});
            return true;
        case ecs::FieldType::Vec3:
            if (!readNumbers(value, 3, numbers.data())) {
                return false;
            }
            store(base, field.offset, Vec3{numbers[0], numbers[1], numbers[2]});
            return true;
        case ecs::FieldType::Vec4:
            if (!readNumbers(value, 4, numbers.data())) {
                return false;
            }
            store(base, field.offset, Vec4{numbers[0], numbers[1], numbers[2], numbers[3]});
            return true;
        case ecs::FieldType::Quat: {
            if (!readNumbers(value, 4, numbers.data())) {
                return false;
            }
            Quat q{};
            q.x = numbers[0];
            q.y = numbers[1];
            q.z = numbers[2];
            q.w = numbers[3];
            store(base, field.offset, q);
            return true;
        }
        case ecs::FieldType::Color:
            if (!readNumbers(value, 4, numbers.data())) {
                return false;
            }
            store(base, field.offset,
                  Color{.r = numbers[0], .g = numbers[1], .b = numbers[2], .a = numbers[3]});
            return true;
        case ecs::FieldType::Rect:
            if (!readNumbers(value, 4, numbers.data())) {
                return false;
            }
            store(base, field.offset,
                  Rect{.position = {numbers[0], numbers[1]}, .size = {numbers[2], numbers[3]}});
            return true;
        case ecs::FieldType::Entity: {
            if (value.isNull()) {
                store(base, field.offset, ecs::Entity{});
                return true;
            }
            const std::optional<std::string_view> text = value.asString();
            const std::optional<u64> id = text ? idFromText(*text) : std::nullopt;
            const auto found = id ? entities.find(*id) : entities.end();
            if (found == entities.end()) {
                return false;
            }
            store(base, field.offset, found->second);
            return true;
        }
        case ecs::FieldType::String: {
            const std::optional<std::string_view> text = value.asString();
            if (text) {
                textAt(base, field.offset).assign(*text);
            }
            return text.has_value();
        }
        case ecs::FieldType::Enum: {
            if (const std::optional<std::string_view> name = value.asString()) {
                const auto named = std::ranges::find(field.enumValues, *name, &ecs::EnumValue::name);
                if (named == field.enumValues.end()) {
                    return false;
                }
                storeEnum(field, base, named->value);
                return true;
            }
            const std::optional<i64> number = value.asInt();
            if (number) {
                storeEnum(field, base, *number);
            }
            return number.has_value();
        }
    }
    return false;
}

// ---- raw JSON, for the components that are not known
// ----------------------------------------------------------

// Copies `value` into `json` as it is, with objects expanded and arrays of numbers inline.
void copyValue(JsonWriter& json, const JsonValue& value) {
    if (value.isObject()) {
        json.beginObject();
        value.forEachMember([&](std::string_view key, const JsonValue& member) {
            json.key(key);
            copyValue(json, member);
        });
        json.endObject();
    } else if (value.isArray()) {
        bool plain = true;
        value.forEach(
            [&](const JsonValue& element) { plain = plain && !element.isObject() && !element.isArray(); });
        json.beginArray(plain ? JsonWriter::Layout::Inline : JsonWriter::Layout::Expanded);
        value.forEach([&](const JsonValue& element) { copyValue(json, element); });
        json.endArray();
    } else if (value.isString()) {
        json.string(value.asString().value_or(""));
    } else if (value.isBool()) {
        json.boolean(value.asBool().value_or(false));
    } else if (value.isInteger()) {
        json.integer(value.asInt().value_or(0));
    } else if (value.isNumber()) {
        json.number(value.asNumber().value_or(0.0));
    } else {
        json.null();
    }
}

// The same value as one compact line.
std::string compactText(const JsonValue& value) {
    JsonWriter json;
    copyValue(json, value);
    return json.text();
}

// ---- the built-in schema ---------------------------------------------------------------------------------

// The Parent of a loaded entity becomes a real one: the Children of its parent are built, which a Parent
// added as plain data would not do. A parent that is gone, or a cycle, leaves the entity without one.
void finishParent(ecs::World& world, ecs::Entity child) {
    const Parent parent = world.get<Parent>(child);
    world.remove<Parent>(child);
    if (parent.entity.isNull() || parent.entity == child || !world.isAlive(parent.entity) ||
        isDescendantOf(world, parent.entity, child)) {
        return;
    }
    setParent(world, child, parent.entity);
}

} // namespace

// ---- SceneSchema -----------------------------------------------------------------------------------------

void SceneSchema::insert(Entry entry) {
    TESERRA_ASSERT(find(entry.name) == nullptr, "The scene schema has a component named '{}' already",
                   entry.name);
    TESERRA_ASSERT(
        entry.meta->tag || !entry.meta->fields.empty(),
        "Component '{}' has no described fields: describe them with TESERRA_FIELDS to put it in a scene",
        entry.name);
    m_entries.push_back(std::move(entry));
}

const SceneSchema::Entry* SceneSchema::find(std::string_view name) const noexcept {
    const auto found = std::ranges::find(m_entries, name, &Entry::name);
    return found != m_entries.end() ? &*found : nullptr;
}

void SceneSchema::addMigration(i64 from, Migration migration) {
    TESERRA_ASSERT(from >= 0 && migration, "A migration is a function from a version of the layout");
    const auto found = std::ranges::find(m_migrations, from, &std::pair<i64, Migration>::first);
    if (found != m_migrations.end()) {
        found->second = std::move(migration);
    } else {
        m_migrations.emplace_back(from, std::move(migration));
    }
}

const SceneSchema::Migration& SceneSchema::migration(i64 from) const noexcept {
    static const Migration kNone;
    const auto found = std::ranges::find(m_migrations, from, &std::pair<i64, Migration>::first);
    return found != m_migrations.end() ? found->second : kNone;
}

SceneSchema SceneSchema::builtIn() {
    SceneSchema schema;
    schema.add<Transform>();
    schema.add<Parent>(&finishParent);
    schema.add<ecs::Disabled>();
    schema.add<CameraFollow>();
    schema.add<CameraLimits>();
    schema.add<CameraZoom>();
    schema.add<CameraShake>();
    schema.add<CameraTransition>();
    schema.add<CameraBlend>();
    schema.add<ParallaxLayer>();
    schema.add<Collider>();
    schema.add<PointLight2D>();
    return schema;
}

// ---- writeScene ------------------------------------------------------------------------------------------

Result<std::string> writeScene(ecs::World& world, const SceneSchema& schema,
                               const SceneWriteOptions& options) {
    // The entities that belong in the file.
    std::vector<ecs::Entity> saved;
    world.forEachEntity([&](ecs::Entity entity) {
        const bool known = std::ranges::any_of(
            schema.entries(), [&](const SceneSchema::Entry& entry) { return entry.has(world, entity); });
        if (known || world.has<StableId>(entity) || world.has<UnknownComponents>(entity)) {
            saved.push_back(entity);
        }
    });

    // Every one has an id of its own; those that have none, or the one of another, get a new one.
    const std::function<u64()> newId = options.newId ? options.newId : randomIds();
    std::unordered_set<u64> used;
    std::vector<ecs::Entity> needId;
    for (const ecs::Entity entity : saved) {
        const StableId* id = world.tryGet<StableId>(entity);
        if (id == nullptr || id->value == 0 || !used.insert(id->value).second) {
            needId.push_back(entity);
        }
    }
    for (const ecs::Entity entity : needId) {
        u64 id = 0;
        for (int attempt = 0; attempt < 64 && (id == 0 || used.contains(id)); ++attempt) {
            id = newId();
        }
        if (id == 0 || used.contains(id)) {
            return fail(ErrorCode::Internal, Module::Scene, "Could not find an unused id for an entity");
        }
        used.insert(id);
        if (StableId* existing = world.tryGet<StableId>(entity)) {
            existing->value = id;
        } else {
            world.add<StableId>(entity, StableId{.value = id});
        }
    }

    EntityIds ids;
    std::vector<std::pair<u64, ecs::Entity>> ordered;
    for (const ecs::Entity entity : saved) {
        const u64 id = world.get<StableId>(entity).value;
        ids.emplace(entity, id);
        ordered.emplace_back(id, entity);
    }
    std::ranges::sort(ordered, {}, &std::pair<u64, ecs::Entity>::first);

    JsonWriter json(2);
    WriteContext context{.ids = ids};
    json.beginObject();
    json.key("version").integer(kSceneFileVersion);
    json.key("entities").beginArray(JsonWriter::Layout::Expanded);
    for (const auto& [id, entity] : ordered) {
        json.beginObject();
        json.key("id").string(idToText(id));
        json.key("components").beginObject();
        for (const SceneSchema::Entry& entry : schema.entries()) {
            if (!entry.has(world, entity)) {
                continue;
            }
            json.key(entry.name).beginObject();
            const auto* data =
                entry.get != nullptr ? static_cast<const std::byte*>(entry.get(world, entity)) : nullptr;
            const auto* defaults = static_cast<const std::byte*>(entry.defaults.get());
            if (data != nullptr && defaults != nullptr) {
                for (const ecs::FieldDescriptor& field : entry.meta->fields) {
                    if (!sameField(field, data, defaults, ids)) {
                        json.key(field.name);
                        writeField(json, field, data, context);
                    }
                }
            }
            json.endObject();
        }
        if (const UnknownComponents* unknown = world.tryGet<UnknownComponents>(entity)) {
            std::vector<const UnknownComponent*> kept;
            kept.reserve(unknown->components.size());
            for (const UnknownComponent& component : unknown->components) {
                kept.push_back(&component);
            }
            std::ranges::sort(kept, {}, &UnknownComponent::name);
            for (const UnknownComponent* component : kept) {
                const Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(component->json);
                if (parsed) {
                    json.key(component->name);
                    copyValue(json, parsed->root());
                }
            }
        }
        json.endObject();
        json.endObject();
    }
    json.endArray();
    json.endObject();
    if (context.dangling > 0) {
        TESERRA_LOG_WARN(LogCategory::Scene,
                         "{} references to entities that are not in the scene were written as null",
                         context.dangling);
    }
    return json.text() + "\n";
}

// ---- readScene -------------------------------------------------------------------------------------------

namespace {

// What the file says about one entity, before anything is made.
struct EntityPlan {
    u64 id = 0;
    JsonValue components;
};

} // namespace

Result<SceneLoad> readScene(ecs::World& world, const SceneSchema& schema, std::string_view json) {
    // The document, migrated to the version this engine writes.
    std::string text(json);
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::string_view(text));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The scene file is not JSON: {}",
                    parsed.error().message);
    }
    std::optional<assets::JsonDocument> document(std::move(*parsed));
    const std::optional<i64> fileVersion = document->root()["version"].asInt();
    if (!document->root().isObject() || !fileVersion) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The scene file has no integer \"version\"");
    }
    if (*fileVersion > kSceneFileVersion) {
        return fail(ErrorCode::Unsupported, Module::Scene,
                    "The scene file is version {}; this engine reads up to {}: update the engine",
                    *fileVersion, kSceneFileVersion);
    }
    for (i64 version = *fileVersion; version < kSceneFileVersion; ++version) {
        const SceneSchema::Migration& migrate = schema.migration(version);
        if (!migrate) {
            return fail(ErrorCode::Unsupported, Module::Scene,
                        "The scene file is version {} and nothing migrates it to version {}", version,
                        version + 1);
        }
        Result<std::string> next = migrate(document->root());
        if (!next) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "Migrating the scene file from version {} failed: {}", version, next.error().message);
        }
        text = std::move(*next);
        Result<assets::JsonDocument> reparsed = assets::JsonDocument::parse(std::string_view(text));
        if (!reparsed || reparsed->root()["version"].asInt() != version + 1) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "The migration from version {} did not make a version {} scene file", version,
                        version + 1);
        }
        document.emplace(std::move(*reparsed));
    }

    // Everything that can make the file unusable is checked before anything is made.
    const JsonValue list = document->root()["entities"];
    if (!list.isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The scene file has no \"entities\" list");
    }
    std::vector<EntityPlan> plans;
    std::unordered_set<u64> seen;
    std::optional<Error> problem;
    list.forEach([&](const JsonValue& entity) {
        if (problem) {
            return;
        }
        const usize number = plans.size();
        const std::optional<std::string_view> idText = entity["id"].asString();
        const std::optional<u64> id = idText ? idFromText(*idText) : std::nullopt;
        if (!entity.isObject() || !id) {
            problem =
                Error{ErrorCode::InvalidData, Module::Scene,
                      std::format("Entity {} of the scene file has no id of 1 to 16 hex digits", number)};
        } else if (!seen.insert(*id).second) {
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("The id {} is used by two entities of the scene file", *idText)};
        } else if (entity["components"].exists() && !entity["components"].isObject()) {
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("The components of entity {} are not an object", *idText)};
        } else {
            plans.push_back({.id = *id, .components = entity["components"]});
        }
    });
    if (problem) {
        return Unexpected(*problem);
    }

    // The entities first, so that a reference can point to one that comes later in the file.
    SceneLoad load;
    load.fileVersion = *fileVersion;
    IdEntities entities;
    load.entities.reserve(plans.size());
    for (const EntityPlan& plan : plans) {
        const ecs::Entity entity = world.create();
        world.add<StableId>(entity, StableId{.value = plan.id});
        entities.emplace(plan.id, entity);
        load.entities.push_back(entity);
    }

    std::vector<std::pair<const SceneSchema::Entry*, ecs::Entity>> finishing;
    for (usize index = 0; index < plans.size(); ++index) {
        const ecs::Entity entity = load.entities[index];
        const std::string idText = idToText(plans[index].id);
        plans[index].components.forEachMember([&](std::string_view name, const JsonValue& value) {
            const SceneSchema::Entry* entry = schema.find(name);
            if (entry == nullptr) {
                // Written by something this build does not have: kept for the next save.
                UnknownComponents* unknown = world.tryGet<UnknownComponents>(entity);
                if (unknown == nullptr) {
                    unknown = &world.add<UnknownComponents>(entity);
                }
                unknown->components.push_back({.name = std::string(name), .json = compactText(value)});
                ++load.unknownComponents;
                return;
            }
            if (entry->has(world, entity)) {
                return; // a name written twice: the first wins
            }
            auto* data = static_cast<std::byte*>(entry->add(world, entity));
            if (!value.isObject()) {
                TESERRA_LOG_WARN(LogCategory::Scene,
                                 "Entity {}: '{}' is not an object; its defaults are used", idText, name);
                ++load.skippedMembers;
            } else if (data != nullptr) {
                value.forEachMember([&](std::string_view fieldName, const JsonValue& fieldValue) {
                    const auto field =
                        std::ranges::find(entry->meta->fields, fieldName, &ecs::FieldDescriptor::name);
                    if (field == entry->meta->fields.end() ||
                        !readField(fieldValue, *field, data, entities)) {
                        TESERRA_LOG_WARN(LogCategory::Scene,
                                         "Entity {}: {}.{} could not be used and was left out", idText, name,
                                         fieldName);
                        ++load.skippedMembers;
                    }
                });
            }
            if (entry->finish != nullptr) {
                finishing.emplace_back(entry, entity);
            }
        });
    }
    for (const auto& [entry, entity] : finishing) {
        entry->finish(world, entity);
    }
    return load;
}

} // namespace teserra::scene

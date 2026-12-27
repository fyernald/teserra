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
#include <teserra/scene/name.hpp>
#include <teserra/scene/parallax.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>

#include "scene_file_detail.hpp"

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
using detail::EntityIds;
using detail::IdEntities;
using detail::idFromText;
using detail::idToText;
using detail::randomIds;
using detail::readNumbers;
using detail::writeF32;
using detail::writeF64;
using detail::writeNumbers;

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
        case ecs::FieldType::F64:
            return sizeof(f64);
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
        case ecs::FieldType::F64:
            writeF64(json, load<f64>(base, field.offset));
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
        case ecs::FieldType::F64: {
            const std::optional<f64> number = value.asNumber();
            if (number && std::isfinite(*number)) {
                store(base, field.offset, *number);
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

// ---- the contexts of codecs
// ----------------------------------------------------------------------------------

u64 SceneWriteContext::idOf(ecs::Entity entity) const {
    const auto found = m_ids->find(entity);
    return found != m_ids->end() ? found->second : 0;
}

ecs::Entity SceneReadContext::entityOf(u64 id) const {
    const auto found = m_entities->find(id);
    return found != m_entities->end() ? found->second : ecs::Entity{};
}

// ---- SceneSchema -----------------------------------------------------------------------------------------

void SceneSchema::insert(Entry entry) {
    TESERRA_ASSERT(find(entry.name) == nullptr, "The scene schema has a component named '{}' already",
                   entry.name);
    TESERRA_ASSERT(entry.meta->tag || !entry.meta->fields.empty() || entry.writeExtra != nullptr,
                   "Component '{}' has no described fields or codec: use TESERRA_FIELDS or SceneCodec to put "
                   "it in a scene",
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
    schema.add<Name>();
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
    schema.add<UiRect>();
    schema.add<UiContainer>();
    schema.add<UiTextPadding>();
    schema.add<UiLayoutItem>();
    schema.add<UiScroll>();
    registerAnimationSceneComponents(schema);
    registerPhysicsSceneComponents(schema);
#if TESERRA_HAS_RENDERER
    registerRenderSceneComponents(schema);
#endif
#if TESERRA_HAS_AUDIO
    registerAudioSceneComponents(schema);
#endif
    registerSkeletonSceneComponents(schema);
    return schema;
}

// ---- writeScene ------------------------------------------------------------------------------------------

namespace detail {

Result<u64> unusedId(const std::function<u64()>& newId, std::unordered_set<u64>& used) {
    u64 id = 0;
    for (int attempt = 0; attempt < 64 && (id == 0 || used.contains(id)); ++attempt) {
        id = newId();
    }
    if (id == 0 || used.contains(id)) {
        return fail(ErrorCode::Internal, Module::Scene, "Could not find an unused id for an entity");
    }
    used.insert(id);
    return id;
}

std::vector<ecs::Entity> savedEntities(ecs::World& world, const SceneSchema& schema) {
    std::vector<ecs::Entity> saved;
    world.forEachEntity([&](ecs::Entity entity) {
        if (world.has<PrefabPart>(entity)) {
            return; // made from a prefab: the instance it belongs to is saved, not this
        }
        const bool known = std::ranges::any_of(
            schema.entries(), [&](const SceneSchema::Entry& entry) { return entry.has(world, entity); });
        if (known || world.has<StableId>(entity) || world.has<UnknownComponents>(entity) ||
            world.has<PrefabInstance>(entity)) {
            saved.push_back(entity);
        }
    });
    return saved;
}

Result<EntityIds> giveStableIds(ecs::World& world, std::span<const ecs::Entity> saved,
                                const SceneWriteOptions& options) {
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
        const Result<u64> id = unusedId(newId, used);
        if (!id) {
            return Unexpected(id.error());
        }
        if (StableId* existing = world.tryGet<StableId>(entity)) {
            existing->value = *id;
        } else {
            world.add<StableId>(entity, StableId{.value = *id});
        }
    }
    EntityIds ids;
    for (const ecs::Entity entity : saved) {
        ids.emplace(entity, world.get<StableId>(entity).value);
    }
    return ids;
}

std::string writeDocument(ecs::World& world, const SceneSchema& schema, const EntityIds& ids,
                          std::span<const ecs::Entity> written, const assets::AssetRegistry* registry,
                          bool warnDangling) {
    std::vector<std::pair<u64, ecs::Entity>> ordered;
    ordered.reserve(written.size());
    for (const ecs::Entity entity : written) {
        ordered.emplace_back(ids.at(entity), entity);
    }
    std::ranges::sort(ordered, {}, &std::pair<u64, ecs::Entity>::first);

    JsonWriter json(2);
    WriteContext context{.ids = ids};
    const SceneWriteContext codecContext(ids, registry);
    json.beginObject();
    json.key("version").integer(kSceneFileVersion);
    json.key("entities").beginArray(JsonWriter::Layout::Expanded);
    for (const auto& [id, entity] : ordered) {
        json.beginObject();
        json.key("id").string(idToText(id));
        // An instance of a prefab is its path and what it overrides; of its own components only the ones that
        // place it (the others come from the prefab).
        const PrefabInstance* instance = world.tryGet<PrefabInstance>(entity);
        if (instance != nullptr) {
            json.key("prefab").string(instance->prefab);
            if (!instance->overrides.empty()) {
                json.key("overrides").beginArray(JsonWriter::Layout::Expanded);
                for (const PrefabOverride& change : instance->overrides) {
                    const Result<assets::JsonDocument> value = assets::JsonDocument::parse(change.json);
                    if (!value) {
                        continue;
                    }
                    json.beginObject();
                    json.key("path").string(change.path);
                    json.key("value");
                    copyValue(json, value->root());
                    json.endObject();
                }
                json.endArray();
            }
        }
        json.key("components").beginObject();
        for (const SceneSchema::Entry& entry : schema.entries()) {
            if (!entry.has(world, entity) ||
                (instance != nullptr && entry.name != "Transform" && entry.name != "Parent")) {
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
            if (entry.writeExtra != nullptr && data != nullptr && defaults != nullptr) {
                entry.writeExtra(json, data, defaults, codecContext);
            }
            json.endObject();
        }
        if (const UnknownComponents* unknown = world.tryGet<UnknownComponents>(entity);
            unknown != nullptr && instance == nullptr) {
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
    if (warnDangling && context.dangling > 0) {
        TESERRA_LOG_WARN(LogCategory::Scene,
                         "{} references to entities that are not in the scene were written as null",
                         context.dangling);
    }
    return json.text() + "\n";
}

} // namespace detail

std::optional<std::string> codecMemberJson(const SceneSchema::Entry& entry, const void* component,
                                           std::string_view member, const assets::AssetRegistry* assets) {
    if (entry.writeExtra == nullptr || component == nullptr) {
        return std::nullopt;
    }
    const std::unordered_map<ecs::Entity, u64> noIds;
    assets::JsonWriter json;
    json.beginObject(assets::JsonWriter::Layout::Inline);
    entry.writeExtra(json, component, entry.defaults.get(), SceneWriteContext(noIds, assets));
    json.endObject();
    const Result<assets::JsonDocument> written = assets::JsonDocument::parse(json.text());
    if (!written) {
        return std::nullopt;
    }
    const assets::JsonValue value = written->root()[member];
    if (!value.exists()) {
        return std::nullopt;
    }
    return compactText(value);
}

Result<void> setCodecMember(const SceneSchema::Entry& entry, void* component, std::string_view member,
                            std::string_view valueJson, assets::AssetRegistry* assets) {
    if (entry.readExtra == nullptr || component == nullptr) {
        return fail(ErrorCode::NotFound, Module::Scene, "{} has no member '{}' outside its fields",
                    entry.name, member);
    }
    TESERRA_TRY_ASSIGN(const assets::JsonDocument document, assets::JsonDocument::parse(valueJson));
    const std::unordered_map<u64, ecs::Entity> noEntities;
    switch (entry.readExtra(member, document.root(), component, SceneReadContext(noEntities, assets))) {
        case SceneMember::Read:
            return {};
        case SceneMember::Unknown:
            return fail(ErrorCode::NotFound, Module::Scene, "{} has no member '{}'", entry.name, member);
        case SceneMember::Bad:
            break;
    }
    return fail(ErrorCode::InvalidData, Module::Scene, "{} cannot take {} as '{}'", entry.name, valueJson,
                member);
}

Result<std::string> writeScene(ecs::World& world, const SceneSchema& schema,
                               const SceneWriteOptions& options) {
    const std::vector<ecs::Entity> saved = detail::savedEntities(world, schema);
    const Result<EntityIds> ids = detail::giveStableIds(world, saved, options);
    if (!ids) {
        return Unexpected(ids.error());
    }
    return detail::writeDocument(world, schema, *ids, saved, options.assets);
}

// ---- reading: what scene files and prefabs share
// ----------------------------------------------------------------

namespace detail {

Result<ParsedScene> parseSceneDocument(std::string_view json, const SceneSchema& schema,
                                       std::string_view what) {
    std::string text(json);
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::string_view(text));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The {} is not JSON: {}", what,
                    parsed.error().message);
    }
    ParsedScene result;
    result.document.emplace(std::move(*parsed));
    const std::optional<i64> fileVersion = result.document->root()["version"].asInt();
    if (!result.document->root().isObject() || !fileVersion) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The {} has no integer \"version\"", what);
    }
    result.fileVersion = *fileVersion;
    if (*fileVersion > kSceneFileVersion) {
        return fail(ErrorCode::Unsupported, Module::Scene,
                    "The {} is version {}; this engine reads up to {}: update the engine", what, *fileVersion,
                    kSceneFileVersion);
    }
    for (i64 version = *fileVersion; version < kSceneFileVersion; ++version) {
        const SceneSchema::Migration& migrate = schema.migration(version);
        if (!migrate) {
            return fail(ErrorCode::Unsupported, Module::Scene,
                        "The {} is version {} and nothing migrates it to version {}", what, version,
                        version + 1);
        }
        Result<std::string> next = migrate(result.document->root());
        if (!next) {
            return fail(ErrorCode::InvalidData, Module::Scene, "Migrating the {} from version {} failed: {}",
                        what, version, next.error().message);
        }
        text = std::move(*next);
        Result<assets::JsonDocument> reparsed = assets::JsonDocument::parse(std::string_view(text));
        if (!reparsed || reparsed->root()["version"].asInt() != version + 1) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "The migration of the {} from version {} did not make a version {} file", what,
                        version, version + 1);
        }
        result.document.emplace(std::move(*reparsed));
    }
    return result;
}

Result<std::vector<EntryPlan>> planEntries(const JsonValue& list, std::string_view what) {
    if (!list.isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene, "The {} has no \"entities\" list", what);
    }
    std::vector<EntryPlan> plans;
    plans.reserve(list.size());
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
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("Entity {} of the {} has no id of 1 to 16 hex digits", number, what)};
        } else if (!seen.insert(*id).second) {
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("The id {} is used by two entities of the {}", *idText, what)};
        } else if (entity["components"].exists() && !entity["components"].isObject()) {
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("The components of entity {} are not an object", *idText)};
        } else if (entity["prefab"].exists() && !entity["prefab"].isString()) {
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("The prefab of entity {} is not a path", *idText)};
        } else if (entity["overrides"].exists() && !entity["overrides"].isArray()) {
            problem = Error{ErrorCode::InvalidData, Module::Scene,
                            std::format("The overrides of entity {} are not a list", *idText)};
        } else {
            plans.push_back({.id = *id, .entry = entity});
        }
    });
    if (problem) {
        return Unexpected(*problem);
    }
    return plans;
}

bool applyMember(const LoadEnv& env, const SceneSchema::Entry& entry, std::byte* data,
                 std::string_view member, const JsonValue& value) {
    const auto field = std::ranges::find(entry.meta->fields, member, &ecs::FieldDescriptor::name);
    if (field != entry.meta->fields.end()) {
        return readField(value, *field, data, env.entities);
    }
    if (entry.readExtra != nullptr) {
        const SceneReadContext context(env.entities, env.options.assets, env.options.background);
        return entry.readExtra(member, value, data, context) == SceneMember::Read;
    }
    return false;
}

namespace {

// The components of one entry's "components" object, made on `entity` (or read into the ones it has).
void loadComponents(const LoadEnv& env, Finishing& finishing, ecs::Entity entity, const JsonValue& components,
                    std::string_view idText) {
    components.forEachMember([&](std::string_view name, const JsonValue& value) {
        const SceneSchema::Entry* entry = env.schema.find(name);
        if (entry == nullptr) {
            // Written by something this build does not have: kept for the next save.
            UnknownComponents* unknown = env.world.tryGet<UnknownComponents>(entity);
            if (unknown == nullptr) {
                unknown = &env.world.add<UnknownComponents>(entity);
            }
            unknown->components.push_back({.name = std::string(name), .json = compactText(value)});
            ++env.stats.unknownComponents;
            return;
        }
        // A component that the entity has already (from a prefab) is read into.
        const bool had = entry->has(env.world, entity);
        auto* data =
            static_cast<std::byte*>(had ? (entry->get != nullptr ? entry->get(env.world, entity) : nullptr)
                                        : entry->add(env.world, entity));
        if (!value.isObject()) {
            TESERRA_LOG_WARN(LogCategory::Scene, "Entity {}: '{}' is not an object; its defaults are used",
                             idText, name);
            ++env.stats.skippedMembers;
        } else if (data != nullptr) {
            value.forEachMember([&](std::string_view fieldName, const JsonValue& fieldValue) {
                if (!applyMember(env, *entry, data, fieldName, fieldValue)) {
                    TESERRA_LOG_WARN(LogCategory::Scene,
                                     "Entity {}: {}.{} could not be used and was left out", idText, name,
                                     fieldName);
                    ++env.stats.skippedMembers;
                }
            });
        }
        if (entry->finish != nullptr) {
            finishing.emplace_back(entry, entity);
        }
    });
}

} // namespace

void loadEntry(const LoadEnv& env, Finishing& finishing, ecs::Entity entity, const JsonValue& entry,
               std::string_view idText) {
    // An instance of a prefab: its entities first, then what places its root, then its overrides.
    const JsonValue prefab = entry["prefab"];
    std::vector<PrefabOverride> overrides;
    if (prefab.exists()) {
        PrefabInstance& instance = env.world.add<PrefabInstance>(entity);
        instance.prefab = std::string(prefab.asString().value_or(""));
        entry["overrides"].forEach([&](const JsonValue& change) {
            const std::optional<std::string_view> path = change["path"].asString();
            if (!path || !change["value"].exists()) {
                TESERRA_LOG_WARN(LogCategory::Scene, "Entity {}: an override has no path or no value",
                                 idText);
                ++env.stats.skippedMembers;
                return;
            }
            overrides.push_back({.path = std::string(*path), .json = compactText(change["value"])});
        });
        instance.overrides = overrides;
        if (const Result<void> filled = fillInstance(env, entity, instance.prefab); !filled) {
            TESERRA_LOG_WARN(LogCategory::Scene, "Entity {}: the prefab '{}' could not be made: {}", idText,
                             instance.prefab, filled.error().message);
            ++env.stats.skippedMembers;
            overrides.clear();
        }
    }
    loadComponents(env, finishing, entity, entry["components"], idText);
    for (const PrefabOverride& change : overrides) {
        if (const Result<void> applied = applyOverride(env, entity, change); !applied) {
            TESERRA_LOG_WARN(LogCategory::Scene, "Entity {}: the override '{}' was left out: {}", idText,
                             change.path, applied.error().message);
            ++env.stats.skippedMembers;
        }
    }
}

Result<PlannedScene> planScene(std::string_view json, const SceneSchema& schema, std::string_view what) {
    Result<ParsedScene> parsed = parseSceneDocument(json, schema, what);
    if (!parsed) {
        return Unexpected(parsed.error());
    }
    Result<std::vector<EntryPlan>> plans = planEntries(parsed->root()["entities"], what);
    if (!plans) {
        return Unexpected(plans.error());
    }
    return PlannedScene{.parsed = std::move(*parsed), .plans = std::move(*plans)};
}

void loadPlans(ecs::World& world, const SceneSchema& schema, const SceneReadOptions& options,
               std::span<const EntryPlan> plans, const IdEntities& entities, SceneLoad& load) {
    LoadStats stats;
    const LoadEnv env{
        .world = world, .schema = schema, .options = options, .entities = entities, .stats = stats};
    Finishing finishing;
    for (usize index = 0; index < plans.size(); ++index) {
        loadEntry(env, finishing, load.entities[index], plans[index].entry, idToText(plans[index].id));
    }
    for (const auto& [entry, entity] : finishing) {
        entry->finish(world, entity);
    }
    load.unknownComponents = stats.unknownComponents;
    load.skippedMembers = stats.skippedMembers;
}

} // namespace detail

// ---- readScene -------------------------------------------------------------------------------------------

Result<SceneLoad> readScene(ecs::World& world, const SceneSchema& schema, std::string_view json,
                            const SceneReadOptions& options) {
    // The document, migrated to the version this engine writes, and everything that can make it unusable
    // checked before anything is made.
    const Result<detail::PlannedScene> planned = detail::planScene(json, schema, "scene file");
    if (!planned) {
        return Unexpected(planned.error());
    }
    const std::vector<detail::EntryPlan>& plans = planned->plans;

    // The entities first, so that a reference can point to one that comes later in the file.
    SceneLoad load;
    load.fileVersion = planned->parsed.fileVersion;
    detail::IdEntities entities;
    load.entities.reserve(plans.size());
    for (const detail::EntryPlan& plan : plans) {
        const ecs::Entity entity = world.create();
        world.add<StableId>(entity, StableId{.value = plan.id});
        entities.emplace(plan.id, entity);
        load.entities.push_back(entity);
    }

    detail::loadPlans(world, schema, options, plans, entities, load);
    return load;
}

// ---- reloadScene -----------------------------------------------------------------------------------------

namespace detail {

void clearSceneEntity(ecs::World& world, const SceneSchema& schema, ecs::Entity entity) {
    if (world.has<PrefabInstance>(entity)) {
        destroyPrefabParts(world, entity);
        world.remove<PrefabInstance>(entity);
    }
    if (world.has<Parent>(entity)) {
        removeParent(world, entity);
    }
    for (const SceneSchema::Entry& entry : schema.entries()) {
        if (entry.has(world, entity)) {
            entry.remove(world, entity);
        }
    }
    if (world.has<UnknownComponents>(entity)) {
        world.remove<UnknownComponents>(entity);
    }
}

void destroySceneEntity(ecs::World& world, ecs::Entity entity) {
    if (world.has<PrefabInstance>(entity)) {
        destroyPrefabParts(world, entity);
    }
    if (world.has<Parent>(entity)) {
        removeParent(world, entity);
    }
    if (const Children* children = world.tryGet<Children>(entity)) {
        const std::vector<ecs::Entity> kids = children->entities;
        for (const ecs::Entity child : kids) {
            if (world.isAlive(child)) {
                removeParent(world, child);
            }
        }
    }
    world.destroy(entity);
}

} // namespace detail

Result<SceneLoad> reloadScene(ecs::World& world, const SceneSchema& schema, std::string_view json,
                              const SceneLoad& previous, const SceneReadOptions& options) {
    const Result<detail::PlannedScene> planned = detail::planScene(json, schema, "scene file");
    if (!planned) {
        return Unexpected(planned.error());
    }
    const std::vector<detail::EntryPlan>& plans = planned->plans;

    // The entities of the old file by their id, then the ones the new file keeps and the ones it makes.
    std::unordered_map<u64, ecs::Entity> old;
    for (const ecs::Entity entity : previous.entities) {
        if (const StableId* id = world.isAlive(entity) ? world.tryGet<StableId>(entity) : nullptr) {
            old.emplace(id->value, entity);
        }
    }
    SceneLoad load;
    load.fileVersion = planned->parsed.fileVersion;
    detail::IdEntities entities;
    load.entities.reserve(plans.size());
    for (const detail::EntryPlan& plan : plans) {
        ecs::Entity entity;
        if (const auto found = old.find(plan.id); found != old.end()) {
            entity = found->second;
            old.erase(found);
            detail::clearSceneEntity(world, schema, entity);
        } else {
            entity = world.create();
            world.add<StableId>(entity, StableId{.value = plan.id});
        }
        entities.emplace(plan.id, entity);
        load.entities.push_back(entity);
    }
    for (const auto& [id, entity] : old) {
        detail::destroySceneEntity(world, entity); // the file no longer has it
    }

    detail::loadPlans(world, schema, options, plans, entities, load);
    return load;
}

// ---- the SceneFile asset ---------------------------------------------------------------------------------

Result<SceneFile> SceneFileLoader::load(assets::AssetLoadContext& /*context*/,
                                        std::span<const std::byte> bytes) {
    const Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(bytes);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A scene file is JSON: {}",
                    parsed.error().message);
    }
    if (!parsed->root().isObject() || !parsed->root()["entities"].isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A scene file is an object with a list of \"entities\"");
    }
    return SceneFile{.json =
                         std::string(reinterpret_cast<const char*>(bytes.data()),
                                     bytes.size())}; // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

Result<void> SceneFileLoader::reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                     SceneFile& asset) {
    Result<SceneFile> reloaded = load(context, bytes);
    if (!reloaded) {
        return Unexpected(reloaded.error()); // the asset keeps what it had
    }
    asset = std::move(*reloaded);
    return {};
}

} // namespace teserra::scene

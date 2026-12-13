#pragma once

// Scene files (docs/adr/0034-scene-file-format.md, docs/architecture/ecs.md#scene-files, #661): a World's
// entities and their components written as JSON and read back.
//
//   scene::SceneSchema schema = scene::SceneSchema::builtIn();
//   schema.add<Health>();                                   // a game component with TESERRA_FIELDS
//   const Result<std::string> text = scene::writeScene(level.world(), schema);
//   ...
//   const Result<scene::SceneLoad> loaded = scene::readScene(other.world(), schema, *text);
//
// The file is one JSON object, `{"version": 1, "entities": [...]}`, and an entity is
// `{"id": "9f2c...", "components": {"Transform": {"position": [0, 1, 0]}}}`: a stable id that means the same
// in every file and every run (a World's own entity handles do not), and its components by registered name
// with the fields of their ComponentFields, a field that has its default value left out.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/ecs/world.hpp>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace teserra::assets {
class JsonValue;
}

namespace teserra::scene {

/// The version of the scene file layout that this engine writes; a file of an older one is migrated on load.
inline constexpr i64 kSceneFileVersion = 1;

/// The id of an entity in scene files: 64 bits, written as a hex string, chosen when the entity is first
/// saved and kept for good, so that a file mentions the entity by something that does not change when
/// entities are added or removed. Entity references (a camera's target, a Parent) are saved as the id of the
/// entity. Ids are random, so two people who add entities to one scene on two branches do not collide.
struct StableId {
    u64 value = 0;
};

/// One component of a loaded entity that the schema does not know (written by a newer engine, or by a plugin
/// that is not loaded): its name and its value as compact JSON, kept so that saving the scene writes it back.
struct UnknownComponent {
    std::string name;
    std::string json;
};

/// The components an entity carried from a file without the schema knowing them.
struct UnknownComponents {
    std::vector<UnknownComponent> components;
};

/// The component types a scene file can hold, by registered name. Add a type with add<T>() (it needs a name
/// registered with TESERRA_COMPONENT, and either fields described with TESERRA_FIELDS or no data at all, a
/// tag); builtIn() has the engine's own.
class SceneSchema {
public:
    /// A component type of the schema, with what the reader and the writer need to treat it without knowing
    /// its type.
    struct Entry {
        std::string_view name;
        const ecs::ComponentMeta* meta = nullptr;
        /// Whether the entity has it, a tag included.
        bool (*has)(const ecs::World&, ecs::Entity) = nullptr;
        /// The component's memory; nullptr for a tag or an entity without it.
        const void* (*get)(ecs::World&, ecs::Entity) = nullptr;
        /// Gives the entity a default-constructed component and returns its memory (nullptr for a tag).
        void* (*add)(ecs::World&, ecs::Entity) = nullptr;
        /// Called once the fields of the component are read and the entities they refer to exist; nullptr for
        /// most. The Parent component builds the Children of its parent here.
        void (*finish)(ecs::World&, ecs::Entity) = nullptr;
        /// A default-constructed component, which saved fields are compared with.
        std::shared_ptr<const void> defaults;
    };

    /// Adds component type `T`. The type needs a registered name (asserted), no other type of the schema may
    /// share it, and `T` must be default-constructible.
    template <ecs::Component T>
    void add(void (*finish)(ecs::World&, ecs::Entity) = nullptr) {
        static_assert(std::is_default_constructible_v<T>, "a scene component must be default-constructible");
        static_assert(ecs::hasRegisteredName<T>(),
                      "a scene component needs a name: TESERRA_COMPONENT(Type, \"Name\") at global scope");
        Entry entry;
        entry.name = ecs::componentName<T>();
        entry.meta = &ecs::componentMeta<T>();
        entry.has = [](const ecs::World& world, ecs::Entity entity) { return world.has<T>(entity); };
        if constexpr (std::is_empty_v<T>) {
            entry.add = [](ecs::World& world, ecs::Entity entity) -> void* {
                world.add<T>(entity);
                return nullptr;
            };
        } else {
            entry.get = [](ecs::World& world, ecs::Entity entity) -> const void* {
                return world.tryGet<T>(entity);
            };
            entry.add = [](ecs::World& world, ecs::Entity entity) -> void* { return &world.add<T>(entity); };
            entry.defaults = std::make_shared<const T>();
        }
        entry.finish = finish;
        insert(std::move(entry));
    }

    /// The entry named `name`, or nullptr.
    [[nodiscard]] const Entry* find(std::string_view name) const noexcept;
    /// The entries in the order they were added, which is the order components are written in.
    [[nodiscard]] std::span<const Entry> entries() const noexcept { return m_entries; }

    /// Turns the JSON of a file of version `from` into the JSON of version `from + 1`, including its
    /// "version" member. Nothing is registered for it while kSceneFileVersion is 1, the first one.
    using Migration = std::function<Result<std::string>(const assets::JsonValue& root)>;
    void addMigration(i64 from, Migration migration);
    /// The migration of version `from`, or an empty function.
    [[nodiscard]] const Migration& migration(i64 from) const noexcept;

    /// The engine's own components that a file can hold with field tables: Transform, Parent, the camera
    /// components, ParallaxLayer, Collider, PointLight2D and Disabled.
    [[nodiscard]] static SceneSchema builtIn();

private:
    void insert(Entry entry);

    std::vector<Entry> m_entries;
    std::vector<std::pair<i64, Migration>> m_migrations;
};

/// How writeScene() chooses the id of an entity that has none.
struct SceneWriteOptions {
    /// Gives each new id; 0 and an id the scene has are asked again. Empty uses random ones. A test or a tool
    /// that wants the same file every time passes its own.
    std::function<u64()> newId{};
};

/// The scene as JSON text: every entity of `world` that has a component of the schema (or a StableId, or
/// components kept from a file), ordered by id, each with its id and its components in the schema's order,
/// then the ones kept from a file. An entity without a StableId is given one, so the world changes: that is
/// what makes a second save of the same world the same text. A reference to an entity that is not saved is
/// written as null.
[[nodiscard]] Result<std::string> writeScene(ecs::World& world, const SceneSchema& schema,
                                             const SceneWriteOptions& options = {});

/// What readScene() made of a file.
struct SceneLoad {
    /// The entities made, in the order of the file.
    std::vector<ecs::Entity> entities;
    /// The version the file had, before any migration.
    i64 fileVersion = 0;
    /// Components that the schema does not know, kept on their entities as UnknownComponents.
    u32 unknownComponents = 0;
    /// Members that could not be used and were left out: a field the component has no more, a value of the
    /// wrong type or out of range, an entity id that no entity has.
    u32 skippedMembers = 0;
};

/// Reads `json` into new entities of `world`, with the components of the schema, a StableId each, and the
/// references between them mapped to the new entities. A file of an older version is migrated first. An
/// unknown component is kept, a member that cannot be used is skipped and counted (and logged), and the rest
/// loads; a file that is not a scene (not JSON, no entities, a duplicate id, a version that is newer than
/// kSceneFileVersion or that has no migration) fails with the reason and leaves `world` as it was.
[[nodiscard]] Result<SceneLoad> readScene(ecs::World& world, const SceneSchema& schema,
                                          std::string_view json);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::StableId, "StableId");
TESERRA_COMPONENT(teserra::scene::UnknownComponents, "UnknownComponents");

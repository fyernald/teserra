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

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/ecs/world.hpp>

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace teserra::assets {
class JsonValue;
class JsonWriter;
} // namespace teserra::assets

namespace teserra::scene {

/// The version of the scene file layout that this engine writes; a file of an older one is migrated on load.
inline constexpr i64 kSceneFileVersion = 1;

/// The id of an entity in scene files: 64 bits, written as a hex string, chosen when the entity is first
/// saved and kept for good, so that a file mentions the entity by something that does not change when
/// entities are added or removed. Entity references (a camera's target, a Parent) are saved as the id of the
/// entity. Ids are random, so two people who add entities to one scene on two branches do not collide.
struct StableId {
    /// The id; 0 is none.
    u64 value = 0;
};

/// What a codec sees while a scene is written: the ids of the entities, and the registry that knows the paths
/// of assets.
class SceneWriteContext {
public:
    /// A context for the entities `ids` and the assets of `assets`, which must outlive it; `assets` may be
    /// null.
    SceneWriteContext(const std::unordered_map<ecs::Entity, u64>& ids,
                      const assets::AssetRegistry* assets) noexcept
        : m_ids(&ids), m_assets(assets) {}

    /// The id `entity` is written as, or 0 for an entity that is not in the file.
    [[nodiscard]] u64 idOf(ecs::Entity entity) const;
    /// The virtual path `asset` is written as: empty for a null asset, an asset the registry does not know,
    /// or when writeScene() was given no registry.
    template <typename T>
    [[nodiscard]] std::string pathOf(const assets::Asset<T>& asset) const {
        if (asset.isNull() || m_assets == nullptr) {
            return {};
        }
        return std::string(m_assets->path(asset.id()));
    }

private:
    const std::unordered_map<ecs::Entity, u64>* m_ids;
    const assets::AssetRegistry* m_assets;
};

/// What a codec sees while a scene is read: the entities of the file by id, and the registry that loads
/// assets.
class SceneReadContext {
public:
    /// A context for the file's ids `entities` and the assets of `assets`, which must outlive it; `assets`
    /// may be null. With `background`, load() is loadAsync().
    SceneReadContext(const std::unordered_map<u64, ecs::Entity>& entities, assets::AssetRegistry* assets,
                     bool background = false) noexcept
        : m_entities(&entities), m_assets(assets), m_background(background) {}

    /// The new entity of the file's id `id`, or a null entity.
    [[nodiscard]] ecs::Entity entityOf(u64 id) const;
    /// Whether assets can be loaded: readScene() was given a registry.
    [[nodiscard]] bool hasAssets() const noexcept { return m_assets != nullptr; }
    /// The asset at `path`, loaded through the registry (a path that the game made in code is found as it is
    /// registered, so it has to be registered before the scene is read); a null asset without a registry. It
    /// may still be loading (SceneReadOptions::background), so a codec keeps it and does not look inside.
    template <typename T>
    [[nodiscard]] assets::Asset<T> load(std::string_view path) const {
        if (m_assets == nullptr) {
            return {};
        }
        return m_background ? m_assets->loadAsync<T>(path) : m_assets->load<T>(path);
    }

private:
    const std::unordered_map<u64, ecs::Entity>* m_entities;
    assets::AssetRegistry* m_assets;
    bool m_background;
};

/// How a codec took a member of a component.
enum class SceneMember : u8 {
    /// The codec has no member of that name.
    Unknown,
    /// Read into the component.
    Read,
    /// It is the codec's member, but the value cannot be used.
    Bad,
};

/// A member that a codec holds, for tools that show a component.
struct SceneMemberInfo {
    /// The member's name in the file.
    std::string_view name{};
    /// For an asset by its path, the extensions of the files it can be, "png tsheet"; empty for other data.
    std::string_view files{};
};

/// Reads and writes what the field table of a component type cannot hold: an asset, a variant, a list.
/// Specialize it for a type and add the type to a schema; the field table (if the type has one) handles the
/// plain fields and the codec the other members of the component's JSON object.
///
///     template <> struct teserra::scene::SceneCodec<Camera> {
///         static void write(assets::JsonWriter& json, const Camera& value, const Camera& defaults,
///                           const SceneWriteContext& context);   // key(...) and a value, for each member
///         static SceneMember read(std::string_view member, const assets::JsonValue& value, Camera& target,
///                                 const SceneReadContext& context);
///         // Optional, for tools: what read() takes.
///         static constexpr std::array kMembers{SceneMemberInfo{.name = "projection"}};
///     };
///
/// read() takes null for an asset that a tool takes away.
template <typename T>
struct SceneCodec {};

namespace detail {

template <typename T>
concept HasSceneCodec = requires { SceneCodec<T>::write; };

template <typename T>
concept HasSceneMembers = requires { SceneCodec<T>::kMembers; };

} // namespace detail

/// One component of a loaded entity that the schema does not know (written by a newer engine, or by a plugin
/// that is not loaded): its name and its value as compact JSON, kept so that saving the scene writes it back.
struct UnknownComponent {
    /// The component's name in the file.
    std::string name;
    /// The component's value as compact JSON.
    std::string json;
};

/// The components an entity carried from a file without the schema knowing them.
struct UnknownComponents {
    /// The components, in the order the file had them.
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
        /// The registered name of the component, as a file writes it.
        std::string_view name;
        /// What the world knows about the component type.
        const ecs::ComponentMeta* meta = nullptr;
        /// Whether the entity has it, a tag included.
        bool (*has)(const ecs::World&, ecs::Entity) = nullptr;
        /// The component's memory; nullptr for a tag or an entity without it.
        void* (*get)(ecs::World&, ecs::Entity) = nullptr;
        /// Gives the entity a default-constructed component and returns its memory (nullptr for a tag).
        void* (*add)(ecs::World&, ecs::Entity) = nullptr;
        /// Takes the component off the entity.
        void (*remove)(ecs::World&, ecs::Entity) = nullptr;
        /// Called once the fields of the component are read and the entities they refer to exist; nullptr for
        /// most. The Parent component builds the Children of its parent here.
        void (*finish)(ecs::World&, ecs::Entity) = nullptr;
        /// A default-constructed component, which saved fields are compared with.
        std::shared_ptr<const void> defaults;
        /// The codec of the type, for the members its field table cannot hold; nullptr without one.
        void (*writeExtra)(assets::JsonWriter&, const void* value, const void* defaults,
                           const SceneWriteContext&) = nullptr;
        /// Reads one member that the field table cannot hold; nullptr without a codec.
        SceneMember (*readExtra)(std::string_view member, const assets::JsonValue&, void* target,
                                 const SceneReadContext&) = nullptr;
        /// The members that the codec holds, if it says so (SceneCodec::kMembers).
        std::span<const SceneMemberInfo> members{};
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
            entry.get = [](ecs::World& world, ecs::Entity entity) -> void* {
                return world.tryGet<T>(entity);
            };
            entry.add = [](ecs::World& world, ecs::Entity entity) -> void* { return &world.add<T>(entity); };
            entry.defaults = std::make_shared<const T>();
        }
        entry.remove = [](ecs::World& world, ecs::Entity entity) { world.remove<T>(entity); };
        entry.finish = finish;
        if constexpr (detail::HasSceneCodec<T>) {
            entry.writeExtra = [](assets::JsonWriter& json, const void* value, const void* defaults,
                                  const SceneWriteContext& context) {
                SceneCodec<T>::write(json, *static_cast<const T*>(value), *static_cast<const T*>(defaults),
                                     context);
            };
            entry.readExtra = [](std::string_view member, const assets::JsonValue& value, void* target,
                                 const SceneReadContext& context) {
                return SceneCodec<T>::read(member, value, *static_cast<T*>(target), context);
            };
            if constexpr (detail::HasSceneMembers<T>) {
                entry.members = SceneCodec<T>::kMembers;
            }
        }
        insert(std::move(entry));
    }

    /// The entry named `name`, or nullptr.
    [[nodiscard]] const Entry* find(std::string_view name) const noexcept;
    /// The entries in the order they were added, which is the order components are written in.
    [[nodiscard]] std::span<const Entry> entries() const noexcept { return m_entries; }

    /// Turns the JSON of a file of version `from` into the JSON of version `from + 1`, including its
    /// "version" member. Nothing is registered for it while kSceneFileVersion is 1, the first one.
    using Migration = std::function<Result<std::string>(const assets::JsonValue& root)>;
    /// Registers the function that turns a file of version `from` into the text of version `from` + 1.
    void addMigration(i64 from, Migration migration);
    /// The migration of version `from`, or an empty function.
    [[nodiscard]] const Migration& migration(i64 from) const noexcept;

    /// The engine's own components that a file can hold: Name, Transform, Parent, the camera components,
    /// ParallaxLayer, Collider, RigidBody2D, Collider2D, PointLight2D and Disabled, and with the renderer
    /// Camera, SpriteRenderer, TilemapRenderer, Tilemap and Text.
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
    /// The registry that knows the virtual paths of the assets the components refer to (sprites, tilesets,
    /// fonts). Without one an asset is not written, and the log says so.
    const assets::AssetRegistry* assets = nullptr;
};

/// How readScene() loads the assets that components refer to.
struct SceneReadOptions {
    /// Loads them by path. Without one the components keep no asset, and the log says so.
    assets::AssetRegistry* assets = nullptr;
    /// Loads them in the background (assets::AssetRegistry::loadAsync(), #990): the entities are made at
    /// once, with assets that are still loading and that nothing draws or plays until they are ready. For a
    /// level that is read behind a loading screen (engine::SceneTransition). The prefabs a scene uses load at
    /// once.
    bool background = false;
};

/// The value of the codec member `member` of `component` (an object of `entry`'s type) as compact JSON, such
/// as
/// "\"assets://hero.png\"" for an asset, as a scene file writes it; std::nullopt when the codec writes
/// nothing for it (a default value, such as no asset) or `entry` has no codec. Assets are written as `assets`
/// knows them. For tools that show a member the field table cannot hold (#1023).
[[nodiscard]] std::optional<std::string> codecMemberJson(const SceneSchema::Entry& entry,
                                                         const void* component, std::string_view member,
                                                         const assets::AssetRegistry* assets);

/// Reads `valueJson` into the codec member `member` of `component` (an object of `entry`'s type), as a scene
/// file is read, loading an asset through `assets`. Errors: InvalidData (the JSON does not parse, or the
/// codec cannot use the value), NotFound (`entry` has no codec, or its codec has no such member).
[[nodiscard]] Result<void> setCodecMember(const SceneSchema::Entry& entry, void* component,
                                          std::string_view member, std::string_view valueJson,
                                          assets::AssetRegistry* assets);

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
    /// wrong type or out of range, an entity id that no entity has, an asset that cannot be loaded.
    u32 skippedMembers = 0;
};

/// Reads `json` into new entities of `world`, with the components of the schema, a StableId each, and the
/// references between them mapped to the new entities. A file of an older version is migrated first. An
/// unknown component is kept, a member that cannot be used is skipped and counted (and logged), and the rest
/// loads; a file that is not a scene (not JSON, no entities, a duplicate id, a version that is newer than
/// kSceneFileVersion or that has no migration) fails with the reason and leaves `world` as it was.
[[nodiscard]] Result<SceneLoad> readScene(ecs::World& world, const SceneSchema& schema, std::string_view json,
                                          const SceneReadOptions& options = {});

/// Reads `json` again into the entities that an earlier readScene() or reloadScene() made (`previous`), found
/// by their StableId, for a scene file that changed while the game runs (#671). An entity that is in both
/// keeps its identity (handles to it stay valid): its components of the schema, its prefab instance and its
/// place in the hierarchy are taken off and read from the file again, while what a game added that the schema
/// does not know stays. An entity of `previous` that the file no longer has is destroyed with its instance
/// parts, and an entity that only the file has is made. A game's runtime changes to the entities of the file
/// (a moved player) are lost, as they are with any reload. Nothing is touched if the file cannot be read. The
/// result lists the entities in the order of the file, to be passed as `previous` next time.
[[nodiscard]] Result<SceneLoad> reloadScene(ecs::World& world, const SceneSchema& schema,
                                            std::string_view json, const SceneLoad& previous,
                                            const SceneReadOptions& options = {});

/// The text of a scene file as an asset (`*.tscene`), so that the registry reloads it when the file
/// changes and `version()` tells that it did.
struct SceneFile {
    /// The text of the file, JSON.
    std::string json;
};

/// Loads scene files (`.tscene`; `.json` too, the name of files made before docs/adr/0039) as SceneFile
/// assets. Registered by registerSceneAssetLoaders().
class SceneFileLoader final : public assets::AssetLoader<SceneFile> {
public:
    /// The name of the asset type, "SceneFile".
    [[nodiscard]] std::string_view typeName() const override { return "SceneFile"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<SceneFile> load(assets::AssetLoadContext& context,
                                         std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the text in place; a file that is not JSON leaves the old one.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      SceneFile& asset) override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"tscene", "json"};
};

/// Adds the engine's components that need codecs to `schema` (Camera, SpriteRenderer, TilemapRenderer,
/// Tilemap and Text): defined with the renderer's scene sources, so only in a build with the renderer.
/// SceneSchema::builtIn() calls it.
void registerRenderSceneComponents(SceneSchema& schema);

/// Adds AudioSource (a codec: its clip by path, its bus by name) and AudioListener to `schema`: defined with
/// the audio sources, so only in a build with the audio module. SceneSchema::builtIn() calls it.
void registerAudioSceneComponents(SceneSchema& schema);
/// Adds the components of skeletal characters (Skeleton, BoneAttachment) to `schema`; in the assets build.
void registerSkeletonSceneComponents(SceneSchema& schema);

/// Adds the components that play animations (AnimationPlayer, Animator) to `schema`; in the assets build.
/// SceneSchema::builtIn() calls it.
void registerAnimationSceneComponents(SceneSchema& schema);
/// Adds the components of physics.hpp and character_controller.hpp.
void registerPhysicsSceneComponents(SceneSchema& schema);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::StableId, "StableId");
TESERRA_COMPONENT(teserra::scene::UnknownComponents, "UnknownComponents");

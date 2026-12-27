#pragma once

// Prefabs (docs/adr/0034-scene-file-format.md, docs/architecture/ecs.md#prefabs, #663): an entity tree stored
// as a `*.tprefab` asset, made again and again by a scene or by gameplay code, with the changes of an
// instance kept as overrides on top of it.
//
//   scene::registerSceneAssetLoaders(app.assets());                  // the App does this
//   const Result<ecs::Entity> goblin = scene::spawnPrefab(level.world(), schema,
//                                                         "assets://prefabs/goblin.tprefab", {.assets =
//                                                         &registry});
//   (void)scene::setPrefabOverride(level.world(), schema, *goblin, "2/SpriteRenderer/tint", "[1, 0, 0, 1]",
//   {.assets = &registry});
//
// A prefab file is a scene file with a `"root"` member that names the entity everything else hangs from:
// `{"version": 1, "root": "1", "entities": [{"id": "1", "components": {...}}, {"id": "2", "components":
// {"Parent":
// {"entity": "1"}}}]}`. The ids are the prefab's own. An entity of a prefab or of a scene may instead be an
// instance of another prefab, `{"id": "3", "prefab": "assets://prefabs/sword.tprefab", "overrides":
// [...]}`: the other prefab's entities are made under it, and its `components` (a Transform, a Parent) are
// applied to its root.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/scene_file.hpp>

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// A prefab asset: the text of its file, checked to be a JSON object with a root and a list of entities. What
/// is in the entities is checked when it is made, against the schema it is made with.
struct Prefab {
    /// The text of the file, JSON.
    std::string json;
};

/// Loads prefab files (`.tprefab`; `.json` too, the name of files made before docs/adr/0039) as Prefab
/// assets.
class PrefabLoader final : public assets::AssetLoader<Prefab> {
public:
    /// The name of the asset type, "Prefab".
    [[nodiscard]] std::string_view typeName() const override { return "Prefab"; }
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<Prefab> load(assets::AssetLoadContext& context,
                                      std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the text in place (a file that is not a prefab leaves the old
    /// one).
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      Prefab& asset) override;

private:
    static constexpr std::array<std::string_view, 2> kExtensions{"tprefab", "json"};
};

/// Registers the loaders of the scene module with `registry`: prefabs, scenes, clips, animators, state
/// machines, dialogues and, with the renderer, tilesets (`.ttileset`). The App does it for its own registry.
void registerSceneAssetLoaders(assets::AssetRegistry& registry);

/// One change that an instance makes to its prefab: the field at `path`, `"<entity id>/<Component>/<field>"`
/// with the id of an entity of the prefab (and, for an entity that is itself an instance, `"<instance
/// id>/<its entity id>/<Component>/<field>"`), is set to `json`, one JSON value as the scene file writes the
/// field.
struct PrefabOverride {
    /// Which field: see above.
    std::string path;
    /// The value, as one JSON value.
    std::string json;
};

/// On the root of an instance: which prefab it was made from and what it changes. A scene saves such an
/// entity as
/// `{"prefab": ..., "overrides": [...]}` and not as the entities it was expanded into.
struct PrefabInstance {
    /// The virtual path of the prefab file.
    std::string prefab;
    /// What the instance changes, in the order it was set.
    std::vector<PrefabOverride> overrides;
    /// The id that the prefab gives its root entity, which the paths of overrides name it by.
    u64 rootId = 0;
    /// The version of the prefab asset (Asset::version(), which counts its reloads) the instance was made
    /// from: refreshPrefabInstances() makes the instance again when the asset has a newer one.
    u32 version = 0;
};

/// On every entity an instance was expanded into, but its root: the root of the instance and the id of this
/// entity in the prefab. The entities of an instance are not saved by a scene; the instance is.
struct PrefabPart {
    /// The root of the instance.
    ecs::Entity instance{};
    /// The id of this entity in the prefab.
    u64 source = 0;
};

/// The deepest chain of prefabs within prefabs that is made; a deeper one is a cycle.
inline constexpr int kMaxPrefabDepth = 16;

/// Makes the entities of the prefab at `path` (loaded through `options.assets`) and returns their root, which
/// has a PrefabInstance. With a `parent` the root is attached to it. Errors: no asset registry, a prefab that
/// does not load or is not a prefab (no root, a root that is not among its entities, a bad id), a prefab
/// within itself. A member of the prefab that cannot be used is skipped and logged, like in a scene.
[[nodiscard]] Result<ecs::Entity> spawnPrefab(ecs::World& world, const SceneSchema& schema,
                                              std::string_view path, const SceneReadOptions& options,
                                              ecs::Entity parent = {});

/// Changes the field at `path` (see PrefabOverride) of the instance `instance` to `valueJson`, and remembers
/// it in the instance's PrefabInstance so that a scene saves it and a new instance of the same file can
/// repeat it. Errors, with nothing changed: `instance` is not an instance, a path that does not name an
/// entity, a component that it has and a field of it, or a value that the field cannot take.
[[nodiscard]] Result<void> setPrefabOverride(ecs::World& world, const SceneSchema& schema,
                                             ecs::Entity instance, std::string_view path,
                                             std::string_view valueJson, const SceneReadOptions& options);

/// Destroys the entities under the root of a prefab instance (the entities it was expanded into, and the ones
/// of the prefabs inside), and leaves the root. Parents are kept consistent.
void destroyPrefabParts(ecs::World& world, ecs::Entity root);

/// Makes the instances again whose prefab was reloaded (the asset has a newer version than the instance was
/// made from), or that have a prefab inside that was: the entities under the root are destroyed and made
/// again from the new file, the overrides of the instance are applied to them, and the root stays the same
/// entity with its `Transform`, `Parent`, `Disabled` and the components a game added that the schema does not
/// know. What a game attached to the entities under the root is lost with them. A prefab that does not load
/// leaves its instances as they are. Returns how many instances were made again. Call it after the registry
/// reloaded changed files (the App's hot reload); it needs `options.assets`.
[[nodiscard]] u32 refreshPrefabInstances(ecs::World& world, const SceneSchema& schema,
                                         const SceneReadOptions& options);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::PrefabInstance, "PrefabInstance");
TESERRA_COMPONENT(teserra::scene::PrefabPart, "PrefabPart");

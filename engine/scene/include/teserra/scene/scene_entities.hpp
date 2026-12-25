#pragma once

// Some entities of a scene as text, and that text back (docs/architecture/ecs.md#some-entities-of-a-scene,
// #1019): what undo, copy and paste and duplicate in a tool are made of. The text is a scene file that holds
// only the entities given, with references to the others of the scene by their StableId.
//
//   const Result<std::string> before = writeEntities(world, schema, entityTree(world, door));
//   destroyTree(world, door);                              // the edit
//   updateEntities(world, schema, *before);                // undone: the same entities, the same ids
//   copyEntities(world, schema, *before);                  // or a copy of them with ids of their own

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/scene_file.hpp>

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// `root` and everything below it in the hierarchy, each parent before its children, in the order they were
/// attached. Empty for an entity that is not alive.
[[nodiscard]] std::vector<ecs::Entity> entityTree(ecs::World& world, ecs::Entity root);

/// `entities` as the text of a scene file, in the format of writeScene(): each entity with its id and its
/// components, an instance of a prefab as its path and its overrides. A reference to an entity of the scene
/// that is not among them is written as its id, so the text read back points to it again. Every entity the
/// scene saves gets a StableId first, as writeScene() gives them, and so does each of `entities`, even one
/// with nothing saved. An entity inside a prefab instance, or one that is not alive, is left out.
[[nodiscard]] Result<std::string> writeEntities(ecs::World& world, const SceneSchema& schema,
                                                std::span<const ecs::Entity> entities,
                                                const SceneWriteOptions& options = {});

/// The entities of the scene, other than `targets`, whose components refer to one of `targets`: a camera that
/// follows it, a child of it, an emitter that it feeds. A reference held by a codec counts as one held by a
/// field. A tool writes them with what it deletes, so that undoing the delete points them at it again (the
/// entities a deleted one is made again as are new ones). Each saved entity is written twice to find out, so
/// this costs about two saves of the scene.
[[nodiscard]] std::vector<ecs::Entity> entitiesReferringTo(ecs::World& world, const SceneSchema& schema,
                                                           std::span<const ecs::Entity> targets);

/// Reads text that writeEntities() or writeScene() made back onto the entities it came from, found by their
/// StableId, as reloadScene() does for each: its components of the schema, its prefab instance and its parent
/// are taken off and read again, while what the schema does not know stays and handles to it stay valid. An
/// entity that is gone is made again with its id. A reference names an entity of the text or any other of
/// the world with that id. Entities of the world that the text does not have are left alone. Nothing is
/// touched if the text cannot be read. The result lists the entities in the order of the text.
[[nodiscard]] Result<SceneLoad> updateEntities(ecs::World& world, const SceneSchema& schema,
                                               std::string_view json, const SceneReadOptions& options = {});

/// Reads text that writeEntities() or writeScene() made as new entities, each with a new StableId (from
/// `newId`, or random ones; an id the world has already is asked again). A reference to an entity of the
/// text points to its copy, and one to any other entity of the world with that id points to it, so a copy
/// of a child keeps the parent of the original. Nothing is made if the text cannot be read. The result lists
/// the copies in the order of the text.
[[nodiscard]] Result<SceneLoad> copyEntities(ecs::World& world, const SceneSchema& schema,
                                             std::string_view json, const SceneReadOptions& options = {},
                                             const std::function<u64()>& newId = {});

/// Destroys `root` and everything below it at once (not at the next transform update, as destroying the root
/// alone does), with the entities inside prefab instances, and takes `root` out of its parent's Children.
/// Nothing for an entity that is not alive.
void destroyTree(ecs::World& world, ecs::Entity root);

} // namespace teserra::scene

#pragma once

// The edits every editor offers, each one step of the document's history (docs/architecture/editor.md#edits,
// #1021): making, deleting, duplicating, copying and pasting entities, parents, names and components. Each is
// Document::change() with the entities it touches, so none has undo code of its own; a tool's own edit is
// written the same way.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/document.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::editor {

/// Makes an entity called `name` with a Transform, below `parent` if it is not null, and selects it. Returns
/// the entity.
Result<ecs::Entity> createEntity(Document& document, std::string name, ecs::Entity parent = {});

/// Makes an entity that shows the picture at `texturePath` (a virtual path, such as "assets://hero.png"),
/// named after the file, at the world point `position`, and selects it: what dropping a picture in the
/// viewport does (#1023). Errors: the document has no asset registry (DocumentOptions::assets).
Result<ecs::Entity> placeSprite(Document& document, std::string_view texturePath, Vec2 position);

/// Makes an instance of the prefab at `prefabPath` at the world point `position` and selects it: what
/// dropping a prefab in the viewport does (#1023). Errors: no asset registry, and those of
/// scene::spawnPrefab().
Result<ecs::Entity> placePrefab(Document& document, std::string_view prefabPath, Vec2 position);

/// Destroys `entities` and everything below them. The entities that refer to them are written with the edit,
/// so undoing it points them at the entities again (a camera at the door it followed).
Result<void> deleteEntities(Document& document, std::span<const ecs::Entity> entities);

/// `entities` and everything below them as text for the clipboard, which pasteEntities() reads, in this
/// document or another. A reference to an entity that is not copied stays the id of that entity. Not an edit.
[[nodiscard]] Result<std::string> copyEntities(Document& document, std::span<const ecs::Entity> entities);

/// Makes copies of the entities in `text`, which copyEntities() wrote, with ids of their own, and selects the
/// top ones. A copied child keeps the parent of the original if it is in this document.
Result<std::vector<ecs::Entity>> pasteEntities(Document& document, std::string_view text);

/// Copies `entities` and everything below them next to the originals and selects the copies: Ctrl+D.
Result<std::vector<ecs::Entity>> duplicateEntities(Document& document, std::span<const ecs::Entity> entities);

/// Puts `children` below `parent`, or at the top of the scene when `parent` is null. Their Transform stays as
/// it is, so it is now relative to the new parent. Fails, changing nothing, if `parent` is one of them or
/// below one of them.
Result<void> setParent(Document& document, std::span<const ecs::Entity> children, ecs::Entity parent);

/// Gives `entity` the name `name` (a Name component), or takes its name off when `name` is empty.
Result<void> rename(Document& document, ecs::Entity entity, std::string name);

/// Gives `entity` a default component of the schema called `component`. Fails if the schema has no component
/// of that name; nothing for an entity that has it already.
Result<void> addComponent(Document& document, ecs::Entity entity, std::string_view component);

/// Takes the component of the schema called `component` off `entity`. Fails if the schema has no component of
/// that name; nothing for an entity without it.
Result<void> removeComponent(Document& document, ecs::Entity entity, std::string_view component);

} // namespace teserra::editor
